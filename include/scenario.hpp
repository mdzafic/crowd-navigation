#pragma once
#include <cstddef>
#include <cstdint>
#include "agents.hpp"
#include "params.hpp"
#include "map.hpp"

namespace crowd
{
    struct World
    {
        float min_x, min_y, max_x, max_y;
    };

    struct Scenario
    {
        Agents agents;
        World world;   // granice u kojima se agenti krecu (+ margina)
    };

    // Referentni scenarij: N agenata na kvadratnoj resetki unutar diska
    // (gustina odredjena razmakom `spacing`), mali slucajni pomak (jitter)
    // da se razbije savrsena simetrija, cilj svakog agenta = tacka
    // suprotna kroz centar (-x, -y). Svi agenti prolaze kroz sredinu.
    Scenario make_antipodal_disk(std::size_t n, const Params& p,
                                 float spacing = 1.2f,
                                 std::uint64_t seed = 42);

                                 // Startovi i ciljevi na razlièitim slobodnim æelijama mape.
    // n == 1: koristi prvu S i prvu G æeliju (test ugla).
    Scenario make_map_scenario(const Map& m, std::size_t n, const Params& p,
                               std::uint64_t seed = 42);

    // Startovi nasumicno u S celijama, ciljevi nasumicno u G celijama mape
    // (svaka celija najvise jednom). n se smanjuje na broj S odnosno G celija.
    Scenario make_spawn_goal_scenario(const Map& m, std::size_t n, const Params& p,
                                      std::uint64_t seed = 42);

    // Pravougaona oblast [x0, x1] x [y0, y1] (redoslijed krajeva nije bitan).
    struct Region
    {
        float x0, y0, x1, y1;
    };

    // Nasumicni raspored: startovi nasumicno razbacani unutar oblasti `start`,
    // ciljevi nasumicno razbacani unutar oblasti `goal`.
    //  - sa mapom: bira se nasumicna slobodna celija ciji je centar u oblasti
    //    (svaka celija najvise jednom, pa se agenti ne preklapaju),
    //  - bez mape: kontinualne pozicije, odbacuju se tacke blize od 2r.
    // Ako u oblasti nema mjesta za n agenata, postavlja se koliko stane
    // (stvarni broj = rezultat.agents.size()).
    Scenario make_region_scenario(std::size_t n, const Params& p,
                                  Region start, Region goal,
                                  const Map* m = nullptr,
                                  std::uint64_t seed = 42);
}
