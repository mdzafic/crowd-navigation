#include "viz_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "raylib.h"
#include "rlgl.h"

using namespace crowd;

namespace
{
    struct KindInfo
    {
        const char* key;
        const char* name;
        Color col;
    };
    // redoslijed = PolyKind
    constexpr int NKINDS = 2;
    const KindInfo KINDS[NKINDS] = {
        {"1", "prostor",  {90, 160, 255, 255}},
        {"2", "prepreka", {240, 150, 60, 255}},
    };

    Vector2 rv(Vec2 v) { return {v.x, v.y}; }

    // lista trouglova iz triangulate() (backface culling je iskljucen, pa
    // orijentacija trougla nije bitna)
    void draw_tris(const std::vector<Vec2>& t, Color c)
    {
        for (std::size_t i = 0; i + 2 < t.size(); i += 3)
            DrawTriangle(rv(t[i]), rv(t[i + 1]), rv(t[i + 2]), c);
    }

    struct KeyItem { const char* key; const char* label; int state; };   // state -1 = komanda

    // donja traka [tipka] opis, prelama se u vise redova; vraca visinu
    int key_bar(const std::vector<KeyItem>& items, bool draw)
    {
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        const int fs = 16, pad = 8, gap = 18, line_h = fs + 6;
        int lines = 1, x = pad;
        for (const KeyItem& it : items)
        {
            const int w = MeasureText(TextFormat("[%s] %s", it.key, it.label), fs);
            if (x + w > sw - pad && x > pad) { ++lines; x = pad; }
            x += w + gap;
        }
        const int bar_h = lines * line_h + pad;
        if (!draw) return bar_h;

        DrawRectangle(0, sh - bar_h, sw, bar_h, Color{10, 10, 14, 220});
        x = pad;
        int y = sh - bar_h + pad / 2 + 3;
        for (const KeyItem& it : items)
        {
            const char* txt = TextFormat("[%s] %s", it.key, it.label);
            const int w = MeasureText(txt, fs);
            if (x + w > sw - pad && x > pad) { x = pad; y += line_h; }
            const Color col = it.state == 1 ? Color{255, 214, 90, 255}
                            : it.state == 0 ? Color{95, 95, 105, 255}
                                            : Color{160, 160, 170, 255};
            DrawText(txt, x, y, fs, col);
            x += w + gap;
        }
        return bar_h;
    }
}

namespace
{
    // Broj odvojenih dijelova slobodnog prostora (4-susjedstvo celija). Agent
    // ne moze preci iz jednog dijela u drugi, pa mapa mora imati tacno jedan.
    int free_components(const Map& m)
    {
        const int w = m.w, h = m.h;
        std::vector<std::uint8_t> seen(static_cast<std::size_t>(w) * h, 0);
        std::vector<int> stack;
        int parts = 0;
        for (int start = 0; start < w * h; ++start)
        {
            if (m.wall[start] || seen[start]) continue;
            ++parts;
            seen[start] = 1;
            stack.push_back(start);
            while (!stack.empty())
            {
                const int i = stack.back();
                stack.pop_back();
                const int x = i % w, y = i / w;
                const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                for (const auto& n : nb)
                {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                    const int j = n[1] * w + n[0];
                    if (!m.wall[j] && !seen[j]) { seen[j] = 1; stack.push_back(j); }
                }
            }
        }
        return parts;
    }
}

