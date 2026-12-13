#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "map.hpp"
#include "metrics.hpp"
#include "raylib.h"
#include "rlgl.h"
#include "sim.hpp"
#include "scenario.hpp"
#include "navfield.hpp"
#include "viz_editor.hpp"
#include "viz_maps.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif

using namespace crowd;

static Color color_for_goal(float x, float y, float gx, float gy)
{
    float ang = std::atan2(gy - y, gx - x);
    float hue = (ang + 3.14159265f) * (180.f / 3.14159265f);
    return ColorFromHSV(hue, 0.75f, 0.95f);
}

// Ikona prozora (naslovna traka + taskbar), crta se u kodu da ne treba fajl:
// tamni krug, nekoliko agenata (cijan) s tragom koji idu prema cilju (crvena meta).
static void set_app_icon()
{
    constexpr int S = 64;
    Image img = GenImageColor(S, S, BLANK);
    const Color bg     = {24, 28, 44, 255};
    const Color rim    = {70, 110, 200, 255};
    const Color agent  = {80, 220, 235, 255};
    const Color trail  = {80, 220, 235, 110};
    const Color target = {235, 70, 70, 255};

    ImageDrawCircle(&img, S / 2, S / 2, 31, rim);
    ImageDrawCircle(&img, S / 2, S / 2, 28, bg);

    // meta (cilj)
    ImageDrawCircle(&img, 45, 32, 10, target);
    ImageDrawCircle(&img, 45, 32, 7, bg);
    ImageDrawCircle(&img, 45, 32, 4, target);

    // agenti s tragovima, konvergiraju prema meti
    struct A { int x, y, dx, dy; };
    const A agents[] = {{24, 21, -4, -2}, {19, 32, -4, 0}, {24, 43, -4, 2}};
    for (const A& a : agents)
    {
        ImageDrawCircle(&img, a.x + 2 * a.dx, a.y + 2 * a.dy, 2, trail);
        ImageDrawCircle(&img, a.x + a.dx, a.y + a.dy, 2, trail);
        ImageDrawCircle(&img, a.x, a.y, 4, agent);
    }

    SetWindowIcon(img);
    UnloadImage(img);
}

// ime mape bez putanje i ekstenzije, npr. "maps/raskrsnica.txt" -> "raskrsnica"
static std::string map_name(std::string name)
{
    const std::size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) name = name.substr(slash + 1);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
    return name;
}

// jedan frame s porukom (dok se priprema simulacija, prije prvog pravog frame-a)
static void draw_loading(const char* text)
{
    BeginDrawing();
    ClearBackground({18, 18, 24, 255});
    const int w = MeasureText(text, 24);
    DrawText(text, GetScreenWidth() / 2 - w / 2, GetScreenHeight() / 2 - 12, 24,
             Color{120, 170, 255, 255});
    EndDrawing();
}

struct ViewerCfg
{
    const Map* map = nullptr;   // nullptr = scenarij bez mape
    bool map_mode = false;      // --map: samo prikaz mape
    bool drawn = false;         // mapa iz editora / .poly: M = nazad u editor
    std::size_t n = 500;
    std::string title;

    // desni panel za izbor mape (TAB / dugme "Mape"); maps == nullptr -> nema panela
    const MapCatalog* maps = nullptr;
    std::string map_path;       // trenutna mapa (istaknuta u panelu)
    bool* show_maps = nullptr;  // da li je panel otvoren; cuva se pri promjeni mape
    MapPick* pick = nullptr;    // izlaz za ViewerExit::SwitchMap
};

enum class ViewerExit { Quit, Editor, SwitchMap };

