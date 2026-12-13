#include "viz_menu.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>
#include "map.hpp"
#include "raylib.h"

namespace fs = std::filesystem;

namespace
{
    struct Variant
    {
        std::string path;   // prazno = ova verzija ne postoji
        int w = 0, h = 0;
    };

    // ista mapa u maloj (ime_mini.txt) i velikoj (ime.txt) verziji
    struct Group
    {
        std::string label;
        Variant small, big;
    };

    struct PolyEntry
    {
        std::string path, label;
        float w = 0.f, h = 0.f;
    };

    // sirina i visina ASCII mape bez parsiranja cijele mape
    bool txt_dims(const std::string& path, int& w, int& h)
    {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        w = h = 0;
        while (std::getline(f, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (h == 0) w = static_cast<int>(line.size());
            ++h;
        }
        return w > 0 && h > 0;
    }

    std::string pretty(std::string key)
    {
        if (key == "lkoridor") return "L-koridor";
        for (char& c : key) if (c == '_') c = ' ';
        if (!key.empty()) key[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(key[0])));
        return key;
    }

    void scan(const std::string& dir, std::vector<Group>& groups, std::vector<PolyEntry>& polys)
    {
        std::map<std::string, Group> by_key;   // sortirano po imenu
        std::error_code ec;
        for (const fs::directory_entry& e : fs::directory_iterator(dir, ec))
        {
            if (!e.is_regular_file(ec)) continue;
            const std::string ext = e.path().extension().string();
            const std::string stem = e.path().stem().string();
            const std::string path = (fs::path(dir) / e.path().filename()).generic_string();
            if (ext == ".txt")
            {
                const bool mini = stem.size() > 5 && stem.ends_with("_mini");
                const std::string key = mini ? stem.substr(0, stem.size() - 5) : stem;
                Variant v{path};
                if (!txt_dims(path, v.w, v.h)) continue;
                Group& g = by_key[key];
                g.label = pretty(key);
                (mini ? g.small : g.big) = v;
            }
            else if (ext == ".poly")
            {
                crowd::PolyMap pm;
                std::string err;
                if (!crowd::PolyMap::load(path, pm, err)) continue;
                polys.push_back({path, stem, pm.width, pm.height});
            }
        }
        for (auto& kv : by_key) groups.push_back(kv.second);
        std::sort(polys.begin(), polys.end(),
                  [](const PolyEntry& a, const PolyEntry& b) { return a.label < b.label; });
    }

    // prvo slobodno ime maps/nova_mapa_K.poly
    std::string new_poly_path(const std::string& dir)
    {
        for (int i = 1;; ++i)
        {
            const std::string p = (fs::path(dir) / ("nova_mapa_" + std::to_string(i) + ".poly")).generic_string();
            std::error_code ec;
            if (!fs::exists(p, ec)) return p;
        }
    }
}

