#pragma once
#include <cstddef>
#include <string>

// Pocetni meni crowd_viz (pokretanje bez argumenata): izbor mape iz foldera
// maps/ (mala i velika verzija iste mape u jednom redu), nacrtane .poly mape,
// crtanje nove mape ili scenarij bez mape. Prozor (raylib) mora biti otvoren.
struct MenuChoice
{
    enum class Kind
    {
        Quit,         // prozor zatvoren
        TxtMap,       // ASCII mapa (path) -> simulacija
        PolyMap,      // nacrtana mapa (path) -> simulacija, moze se urediti
        NewDrawing,   // nova mapa -> editor, snima se u path
        Disk          // bez mape: antipodalni disk
    };
    Kind kind = Kind::Quit;
    std::string path;
};

// n_agents: broj agenata iz polja u meniju (cuva se izmedju poziva).
// status: poruka koja se prikaze u meniju (npr. greska pri ucitavanju mape);
// meni je brise kad korisnik nesto izabere.
MenuChoice run_menu(const std::string& maps_dir, std::size_t& n_agents, std::string& status);
