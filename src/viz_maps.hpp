#pragma once
#include <string>
#include <vector>
#include "raylib.h"

// Desni panel crowd_viz za izbor mape: mape iz foldera maps/ (mala i velika
// verzija iste mape u jednom redu), nacrtane .poly mape i crtanje nove mape.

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

struct PolyEntry
{
    std::string path, label;
    float w = 0.f, h = 0.f;
};

struct MapCatalog
{
    std::string dir;
    std::vector<MapGroup> groups;
    std::vector<PolyEntry> polys;

    void scan(const std::string& maps_dir);   // (ponovo) procitaj folder
    std::string default_map() const;          // velika "pravougaonik", inace prva velika mapa
    std::string new_poly_path() const;        // prvo slobodno maps/nova_mapa_K.poly
};

struct MapPick
{
    enum class Kind { None, TxtMap, PolyMap, NewDrawing };
    Kind kind = Kind::None;
    std::string path;
    std::size_t n = 0;       // broj agenata (0 = kao do sada)
};

// Crta panel u pravougaoniku r (izmedju BeginDrawing/EndDrawing) i vraca
// mapu na koju je korisnik kliknuo (Kind::None ako nije). current = putanja
// trenutno ucitane mape (istaknuta). scroll se cuva izmedju frame-ova.
MapPick draw_map_panel(const MapCatalog& cat, Rectangle r, const std::string& current, float& scroll);
