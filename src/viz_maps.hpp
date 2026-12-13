#pragma once
#include <string>
#include <vector>
#include "raylib.h"

// Desni panel crowd_viz za izbor mape: mape iz foldera maps/ (mala i velika
// verzija iste mape u jednom redu) i crtanje vlastite mape (ne snima se).

struct MapVariant
{
    std::string path;   // prazno = ova verzija ne postoji
    int w = 0, h = 0;
};

// ista mapa u maloj (ime_mini.txt) i velikoj (ime.txt) verziji
struct MapGroup
{
    std::string label;
    MapVariant small, big;
};

struct MapCatalog
{
    std::string dir;
    std::vector<MapGroup> groups;

    void scan(const std::string& maps_dir);   // (ponovo) procitaj folder
    std::string default_map() const;          // velika "pravougaonik", inace prva velika mapa
};

struct MapPick
{
    enum class Kind { None, TxtMap, Drawing };
    Kind kind = Kind::None;
    std::string path;
    std::size_t n = 0;       // broj agenata (0 = kao do sada)
};

// Crta panel u pravougaoniku r (izmedju BeginDrawing/EndDrawing) i vraca
// mapu na koju je korisnik kliknuo (Kind::None ako nije). current = putanja
// trenutno ucitane mape (istaknuta; prazno = nacrtana mapa). scroll se cuva
// izmedju frame-ova.
MapPick draw_map_panel(const MapCatalog& cat, Rectangle r, const std::string& current, float& scroll);
