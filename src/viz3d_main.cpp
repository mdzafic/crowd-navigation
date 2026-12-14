// crowd_viz3d: 3D prikaz iste simulacije (prototip, "Hitman crowd" stil).
//
// Simulacija ostaje 2D (ORCA u ravni), ovdje se samo drugacije crta:
//   2D (x, y)  ->  3D (X = x, Y = visina, Z = y)
// Agenti su za sada proceduralne figure ljudi (trup, glava, ruke, noge) sa
// animacijom hoda: korak napreduje proporcionalno predjenom putu, pa noge
// ne "klize", a agent koji stoji ne mase nogama. Kasnije se figura moze
// zamijeniti pravim animiranim modelom (npr. Mixamo -> glTF).
//
// Simulacija radi u realnom vremenu (korak p.dt), a izmedju dva koraka se
// pozicije linearno interpoliraju da kretanje bude glatko pri 60 FPS.
//
// Upotreba: crowd_viz3d [mapa.txt] [N]

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "map.hpp"
#include "metrics.hpp"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "scenario.hpp"
#include "sim.hpp"
#include "viz_icon.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif

using namespace crowd;

namespace
{
    constexpr float WALL_H = 2.6f;      // visina zidova [m]
    constexpr float LOD_DIST = 45.f;    // dalje od ovoga: pojednostavljena figura

    // ---------------- osvjetljenje (jednostavan Lambert + magla) ----------------
    const char* LIT_VS = R"(#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
out vec3 fragNormal;
out vec4 fragColor;
out vec3 fragPos;
void main() {
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    fragColor = vertexColor;
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

    const char* LIT_FS = R"(#version 330
in vec3 fragNormal;
in vec4 fragColor;
in vec3 fragPos;
uniform vec4 colDiffuse;
uniform vec3 camPos;
uniform float fogStart;
out vec4 finalColor;
void main() {
    vec3 n = normalize(fragNormal);
    vec3 L = normalize(vec3(0.45, 1.0, 0.3));
    float diff = abs(dot(n, L));                  // abs: zidovi su jednostrani
    float sky = 0.5 + 0.5 * n.y;                  // nebo odozgo svjetlije
    vec3 base = colDiffuse.rgb * fragColor.rgb;
    vec3 c = base * (0.30 + 0.15 * sky + 0.65 * diff);
    float d = length(fragPos - camPos);
    float fog = clamp((d - fogStart) / (2.0 * fogStart), 0.0, 0.6);
    c = mix(c, vec3(0.62, 0.68, 0.76), fog);
    finalColor = vec4(c, colDiffuse.a * fragColor.a);
})";

    Vector3 to3(float x, float y, float h = 0.f) { return {x, h, y}; }

    // ---------------- geometrija mape ----------------
    struct MeshBuilder
    {
        std::vector<float> v, n;