static ViewerExit run_viewer(const ViewerCfg& cfg)
{
    Params p;

    static const Map no_map;
    const Map& map = cfg.map ? *cfg.map : no_map;
    const bool map_mode = cfg.map && cfg.map_mode;
    const bool map_sim = cfg.map && !cfg.map_mode;
    const bool show_map = map_mode || map_sim;
    const std::size_t n = cfg.n;

    SetWindowTitle(cfg.title.c_str());
    draw_loading("Priprema simulacije...");

    // u map modu je Sim samo placeholder (1 agent), ne crta se i ne pokrece
    Scenario sc = map_sim ? make_map_scenario(map, n, p)
        : make_antipodal_disk(n, p);
    const Map* mp = map_sim ? &map : nullptr;
    Sim sim(sc.agents, sc.world, p, mp);

    // mapa sa tacnim zidovima (iz poligona): crta se tacan oblik, ne celije
    rlDisableBackfaceCulling();
    std::vector<Vec2> free_tris, obst_tris;
    for (const auto& poly : map.free_polys)
        for (const Vec2& v : triangulate(poly)) free_tris.push_back(v);
    for (const auto& poly : map.obstacle_polys)
        for (const Vec2& v : triangulate(poly)) obst_tris.push_back(v);

    float min_x = sc.world.min_x, max_x = sc.world.max_x;
    float min_y = sc.world.min_y, max_y = sc.world.max_y;
    if (show_map)
    {
        min_x = 0.f; min_y = 0.f;
        max_x = map.widthWorld(); max_y = map.heightWorld();
    }

    // E: bocna traka za nasumicni raspored (lijevo); mapa se crta desno od nje
    bool show_panel = !map_mode;
    constexpr int SB = 230;          // sirina bocne trake [px]
    constexpr int HUD_TOP = 58, HUD_BOTTOM = 30;
    // TAB: desni panel za izbor mape
    constexpr int RB = 310;          // sirina desnog panela [px]
    bool show_maps = cfg.maps && cfg.show_maps && *cfg.show_maps;
    float maps_scroll = 0.f;

    // dio prozora u kojem se vidi mapa (bez bocnih traka i HUD traka)
    auto view_rect = [&]() -> Rectangle {
        const float left = show_panel ? static_cast<float>(SB) : 0.f;
        const float right = show_maps ? static_cast<float>(RB) : 0.f;
        const float top = map_mode ? 36.f : static_cast<float>(HUD_TOP);
        return {left, top,
                std::max(1.f, GetScreenWidth() - left - right),
                std::max(1.f, GetScreenHeight() - top - HUD_BOTTOM)};
    };

    // kamera koja uklapa cijeli svijet u vidljivi dio prozora
    auto fit_camera = [&]() {
        const Rectangle v = view_rect();
        Camera2D c{};
        c.offset = {v.x + v.width / 2.f, v.y + v.height / 2.f};
        c.target = {(min_x + max_x) / 2.f, (min_y + max_y) / 2.f};
        c.zoom = 0.96f * std::min(v.width / (max_x - min_x), v.height / (max_y - min_y));
        return c;
    };
    // pri promjeni velicine prozora / panela: refit, ili samo pomjeri centar ako je korisnik zumirao
    auto refit_or_recenter = [&](bool cam_user, Camera2D& c) {
        if (!cam_user) { c = fit_camera(); return; }
        const Rectangle v = view_rect();
        c.offset = {v.x + v.width / 2.f, v.y + v.height / 2.f};   // target ostaje u centru pogleda
    };
    Camera2D cam = fit_camera();
    bool cam_user = false;   // korisnik je pomjerao/zumirao -> ne refitaj na resize

    bool paused = false, show_goals = false, show_segments = true, show_field = false;
    bool show_markers = false;   // C: markeri ciljeva + oznaka agenata koji su stigli
    int steps_per_frame = 1;
    long long steps_done = 0;   // broj odradjenih koraka simulacije (za HUD)
    long long finish_step = -1; // korak u kojem su svi stigli na cilj (-1 = jos nisu)

    // T: tragovi putanja, kruzni bafer zadnjih TRAIL_LEN pozicija po agentu
    bool show_trails = false;
    constexpr int TRAIL_LEN = 40;
    std::vector<Vector2> trail(sim.state().size() * TRAIL_LEN);
    int trail_head = 0, trail_count = 0;
    auto record_trail = [&]() {
        const Agents& s = sim.state();
        for (std::size_t i = 0; i < s.size(); ++i)
            trail[i * TRAIL_LEN + trail_head] = {s.x[i], s.y[i]};
        trail_head = (trail_head + 1) % TRAIL_LEN;
        trail_count = std::min(trail_count + 1, TRAIL_LEN);
    };
    record_trail();

    // ---- E: panel za nasumicni raspored (start oblast, ciljna oblast, N) ----
    // Polja: 0 = N, 1..4 = start x0 x1 y0 y1, 5..8 = cilj x0 x1 y0 y1.
    constexpr int NBOX = 9;
    std::string box_txt[NBOX];
    bool box_bad[NBOX] = {};
    int focus = -1;                 // polje u koje se kuca (-1 = nijedno)
    std::uint64_t gen_seed = 42;
    std::string panel_msg;
    auto fmt = [](float v) { return std::string(TextFormat("%.1f", v)); };
    auto set_region = [&](int first, Region r) {
        if (r.x0 > r.x1) std::swap(r.x0, r.x1);
        if (r.y0 > r.y1) std::swap(r.y0, r.y1);
        box_txt[first] = fmt(r.x0);     box_txt[first + 1] = fmt(r.x1);
        box_txt[first + 2] = fmt(r.y0); box_txt[first + 3] = fmt(r.y1);
    };
    // pocetne vrijednosti: obje oblasti = cijeli prostor (isto kao make_map_scenario),
    // korisnik ih onda suzava na dio mape gdje zeli startove odnosno ciljeve
    const Region whole{min_x, min_y, max_x, max_y};
    auto reset_regions = [&]() {
        set_region(1, whole);
        set_region(5, whole);
        for (int i = 1; i < NBOX; ++i) box_bad[i] = false;
    };
    box_txt[0] = std::to_string(n);
    reset_regions();
    auto read_box = [&](int i, float& v) {
        char* end = nullptr;
        v = std::strtof(box_txt[i].c_str(), &end);
        box_bad[i] = box_txt[i].empty() || *end != '\0' || !std::isfinite(v);
        return !box_bad[i];
    };
    auto read_region = [&](int first, Region& r) {
        bool ok = read_box(first, r.x0);
        ok &= read_box(first + 1, r.x1);
        ok &= read_box(first + 2, r.y0);
        ok &= read_box(first + 3, r.y1);
        return ok;
    };
    // Priprema simulacije (raspored agenata + navigacijska polja) traje i do
    // nekoliko sekundi za velike N, pa ide u pozadinski thread: prozor se i
    // dalje crta i prikazuje traku napretka. Thread cita samo p, mp (mapa se ne
    // mijenja) i svoje kopije; rezultat preuzima glavni thread kad je done.
    struct GenJob
    {
        std::thread th;
        std::atomic<bool> done{false};
        std::atomic<int> stage{0};        // 0 = raspored agenata, 1 = navigacijska polja
        NavProgress prog;
        std::optional<Scenario> sc;
        std::optional<Sim> sim;
        bool regen = true;                // false = reset (R) postojeceg rasporeda
        std::size_t want = 0;
        std::uint64_t seed = 0;
        double t0 = 0.0;
    };
    std::unique_ptr<GenJob> job;
    std::string done_msg;                 // "Gotovo za x s", prikazuje se kratko nakon pripreme
    double done_at = -100.0;

    auto start_job = [&](bool regen, std::size_t want, Region rs, Region rg) {
        if (job) return;
        job = std::make_unique<GenJob>();
        job->regen = regen;
        job->want = regen ? want : sc.agents.size();
        job->seed = regen ? gen_seed++ : 0;
        job->t0 = GetTime();
        paused = true;
        GenJob* j = job.get();
        Scenario base = regen ? Scenario{} : sc;
        job->th = std::thread([j, regen, want, rs, rg, p, mp, base = std::move(base)]() mutable {
            Scenario ns = regen ? make_region_scenario(want, p, rs, rg, mp, j->seed)
                                : std::move(base);
            j->stage = 1;
            if (ns.agents.size() > 0)
                j->sim.emplace(ns.agents, ns.world, p, mp, &j->prog);
            j->sc.emplace(std::move(ns));
            j->done.store(true, std::memory_order_release);
        });
    };

    // udio zavrsene pripreme 0..1, ili -1 kad napredak nije poznat
    // (raspored agenata / scenarij bez mape)
    auto prep_fraction = [&]() -> float {
        if (!job || job->stage.load() == 0 || !job->prog.started.load()) return -1.f;
        const long long tot = job->prog.total.load();
        if (tot <= 0) return 1.f;
        return std::clamp(static_cast<float>(job->prog.done.load()) / static_cast<float>(tot), 0.f, 1.f);
    };

    // glavni thread: preuzmi rezultat zavrsene pripreme
    auto finish_job = [&]() {
        job->th.join();
        const double secs = GetTime() - job->t0;
        Scenario& ns = *job->sc;
        if (ns.agents.size() == 0)
        {
            panel_msg = "Nema slobodnog mjesta\nu oblasti";
            job.reset();
            return;
        }
        if (job->regen)
            panel_msg = ns.agents.size() < job->want
                ? TextFormat("Postavljeno %zu/%zu\n(nema mjesta za vise)", ns.agents.size(), job->want)
                : TextFormat("Postavljeno %zu agenata\nseed %llu", ns.agents.size(),
                             static_cast<unsigned long long>(job->seed));
        done_msg = TextFormat("Gotovo za %.1f s", secs);
        done_at = GetTime();
        sc = std::move(ns);
        sim = std::move(*job->sim);
        job.reset();
        trail.assign(sim.state().size() * TRAIL_LEN, Vector2{});
        paused = true; steps_done = 0; finish_step = -1; trail_count = 0; trail_head = 0;
        record_trail();
        if (!show_map)   // bez mape svijet zavisi od oblasti -> prilagodi kameru
        {
            min_x = sc.world.min_x; max_x = sc.world.max_x;
            min_y = sc.world.min_y; max_y = sc.world.max_y;
            if (!cam_user) cam = fit_camera();
        }
    };

    // procitaj polja, nasumicno razbacaj startove/ciljeve i resetuj simulaciju
    auto regenerate = [&]() {
        if (job) return;   // priprema vec traje
        Region rs{}, rg{};
        float nf = 0.f;
        bool ok = read_box(0, nf) && nf >= 1.f;
        box_bad[0] = !ok;
        ok &= read_region(1, rs);
        ok &= read_region(5, rg);
        if (!ok) { panel_msg = "Neispravna vrijednost\n(crveno polje)"; return; }

        start_job(true, static_cast<std::size_t>(nf), rs, rg);
    };

    // raspored bocne trake (ekranske koordinate)
    //   N    [   ]
    //   START  x [  ] - [  ]
    //          y [  ] - [  ]
    //   CILJ   x [  ] - [  ]
    //          y [  ] - [  ]
    //   [ Generisi ]
    const int PX = 14, PY = HUD_TOP + 16, BW = 78, BH = 30, ROW = 36;
    const int FS = 18;                                   // font polja i oznaka
    const int COL0 = PX + 20, COL1 = COL0 + BW + 20;     // x pozicije lijevog i desnog polja
    auto box_rect = [&](int i) -> Rectangle {
        if (i == 0) return {COL0 * 1.f, PY + 36.f, BW * 1.f, BH * 1.f};
        const int grp = (i - 1) / 4, k = (i - 1) % 4;       // grupa: start/cilj; k: x0 x1 y0 y1
        const float y = PY + 106.f + grp * 106.f + (k / 2) * ROW;
        return {(k % 2 ? COL1 : COL0) * 1.f, y, BW * 1.f, BH * 1.f};
    };
    const Rectangle gen_btn = {PX * 1.f, PY + 296.f, SB - 2.f * PX, 38.f};
    const Rectangle reset_btn = {PX * 1.f, PY + 342.f, SB - 2.f * PX, 30.f};
    auto over_panel = [&]() {
        const Vector2 m = GetMousePosition();
        if (m.y <= HUD_TOP) return false;
        return (show_panel && m.x < SB) || (show_maps && m.x > GetScreenWidth() - RB);
    };

    // desni klik + povuci = start oblast, SHIFT + desni klik + povuci = ciljna oblast
    bool sel_active = false, sel_goal = false;
    Vector2 sel_a{}, sel_b{};
    bool panning = false;

    ViewerExit exit_to = ViewerExit::Quit;
    // dugme "Uredi mapu" (samo za mape iz editora / .poly): u gornjoj traci,
    // desno od teksta sa statistikom. edit_btn_x samo raste (racuna se iz
    // sirine teksta pri crtanju), pa dugme ne skace kad se brojevi mijenjaju.
    // Ispred njega je dugme "Mape (TAB)" koje otvara desni panel za izbor mape.
    float edit_btn_x = 0.f;
    auto maps_btn = [&]() -> Rectangle {
        return {edit_btn_x, 10.f, 150.f, 38.f};
    };
    auto edit_btn = [&]() -> Rectangle {
        return {edit_btn_x + (cfg.maps ? 160.f : 0.f), 10.f, 190.f, 38.f};
    };
    bool switch_map = false;   // korisnik je izabrao mapu u desnom panelu
    while (!WindowShouldClose())
    {
        if (job && job->done.load(std::memory_order_acquire)) finish_job();
        const bool busy = job != nullptr;

        // ---- panel: fokus, kucanje, dugme ----
        if (show_panel && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            focus = -1;
            for (int i = 0; i < NBOX; ++i)
                if (CheckCollisionPointRec(GetMousePosition(), box_rect(i))) focus = i;
            if (CheckCollisionPointRec(GetMousePosition(), gen_btn)) regenerate();
            if (CheckCollisionPointRec(GetMousePosition(), reset_btn))
            {
                reset_regions();
                panel_msg = "Oblasti vracene na\ncijelu mapu";
            }
        }
        const bool typing = show_panel && focus >= 0;
        if (typing)
        {
            for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
                if (((ch >= '0' && ch <= '9') || ch == '.' || ch == '-') && box_txt[focus].size() < 10)
                    box_txt[focus] += static_cast<char>(ch);
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !box_txt[focus].empty())
                box_txt[focus].pop_back();
            if (IsKeyPressed(KEY_TAB))
                focus = (focus + (IsKeyDown(KEY_LEFT_SHIFT) ? NBOX - 1 : 1)) % NBOX;
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) { regenerate(); focus = -1; }
        }
        else
        {
            while (GetCharPressed() > 0) {}   // isprazni red znakova
        }

        // ---- izbor oblasti misem (desno dugme) ----
        if (!map_mode && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !over_panel())
        {
            sel_active = true;
            sel_goal = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            sel_a = sel_b = GetScreenToWorld2D(GetMousePosition(), cam);
        }
        if (sel_active)
        {
            sel_b = GetScreenToWorld2D(GetMousePosition(), cam);
            if (IsMouseButtonReleased(MOUSE_BUTTON_RIGHT))
            {
                sel_active = false;
                if (std::fabs(sel_b.x - sel_a.x) > 1e-3f && std::fabs(sel_b.y - sel_a.y) > 1e-3f)
                {
                    set_region(sel_goal ? 5 : 1, {sel_a.x, sel_a.y, sel_b.x, sel_b.y});
                    if (!show_panel) { show_panel = true; refit_or_recenter(cam_user, cam); }
                    panel_msg = sel_goal ? "Ciljna oblast izabrana.\nENTER = generisi"
                                         : "Start oblast izabrana.\nENTER = generisi";
                }
            }
        }

        // ---- ulaz ----
        if (!typing) {
        if (cfg.maps && (IsKeyPressed(KEY_TAB) || (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                         CheckCollisionPointRec(GetMousePosition(), maps_btn()))))
        {
            show_maps = !show_maps;
            refit_or_recenter(cam_user, cam);   // mapa zauzme oslobodjeni prostor
        }
        if (cfg.drawn && (IsKeyPressed(KEY_M) || (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                          CheckCollisionPointRec(GetMousePosition(), edit_btn()))))
        {
            exit_to = ViewerExit::Editor;
            break;
        }
        if (IsKeyPressed(KEY_ENTER) && show_panel) regenerate();
        if (IsKeyPressed(KEY_E) && !map_mode)
        {
            show_panel = !show_panel; focus = -1;
            refit_or_recenter(cam_user, cam);   // mapa zauzme oslobodjeni prostor
        }
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_G)) show_goals = !show_goals;
        if (IsKeyPressed(KEY_C)) show_markers = !show_markers;
        if (IsKeyPressed(KEY_L)) show_segments = !show_segments;
        if (IsKeyPressed(KEY_F)) show_field = !show_field;
        if (IsKeyPressed(KEY_UP))   steps_per_frame = std::min(steps_per_frame * 2, 64);
        if (IsKeyPressed(KEY_DOWN)) steps_per_frame = std::max(steps_per_frame / 2, 1);
        if (IsKeyPressed(KEY_HOME)) { cam = fit_camera(); cam_user = false; }
        if (IsKeyPressed(KEY_R))    start_job(false, 0, Region{}, Region{});   // isti raspored, iznova (polja u pozadini)
        if (IsKeyPressed(KEY_T))    show_trails = !show_trails;
        if (IsKeyPressed(KEY_F11))  ToggleBorderlessWindowed();
        }

        if (IsWindowResized())
            refit_or_recenter(cam_user, cam);

        // pan samo ako klik nije poceo na panelu
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) panning = !over_panel();
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) panning = false;
        if (panning)
        {
            Vector2 d = GetMouseDelta();
            cam.target.x -= d.x / cam.zoom;
            cam.target.y -= d.y / cam.zoom;
            if (d.x != 0.f || d.y != 0.f) cam_user = true;
        }
        float wheel = GetMouseWheelMove();
        if (wheel != 0.f && !over_panel())
        {
            cam_user = true;
            Vector2 before = GetScreenToWorld2D(GetMousePosition(), cam);
            cam.zoom = std::clamp(cam.zoom * (1.f + 0.15f * wheel), 0.5f, 200.f);
            Vector2 after = GetScreenToWorld2D(GetMousePosition(), cam);
            cam.target.x += before.x - after.x;
            cam.target.y += before.y - after.y;
        }

        // ---- simulacija; u map modu se ne pokrece, ni dok traje priprema ----
        if (!map_mode && !busy)
        {
            int steps = !paused ? steps_per_frame : (IsKeyPressed(KEY_RIGHT) ? 1 : 0);
            for (int k = 0; k < steps; ++k)
            {
                sim.step();
                ++steps_done;
                record_trail();
                // svi stigli prvi put -> automatska pauza, vrijeme ostaje zamrznuto
                if (finish_step < 0 && goalReachedCount(sim.state(), 0.25f) == sim.state().size())
                {
                    finish_step = steps_done;
                    paused = true;
                    break;
                }
            }
        }

        // ---- crtanje ----
        const Agents& a = sim.state();
        BeginDrawing();
        ClearBackground({18, 18, 24, 255});
        BeginMode2D(cam);

        if (show_map && map.exact)
        {
            const Color free_c = {45, 47, 58, 255}, wall_c = {20, 20, 26, 255};
            DrawRectangleV({0.f, 0.f}, {map.widthWorld(), map.heightWorld()}, wall_c);
            for (std::size_t k = 0; k + 2 < free_tris.size(); k += 3)
                DrawTriangle({free_tris[k].x, free_tris[k].y}, {free_tris[k + 1].x, free_tris[k + 1].y},
                             {free_tris[k + 2].x, free_tris[k + 2].y}, free_c);
            for (std::size_t k = 0; k + 2 < obst_tris.size(); k += 3)
                DrawTriangle({obst_tris[k].x, obst_tris[k].y}, {obst_tris[k + 1].x, obst_tris[k + 1].y},
                             {obst_tris[k + 2].x, obst_tris[k + 2].y}, wall_c);
        }
        if (show_map)
        {
            for (int cy = 0; !map.exact && cy < map.h; ++cy)
                for (int cx = 0; cx < map.w; ++cx)
                {
                    const std::size_t i = static_cast<std::size_t>(cy) * map.w + cx;
                    Color c = {45, 47, 58, 255};
                    if (map.wall[i])  c = {20, 20, 26, 255};
                    DrawRectangleV({cx * map.cell, cy * map.cell},
                                   {map.cell, map.cell}, c);
                }
            if (show_segments)
                for (const Segment& s : map.segments)
                    DrawLineV({s.a.x, s.a.y}, {s.b.x, s.b.y}, YELLOW);

            // strelice navigacijskog polja za cilj agenta 0
            if (map_sim && show_field && a.size() > 0)
            {
                const NavFields& nf = sim.nav();
                const int t0 = sim.agent_field(0);
                for (int cy = 0; cy < map.h; ++cy)
                    for (int cx = 0; cx < map.w; ++cx)
                    {
                        float dx, dy;
                        if (!nf.cell_dir(t0, cy * map.w + cx, dx, dy)) continue;
                        const float px = (cx + 0.5f) * map.cell, py = (cy + 0.5f) * map.cell;
                        DrawLineV({px, py}, {px + dx * 0.4f * map.cell,
                                             py + dy * 0.4f * map.cell}, SKYBLUE);
                    }
            }
        }
        else
        {
            DrawCircleLinesV({0.f, 0.f}, 0.1f, GRAY);   // ishodiste
        }

        if (!map_mode)
        {
            const float r = p.radius;

            // tragovi putanja: od najstarije (providno) do najnovije pozicije
            if (show_trails && trail_count > 1)
                for (std::size_t i = 0; i < a.size(); ++i)
                {
                    Color c = color_for_goal(sc.agents.x[i], sc.agents.y[i],
                                             a.gx[i], a.gy[i]);
                    const int start = (trail_head - trail_count + TRAIL_LEN) % TRAIL_LEN;
                    for (int k = 1; k < trail_count; ++k)
                    {
                        const Vector2 p0 = trail[i * TRAIL_LEN + (start + k - 1) % TRAIL_LEN];
                        const Vector2 p1 = trail[i * TRAIL_LEN + (start + k) % TRAIL_LEN];
                        const float t = static_cast<float>(k) / trail_count;
                        DrawLineEx(p0, p1, 0.25f * r, Fade(c, 0.5f * t));
                    }
                }

            // markeri ciljeva (ispod agenata): prsten + krstic u boji agenta
            if (show_markers)
                for (std::size_t i = 0; i < a.size(); ++i)
                {
                    Color c = color_for_goal(sc.agents.x[i], sc.agents.y[i],
                                             a.gx[i], a.gy[i]);
                    const Vector2 g = {a.gx[i], a.gy[i]};
                    DrawRing(g, 0.55f * r, 0.75f * r, 0.f, 360.f, 24, Fade(c, 0.8f));
                    DrawLineEx({g.x - 0.4f * r, g.y}, {g.x + 0.4f * r, g.y}, 0.12f * r, Fade(c, 0.8f));
                    DrawLineEx({g.x, g.y - 0.4f * r}, {g.x, g.y + 0.4f * r}, 0.12f * r, Fade(c, 0.8f));
                }

            for (std::size_t i = 0; i < a.size(); ++i)
            {
                Color c = color_for_goal(sc.agents.x[i], sc.agents.y[i],
                                         a.gx[i], a.gy[i]);
                const float dx = a.gx[i] - a.x[i], dy = a.gy[i] - a.y[i];
                const bool arrived = dx * dx + dy * dy < 0.25f * 0.25f;
                if (show_goals && !arrived)
                    DrawLineV({a.x[i], a.y[i]}, {a.gx[i], a.gy[i]}, Fade(c, 0.15f));
                if (arrived && show_markers)
                {
                    // stigao: zatamnjen agent sa bijelim obrubom
                    DrawCircleV({a.x[i], a.y[i]}, r, Fade(c, 0.35f));
                    DrawRing({a.x[i], a.y[i]}, 0.85f * r, r, 0.f, 360.f, 24, Fade(RAYWHITE, 0.7f));
                }
                else
                    DrawCircleV({a.x[i], a.y[i]}, r, c);
            }
        }

        // oblasti iz panela: zeleno = start, crveno = cilj; povlacenje = isprekidano bijelo
        if (show_panel)
        {
            const float lw = 2.f / cam.zoom;   // ~2 px bez obzira na zoom
            auto draw_region = [&](int first, Color c) {
                Region r{};
                if (!read_region(first, r)) return;
                const Rectangle rr = {std::min(r.x0, r.x1), std::min(r.y0, r.y1),
                                      std::fabs(r.x1 - r.x0), std::fabs(r.y1 - r.y0)};
                DrawRectangleRec(rr, Fade(c, 0.12f));
                DrawRectangleLinesEx(rr, lw, Fade(c, 0.9f));
            };
            draw_region(1, Color{90, 220, 120, 255});
            draw_region(5, Color{240, 90, 90, 255});
        }
        if (sel_active)
        {
            const Rectangle rr = {std::min(sel_a.x, sel_b.x), std::min(sel_a.y, sel_b.y),
                                  std::fabs(sel_b.x - sel_a.x), std::fabs(sel_b.y - sel_a.y)};
            const Color c = sel_goal ? Color{240, 90, 90, 255} : Color{90, 220, 120, 255};
            DrawRectangleRec(rr, Fade(c, 0.2f));
            DrawRectangleLinesEx(rr, 2.f / cam.zoom, RAYWHITE);
        }
        EndMode2D();

        // ---- HUD ----
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        const Color bar_bg = {10, 10, 14, 200};

        // donja traka: [tipka] opis; ukljucene opcije svijetle, iskljucene sive,
        // obicne komande (bez stanja) srednje sive. Prelama se ako ne stane.
        struct KeyItem { const char* key; const char* label; int state; }; // -1 = komanda
        // visina donje trake (prelama se u vise redova ako ne stane)
        auto key_bar_height = [&](const std::vector<KeyItem>& items) {
            const int fs = 16, pad = 8, gap = 18, line_h = fs + 6;
            int lines = 1, x = pad;
            for (const KeyItem& it : items)
            {
                const int wdt = MeasureText(TextFormat("[%s] %s", it.key, it.label), fs);
                if (x + wdt > sw - pad && x > pad) { ++lines; x = pad; }
                x += wdt + gap;
            }
            return lines * line_h + pad;
        };
        auto draw_key_bar = [&](const std::vector<KeyItem>& items) {
            const int fs = 16, pad = 8, gap = 18, line_h = fs + 6;
            const int bar_h = key_bar_height(items);
            DrawRectangle(0, sh - bar_h, sw, bar_h, bar_bg);
            int x = pad;
            int y = sh - bar_h + pad / 2 + 3;
            for (const KeyItem& it : items)
            {
                const char* txt = TextFormat("[%s] %s", it.key, it.label);
                const int wdt = MeasureText(txt, fs);
                if (x + wdt > sw - pad && x > pad) { x = pad; y += line_h; }
                const Color col = it.state == 1 ? Color{255, 214, 90, 255}
                                : it.state == 0 ? Color{95, 95, 105, 255}
                                                : Color{160, 160, 170, 255};
                DrawText(txt, x, y, fs, col);
                x += wdt + gap;
            }
        };

        if (map_mode)
        {
            DrawRectangle(0, 0, sw, 36, bar_bg);
            DrawText(TextFormat("mapa %dx%d   segmenata %zu   %d FPS",
                                map.w, map.h, map.segments.size(), GetFPS()),
                     10, 8, 20, RAYWHITE);
            draw_key_bar({{"L", "konture zidova", show_segments ? 1 : 0},
                          {"HOME", "kamera", -1}, {"F11", "fullscreen", -1},
                          {"tocak", "zoom", -1}, {"LMB", "pan", -1}});
        }
        else
        {
            std::vector<KeyItem> key_items = {
                {"SPACE", "pauza", -1}, {"RIGHT", "korak", -1},
                {"UP/DOWN", "brzina", -1},
                {"G", "linije", show_goals ? 1 : 0},
                {"C", "ciljevi", show_markers ? 1 : 0},
                {"T", "tragovi", show_trails ? 1 : 0},
                {"F", "polje", show_field ? 1 : 0},
                {"L", "zidovi", show_segments ? 1 : 0},
                {"R", "reset", -1}, {"E", "raspored", show_panel ? 1 : 0},
                {"RMB", "start obl.", -1}, {"SHIFT+RMB", "cilj obl.", -1},
                {"HOME", "kamera", -1},
                {"F11", "fullscreen", -1}, {"tocak", "zoom", -1},
                {"LMB", "pan", -1}};
            if (cfg.drawn) key_items.insert(key_items.begin(), KeyItem{"M", "uredi mapu", -1});
            if (cfg.maps) key_items.insert(key_items.begin(), KeyItem{"TAB", "mape", show_maps ? 1 : 0});
            const int key_bar_h = key_bar_height(key_items);
            const std::size_t reached = goalReachedCount(a, 0.25f);
            // preklapanja i min udaljenost preko mreze (O(N)); brute force O(N^2)
            // bi za N = 10000 bio ~10^8 parova po frame-u
            const float stat_range = 4.f * p.radius;
            std::size_t overlaps = 0;
            float min_d = 0.f;
            pairStats(a, p.radius, stat_range, overlaps, min_d);
            const char* min_txt = std::isfinite(min_d) ? TextFormat("%.2f", min_d)
                                : a.size() < 2 ? "-" : TextFormat("> %.1f", stat_range);
            DrawRectangle(0, 0, sw, 58, bar_bg);
            const char* line1 = TextFormat("t = %.1f s     korak %lld     brzina x%d",
                                           steps_done * p.dt, steps_done, steps_per_frame);
            const int line1_w = MeasureText(line1, 20);
            DrawText(line1, 10, 8, 20, RAYWHITE);
            const char* line2 = TextFormat("N=%zu    na cilju %zu/%zu    preklapanja %zu    min udalj. %s    %d FPS",
                                           a.size(), reached, a.size(), overlaps, min_txt, GetFPS());
            const int line2_w = MeasureText(line2, 18);
            DrawText(line2, 10, 33, 18, Color{180, 180, 190, 255});
            edit_btn_x = std::max(edit_btn_x, 10.f + std::max(line1_w, line2_w) + 40.f);
            if (finish_step >= 0)
            {
                const char* dtxt = TextFormat("SVI NA CILJU za %.1f s", finish_step * p.dt);
                const int dw = MeasureText(dtxt, 22);
                DrawText(dtxt, sw - dw - 16, 18, 22, Color{120, 220, 120, 255});
            }
            else if (busy)
            {
                const char* ptxt = prep_fraction() >= 0.f
                    ? TextFormat("PRIPREMA %d%%", static_cast<int>(100.f * prep_fraction()))
                    : "PRIPREMA...";
                const int pw = MeasureText(ptxt, 24);
                DrawText(ptxt, sw - pw - 16, 17, 24, Color{120, 170, 255, 255});
            }
            else if (paused)
            {
                const char* ptxt = "|| PAUZA";
                const int pw = MeasureText(ptxt, 24);
                DrawText(ptxt, sw - pw - 16, 17, 24, Color{255, 200, 40, 255});
            }
            // ---- bocna traka: nasumicni raspored ----
            if (show_panel)
            {
                const Color txt = {200, 200, 210, 255}, dim = {120, 120, 132, 255};
                const Color c_start = {90, 220, 120, 255}, c_goal = {240, 90, 90, 255};
                DrawRectangle(0, HUD_TOP, SB, sh - HUD_TOP, Color{14, 14, 19, 255});
                DrawLine(SB, HUD_TOP, SB, sh, Color{60, 60, 75, 255});
                DrawText("Nasumicni raspored", PX, PY, 20, RAYWHITE);

                // tekst vertikalno centriran u redu polja
                const auto row_y = [&](int i) { return static_cast<int>(box_rect(i).y) + (BH - FS) / 2; };
                DrawText("N", PX, row_y(0), FS, txt);
                DrawText("agenata", COL0 + BW + 8, row_y(0), FS, dim);

                const char* grp_name[2] = {"START  (od - do)", "CILJ  (od - do)"};
                const Color grp_col[2] = {c_start, c_goal};
                for (int g = 0; g < 2; ++g)
                {
                    const int ix = 1 + g * 4, iy = 3 + g * 4;
                    const int ly = static_cast<int>(box_rect(ix).y) - FS - 8;   // naslov grupe iznad polja
                    DrawRectangle(PX, ly + 4, 11, 11, grp_col[g]);           // kvadratic u boji oblasti
                    DrawText(grp_name[g], PX + 18, ly, FS, grp_col[g]);
                    DrawText("x", PX, row_y(ix), FS, txt);
                    DrawText("y", PX, row_y(iy), FS, txt);
                    DrawText("-", COL0 + BW + 6, row_y(ix), FS, dim);
                    DrawText("-", COL0 + BW + 6, row_y(iy), FS, dim);
                }

                for (int i = 0; i < NBOX; ++i)
                {
                    const Rectangle r = box_rect(i);
                    const bool f = (i == focus);
                    const bool hov = CheckCollisionPointRec(GetMousePosition(), r);
                    DrawRectangleRec(r, f ? Color{40, 40, 55, 255} : Color{26, 26, 34, 255});
                    DrawRectangleLinesEx(r, f || box_bad[i] ? 2.f : 1.f,
                                         box_bad[i] ? Color{240, 70, 70, 255}
                                       : f ? Color{255, 214, 90, 255}
                                       : hov ? Color{130, 130, 150, 255}
                                             : Color{70, 70, 85, 255});
                    const int ty = static_cast<int>(r.y) + (BH - FS) / 2;
                    DrawText(box_txt[i].c_str(), static_cast<int>(r.x) + 7, ty, FS, RAYWHITE);
                    if (f && (static_cast<int>(GetTime() * 2.0) % 2 == 0))   // treptajuci kursor
                    {
                        const int cx = static_cast<int>(r.x) + 8 + MeasureText(box_txt[i].c_str(), FS);
                        DrawRectangle(cx, ty, 2, FS, RAYWHITE);
                    }
                }

                const bool hover = !busy && CheckCollisionPointRec(GetMousePosition(), gen_btn);
                DrawRectangleRec(gen_btn, busy ? Color{45, 50, 70, 255}
                                        : hover ? Color{70, 110, 200, 255} : Color{50, 80, 160, 255});
                const char* bt = busy ? "Priprema..." : "Generisi";
                DrawText(bt, static_cast<int>(gen_btn.x + (gen_btn.width - MeasureText(bt, 20)) / 2),
                         static_cast<int>(gen_btn.y + (gen_btn.height - 20) / 2), 20,
                         busy ? Color{150, 150, 165, 255} : RAYWHITE);

                const bool hover_r = CheckCollisionPointRec(GetMousePosition(), reset_btn);
                DrawRectangleRec(reset_btn, hover_r ? Color{48, 48, 62, 255} : Color{32, 32, 42, 255});
                DrawRectangleLinesEx(reset_btn, 1.f, Color{80, 80, 95, 255});
                const char* rt = "Reset (cijela mapa)";
                DrawText(rt, static_cast<int>(reset_btn.x + (reset_btn.width - MeasureText(rt, 16)) / 2),
                         static_cast<int>(reset_btn.y + (reset_btn.height - 16) / 2), 16, txt);

                const int msg_y = static_cast<int>(reset_btn.y + reset_btn.height) + 14;
                if (!panel_msg.empty())
                    DrawText(panel_msg.c_str(), PX, msg_y, 16, Color{255, 214, 90, 255});

                // legenda: TIPKA = znacenje (tipka zuto, znacenje sivo)
                struct Leg { const char* key; const char* what; };
                const Leg legend[] = {
                    {"TAB", "sljedece polje"},
                    {"ENTER", "generisi"},
                    {"RMB", "start oblast"},
                    {"SHIFT+RMB", "cilj oblast"},
                    {"E", "sakrij traku"},
                };
                int leg_y = msg_y + 56;
                DrawLine(PX, leg_y - 10, SB - PX, leg_y - 10, Color{50, 50, 62, 255});
                DrawText("Tipke", PX, leg_y, 16, txt);
                leg_y += 24;
                for (const Leg& l : legend)
                {
                    const int kw = MeasureText(l.key, 16);
                    DrawText(l.key, PX, leg_y, 16, Color{255, 214, 90, 255});
                    DrawText(TextFormat("= %s", l.what), PX + kw + 6, leg_y, 16, txt);
                    leg_y += 22;
                }
                DrawText("RMB = desni klik misa\n(drzi i povuci po mapi)", PX, leg_y + 6, 14, dim);

                // ---- traka napretka pripreme, na dnu panela (iznad donje trake tipki) ----
                const bool show_done = !busy && GetTime() - done_at < 4.0;
                if (busy || show_done)
                {
                    const int bx = PX, bw = SB - 2 * PX, bh = 92;
                    const int by = sh - key_bar_h - bh - 12;
                    DrawRectangle(bx, by, bw, bh, Color{22, 24, 34, 255});
                    DrawRectangleLinesEx({bx * 1.f, by * 1.f, bw * 1.f, bh * 1.f}, 1.f,
                                         Color{70, 90, 140, 255});
                    const int ix = bx + 10, iw = bw - 20;
                    const Rectangle bar = {ix * 1.f, by + 50.f, iw * 1.f, 12.f};
                    DrawRectangleRec(bar, Color{40, 42, 56, 255});
                    if (show_done)
                    {
                        DrawText("Priprema zavrsena", ix, by + 8, 16, RAYWHITE);
                        DrawText(TextFormat("N = %zu agenata", sim.state().size()), ix, by + 28, 14, txt);
                        DrawRectangleRec(bar, Color{90, 200, 120, 255});
                        DrawText(done_msg.c_str(), ix, by + 70, 14, Color{120, 220, 140, 255});
                    }
                    else
                    {
                        const float frac = prep_fraction();
                        const double el = GetTime() - job->t0;
                        DrawText("Priprema simulacije", ix, by + 8, 16, RAYWHITE);
                        const bool fields = job->stage.load() == 1 && frac >= 0.f;
                        const char* what = job->stage.load() == 0
                            ? TextFormat("Raspored %zu agenata...", job->want)
                            : fields ? TextFormat("Nav. polja %d/%d", job->prog.fields_done.load(),
                                                  job->prog.fields_total.load())
                                     : "Inicijalizacija...";
                        DrawText(what, ix, by + 28, 14, txt);
                        if (frac >= 0.f)
                            DrawRectangle(ix, by + 50, static_cast<int>(iw * frac), 12,
                                          Color{80, 140, 240, 255});
                        else
                        {
                            // neodredjen napredak: blok koji putuje lijevo-desno
                            const float t = static_cast<float>(std::fmod(el * 0.8, 2.0));
                            const float pos = t < 1.f ? t : 2.f - t;
                            const int seg = iw / 4;
                            DrawRectangle(ix + static_cast<int>((iw - seg) * pos), by + 50, seg, 12,
                                          Color{80, 140, 240, 255});
                        }
                        DrawText(frac >= 0.f ? TextFormat("%d%%   %.1f s", static_cast<int>(100.f * frac), el)
                                             : TextFormat("%.1f s", el),
                                 ix, by + 70, 14, dim);
                    }
                }
            }

            auto top_button = [&](Rectangle r, const char* t, Color base, Color hover) {
                const bool h = CheckCollisionPointRec(GetMousePosition(), r);
                DrawRectangleRec(r, h ? hover : base);
                DrawRectangleLinesEx(r, 1.f, Color{120, 130, 160, 255});
                DrawText(t, static_cast<int>(r.x + (r.width - MeasureText(t, 20)) / 2),
                         static_cast<int>(r.y + (r.height - 20) / 2), 20, RAYWHITE);
            };
            // ---- desni panel: izbor mape ----
            if (cfg.maps && show_maps)
            {
                const Rectangle rr = {static_cast<float>(sw - RB), static_cast<float>(HUD_TOP),
                                      static_cast<float>(RB), static_cast<float>(sh - HUD_TOP - key_bar_h)};
                MapPick pk = draw_map_panel(*cfg.maps, rr, cfg.map_path, maps_scroll);
                if (pk.kind != MapPick::Kind::None && cfg.pick)
                {
                    float nf = 0.f;   // broj agenata iz lijevog panela, ako je ispravan
                    pk.n = (read_box(0, nf) && nf >= 1.f) ? static_cast<std::size_t>(nf) : cfg.n;
                    *cfg.pick = pk;
                    switch_map = true;
                }
            }
            if (cfg.maps)
                top_button(maps_btn(), "Mape (TAB)",
                           show_maps ? Color{70, 72, 92, 255} : Color{40, 42, 56, 255}, Color{60, 64, 84, 255});
            if (cfg.drawn)
                top_button(edit_btn(), "Uredi mapu (M)", Color{50, 80, 160, 255}, Color{70, 110, 200, 255});
            draw_key_bar(key_items);
        }
        EndDrawing();
        if (switch_map) { exit_to = ViewerExit::SwitchMap; break; }
    }
    if (job) job->th.join();   // ne izlazi dok pozadinski thread koristi mapu
    if (cfg.show_maps) *cfg.show_maps = show_maps;
    return exit_to;
}

