#pragma once
#include <atomic>
#include <cstdint>
#include <vector>
#include "map.hpp"

namespace crowd
{
    // Napredak izgradnje polja; moze se citati iz drugog threada (npr. traka u GUI-ju).
    // done/total su u jedinicama posla (~ broj obidjenih celija u Dijkstri).
    struct NavProgress
    {
        std::atomic<long long> done{0}, total{0};
        std::atomic<int> fields_done{0}, fields_total{0};
        std::atomic<bool> started{false};   // total i fields_total su postavljeni
    };

    // Navigacijska polja na mapi, grupisana po blokovima ciljeva (dvije razine).
    //
    // Mapa je podijeljena na blokove BLOCK x BLOCK celija. Slobodne celije jednog
    // bloka koje su povezane UNUTAR bloka cine "komponentu" (zid moze presjeci blok
    // na vise komponenti). Za cilj agenta postoje:
    //  - globalno polje komponente u kojoj je cilj: Dijkstra preko cijele mape sa
    //    svim celijama komponente kao izvorima; vodi agenta do komponente.
    //    Dijele ga svi agenti ciji je cilj u istoj komponenti -> broj polja ne
    //    zavisi od N nego od velicine mape (najvise ~ broj blokova).
    //  - lokalno polje ciljne celije: Dijkstra samo po celijama komponente
    //    (najvise BLOCK^2); unutar komponente vodi tacno do ciljne celije, pa
    //    agent ne zapinje za zid unutar bloka.
    //
    // Smjerovi se cuvaju kao int8 (x127) i samo za slobodne celije.
    // Zid / nedostizno = DIR_NONE u x komponenti.
    class NavFields
    {
    public:
        static constexpr int BLOCK = 16;

        // Gradi polja za ciljeve (gx, gy); vraca indeks cilja ("target") po agentu.
        // Globalna polja se grade paralelno (OpenMP), rezultat ne zavisi od broja niti.
        // Ako je progress zadan, azurira se tokom izgradnje.
        std::vector<int> build(const Map& m, const std::vector<float>& gx,
                               const std::vector<float>& gy, float radius,
                               NavProgress* progress = nullptr);

        // Smjer kretanja prema cilju `t` iz tacke (x, y), bilinearno izgladjen.
        // false -> agent treba ici pravo na tacnu poziciju cilja (stigao je u
        // ciljnu celiju ili nema validnog smjera).
        bool steer(int t, float x, float y, float& ox, float& oy) const;

        // Smjer u centru celije (za prikaz); false za zid / nedostizno / ciljnu celiju.
        bool cell_dir(int t, int cell, float& dx, float& dy) const;

        std::size_t global_count() const noexcept { return global_.size(); }
        std::size_t target_count() const noexcept { return targets_.size(); }
        std::size_t bytes() const noexcept;   // memorija polja (bez pomocnih nizova mape)

    private:
        static constexpr std::int8_t DIR_NONE = -128;

        struct Target
        {
            int comp = -1;                 // komponenta u kojoj je cilj
            int goal_cell = -1;
            int field = -1;                // indeks globalnog polja komponente
            std::vector<std::int8_t> dir;  // 2 * velicina komponente, po comp_pos_
        };

        // smjer u celiji c za cilj t; false ako celija nije validna
        bool dir_at(const Target& t, int c, float& dx, float& dy) const;

        int w_ = 0, h_ = 0;
        float cell_ = 1.f;
        std::vector<int> free_idx_;      // celija -> indeks slobodne celije, -1 = zid
        std::vector<int> comp_of_;       // celija -> komponenta, -1 = zid
        std::vector<int> comp_pos_;      // celija -> pozicija unutar svoje komponente
        std::vector<int> comp_start_;    // CSR: celije komponente k su
        std::vector<int> comp_cells_;    //   comp_cells_[comp_start_[k] .. comp_start_[k+1])
        std::vector<std::vector<std::int8_t>> global_;   // 2 * broj slobodnih celija
        std::vector<Target> targets_;
    };
}