        void tri(Vector3 a, Vector3 b, Vector3 c, Vector3 nn)
        {
            for (Vector3 p : {a, b, c})
            {
                v.insert(v.end(), {p.x, p.y, p.z});
                n.insert(n.end(), {nn.x, nn.y, nn.z});
            }
        }
        void quad(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 nn)
        {
            tri(a, b, c, nn);
            tri(a, c, d, nn);
        }
        // Mesh bez indeksa (raylib indeksi su 16-bitni, velike mape bi prekoracile).
        Mesh build() const
        {
            Mesh m{};
            m.vertexCount = static_cast<int>(v.size() / 3);
            m.triangleCount = m.vertexCount / 3;
            m.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned>(v.size() * sizeof(float))));
            m.normals = static_cast<float*>(MemAlloc(static_cast<unsigned>(n.size() * sizeof(float))));
            std::copy(v.begin(), v.end(), m.vertices);
            std::copy(n.begin(), n.end(), m.normals);
            UploadMesh(&m, false);
            return m;
        }
    };

    // Zidovi: svaki segment granice izvucen u vertikalni pravougaonik,
    // plus "poklopac" na vrhu zid-celija (redovi spojeni u duze pravougaonike).
    Mesh build_walls(const Map& map)
    {
        MeshBuilder b;
        for (const Segment& s : map.segments)
        {
            // slobodan prostor je lijevo od a->b (det > 0): normala gleda tamo
            const float ex = s.b.x - s.a.x, ey = s.b.y - s.a.y;
            const float len = std::sqrt(ex * ex + ey * ey);
            if (len < 1e-6f) continue;
            const Vector3 nn{-ey / len, 0.f, ex / len};
            b.quad(to3(s.a.x, s.a.y, 0.f), to3(s.b.x, s.b.y, 0.f),
                   to3(s.b.x, s.b.y, WALL_H), to3(s.a.x, s.a.y, WALL_H), nn);
        }
        if (!map.exact)
        {
            const Vector3 up{0.f, 1.f, 0.f};
            for (int cy = 0; cy < map.h; ++cy)
            {
                int cx = 0;
                while (cx < map.w)
                {
                    if (!map.isWall(cx, cy)) { ++cx; continue; }
                    const int x0 = cx;
                    while (cx < map.w && map.isWall(cx, cy)) ++cx;
                    const float ax = x0 * map.cell, bx = cx * map.cell;
                    const float ay = cy * map.cell, by = (cy + 1) * map.cell;
                    b.quad(to3(ax, ay, WALL_H), to3(bx, ay, WALL_H),
                           to3(bx, by, WALL_H), to3(ax, by, WALL_H), up);
                }
            }
        }
        return b.build();
    }

    // Pod: cijela mapa (zidovi ga ionako pokrivaju) ili, za tacnu mapu,
    // samo slobodni poligoni.
    Mesh build_floor(const Map& map)
    {
        MeshBuilder b;
        const Vector3 up{0.f, 1.f, 0.f};
        if (map.exact)
        {
            for (const auto& poly : map.free_polys)
            {
                const std::vector<Vec2> t = triangulate(poly);
                for (std::size_t k = 0; k + 2 < t.size(); k += 3)
                    b.tri(to3(t[k].x, t[k].y), to3(t[k + 1].x, t[k + 1].y),
                          to3(t[k + 2].x, t[k + 2].y), up);
            }
        }
        else
        {
            const float w = map.widthWorld(), h = map.heightWorld();
            b.quad(to3(0, 0), to3(w, 0), to3(w, h), to3(0, h), up);
        }
        return b.build();
    }

    // ---------------- figura covjeka ----------------
    // Jedinicni cilindar (osa Y, 0..1, radijus 1) i sfera (radijus 1): svaki dio
    // tijela je jedan od njih, skaliran i postavljen matricom.
    struct Body
    {
        Mesh cyl{}, sph{};
        Material mat{};

        void limb(Vector3 p0, Vector3 p1, float r, Color c)
        {
            // Valjak je simetrican: crtaj ga uvijek odozdo prema gore. Za smjer tacno
            // nadolje (noga kad agent stoji) QuaternionFromVector3ToVector3 nema
            // jednoznacnu osu i vraca "bez rotacije", pa bi noga isla od kuka navise.
            if (p1.y < p0.y) std::swap(p0, p1);
            const Vector3 d = Vector3Subtract(p1, p0);
            const float len = Vector3Length(d);
            if (len < 1e-5f) return;
            const Quaternion q = QuaternionFromVector3ToVector3({0.f, 1.f, 0.f}, Vector3Scale(d, 1.f / len));
            const Matrix m = MatrixMultiply(MatrixMultiply(MatrixScale(r, len, r), QuaternionToMatrix(q)),
                                            MatrixTranslate(p0.x, p0.y, p0.z));
            mat.maps[MATERIAL_MAP_DIFFUSE].color = c;
            DrawMesh(cyl, mat, m);
        }
        void ball(Vector3 p, float r, Color c)
        {
            mat.maps[MATERIAL_MAP_DIFFUSE].color = c;
            DrawMesh(sph, mat, MatrixMultiply(MatrixScale(r, r, r), MatrixTranslate(p.x, p.y, p.z)));
        }
    };

    // Stanje prikaza jednog agenta (ne utice na simulaciju).
    struct Look
    {
        float heading = 0.f;   // ugao u ravni (0 = +Z)
        float phase = 0.f;     // faza hoda [rad]
        float amp = 0.f;       // amplituda hoda 0..1 (0 = stoji)
        Color shirt{}, pants{}, skin{}, hair{};
    };

    float wrap_pi(float a)
    {
        while (a > PI) a -= 2.f * PI;
        while (a < -PI) a += 2.f * PI;
        return a;
    }

    // Jedan covjek visine ~1.75 m na poziciji p (tlo), okrenut ka heading.
    void draw_person(Body& b, Vector3 p, const Look& L, bool lod)
    {
        const Vector3 F{std::sin(L.heading), 0.f, std::cos(L.heading)};   // naprijed
        const Vector3 S{F.z, 0.f, -F.x};                                     // u stranu
        auto at = [&](float side, float fwd, float h) {
            return Vector3{p.x + S.x * side + F.x * fwd, h, p.z + S.z * side + F.z * fwd};
        };

        if (lod)   // daleko: trup + glava, dva poziva umjesto deset
        {
            b.limb(at(0, 0, 0.f), at(0, 0, 1.45f), 0.17f, L.shirt);
            b.ball(at(0, 0, 1.6f), 0.12f, L.skin);
            return;
        }

        const float sw = L.amp * std::sin(L.phase);                 // zamah lijeve noge naprijed
        const float liftL = L.amp * 0.10f * std::max(0.f, std::cos(L.phase));
        const float liftR = L.amp * 0.10f * std::max(0.f, -std::cos(L.phase));
        const float bob = L.amp * 0.025f * std::abs(std::cos(L.phase));   // tijelo lagano gore-dolje

        // noge (kuk -> stopalo)
        b.limb(at(0.10f, 0, 0.92f + bob), at(0.10f, 0.30f * sw, 0.06f + liftL), 0.075f, L.pants);
        b.limb(at(-0.10f, 0, 0.92f + bob), at(-0.10f, -0.30f * sw, 0.06f + liftR), 0.075f, L.pants);
        b.ball(at(0.10f, 0.30f * sw + 0.05f, 0.05f + liftL), 0.07f, DARKGRAY);   // cipele
        b.ball(at(-0.10f, -0.30f * sw + 0.05f, 0.05f + liftR), 0.07f, DARKGRAY);

        // karlica + trup
        b.limb(at(0, 0, 0.85f + bob), at(0, 0, 1.0f + bob), 0.17f, L.pants);
        b.limb(at(0, 0, 0.98f + bob), at(0, 0, 1.46f + bob), 0.18f, L.shirt);
        b.ball(at(0, 0, 1.46f + bob), 0.18f, L.shirt);   // ramena zaobljena

        // ruke: suprotno od noge na istoj strani
        b.limb(at(0.22f, 0, 1.42f + bob), at(0.25f, -0.22f * sw, 0.88f + bob), 0.05f, L.shirt);
        b.limb(at(-0.22f, 0, 1.42f + bob), at(-0.25f, 0.22f * sw, 0.88f + bob), 0.05f, L.shirt);
        b.ball(at(0.25f, -0.22f * sw, 0.86f + bob), 0.05f, L.skin);
        b.ball(at(-0.25f, 0.22f * sw, 0.86f + bob), 0.05f, L.skin);

        // vrat + glava + kosa
        b.limb(at(0, 0, 1.5f + bob), at(0, 0, 1.6f + bob), 0.05f, L.skin);
        b.ball(at(0, 0.01f, 1.67f + bob), 0.115f, L.skin);
        b.ball(at(0, -0.015f, 1.71f + bob), 0.105f, L.hair);
    }

    // Boje "civila": raznovrsna odjeca, kao gomila u igrici.
    Look make_look(std::size_t id)
    {
        static const Color shirts[] = {{180, 60, 55, 255}, {60, 90, 160, 255}, {225, 225, 215, 255},
                                       {70, 130, 90, 255}, {200, 160, 60, 255}, {40, 40, 45, 255},
                                       {130, 80, 140, 255}, {90, 150, 170, 255}};
        static const Color pants[] = {{45, 50, 70, 255}, {35, 35, 38, 255}, {95, 80, 60, 255},
                                      {70, 75, 85, 255}, {150, 140, 115, 255}};
        static const Color skins[] = {{241, 200, 170, 255}, {224, 172, 130, 255},
                                      {190, 135, 95, 255}, {130, 90, 60, 255}};
        static const Color hairs[] = {{40, 30, 25, 255}, {90, 60, 35, 255},
                                      {200, 170, 110, 255}, {25, 25, 25, 255}, {150, 150, 150, 255}};
        std::uint32_t h = static_cast<std::uint32_t>(id) * 2654435761u;
        auto pick = [&](std::size_t n) { h = h * 1664525u + 1013904223u; return (h >> 16) % n; };
        Look L;
        L.shirt = shirts[pick(std::size(shirts))];
        L.pants = pants[pick(std::size(pants))];
        L.skin = skins[pick(std::size(skins))];
        L.hair = hairs[pick(std::size(hairs))];
        L.phase = static_cast<float>(pick(628)) * 0.01f;   // da ne hodaju svi u korak
        return L;
    }

    Color color_for_goal(float x, float y, float gx, float gy)
    {
        const float ang = std::atan2(gy - y, gx - x);
        return ColorFromHSV((ang + PI) * RAD2DEG, 0.75f, 0.95f);
    }

    // ---------------- oznake na tlu (bez osvjetljenja) ----------------
    // prsten u ravni tla, na visini c.y
    void ground_ring(Vector3 c, float r0, float r1, Color col, int seg = 24)
    {
        rlBegin(RL_TRIANGLES);
        rlColor4ub(col.r, col.g, col.b, col.a);
        for (int k = 0; k < seg; ++k)
        {
            const float a0 = 2.f * PI * k / seg, a1 = 2.f * PI * (k + 1) / seg;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            rlVertex3f(c.x + r0 * c0, c.y, c.z + r0 * s0);
            rlVertex3f(c.x + r1 * c0, c.y, c.z + r1 * s0);
            rlVertex3f(c.x + r1 * c1, c.y, c.z + r1 * s1);
            rlVertex3f(c.x + r0 * c0, c.y, c.z + r0 * s0);
            rlVertex3f(c.x + r1 * c1, c.y, c.z + r1 * s1);
            rlVertex3f(c.x + r0 * c1, c.y, c.z + r0 * s1);
        }
        rlEnd();
    }

    // marker cilja kao u 2D: prsten + krstic u boji agenta
    void goal_marker(Vector3 g, Color col)
    {
        g.y = 0.03f;
        ground_ring(g, 0.28f, 0.38f, col);
        DrawCube(g, 0.4f, 0.01f, 0.06f, col);
        DrawCube(g, 0.06f, 0.01f, 0.4f, col);
    }

    // zastavica na cilju odabranog agenta (vidi se i iza zidova i iz daljine)
    void goal_flag(Vector3 g, Color col)
    {
        DrawCylinderEx({g.x, 0.f, g.z}, {g.x, 3.0f, g.z}, 0.05f, 0.05f, 8, RAYWHITE);
        const Vector3 a{g.x, 3.0f, g.z}, b{g.x, 2.3f, g.z}, c{g.x + 0.9f, 2.65f, g.z};
        DrawTriangle3D(a, b, c, col);
        DrawTriangle3D(a, c, b, col);
        ground_ring({g.x, 0.03f, g.z}, 0.45f, 0.6f, col, 32);
    }

    // Putanja kojom navigacijsko polje vodi agenta od (x, y) do cilja (gx, gy):
    // isto pravilo kao u simulaciji (NavFields::steer), samo bez drugih agenata.
    std::vector<Vector3> trace_route(const NavFields& nf, int field, float x, float y, float gx, float gy)
    {
        constexpr float STEP = 0.35f;
        std::vector<Vector3> pts{to3(x, y, 0.06f)};
        for (int k = 0; k < 4000; ++k)
        {
            const float ddx = gx - x, ddy = gy - y;
            if (ddx * ddx + ddy * ddy < STEP * STEP) break;
            float ox, oy;
            if (!nf.steer(field, x, y, ox, oy)) break;   // u ciljnoj celiji: pravo na cilj
            const float len = std::sqrt(ox * ox + oy * oy);
            if (len < 1e-6f) break;
            x += ox / len * STEP;
            y += oy / len * STEP;
            if (k % 2 == 1) pts.push_back(to3(x, y, 0.06f));
        }
        pts.push_back(to3(gx, gy, 0.06f));
        return pts;
    }

    float route_length(const std::vector<Vector3>& r)
    {
        float s = 0.f;
        for (std::size_t k = 1; k < r.size(); ++k) s += Vector3Distance(r[k - 1], r[k]);
        return s;
    }

    // ---------------- kamera ----------------
    // Orbit oko tacke na tlu: desni klik = rotacija, lijevi povuci = pomjeranje,
    // tocak = zum. F = prati odabranog agenta iz treceg lica (kamera iza ledja).
    struct OrbitCam
    {
        Vector3 target{};
        float yaw = 0.6f, pitch = 0.9f, dist = 40.f;

        Camera3D camera() const
        {
            Camera3D c{};
            c.target = target;
            c.position = {target.x + dist * std::cos(pitch) * std::sin(yaw),
                          target.y + dist * std::sin(pitch),
                          target.z + dist * std::cos(pitch) * std::cos(yaw)};
            c.up = {0.f, 1.f, 0.f};
            c.fovy = 50.f;
            c.projection = CAMERA_PERSPECTIVE;
            return c;
        }
    };

    // ---------------- dugmad u gornjoj traci ----------------
    struct Button
    {
        Rectangle r{};
        const char* label = "";
        bool active = false;   // ukljucen prekidac (istaknuto)

        bool hover() const { return CheckCollisionPointRec(GetMousePosition(), r); }
        bool clicked() const { return hover() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); }
        void draw() const
        {
            const Color bg = active ? Color{70, 110, 200, 255}
                           : hover() ? Color{70, 70, 85, 255} : Color{45, 45, 55, 255};
            DrawRectangleRec(r, bg);
            DrawRectangleLinesEx(r, 1.f, Color{100, 100, 120, 255});
            const int w = MeasureText(label, 18);
            DrawText(label, static_cast<int>(r.x + (r.width - w) / 2), static_cast<int>(r.y + 7), 18, RAYWHITE);
        }
    };

    float dist_point_segment(Vector2 p, Vector2 a, Vector2 b)
    {
        const Vector2 ab = Vector2Subtract(b, a);
        const float l2 = Vector2LengthSqr(ab);
        const float t = l2 > 0.f ? std::clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / l2, 0.f, 1.f) : 0.f;
        return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
    }
}