// Zajednicko stanje izbora mape: katalog maps/, stanje desnog panela i izbor.
struct MapsState
{
    MapCatalog cat;
    bool show_maps = false;
    MapPick next;    // mapa izabrana u panelu (popunjava run_viewer)
};

static void attach_maps(ViewerCfg& cfg, MapsState& ms, const std::string& path)
{
    cfg.maps = &ms.cat;
    cfg.map_path = path;
    cfg.show_maps = &ms.show_maps;
    cfg.pick = &ms.next;
}

enum class Flow { Quit, SwitchMap };

// Sesija nad .poly mapom: editor <-> simulacija, dok korisnik ne zatvori
// prozor (Quit) ili u desnom panelu izabere drugu mapu (SwitchMap -> ms.next).
static Flow run_poly_session(PolyMap& pm, const std::string& path, std::size_t n,
                             bool start_in_editor, MapsState& ms)
{
    Map map;
    ViewerCfg cfg;
    cfg.n = n;
    cfg.drawn = true;
    cfg.title = std::string("Simulacija navigacije gomile \xE2\x80\x94 ") + map_name(path);
    attach_maps(cfg, ms, path);
    for (bool editor = start_in_editor;; editor = true)
    {
        if (editor && run_map_editor(pm, path) == EditorResult::Quit) return Flow::Quit;
        std::string err;
        if (!rasterize(pm, map, err))
        {
            if (!editor) std::fprintf(stderr, "Greska u mapi: %s\n", err.c_str());
            continue;   // nazad u editor da se ispravi
        }
        ms.cat.scan(ms.cat.dir);   // mapa je mozda upravo snimljena -> pojavi se u panelu
        cfg.map = &map;
        const ViewerExit e = run_viewer(cfg);
        if (e == ViewerExit::Quit) return Flow::Quit;
        if (e == ViewerExit::SwitchMap) return Flow::SwitchMap;
    }
}

