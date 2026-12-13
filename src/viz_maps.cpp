#include "viz_maps.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include "map.hpp"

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
    polys.clear();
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

std::string MapCatalog::new_poly_path() const
{
    for (int i = 1;; ++i)
    {
        const std::string p = (fs::path(dir) / ("nova_mapa_" + std::to_string(i) + ".poly")).generic_string();
        std::error_code ec;
        if (!fs::exists(p, ec)) return p;
    }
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
    const float pad = 14.f, bw = (r.width - 3.f * pad) / 2.f;
    BeginScissorMode(static_cast<int>(r.x), static_cast<int>(r.y),
                     static_cast<int>(r.width), static_cast<int>(r.height));

    auto button = [&](Rectangle b, const char* text, Color base, bool cur, int fs = 16) {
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
    for (const MapGroup& g : cat.groups)
    {
        DrawText(g.label.c_str(), static_cast<int>(x), static_cast<int>(y), 18, c_text);
        y += 24.f;
        if (!g.small.path.empty() &&
            button({x, y, bw, 34.f}, TextFormat("mala %dx%d", g.small.w, g.small.h), c_small,
                   g.small.path == current))
            pick = {MapPick::Kind::TxtMap, g.small.path};
        if (!g.big.path.empty() &&
            button({x + bw + pad, y, bw, 34.f}, TextFormat("velika %dx%d", g.big.w, g.big.h), c_big,
                   g.big.path == current))
            pick = {MapPick::Kind::TxtMap, g.big.path};
        y += 46.f;
    }

    y += 8.f;
    DrawLine(static_cast<int>(x), static_cast<int>(y), static_cast<int>(r.x + r.width - pad),
             static_cast<int>(y), Color{50, 50, 62, 255});
    y += 12.f;
    DrawText("Nacrtane mape", static_cast<int>(x), static_cast<int>(y), 18, c_text);
    y += 26.f;
    if (cat.polys.empty())
    {
        DrawText("(jos nema)", static_cast<int>(x), static_cast<int>(y), 16, c_dim);
        y += 26.f;
    }
    for (const PolyEntry& e : cat.polys)
    {
        if (button({x, y, r.width - 2.f * pad, 34.f}, TextFormat("%s   %.0fx%.0f", e.label.c_str(), e.w, e.h),
                   c_big, e.path == current))
            pick = {MapPick::Kind::PolyMap, e.path};
        y += 42.f;
    }
    y += 6.f;
    if (button({x, y, r.width - 2.f * pad, 38.f}, "Nacrtaj novu mapu", Color{40, 110, 80, 255}, false, 18))
        pick = {MapPick::Kind::NewDrawing, cat.new_poly_path()};
    y += 52.f;
    DrawText("TAB = zatvori panel", static_cast<int>(x), static_cast<int>(y), 14, c_dim);
    y += 24.f;
    EndScissorMode();

    // tocak nad panelom pomjera listu
    const float content = y + scroll - r.y;
    const float wheel = inside ? GetMouseWheelMove() : 0.f;
    scroll = std::clamp(scroll - 50.f * wheel, 0.f, std::max(0.f, content - r.height));
    return pick;
}
