#pragma once
#include <string>
#include "map.hpp"

// Interaktivni editor mape u crowd_viz: korisnik klikom zadaje tacke, koje se
// spajaju linijama i zatvaraju u poligone (prostor, prepreka, start, cilj).
// Prozor (raylib) mora vec biti otvoren.
enum class EditorResult
{
    Quit,       // prozor zatvoren
    Simulate    // korisnik je pokrenuo simulaciju; pm je ispravan za rasterize
};

EditorResult run_map_editor(crowd::PolyMap& pm, const std::string& save_path);
