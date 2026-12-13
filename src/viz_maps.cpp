#include "viz_maps.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;

namespace
{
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
}

void MapCatalog::scan(const std::string& maps_dir)
{
    dir = maps_dir;
    groups.clear();
    std::map<std::string, MapGroup> by_key;   // sortirano po imenu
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
            MapVariant v{path};
            if (!txt_dims(path, v.w, v.h)) continue;
            MapGroup& g = by_key[key];
            g.label = pretty(key);
            (mini ? g.small : g.big) = v;
        }
    }
    for (auto& kv : by_key) groups.push_back(kv.second);
}

std::string MapCatalog::default_map() const
{
    for (const MapGroup& g : groups)
        if (g.label == "Pravougaonik" && !g.big.path.empty()) return g.big.path;
    for (const MapGroup& g : groups)
        if (!g.big.path.empty()) return g.big.path;
    for (const MapGroup& g : groups)
        if (!g.small.path.empty()) return g.small.path;
    return "";
}

MapPick draw_map_panel(const MapCatalog& cat, Rectangle r, const std::string& current, float& scroll)
{
    const Vector2 mouse = GetMousePosition();
    const bool inside = CheckCollisionPointRec(mouse, r);
    const bool click = inside && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const Color c_text = {200, 200, 210, 255}, c_dim = {120, 120, 132, 255};
    const Color c_small = {45, 70, 130, 255}, c_big = {50, 80, 160, 255};
    const Color c_cur = {255, 214, 90, 255};

    DrawRectangleRec(r, Color{14, 14, 19, 255});
    DrawLine(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.x),
             static_cast<int>(r.y + r.height), Color{60, 60, 75, 255});

    MapPick pick;
    const float pad = 14.f, gap = 8.f, bw = (r.width - 2.f * pad - gap) / 2.f;
    BeginScissorMode(static_cast<int>(r.x), static_cast<int>(r.y),
                     static_cast<int>(r.width), static_cast<int>(r.height));

    auto button = [&](Rectangle b, const char* text, Color base, bool cur, int fs = 18) {
        const bool hov = inside && CheckCollisionPointRec(mouse, b);
        DrawRectangleRec(b, hov ? ColorBrightness(base, 0.25f) : base);
        DrawRectangleLinesEx(b, cur ? 2.f : 1.f, cur ? c_cur : Color{110, 120, 150, 255});
        DrawText(text, static_cast<int>(b.x + (b.width - MeasureText(text, fs)) / 2),
                 static_cast<int>(b.y + (b.height - fs) / 2), fs, RAYWHITE);
        return hov && click;
    };

    float y = r.y + 16.f - scroll;
    const float x = r.x + pad;
    DrawText("Mape", static_cast<int>(x), static_cast<int>(y), 20, RAYWHITE);
    y += 34.f;
    // dimenzije jednom za sve: standardna mala (i velika) velicina je ona koju
    // ima najvise mapa. Mape druge velicine (npr. testna vrata.txt, 32x20) se
    // ne prikazuju u panelu; i dalje se mogu koristiti u testovima i benchmarku.
    auto most_common = [&](bool small, int& w, int& h) {
        std::map<std::pair<int, int>, int> cnt;
        for (const MapGroup& g : cat.groups)
        {
            const MapVariant& v = small ? g.small : g.big;
            if (!v.path.empty()) ++cnt[{v.w, v.h}];
        }
        w = h = 0;
        int best = 0;
        for (const auto& [wh, c] : cnt)
            if (c > best) { best = c; w = wh.first; h = wh.second; }
    };
    int sw = 0, shh = 0, bw_ = 0, bh = 0;
    most_common(true, sw, shh);
    most_common(false, bw_, bh);
    auto shown = [](const MapVariant& v, int w, int h) {
        return !v.path.empty() && v.w == w && v.h == h;
    };
    if (sw > 0)
    {
        DrawText(TextFormat("mala:   %d x %d m", sw, shh), static_cast<int>(x), static_cast<int>(y), 18, c_dim);
        y += 24.f;
    }
    if (bw_ > 0)
    {
        DrawText(TextFormat("velika: %d x %d m", bw_, bh), static_cast<int>(x), static_cast<int>(y), 18, c_dim);
        y += 24.f;
    }
    y += 12.f;
    for (const MapGroup& g : cat.groups)
    {
        const bool has_small = shown(g.small, sw, shh), has_big = shown(g.big, bw_, bh);
        if (!has_small && !has_big) continue;
        DrawText(g.label.c_str(), static_cast<int>(x), static_cast<int>(y), 18, c_text);
        y += 24.f;
        if (has_small &&
            button({x, y, bw, 30.f}, "mala", c_small,
                   g.small.path == current))
            pick = {MapPick::Kind::TxtMap, g.small.path};
        if (has_big &&
            button({x + bw + gap, y, bw, 30.f}, "velika", c_big,
                   g.big.path == current))
            pick = {MapPick::Kind::TxtMap, g.big.path};
        y += 40.f;
    }

    y += 8.f;
    DrawLine(static_cast<int>(x), static_cast<int>(y), static_cast<int>(r.x + r.width - pad),
             static_cast<int>(y), Color{50, 50, 62, 255});
    y += 12.f;
    if (button({x, y, r.width - 2.f * pad, 38.f}, "Nacrtaj mapu", Color{40, 110, 80, 255},
               current.empty(), 20))
        pick = {MapPick::Kind::Drawing, ""};
    y += 50.f;
    DrawText("TAB = zatvori panel", static_cast<int>(x), static_cast<int>(y), 16, c_dim);
    y += 24.f;
    EndScissorMode();

    // tocak nad panelom pomjera listu
    const float content = y + scroll - r.y;
    const float wheel = inside ? GetMouseWheelMove() : 0.f;
    scroll = std::clamp(scroll - 50.f * wheel, 0.f, std::max(0.f, content - r.height));
    return pick;
}