MenuChoice run_menu(const std::string& maps_dir, std::size_t& n_agents, std::string& status)
{
    SetWindowTitle("Simulacija navigacije gomile \xE2\x80\x94 izbor mape");

    std::vector<Group> groups;
    std::vector<PolyEntry> polys;
    scan(maps_dir, groups, polys);

    std::string n_txt = std::to_string(n_agents);
    bool n_focus = false, n_bad = false;
    float scroll = 0.f, content_h = 0.f;

    const Color c_text = {200, 200, 210, 255}, c_dim = {120, 120, 132, 255};
    const Color c_small = {45, 70, 130, 255}, c_big = {50, 80, 160, 255};
    const Color c_other = {40, 42, 56, 255};

    MenuChoice choice;
    bool chosen = false;
    while (!chosen && !WindowShouldClose())
    {
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        const Vector2 mouse = GetMousePosition();
        const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

        // ---- broj agenata ----
        const float colw = 900.f;
        const float x0 = std::max(20.f, (sw - colw) / 2.f);
        const Rectangle n_box = {x0 + colw - 120.f, 34.f - scroll, 120.f, 36.f};
        if (click) n_focus = CheckCollisionPointRec(mouse, n_box);
        if (n_focus)
        {
            for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
                if (ch >= '0' && ch <= '9' && n_txt.size() < 6) n_txt += static_cast<char>(ch);
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !n_txt.empty())
                n_txt.pop_back();
        }
        else
            while (GetCharPressed() > 0) {}
        const long long n_val = n_txt.empty() ? 0 : std::atoll(n_txt.c_str());

        const float wheel = GetMouseWheelMove();
        if (wheel != 0.f)
            scroll = std::clamp(scroll - 60.f * wheel, 0.f, std::max(0.f, content_h - sh + 40.f));

        // dugme: crta se i provjerava klik u istom prolazu
        auto button = [&](Rectangle r, const char* text, Color base, int fs = 20) {
            const bool hov = CheckCollisionPointRec(mouse, r);
            DrawRectangleRec(r, hov ? ColorBrightness(base, 0.25f) : base);
            DrawRectangleLinesEx(r, 1.f, Color{110, 120, 150, 255});
            DrawText(text, static_cast<int>(r.x + (r.width - MeasureText(text, fs)) / 2),
                     static_cast<int>(r.y + (r.height - fs) / 2), fs, RAYWHITE);
            return hov && click;
        };
        auto pick = [&](MenuChoice::Kind k, const std::string& path) {
            if (n_val < 1 || n_val > 200000) { n_bad = true; return; }
            n_agents = static_cast<std::size_t>(n_val);
            choice = {k, path};
            chosen = true;
            status.clear();
        };

        BeginDrawing();
        ClearBackground({18, 18, 24, 255});
        float y = 30.f - scroll;

        DrawText("Izaberi mapu", static_cast<int>(x0), static_cast<int>(y), 34, RAYWHITE);
        DrawText("Broj agenata", static_cast<int>(n_box.x - 140.f), static_cast<int>(n_box.y + 9.f), 20, c_text);
        DrawRectangleRec(n_box, n_focus ? Color{40, 40, 55, 255} : Color{26, 26, 34, 255});
        DrawRectangleLinesEx(n_box, n_focus || n_bad ? 2.f : 1.f,
                             n_bad ? Color{240, 70, 70, 255}
                                   : n_focus ? Color{255, 214, 90, 255} : Color{70, 70, 85, 255});
        DrawText(n_txt.c_str(), static_cast<int>(n_box.x + 10.f), static_cast<int>(n_box.y + 8.f), 22, RAYWHITE);
        if (n_focus && static_cast<int>(GetTime() * 2.0) % 2 == 0)
            DrawRectangle(static_cast<int>(n_box.x + 12.f) + MeasureText(n_txt.c_str(), 22),
                          static_cast<int>(n_box.y + 8.f), 2, 22, RAYWHITE);
        if (n_bad)
            DrawText("broj agenata: 1 - 200000", static_cast<int>(n_box.x - 140.f),
                     static_cast<int>(n_box.y + 42.f), 16, Color{240, 90, 90, 255});
        y += 70.f;

        if (!status.empty())
        {
            DrawText(status.c_str(), static_cast<int>(x0), static_cast<int>(y), 18, Color{255, 140, 90, 255});
            y += 32.f;
        }

        // ---- mape iz maps/ ----
        DrawText("Mape", static_cast<int>(x0), static_cast<int>(y), 22, c_dim);
        DrawText("mala", static_cast<int>(x0 + 260.f), static_cast<int>(y + 4.f), 18, c_dim);
        DrawText("velika", static_cast<int>(x0 + 560.f), static_cast<int>(y + 4.f), 18, c_dim);
        y += 34.f;
        if (groups.empty())
            DrawText(("(nema .txt mapa u " + maps_dir + ")").c_str(), static_cast<int>(x0), static_cast<int>(y), 18, c_dim), y += 30.f;
        for (const Group& g : groups)
        {
            DrawText(g.label.c_str(), static_cast<int>(x0), static_cast<int>(y + 12.f), 24, c_text);
            if (!g.small.path.empty() &&
                button({x0 + 250.f, y, 280.f, 46.f}, TextFormat("mala   %d x %d", g.small.w, g.small.h), c_small))
                pick(MenuChoice::Kind::TxtMap, g.small.path);
            if (!g.big.path.empty() &&
                button({x0 + 550.f, y, 280.f, 46.f}, TextFormat("velika   %d x %d", g.big.w, g.big.h), c_big))
                pick(MenuChoice::Kind::TxtMap, g.big.path);
            y += 56.f;
        }

        // ---- nacrtane mape ----
        y += 16.f;
        DrawText("Nacrtane mape (.poly)", static_cast<int>(x0), static_cast<int>(y), 22, c_dim);
        y += 34.f;
        if (polys.empty())
        {
            DrawText("(jos nema - nacrtaj novu mapu)", static_cast<int>(x0), static_cast<int>(y), 18, c_dim);
            y += 30.f;
        }
        float px = x0;
        for (const PolyEntry& e : polys)
        {
            if (px + 280.f > x0 + colw + 1.f) { px = x0; y += 56.f; }
            if (button({px, y, 280.f, 46.f}, TextFormat("%s   %.0f x %.0f", e.label.c_str(), e.w, e.h), c_big, 18))
                pick(MenuChoice::Kind::PolyMap, e.path);
            px += 300.f;
        }
        if (!polys.empty()) y += 56.f;

        // ---- ostalo ----
        y += 24.f;
        if (button({x0, y, 300.f, 50.f}, "Nacrtaj novu mapu", Color{40, 110, 80, 255}))
            pick(MenuChoice::Kind::NewDrawing, new_poly_path(maps_dir));
        if (button({x0 + 320.f, y, 360.f, 50.f}, "Bez mape: antipodalni disk", c_other))
            pick(MenuChoice::Kind::Disk, "");
        y += 70.f;
        DrawText("U simulaciji i editoru dugme \"Mape\" (ili TAB) vraca u ovaj meni.",
                 static_cast<int>(x0), static_cast<int>(y), 18, c_dim);
        y += 30.f;
        content_h = y + scroll;

        EndDrawing();
    }
    return choice;
}