// Simulacija sa desnim panelom za izbor mape: izabrana mapa se ucitava u
// istom prozoru, dok korisnik ne zatvori prozor.
static int run_maps_loop(MapsState& ms, MapPick cur)
{
    const std::string title0 = "Simulacija navigacije gomile";
    MapPick last_ok;   // zadnja mapa koja se uspjesno ucitala (povratak ako nova ne valja)
    for (;;)
    {
        ms.next = MapPick{};
        Flow f = Flow::Quit;
        std::string err;
        bool failed = false;
        switch (cur.kind)
        {
            case MapPick::Kind::None:
                return 0;
            case MapPick::Kind::TxtMap:
            {
                Map map;
                draw_loading("Ucitavanje mape...");
                if (!Map::load(cur.path, map, err)) { failed = true; break; }
                ViewerCfg cfg;
                cfg.map = &map;
                cfg.n = cur.n;
                cfg.title = title0 + " \xE2\x80\x94 " + map_name(cur.path);
                attach_maps(cfg, ms, cur.path);
                last_ok = cur;
                f = run_viewer(cfg) == ViewerExit::SwitchMap ? Flow::SwitchMap : Flow::Quit;
                break;
            }
            case MapPick::Kind::PolyMap:
            case MapPick::Kind::NewDrawing:
            {
                // nova mapa: prazan prostor u editoru; postojeca: simulacija odmah
                PolyMap pm;
                const bool fresh = cur.kind == MapPick::Kind::NewDrawing;
                if (fresh) { pm.width = EDITOR_DEFAULT_W; pm.height = EDITOR_DEFAULT_H; pm.cell = 1.f; }
                else if (!PolyMap::load(cur.path, pm, err)) { failed = true; break; }
                if (!fresh) last_ok = cur;
                f = run_poly_session(pm, cur.path, cur.n, fresh, ms);
                break;
            }
        }
        if (failed)
        {
            std::fprintf(stderr, "Greska pri ucitavanju mape: %s\n", err.c_str());
            if (last_ok.kind == MapPick::Kind::None) return 1;
            cur = last_ok;   // ostani na prethodnoj mapi
            continue;
        }
        if (f == Flow::Quit) return 0;
        ms.cat.scan(ms.cat.dir);
        if (ms.next.n == 0) ms.next.n = cur.n;
        cur = ms.next;
    }
}

