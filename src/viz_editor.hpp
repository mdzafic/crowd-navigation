#pragma once
#include <string>
#include "map.hpp"

// Interaktivni editor mape u crowd_viz: korisnik klikom zadaje tacke, koje se
// spajaju linijama i zatvaraju u poligone (prostor, prepreka).
// Prozor (raylib) mora vec biti otvoren.
enum class EditorResult
{
    Quit,       // prozor zatvoren
    Simulate,   // korisnik je pokrenuo simulaciju; pm je ispravan za rasterize
    Menu        // nazad u pocetni meni (mapa je snimljena ako ima oblika)
};

// Velicina praznog prostora za crtanje [m] = velicina velikih mapa u maps/.
// Koristi se za novu mapu, prazan fajl i posle "obrisi sve" (N).
constexpr float EDITOR_DEFAULT_W = 700.f, EDITOR_DEFAULT_H = 400.f;

// menu = true: dugme "Mape" (i TAB) vraca u pocetni meni.
EditorResult run_map_editor(crowd::PolyMap& pm, const std::string& save_path, bool menu = false);