EditorResult run_map_editor(PolyMap& pm)
{
    SetExitKey(KEY_NULL);   // ESC = odustani od poligona koji se crta, ne zatvara prozor
    rlDisableBackfaceCulling();
    SetWindowTitle("Simulacija navigacije gomile \xE2\x80\x94 crtanje mape");

    constexpr int HUD_TOP = 62;
    if (pm.shapes.empty())   // prazna mapa -> uvijek veliki prostor
    {
        pm.width = EDITOR_DEFAULT_W;
        pm.height = EDITOR_DEFAULT_H;
    }
    float W = pm.width, H = pm.height;

    int kind = static_cast<int>(PolyKind::Space);
    std::vector<Vec2> cur;                 // poligon koji se upravo crta
    // P: prikaz celija navigacijske mreze umjesto poligona (zidovi su i dalje tacne linije)
    bool show_raster = false, show_grid = true, show_segments = false;
    std::vector<std::vector<Vec2>> tris;   // triangulacija svakog oblika (za popunu)

    Map raster;                            // pregled: kako ce simulacija vidjeti mapu
    std::string raster_err;
    bool dirty = true;

    std::string msg;
    bool msg_bad = false;
    double msg_at = -100.0, clear_armed = -100.0;
    auto say = [&](const std::string& s, bool bad = false) { msg = s; msg_bad = bad; msg_at = GetTime(); };

    std::vector<KeyItem> keys;
    auto build_keys = [&]() {
        keys = {{"LMB", "tacka", -1}, {"ENTER/RMB", "zatvori poligon", -1},
                {"BACKSPACE", "ponisti", -1}, {"DEL", "obrisi oblik", -1},
                {"ESC", "odustani", -1}, {"1/2", "prostor/prepreka", -1},

                {"N", "obrisi sve", -1}, {"P", "celije", show_raster ? 1 : 0},
                {"G", "mreza", show_grid ? 1 : 0}, {"L", "zidovi", show_segments ? 1 : 0},
                {"F5/SPACE", "simuliraj", -1}, {"RMB+povuci", "pan", -1}, {"tocak", "zoom", -1},
                {"HOME", "kamera", -1}};
    };
    build_keys();

    auto view_rect = [&]() -> Rectangle {
        const float bottom = static_cast<float>(key_bar(keys, false));
        return {0.f, static_cast<float>(HUD_TOP), static_cast<float>(GetScreenWidth()),
                std::max(1.f, GetScreenHeight() - HUD_TOP - bottom)};
    };
    auto fit_camera = [&]() {
        const Rectangle v = view_rect();
        Camera2D c{};
        c.offset = {v.x + v.width / 2.f, v.y + v.height / 2.f};
        c.target = {W / 2.f, H / 2.f};
        c.zoom = 0.92f * std::min(v.width / W, v.height / H);
        return c;
    };
    Camera2D cam = fit_camera();
    bool cam_user = false;

    Vector2 rmb_start{};
    bool rmb_drag = false;

    // samo jedan poligon prostora: drugi bi bio odvojen dio mape
    auto has_space = [&]() {
        for (const PolyShape& s : pm.shapes)
            if (s.kind == PolyKind::Space) return true;
        return false;
    };
    const char* ONE_SPACE = "Prostor je vec nacrtan (dozvoljen je samo jedan). DEL ga brise.";

    auto close_polygon = [&]() {
        if (kind == static_cast<int>(PolyKind::Space) && has_space())
        {
            say(ONE_SPACE, true);
            cur.clear();
            return false;
        }
        if (cur.size() >= 2 && std::fabs(cur.back().x - cur.front().x) < 1e-6f &&
            std::fabs(cur.back().y - cur.front().y) < 1e-6f)
            cur.pop_back();
        if (cur.size() < 3)
        {
            say("Poligon treba bar 3 tacke", true);
            return false;
        }
        pm.shapes.push_back({static_cast<PolyKind>(kind), cur});
        say(TextFormat("Dodan poligon: %s (%zu tacaka)", KINDS[kind].name, cur.size()));
        cur.clear();
        kind = static_cast<int>(PolyKind::Obstacle);   // prostor postoji -> dalje prepreke
        dirty = true;
        return true;
    };

    EditorResult result = EditorResult::Quit;
    while (!WindowShouldClose())
    {
        // ---- pregled rasterizacije (samo kad se oblici promijene) ----
        if (dirty)
        {
            dirty = false;
            tris.clear();
            for (const PolyShape& s : pm.shapes) tris.push_back(triangulate(s.pts));
            raster_err.clear();
            if (!rasterize(pm, raster, raster_err) && pm.shapes.empty())
                raster_err = "nacrtaj prostor: tipka 1, pa klikci tacke";
            else if (raster_err.empty())
            {
                const int parts = free_components(raster);
                if (parts > 1)
                    raster_err = TextFormat("prostor nije povezan (broj odvojenih dijelova: %d)", parts);
            }
        }

        const Vector2 mouse = GetMousePosition();
        const int bar_h = key_bar(keys, false);
        const bool over_hud = mouse.y < HUD_TOP || mouse.y > GetScreenHeight() - bar_h;

        // dugme u gornjoj traci (desno): [Pokreni simulaciju]
        const float sw_f = static_cast<float>(GetScreenWidth());
        const Rectangle sim_btn  = {sw_f - 230.f, 8.f, 220.f, HUD_TOP - 16.f};
        const bool lmb = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        const bool want_sim = IsKeyPressed(KEY_F5) || IsKeyPressed(KEY_SPACE) ||
                              (lmb && CheckCollisionPointRec(mouse, sim_btn));

        // tacka pod misem: poravnata na mrezu i unutar mape
        const Vector2 mw = GetScreenToWorld2D(mouse, cam);
        Vec2 pt{std::round(mw.x / pm.cell) * pm.cell, std::round(mw.y / pm.cell) * pm.cell};
        pt.x = std::clamp(pt.x, 0.f, W);
        pt.y = std::clamp(pt.y, 0.f, H);

        // blizu prve tacke -> klik zatvara poligon
        bool near_first = false;
        if (cur.size() >= 3)
        {
            const Vector2 f = GetWorldToScreen2D(rv(cur.front()), cam);
            const Vector2 p = GetWorldToScreen2D(rv(pt), cam);
            near_first = std::hypot(f.x - p.x, f.y - p.y) < 12.f;
        }

        // oblik pod misem (za DEL): zadnji nacrtani ima prednost
        int hovered = -1;
        if (cur.empty() && !over_hud)
            for (int k = static_cast<int>(pm.shapes.size()) - 1; k >= 0 && hovered < 0; --k)
                if (pointInPolygon(pm.shapes[k].pts, mw.x, mw.y)) hovered = k;

        // ---- mis ----
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !over_hud)
        {
            if (near_first)
                close_polygon();
            else if (cur.empty() && kind == static_cast<int>(PolyKind::Space) && has_space())
                say(ONE_SPACE, true);
            else if (cur.empty() || std::fabs(cur.back().x - pt.x) > 1e-6f ||
                     std::fabs(cur.back().y - pt.y) > 1e-6f)
                cur.push_back(pt);
        }
        // desno dugme: klik = zatvori poligon, povuci = pomjeri pogled
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { rmb_start = mouse; rmb_drag = false; }
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))
        {
            if (std::hypot(mouse.x - rmb_start.x, mouse.y - rmb_start.y) > 4.f)
                rmb_drag = true;
            const Vector2 d = GetMouseDelta();
            if ((rmb_drag || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) && (d.x != 0.f || d.y != 0.f))
            {
                cam.target.x -= d.x / cam.zoom;
                cam.target.y -= d.y / cam.zoom;
                cam_user = true;
            }
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_RIGHT) && !rmb_drag && !cur.empty())
            close_polygon();

        const float wheel = GetMouseWheelMove();
        if (wheel != 0.f)
        {
            cam_user = true;
            const Vector2 before = GetScreenToWorld2D(mouse, cam);
            cam.zoom = std::clamp(cam.zoom * (1.f + 0.15f * wheel), 0.2f, 400.f);
            const Vector2 after = GetScreenToWorld2D(mouse, cam);
            cam.target.x += before.x - after.x;
            cam.target.y += before.y - after.y;
        }

        // ---- tastatura ----
        for (int k = 0; k < NKINDS; ++k)
            if (IsKeyPressed(KEY_ONE + k) || IsKeyPressed(KEY_KP_1 + k)) kind = k;
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) close_polygon();
        if (IsKeyPressed(KEY_ESCAPE) && !cur.empty()) { cur.clear(); say("Poligon odbacen"); }
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))
        {
            if (!cur.empty()) cur.pop_back();
            else if (!pm.shapes.empty())
            {
                say(TextFormat("Uklonjen zadnji poligon (%s)",
                               KINDS[static_cast<int>(pm.shapes.back().kind)].name));
                pm.shapes.pop_back();
                dirty = true;
            }
        }
        if (IsKeyPressed(KEY_DELETE) && hovered >= 0)
        {
            say(TextFormat("Obrisan poligon (%s)",
                           KINDS[static_cast<int>(pm.shapes[hovered].kind)].name));
            pm.shapes.erase(pm.shapes.begin() + hovered);
            dirty = true;
        }
        if (IsKeyPressed(KEY_N))
        {
            if (GetTime() - clear_armed < 2.0)
            {
                pm.shapes.clear(); cur.clear(); dirty = true;
                W = pm.width = EDITOR_DEFAULT_W;   // nova mapa = veliki prostor
                H = pm.height = EDITOR_DEFAULT_H;
                cam = fit_camera(); cam_user = false;
                clear_armed = -100.0;
                say("Sve obrisano");
            }
            else
            {
                clear_armed = GetTime();
                say("Pritisni N jos jednom za brisanje svega", true);
            }
        }
        if (IsKeyPressed(KEY_P)) { show_raster = !show_raster; build_keys(); }
        if (IsKeyPressed(KEY_G)) { show_grid = !show_grid; build_keys(); }
        if (IsKeyPressed(KEY_L)) { show_segments = !show_segments; build_keys(); }
        if (IsKeyPressed(KEY_HOME)) { cam = fit_camera(); cam_user = false; }
        if (IsKeyPressed(KEY_F11)) ToggleBorderlessWindowed();
        if (IsWindowResized())
        {
            if (!cam_user) cam = fit_camera();
            else
            {
                const Rectangle v = view_rect();
                cam.offset = {v.x + v.width / 2.f, v.y + v.height / 2.f};
            }
        }
        if (want_sim)
        {
            if (!cur.empty() && !close_polygon()) cur.clear();
            std::string err;
            Map test;
            if (!rasterize(pm, test, err))
                say("Ne moze se simulirati: " + err, true);
            else if (const int parts = free_components(test); parts > 1)
                say(TextFormat("Ne moze se simulirati: prostor nije povezan (odvojenih dijelova: %d), "
                               "agent ne moze preci iz jednog u drugi", parts), true);
            else
            {
                result = EditorResult::Simulate;
                break;
            }
        }

        // ---- crtanje ----
        BeginDrawing();
        ClearBackground({14, 14, 18, 255});
        BeginMode2D(cam);
        const float px = 1.f / cam.zoom;   // 1 piksel u metrima

        DrawRectangleV({0.f, 0.f}, {W, H}, {26, 27, 34, 255});
        if (!show_raster)
        {
            // tacan oblik: prvo prostor (svijetlo), pa prepreke (boja pozadine)
            for (const PolyKind k : {PolyKind::Space, PolyKind::Obstacle})
                for (std::size_t s = 0; s < pm.shapes.size() && s < tris.size(); ++s)
                    if (pm.shapes[s].kind == k)
                        draw_tris(tris[s], k == PolyKind::Space ? Color{52, 56, 72, 255}
                                                                : Color{26, 27, 34, 255});
            if (show_segments && raster_err.empty())
                for (const Segment& s : raster.segments)
                    DrawLineV(rv(s.a), rv(s.b), YELLOW);
        }
        else if (raster_err.empty())
        {
            const float c = raster.cell;
            for (int cy = 0; cy < raster.h; ++cy)
                for (int cx = 0; cx < raster.w; ++cx)
                {
                    const std::size_t i = static_cast<std::size_t>(cy) * raster.w + cx;
                    if (raster.wall[i]) continue;
                    DrawRectangleV({cx * c, cy * c}, {c, c}, Color{52, 56, 72, 255});
                }
            if (show_segments)
                for (const Segment& s : raster.segments)
                    DrawLineV(rv(s.a), rv(s.b), YELLOW);
        }

        // mreza: svaka celija kad je dovoljno zumirano, inace samo svakih 10 (ili 50) celija
        int gstep = 0;
        for (const int s : {1, 10, 50})
            if (s * pm.cell * cam.zoom >= 6.f) { gstep = s; break; }
        if (show_grid && gstep > 0)
        {
            const int major = gstep == 1 ? 5 : 5 * gstep;
            const float g = gstep * pm.cell;
            const int nx = static_cast<int>(std::floor(W / g));
            const int ny = static_cast<int>(std::floor(H / g));
            for (int i = 0; i <= nx; ++i)
                DrawLineV({i * g, 0.f}, {i * g, H},
                          (i * gstep) % major == 0 ? Color{70, 72, 88, 255} : Color{40, 42, 52, 255});
            for (int j = 0; j <= ny; ++j)
                DrawLineV({0.f, j * g}, {W, j * g},
                          (j * gstep) % major == 0 ? Color{70, 72, 88, 255} : Color{40, 42, 52, 255});
        }
        DrawRectangleLinesEx({0.f, 0.f, W, H}, 2.f * px, {110, 110, 130, 255});

        // gotovi poligoni: obrisi u boji vrste
        for (int k = 0; k < static_cast<int>(pm.shapes.size()); ++k)
        {
            const PolyShape& s = pm.shapes[k];
            const Color col = KINDS[static_cast<int>(s.kind)].col;
            const bool hov = k == hovered;
            const float th = (hov ? 4.f : 2.5f) * px;
            for (std::size_t i = 0; i < s.pts.size(); ++i)
                DrawLineEx(rv(s.pts[i]), rv(s.pts[(i + 1) % s.pts.size()]), th,
                           hov ? RAYWHITE : col);
            for (const Vec2& q : s.pts) DrawCircleV(rv(q), 3.f * px, col);
        }

        // poligon u izradi: linije, gumena linija do misa, isprekidano zatvaranje
        if (!cur.empty())
        {
            const Color col = KINDS[kind].col;
            for (std::size_t i = 0; i + 1 < cur.size(); ++i)
                DrawLineEx(rv(cur[i]), rv(cur[i + 1]), 3.f * px, col);
            if (!over_hud)
            {
                DrawLineEx(rv(cur.back()), rv(pt), 2.f * px, Fade(col, 0.7f));
                if (cur.size() >= 2) DrawLineEx(rv(pt), rv(cur.front()), 1.5f * px, Fade(col, 0.3f));
            }
            for (const Vec2& q : cur) DrawCircleV(rv(q), 4.f * px, col);
            DrawRing(rv(cur.front()), (near_first ? 9.f : 6.f) * px, (near_first ? 12.f : 8.f) * px,
                     0.f, 360.f, 24, near_first ? RAYWHITE : col);
        }

        // kursor
        if (!over_hud)
        {
            const Color cc = KINDS[kind].col;
            DrawLineEx({pt.x - 8.f * px, pt.y}, {pt.x + 8.f * px, pt.y}, 1.5f * px, cc);
            DrawLineEx({pt.x, pt.y - 8.f * px}, {pt.x, pt.y + 8.f * px}, 1.5f * px, cc);
        }
        EndMode2D();

        // ---- HUD ----
        const int sw = GetScreenWidth();
        DrawRectangle(0, 0, sw, HUD_TOP, Color{10, 10, 14, 220});
        int x = 10;
        DrawText("Crtanje mape", x, 8, 20, RAYWHITE);
        x += MeasureText("Crtanje mape", 20) + 24;
        for (int k = 0; k < NKINDS; ++k)
        {
            const char* t = TextFormat("%s %s", KINDS[k].key, KINDS[k].name);
            const int w = MeasureText(t, 18) + 16;
            const Rectangle r = {static_cast<float>(x), 5.f, static_cast<float>(w), 26.f};
            if (k == kind) DrawRectangleRec(r, Fade(KINDS[k].col, 0.85f));
            else DrawRectangleLinesEx(r, 1.f, Fade(KINDS[k].col, 0.7f));
            DrawText(t, x + 8, 9, 18, k == kind ? Color{15, 15, 20, 255} : KINDS[k].col);
            x += w + 8;
        }
        DrawText(TextFormat("%.0f x %.0f m   celija %.2g m   poligona %zu",
                            W, H, pm.cell, pm.shapes.size()),
                 x + 16, 10, 18, Color{160, 160, 170, 255});

        std::string info = TextFormat("x = %.2f   y = %.2f", pt.x, pt.y);
        if (!cur.empty())
        {
            const float len = std::hypot(pt.x - cur.back().x, pt.y - cur.back().y);
            info += TextFormat("     tacaka %zu   duzina linije %.2f m", cur.size(), len);
        }
        DrawText(info.c_str(), 10, 37, 18, Color{200, 200, 210, 255});
        const int ix = 10 + MeasureText(info.c_str(), 18) + 30;
        if (raster_err.empty())
        {
            std::size_t nfree = 0;
            for (auto w : raster.wall) nfree += (w == 0);
            DrawText(TextFormat("mreza %d x %d   slobodnih celija %zu   segmenata %zu",
                                raster.w, raster.h, nfree, raster.segments.size()),
                     ix, 37, 18, Color{120, 200, 140, 255});
        }
        else
            DrawText(raster_err.c_str(), ix, 37, 18, Color{240, 150, 90, 255});

        if (GetTime() - msg_at < 4.0 && !msg.empty())
        {
            const int fs = 20, w = MeasureText(msg.c_str(), fs);
            const int y = GetScreenHeight() - bar_h - fs - 18;
            DrawRectangle(sw / 2 - w / 2 - 12, y - 6, w + 24, fs + 12, Color{10, 10, 14, 220});
            DrawText(msg.c_str(), sw / 2 - w / 2, y, fs,
                     msg_bad ? Color{255, 140, 90, 255} : Color{255, 214, 90, 255});
        }
        auto button = [&](Rectangle r, const char* text, Color base, Color hover) {
            const bool h = CheckCollisionPointRec(mouse, r);
            DrawRectangleRec(r, h ? hover : base);
            DrawRectangleLinesEx(r, 1.f, Color{120, 130, 160, 255});
            const int fs = 20, w = MeasureText(text, fs);
            DrawText(text, static_cast<int>(r.x + (r.width - w) / 2),
                     static_cast<int>(r.y + (r.height - fs) / 2), fs, RAYWHITE);
        };
        button(sim_btn, "Pokreni simulaciju", Color{50, 80, 160, 255}, Color{70, 110, 200, 255});
        key_bar(keys, true);
        EndDrawing();
    }
    SetExitKey(KEY_ESCAPE);
    return result;
}