int main(int argc, char** argv)
{
#ifdef _OPENMP
    // Sim::step koristi schedule(runtime); bez OMP_SCHEDULE libgomp bi uzeo
    // dynamic,1 (sporo), pa je podrazumijevano dynamic,64 kao u crowd_bench (EXP-008).
    if (!std::getenv("OMP_SCHEDULE")) omp_set_schedule(omp_sched_dynamic, 64);
#endif
    // (bez argumenata)                : veliki Pravougaonik, ostale mape u desnom panelu (TAB)
    // --sim <fajl> [N]                : simulacija na mapi (.txt ili .poly; .poly se moze urediti)
    // --draw [fajl.poly] [W H [N]]    : crtanje mape poligonima, F5 = simulacija
    // --map <fajl>                    : samo prikaz mape (.txt ili .poly)
    const std::vector<std::string> args(argv, argv + argc);
    const char* usage =
        "Upotreba: crowd_viz [--sim <fajl> [N] | --draw [fajl.poly] [W H [N]] | --map <fajl>]\n";

    MapsState ms;
    ms.cat.scan("maps");
    MapPick start;          // pocetna mapa za run_maps_loop
    start.n = 200;
    bool view_only = false; // --map
    bool draw = false;      // --draw: editor sa zadanim fajlom/velicinom
    Map view_map;
    PolyMap pm;
    std::string poly_path = "maps/nacrtana.poly";

    if (args.size() == 1)
    {
        const std::string def = ms.cat.default_map();
        start = def.empty() ? MapPick{MapPick::Kind::NewDrawing, ms.cat.new_poly_path(), 200}
                            : MapPick{MapPick::Kind::TxtMap, def, 200};
    }
    else if (args[1] == "--draw")
    {
        draw = true;
        std::size_t k = 2;
        if (k < args.size() && args[k].ends_with(".poly")) poly_path = args[k++];
        std::vector<float> nums;
        for (; k < args.size(); ++k)
        {
            char* end = nullptr;
            const float v = std::strtof(args[k].c_str(), &end);
            if (end == args[k].c_str() || *end != '\0' || !(v > 0.f)) { std::fputs(usage, stderr); return 1; }
            nums.push_back(v);
        }
        if (nums.size() == 1 || nums.size() > 3) { std::fputs(usage, stderr); return 1; }

        std::string err;
        if (FILE* f = std::fopen(poly_path.c_str(), "rb"))   // postojeci fajl -> nastavi crtanje
        {
            std::fclose(f);
            if (!PolyMap::load(poly_path, pm, err))
            {
                std::fprintf(stderr, "Greska pri ucitavanju mape: %s\n", err.c_str());
                return 1;
            }
        }
        else
        {
            pm.width = EDITOR_DEFAULT_W; pm.height = EDITOR_DEFAULT_H; pm.cell = 1.f;
        }
        if (nums.size() >= 2) { pm.width = nums[0]; pm.height = nums[1]; }
        start.n = nums.size() == 3 ? static_cast<std::size_t>(nums[2]) : 200;
        if (pm.width * pm.height / (pm.cell * pm.cell) > 4e6f)
        {
            std::fprintf(stderr, "Mapa je prevelika za crtanje (max ~4M celija)\n");
            return 1;
        }
    }
    else if (args.size() > 2 && args[1] == "--sim")
    {
        const bool poly = args[2].ends_with(".poly");
        start = {poly ? MapPick::Kind::PolyMap : MapPick::Kind::TxtMap, args[2],
                 args.size() > 3 ? std::strtoull(args[3].c_str(), nullptr, 10) : 200};
        if (start.n == 0) { std::fputs(usage, stderr); return 1; }
    }
    else if (args.size() > 2 && args[1] == "--map")
    {
        std::string err;
        if (!Map::load(args[2], view_map, err))
        {
            std::fprintf(stderr, "Greska pri ucitavanju mape: %s\n", err.c_str());
            return 1;
        }
        view_only = true;
    }
    else
    {
        std::fputs(usage, stderr);
        return 1;
    }

    // prozor promjenjive velicine, odmah maksimiziran; F11 = fullscreen bez okvira
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1280, 800, "Simulacija navigacije gomile");
    set_app_icon();
    MaximizeWindow();
    SetTargetFPS(60);

    int rc = 0;
    if (view_only)
    {
        ViewerCfg cfg;
        cfg.map = &view_map;
        cfg.map_mode = true;
        cfg.n = 1;
        cfg.title = std::string("Simulacija navigacije gomile \xE2\x80\x94 mapa: ") + map_name(args[2]);
        run_viewer(cfg);
    }
    else if (draw)
    {
        if (run_poly_session(pm, poly_path, start.n, true, ms) == Flow::SwitchMap)
        {
            ms.cat.scan(ms.cat.dir);
            if (ms.next.n == 0) ms.next.n = start.n;
            rc = run_maps_loop(ms, ms.next);
        }
    }
    else
        rc = run_maps_loop(ms, start);
    CloseWindow();
    return rc;
}
