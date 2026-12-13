#pragma once
#include <atomic>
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
    extern std::atomic<unsigned long long> g_cand, g_inradius, g_inserted;
#endif

    // Vrijeme faza jednog koraka (ms); popunjava se samo ako je zadan pokazivac.
    struct StepTimes
    {
        double grid_ms = 0, topk_ms = 0, orca_ms = 0;
        double reorder_ms = 0;
        double topk_thread_min_ms = 0, topk_thread_avg_ms = 0, topk_thread_max_ms = 0;
        double orca_thread_min_ms = 0, orca_thread_avg_ms = 0, orca_thread_max_ms = 0;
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
        // Maps the current SoA index to its stable ID from the initial state.
        std::size_t original_id(std::size_t current_index) const noexcept
        {
            return original_ids_[current_index];
        }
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

        // 0 disables sorting; otherwise reorder agents by grid cell every K steps.
        void set_reorder_interval(std::size_t interval)
        {
            reorder_interval_ = interval;
            if (interval == 0) return;
            reorder_float_scratch_.resize(cur_.size());
            reorder_size_scratch_.resize(cur_.size());
            reorder_id_scratch_.resize(neighbor_ids_.size());
            reorder_distance_scratch_.resize(neighbor_distances_.size());
            reorder_field_scratch_.resize(agent_field_.size());
            reorder_old_to_new_.resize(cur_.size());
        }
        std::size_t reorder_interval() const noexcept { return reorder_interval_; }

        void set_parallel_grid_build(bool enabled)
        {
            grid_.set_parallel_build(enabled);
        }

        // EXP-014: filter zidova (udaljenost agenta do svakog segmenta) kao
        // SIMD petlja nad SoA kopijom segmenata; false = stara petlja po
        // map_->segments. Rezultat je bit-identican.
        void set_simd_walls(bool enabled) noexcept { simd_walls_ = enabled; }
        bool simd_walls() const noexcept { return simd_walls_; }

        // EXP-015: SIMD racunanje d2 u k_nearest (vidi Grid::set_simd_knn).
        void set_simd_knn(bool enabled) noexcept { grid_.set_simd_knn(enabled); }
        bool simd_knn() const noexcept { return grid_.simd_knn(); }

    private:
        int collect_wall_lines(Vec2 position, Vec2 velocity, Line* wall_lines) const;
        int collect_wall_lines_simd(Vec2 position, Vec2 velocity, Line* wall_lines) const;

        void reorder_by_grid_cell();
        void update_agent(std::size_t i, const std::int32_t* ids, std::size_t count,
                          Line* wall_lines, Line* orca_line_buffer);

        bool fused_ = false;
        bool simd_walls_ = false;             // EXP-014
        // EXP-014: segmenti mape kao Structure of Arrays (a, edge = b - a,
        // |edge|^2), izracunato jednom u konstruktoru, istim izrazima kao u
        // staroj petlji (pa su vrijednosti iste do bita).
        struct WallSoA
        {
            std::vector<float> ax, ay, ex, ey, len2;
        } walls_;
        Params p_;
        Agents cur_, next_;                   // dvostruko baferovanje
        Grid grid_;
        std::vector<std::int32_t> neighbor_ids_;
        std::vector<float> neighbor_distances_;
        std::vector<std::size_t> neighbor_counts_;
        std::vector<std::size_t> original_ids_;
        std::vector<Line> orca_line_buffers_;
        std::vector<Line> wall_line_buffers_;
        std::size_t reorder_interval_ = 0;
        std::vector<float> reorder_float_scratch_;
        std::vector<std::size_t> reorder_size_scratch_;
        std::vector<std::int32_t> reorder_id_scratch_;
        std::vector<float> reorder_distance_scratch_;
        std::vector<int> reorder_field_scratch_;
        std::vector<std::int32_t> reorder_old_to_new_;
        std::size_t steps_ = 0;
        const Map* map_ = nullptr;
        NavFields nav_;
        std::vector<int> agent_field_;
        std::vector<ThreadBusy> busy_;         // vrijeme rada po niti (EXP-008)
        std::vector<float> goal_x_, goal_y_;   // pravi ciljevi (cur_.gx se u koraku privremeno mijenja)
    };
}