int main(int argc, char** argv)
{
#ifdef _OPENMP
    if (!std::getenv("OMP_SCHEDULE")) omp_set_schedule(omp_sched_dynamic, 64);
#endif
    const std::string map_path = argc > 1 ? argv[1] : "maps/raskrsnica_mini.txt";
    const std::size_t n = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 200;
    if (n == 0 || argc > 3)
    {
        std::fputs("Upotreba: crowd_viz3d [mapa.txt|.poly] [N]\n", stderr);
        return 1;
    }

    Map map;
    std::string err;
    if (!Map::load(map_path, map, err))
    {
        std::fprintf(stderr, "Greska pri ucitavanju mape: %s\n", err.c_str());
        return 1;
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1280, 800, "Simulacija navigacije gomile - 3D");
    set_app_icon(true);
    SetExitKey(KEY_NULL);   // ESC ponistava odabir agenta, ne zatvara prozor
    MaximizeWindow();
    SetTargetFPS(60);

    BeginDrawing();
    ClearBackground({18, 18, 24, 255});
    DrawText("Priprema simulacije...", 40, 40, 24, RAYWHITE);
    EndDrawing();

    Params p;
    std::uint64_t seed = 42;   // isti pocetni raspored kao crowd_viz; N = novi raspored (seed + 1)
    Scenario sc = make_map_scenario(map, n, p, seed);
    // unique_ptr: Restart / Novi raspored prave novu simulaciju
    auto sim = std::make_unique<Sim>(sc.agents, sc.world, p, &map);
    std::size_t N = sim->state().size();
    // ciljevi iz scenarija (Sim ne preuredjuje agente u ovom programu, indeksi su stabilni)
    const std::vector<float>& goal_x = sc.agents.gx;
    const std::vector<float>& goal_y = sc.agents.gy;

    // osvjetljenje
    Shader lit = LoadShaderFromMemory(LIT_VS, LIT_FS);
    const int cam_loc = GetShaderLocation(lit, "camPos");
    // magla tek iza cijele mape (pregled odozgo ostaje ostar), u igri bi bila blize
    const float fog_start = 1.5f * std::max(map.widthWorld(), map.heightWorld());
    SetShaderValue(lit, GetShaderLocation(lit, "fogStart"), &fog_start, SHADER_UNIFORM_FLOAT);

    Model walls = LoadModelFromMesh(build_walls(map));
    Model floor = LoadModelFromMesh(build_floor(map));
    walls.materials[0].shader = lit;
    floor.materials[0].shader = lit;

    Body body;
    body.cyl = GenMeshCylinder(1.f, 1.f, 10);
    body.sph = GenMeshSphere(1.f, 8, 10);
    body.mat = LoadMaterialDefault();
    body.mat.shader = lit;

    // stanje prikaza: prethodne i trenutne pozicije za interpolaciju
    std::vector<float> px, py;
    std::vector<Look> look;
    std::vector<Vector3> shown;
    std::vector<Color> goal_col;
    auto init_display = [&]() {
        N = sim->state().size();
        px = sim->state().x;
        py = sim->state().y;
        look.resize(N);
        shown.resize(N);
        goal_col.resize(N);
        for (std::size_t i = 0; i < N; ++i)
        {
            look[i] = make_look(i);
            look[i].heading = std::atan2(goal_x[i] - px[i], goal_y[i] - py[i]);
            shown[i] = to3(px[i], py[i]);
            goal_col[i] = color_for_goal(px[i], py[i], goal_x[i], goal_y[i]);   // kao u 2D
        }
    };
    init_display();

    // pocetni pogled: izbliza, na agenta najblizeg sredistu gomile
    OrbitCam oc;
    auto start_view = [&]() {
        float cx = 0.f, cz = 0.f;
        for (const Vector3& s : shown) { cx += s.x; cz += s.z; }
        cx /= N; cz /= N;
        std::size_t best = 0;
        float bd = 1e30f;
        for (std::size_t i = 0; i < N; ++i)
        {
            const float d = (shown[i].x - cx) * (shown[i].x - cx) + (shown[i].z - cz) * (shown[i].z - cz);
            if (d < bd) { bd = d; best = i; }
        }
        oc.target = {shown[best].x, 0.f, shown[best].z};
        oc.dist = 22.f;
        oc.yaw = 0.6f;
        oc.pitch = 0.65f;
    };
    auto overview = [&]() {
        oc.target = to3(map.widthWorld() / 2.f, map.heightWorld() / 2.f);
        oc.dist = 0.9f * std::max(map.widthWorld(), map.heightWorld());
        oc.yaw = 0.6f;
        oc.pitch = 0.9f;
    };
    start_view();

    bool paused = false, show_goals = false, follow = false;
    long sel = -1;            // odabrani agent (-1 = nijedan)
    float sim_speed = 1.f;    // koraka simulacije u odnosu na realno vrijeme
    float acc = 0.f;          // vrijeme od zadnjeg koraka [s]
    double last_step_ms = 0.0;
    bool finished = false;    // svi na cilju: koraci i vrijeme stoje (do Restart / Novi raspored)

    // stanje misa: lijevi klik bez pomjeranja = odabir agenta, povlacenje = pomjeranje kamere
    bool ldown = false, ldrag = false, rdown = false;
    Vector2 lpress{};

    constexpr int BAR_H = 44, HELP_H = 26;

    auto faster = [&]() { sim_speed = std::min(sim_speed * 2.f, 16.f); };
    auto slower = [&]() { sim_speed = std::max(sim_speed / 2.f, 0.125f); };
    auto toggle_follow = [&]() {
        follow = !follow;
        if (!follow) return;
        if (sel < 0)   // nista odabrano: agent najblizi centru pogleda
        {
            float bd = 1e30f;
            for (std::size_t i = 0; i < N; ++i)
            {
                const float d = Vector3DistanceSqr({shown[i].x, 0.f, shown[i].z}, {oc.target.x, 0.f, oc.target.z});
                if (d < bd) { bd = d; sel = static_cast<long>(i); }
            }
        }
        oc.dist = 7.f;
        oc.pitch = 0.35f;
    };
    // Restart: isti raspored ispocetka. Novi raspored: novi nasumicni startovi i ciljevi.
    // Kamera, brzina i odabrani agent ostaju (agent #i u novom rasporedu je drugi covjek).
    auto restart = [&](bool new_layout) {
        if (new_layout) ++seed;
        BeginDrawing();   // na velikoj mapi gradnja navigacijskih polja traje malo
        ClearBackground({18, 18, 24, 255});
        DrawText("Priprema simulacije...", 40, 40, 24, RAYWHITE);
        EndDrawing();
        sc = make_map_scenario(map, n, p, seed);
        sim = std::make_unique<Sim>(sc.agents, sc.world, p, &map);
        init_display();
        acc = 0.f;
        last_step_ms = 0.0;
        finished = false;
        if (sel >= static_cast<long>(N)) { sel = -1; follow = false; }
    };

    while (!WindowShouldClose())
    {
        const float dt = std::min(GetFrameTime(), 0.1f);
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        const Vector2 mouse = GetMousePosition();
        const bool over_ui = mouse.y < BAR_H || mouse.y > sh - HELP_H;

        // ---------------- dugmad (desno u gornjoj traci) ----------------
        char speed_lbl[16];
        std::snprintf(speed_lbl, sizeof speed_lbl, "x%g", sim_speed);
        Button btn[] = {{{}, "Restart", false},
                        {{}, "Novi raspored", false},
                        {{}, finished ? "Gotovo" : paused ? "Nastavi" : "Pauza", paused && !finished},
                        {{}, "-", false},
                        {{}, speed_lbl, false},
                        {{}, "+", false},
                        {{}, "Ciljevi", show_goals},
                        {{}, "Prati", follow},
                        {{}, "Pocetni pogled", false},
                        {{}, "Pregled mape", false}};
        {
            float x = static_cast<float>(sw) - 8.f;
            for (int k = static_cast<int>(std::size(btn)) - 1; k >= 0; --k)
            {
                const float w = std::max(34.f, static_cast<float>(MeasureText(btn[k].label, 18) + 20));
                x -= w;
                btn[k].r = {x, 7.f, w, 30.f};
                // razmak izmedju grupa: simulacija | pauza | brzina | prikaz | kamera
                x -= (k == 2 || k == 3 || k == 6 || k == 8) ? 14.f : 4.f;
            }
        }
        if (btn[0].clicked()) restart(false);
        if (btn[1].clicked()) restart(true);
        if (btn[2].clicked()) paused = !paused;
        if (btn[3].clicked()) slower();
        if (btn[4].clicked()) sim_speed = 1.f;
        if (btn[5].clicked()) faster();
        if (btn[6].clicked()) show_goals = !show_goals;
        if (btn[7].clicked()) toggle_follow();
        if (btn[8].clicked()) { start_view(); follow = false; }
        if (btn[9].clicked()) { overview(); follow = false; }

        // ---------------- tastatura ----------------
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_C)) show_goals = !show_goals;
        if (IsKeyPressed(KEY_F)) toggle_follow();
        if (IsKeyPressed(KEY_R)) restart(false);   // kao u crowd_viz
        if (IsKeyPressed(KEY_N)) restart(true);
        if (IsKeyPressed(KEY_V)) { start_view(); follow = false; }
        if (IsKeyPressed(KEY_M)) { overview(); follow = false; }
        if (IsKeyPressed(KEY_ESCAPE) && sel >= 0) { sel = -1; follow = false; }
        if (IsKeyPressed(KEY_TAB)) sel = (sel + 1) % static_cast<long>(N);
        // +/- kao znakovi, ne fizicki tasteri: radi na svakom rasporedu tastature
        for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
        {
            if (ch == '+') faster();
            if (ch == '-') slower();
        }

        // ---------------- mis ----------------
        const Camera3D cam_before = oc.camera();
        const Vector2 md = GetMouseDelta();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !over_ui) { ldown = true; ldrag = false; lpress = mouse; }
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !over_ui) rdown = true;
        if (!IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) rdown = false;

        if (ldown && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        {
            if (!ldrag && Vector2Distance(mouse, lpress) > 5.f) { ldrag = true; follow = false; }
            if (ldrag)
            {
                // pomjeranje u ravni tla, brzina srazmjerna udaljenosti kamere
                const float k = oc.dist * 0.0015f;
                const float sy = std::sin(oc.yaw), cy = std::cos(oc.yaw);
                oc.target.x += (-md.x * cy - md.y * sy) * k;
                oc.target.z += (md.x * sy - md.y * cy) * k;
            }
        }
        if (ldown && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
        {
            if (!ldrag)
            {
                // klik: agent ciji je lik (stopala -> glava) na ekranu najblizi kursoru
                long best = -1;
                float bd = 1e30f;
                const Vector3 fwd = Vector3Subtract(cam_before.target, cam_before.position);
                for (std::size_t i = 0; i < N; ++i)
                {
                    const Vector3 foot = shown[i], head{shown[i].x, 1.75f, shown[i].z};
                    if (Vector3DotProduct(Vector3Subtract(foot, cam_before.position), fwd) <= 0.f) continue;
                    const Vector2 a = GetWorldToScreen(foot, cam_before), b = GetWorldToScreen(head, cam_before);
                    const float tol = 8.f + 0.3f * Vector2Distance(a, b);   // sirina lika na ekranu
                    const float d = dist_point_segment(mouse, a, b);
                    if (d < tol && d < bd) { bd = d; best = static_cast<long>(i); }
                }
                sel = best;   // klik u prazno = ponisti odabir
                if (sel < 0) follow = false;
            }
            ldown = false;
        }
        if (rdown)
        {
            oc.yaw -= md.x * 0.005f;
            oc.pitch = std::clamp(oc.pitch + md.y * 0.005f, 0.08f, 1.5f);
        }
        const float wheel = over_ui ? 0.f : GetMouseWheelMove();
        if (wheel != 0.f) oc.dist = std::clamp(oc.dist * std::pow(0.88f, wheel), 2.f, 600.f);

        // ---------------- simulacija ----------------
        if (!paused && !finished)
        {
            acc += dt * sim_speed;
            int guard = 0;
            while (acc >= p.dt && guard++ < 16)
            {
                px = sim->state().x;
                py = sim->state().y;
                const double t0 = GetTime();
                sim->step();
                last_step_ms = (GetTime() - t0) * 1000.0;
                acc -= p.dt;
                // svi stigli (isti kriterij kao crowd_viz): koraci i vrijeme se zamrzavaju
                if (goalReachedCount(sim->state(), 0.25f) == N)
                {
                    finished = true;
                    acc = p.dt;   // alpha = 1: prikaz stane tacno na zadnjem koraku
                    break;
                }
            }
            if (!finished && acc >= p.dt) acc = 0.f;   // simulacija ne stize: ne gomilaj zaostatak
        }
        const float alpha = std::clamp(acc / p.dt, 0.f, 1.f);

        // ---------------- animacija ----------------
        const Agents& a = sim->state();
        for (std::size_t i = 0; i < N; ++i)
        {
            const Vector3 pos = to3(px[i] + (a.x[i] - px[i]) * alpha, py[i] + (a.y[i] - py[i]) * alpha);
            const float mx = pos.x - shown[i].x, mz = pos.z - shown[i].z;
            const float moved = std::sqrt(mx * mx + mz * mz);
            shown[i] = pos;

            Look& L = look[i];
            const float speed = dt > 0.f ? moved / dt : 0.f;
            // amplituda prati brzinu (glatko), faza napreduje s predjenim putem
            const float target_amp = std::clamp(speed / p.v_max, 0.f, 1.f);
            L.amp += (target_amp - L.amp) * std::min(1.f, 6.f * dt);
            L.phase += moved / 0.75f * PI;   // ~0.75 m po koraku
            // okretanje ka smjeru kretanja (glatko, da se ne trza)
            const float vx = a.x[i] - px[i], vy = a.y[i] - py[i];
            if (vx * vx + vy * vy > 1e-6f)
            {
                const float want = std::atan2(vx, vy);
                L.heading = wrap_pi(L.heading + wrap_pi(want - L.heading) * std::min(1.f, 8.f * dt));
            }
        }

        if (follow && sel >= 0)
        {
            // kamera iza ledja odabranog agenta (trece lice)
            const Vector3 t{shown[sel].x, 1.4f, shown[sel].z};
            oc.target = Vector3Lerp(oc.target, t, std::min(1.f, 8.f * dt));
            if (!rdown)
                oc.yaw += wrap_pi(look[sel].heading + PI - oc.yaw) * std::min(1.f, 2.f * dt);
        }

        // putanja odabranog agenta kroz navigacijsko polje (racuna se svaki frame, jeftino)
        std::vector<Vector3> route;
        bool sel_arrived = false;
        if (sel >= 0)
        {
            const float sx = shown[sel].x, sy = shown[sel].z;
            const float gdx = goal_x[sel] - sx, gdy = goal_y[sel] - sy;
            sel_arrived = gdx * gdx + gdy * gdy < 0.25f * 0.25f;
            if (!sel_arrived)
                route = trace_route(sim->nav(), sim->agent_field(static_cast<std::size_t>(sel)),
                                    sx, sy, goal_x[sel], goal_y[sel]);
        }

        // ---------------- crtanje ----------------
        const Camera3D cam = oc.camera();
        SetShaderValue(lit, cam_loc, &cam.position, SHADER_UNIFORM_VEC3);

        BeginDrawing();
        ClearBackground({158, 173, 194, 255});
        BeginMode3D(cam);
        rlDisableBackfaceCulling();

        DrawModel(floor, {0.f, 0.f, 0.f}, 1.f, {196, 192, 182, 255});
        DrawModel(walls, {0.f, 0.f, 0.f}, 1.f, {120, 112, 105, 255});

        // sjena ispod svakog agenta (tamni krug), bez osvjetljenja
        for (std::size_t i = 0; i < N; ++i)
            DrawCylinder({shown[i].x, 0.01f, shown[i].z}, 0.32f, 0.32f, 0.005f, 10, Fade(BLACK, 0.22f));

        // C: kao u 2D, marker na cilju svakog agenta i prsten iste boje ispod agenta
        if (show_goals)
            for (std::size_t i = 0; i < N; ++i)
            {
                goal_marker(to3(goal_x[i], goal_y[i]), goal_col[i]);
                ground_ring({shown[i].x, 0.02f, shown[i].z}, 0.36f, 0.46f, goal_col[i]);
            }

        // odabrani agent: zut prsten, putanja do cilja i zastavica na cilju
        if (sel >= 0)
        {
            const Color hl{255, 210, 40, 255};
            ground_ring({shown[sel].x, 0.025f, shown[sel].z}, 0.45f, 0.6f, hl, 32);
            for (std::size_t k = 1; k < route.size(); ++k)
                DrawCylinderEx(route[k - 1], route[k], 0.07f, 0.07f, 4, Fade(hl, 0.85f));
            if (!sel_arrived)   // stigao: bez zastavice (stub bi prolazio kroz agenta)
                goal_flag(to3(goal_x[sel], goal_y[sel]), hl);
        }

        for (std::size_t i = 0; i < N; ++i)
        {
            const Vector3 d = Vector3Subtract(shown[i], cam.position);
            const bool lod = Vector3LengthSqr(d) > LOD_DIST * LOD_DIST;
            draw_person(body, shown[i], look[i], lod);
        }

        EndMode3D();

        // ---------------- HUD ----------------
        DrawRectangle(0, 0, sw, BAR_H, Color{20, 20, 26, 230});
        DrawText(TextFormat("N = %zu   na cilju %zu   korak %zu   t = %.1f s   (%.2f ms/korak)   %d FPS",
                            N, goalReachedCount(sim->state(), 0.25f), sim->steps(),
                            sim->steps() * p.dt, last_step_ms, GetFPS()),
                 12, 13, 20, RAYWHITE);
        for (const Button& b : btn) b.draw();

        if (finished)   // kao u crowd_viz: zeleno, desno ispod trake
        {
            const char* dtxt = TextFormat("SVI NA CILJU za %.1f s (korak %zu)", sim->steps() * p.dt, sim->steps());
            const int dw = MeasureText(dtxt, 22);
            DrawRectangle(sw - dw - 28, BAR_H + 8, dw + 20, 34, Color{20, 20, 26, 220});
            DrawText(dtxt, sw - dw - 18, BAR_H + 14, 22, Color{120, 220, 120, 255});
        }

        if (sel >= 0)
        {
            const char* info = sel_arrived
                ? TextFormat("Agent #%ld je stigao na cilj", sel)
                : TextFormat("Agent #%ld   do cilja: %.1f m putanjom (%.1f m vazdusno)   zuta zastavica = cilj",
                             sel, route_length(route),
                             std::hypot(goal_x[sel] - shown[sel].x, goal_y[sel] - shown[sel].z));
            const int w = MeasureText(info, 18);
            DrawRectangle(8, BAR_H + 8, w + 20, 30, Color{20, 20, 26, 200});
            DrawText(info, 18, BAR_H + 14, 18, Color{255, 210, 40, 255});
        }

        DrawRectangle(0, sh - HELP_H, sw, HELP_H, Color{20, 20, 26, 230});
        DrawText("klik na agenta: njegov cilj i putanja   lijevi povuci: pomjeri   desni povuci: rotiraj   tocak: zum   "
                 "|   SPACE pauza   +/- brzina   C ciljevi   F prati   TAB sljedeci agent   R restart   N novi raspored   V pocetni pogled   M pregled",
                 12, sh - HELP_H + 5, 16, Color{190, 190, 200, 255});
        EndDrawing();
    }

    UnloadMesh(body.cyl);
    UnloadMesh(body.sph);
    UnloadModel(walls);
    UnloadModel(floor);
    UnloadShader(lit);
    CloseWindow();
    return 0;
}
