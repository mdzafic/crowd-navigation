#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "agents.hpp"
#include "grid.hpp"
#include "orca.hpp"
#include "params.hpp"
#include "navfield.hpp"
#include "map.hpp"

namespace crowd
{
#ifdef CROWD_DIAG
    extern unsigned long long g_cand, g_inradius, g_inserted;
#endif

    // Vrijeme faza jednog koraka (ms); popunjava se samo ako je zadan pokazivac.
    struct StepTimes
    {
        double grid_ms = 0, topk_ms = 0, orca_ms = 0;
        // Neravnoteza opterecenja niti u fazi: max / prosjek vremena rada
        // (1.0 = sve niti radile jednako dugo; 1.5 = najsporija 50% iznad prosjeka).
        double topk_imb = 1, orca_imb = 1;
        // EXP-009: faze 2 i 3 spojene -> topk_ms = 0, orca_ms = obje faze.
        bool fused = false;
    };

    // Vrijeme rada jedne niti u fazama 2 i 3 (s). Poravnato na cache liniju
    // (64 B) da niti ne pisu u istu liniju (false sharing).
    struct alignas(64) ThreadBusy
    {
        double topk = 0, orca = 0;
    };

    // Tanak interfejs izmedju simulacije i vizualizatora.
    class Sim
    {
    public:
        Sim(Agents initial, World world, const Params& p);

        const Agents& state() const noexcept { return cur_; }
        void step(StepTimes* times = nullptr);   // jedan korak od p.dt
        std::size_t steps() const noexcept { return steps_; }
        std::size_t reached() const noexcept; // broj agenata na cilju
        std::size_t neighbor_count(std::size_t i) const noexcept { return neighbor_counts_[i]; }
        const std::int32_t* neighbors(std::size_t i) const noexcept
        {
            return neighbor_ids_.data() + i * p_.max_neighbors;
        }
        // progress (opciono): napredak izgradnje navigacijskih polja, za GUI
        Sim(Agents initial, World world, const Params& p, const Map* map,
            NavProgress* progress = nullptr);

        const NavFields& nav() const noexcept { return nav_; }
        int agent_field(std::size_t i) const noexcept { return agent_field_[i]; }

        // EXP-009: true = faze 2 i 3 u jednoj petlji; false (podrazumijevano) =
        // odvojene petlje sa barijerom. Spajanje nije dalo mjerljivu dobit
        // (razlika unutar suma), a odvojene faze se mogu mjeriti posebno.
        void set_fused(bool f) noexcept { fused_ = f; }
        bool fused() const noexcept { return fused_; }

    private:
        void update_agent(std::size_t i, const std::int32_t* ids, std::size_t count,
                          Line* wall_lines, std::size_t line_buffer_stride);

        bool fused_ = false;
        Params p_;
        Agents cur_, next_;                   // dvostruko baferovanje
        Grid grid_;
        std::vector<std::int32_t> neighbor_ids_;
        std::vector<float> neighbor_distances_;
        std::vector<std::size_t> neighbor_counts_;
        std::vector<Line> orca_line_buffers_;
        std::size_t steps_ = 0;
        const Map* map_ = nullptr;
        NavFields nav_;
        std::vector<int> agent_field_;
        std::vector<ThreadBusy> busy_;         // vrijeme rada po niti (EXP-008)
        std::vector<float> goal_x_, goal_y_;   // pravi ciljevi (cur_.gx se u koraku privremeno mijenja)
    };
}