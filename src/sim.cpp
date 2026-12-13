
#include "sim.hpp"
#include <cmath>
#include <utility>
#include <chrono>
#include <vector>
#include <algorithm>
#include <cassert>
#include <limits>
#include <numeric>
#ifdef _OPENMP
#include <omp.h>
#endif

namespace
{
    // Male pomocne funkcije da kod radi i bez OpenMP-a.
#ifdef _OPENMP
    inline int thread_id() { return omp_get_thread_num(); }
    inline int team_size() { return omp_get_num_threads(); }
    inline int max_threads() { return omp_get_max_threads(); }
#else
    inline int thread_id() { return 0; }
    inline int team_size() { return 1; }
    inline int max_threads() { return 1; }
#endif
    inline double wtime()
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    struct ThreadTimeStats
    {
        double min_ms = 0, avg_ms = 0, max_ms = 0;
    };

    template <class T>
    void reorder_by_grid_order(std::vector<T>& values, std::vector<T>& scratch,
                               const std::vector<std::int32_t>& order,
                               std::size_t width = 1)
    {
        if (values.empty() || width == 0) return;
        assert(values.size() == order.size() * width);
        scratch.resize(values.size());
        for (std::size_t dst = 0; dst < order.size(); ++dst)
        {
            const std::size_t src = static_cast<std::size_t>(order[dst]);
            assert(src < order.size());
            for (std::size_t j = 0; j < width; ++j)
                scratch[dst * width + j] = values[src * width + j];
        }
        values.swap(scratch);
    }

    void reorder_agents_by_grid_order(crowd::Agents& agents,
                                      const std::vector<std::int32_t>& order,
                                      std::vector<float>& float_scratch)
    {
        reorder_by_grid_order(agents.x, float_scratch, order);
        reorder_by_grid_order(agents.y, float_scratch, order);
        reorder_by_grid_order(agents.vx, float_scratch, order);
        reorder_by_grid_order(agents.vy, float_scratch, order);
        reorder_by_grid_order(agents.gx, float_scratch, order);
        reorder_by_grid_order(agents.gy, float_scratch, order);
    }

    template <class Get>
    ThreadTimeStats thread_time_stats(const std::vector<crowd::ThreadBusy>& b,
                                      int team, Get get)
    {
        if (team <= 0) return {};
        double mn = std::numeric_limits<double>::max();
        double mx = 0, sum = 0;
        for (int t = 0; t < team; ++t)
        {
            const double v = get(b[static_cast<std::size_t>(t)]);
            mn = std::min(mn, v);
            mx = std::max(mx, v);
            sum += v;
        }
        constexpr double seconds_to_ms = 1000.0;
        return {mn * seconds_to_ms, (sum / team) * seconds_to_ms,
                mx * seconds_to_ms};
    }
}

#ifdef CROWD_DIAG
namespace crowd
{
    std::atomic<unsigned long long> g_cand{0};
    std::atomic<unsigned long long> g_inradius{0};
    std::atomic<unsigned long long> g_inserted{0};
}
#endif

static int subdiv_from_env() {
    const char* s = std::getenv("CROWD_SUBDIV");
    return s ? std::max(1, std::atoi(s)) : 3;
}

namespace crowd
{
    Sim::Sim(Agents initial, World world, const Params& p)
        : p_(p), cur_(std::move(initial)),
        grid_(world, p.interaction_radius(), cur_.size(), subdiv_from_env()),
        neighbor_ids_(cur_.size()* p.max_neighbors, -1),
        neighbor_distances_(cur_.size()* p.max_neighbors, 0.f),
        neighbor_counts_(cur_.size(), 0),
        original_ids_(cur_.size()),
        orca_line_buffers_(static_cast<std::size_t>(max_threads()) *
            static_cast<std::size_t>(lineBufferSize(
                static_cast<int>(p.max_neighbors))))
    {
        next_ = cur_;
        std::iota(original_ids_.begin(), original_ids_.end(), std::size_t{0});
    }

    Sim::Sim(Agents initial, World world, const Params& p, const Map* map,
             NavProgress* progress)
        : Sim(std::move(initial), world, p)
    {
        if (!map) return;
        map_ = map;
        goal_x_ = cur_.gx;
        goal_y_ = cur_.gy;
        agent_field_ = nav_.build(*map_, goal_x_, goal_y_, p_.radius, progress);
        const std::size_t stride = static_cast<std::size_t>(lineBufferSize(
            static_cast<int>(p_.max_neighbors + map_->segments.size())));
        orca_line_buffers_.resize(static_cast<std::size_t>(max_threads()) * stride);
        wall_line_buffers_.resize(
            static_cast<std::size_t>(max_threads()) * map_->segments.size());

        // EXP-014: SoA kopija segmenata za SIMD filter zidova.
        const std::size_t segment_count = map_->segments.size();
        walls_.ax.resize(segment_count);
        walls_.ay.resize(segment_count);
        walls_.ex.resize(segment_count);
        walls_.ey.resize(segment_count);
        walls_.len2.resize(segment_count);
        for (std::size_t s = 0; s < segment_count; ++s)
        {
            const Segment& segment = map_->segments[s];
            const Vec2 edge = segment.b - segment.a;
            const float edgeLengthSq = lengthSq(edge);
            walls_.ax[s] = segment.a.x;
            walls_.ay[s] = segment.a.y;
            // Degenerisan segment (stara petlja: t = 0 -> najbliza tacka = a):
            // edge = 0 i len2 = 1 daju t = +-0, pa a + 0*t == a do bita.
            // Tako u SIMD petlji nema uslova (select sa -ftrapping-math GCC
            // ne vektorizira).
            const bool degenerate = !(edgeLengthSq > 1.0e-12f);
            walls_.ex[s] = degenerate ? 0.0f : edge.x;
            walls_.ey[s] = degenerate ? 0.0f : edge.y;
            walls_.len2[s] = degenerate ? 1.0f : edgeLengthSq;
        }
    }

    // Zidna ORCA ograničenja za agenta na poziciji `position`: za svaki
    // segment najbliža tačka, i ako je unutar dometa -> jedna linija.
    // Stara (skalarna) verzija, baseline za EXP-014.
    int Sim::collect_wall_lines(Vec2 position, Vec2 velocity, Line* wall_lines) const
    {
        const float wallRange = p_.radius + p_.v_max * p_.horizon_T;
        const float wallRangeSq = wallRange * wallRange;
        int wallCount = 0;

        for (const Segment& segment : map_->segments)
        {
            const Vec2 edge = segment.b - segment.a;
            const float edgeLengthSq = lengthSq(edge);

            float t = 0.0f;

            if (edgeLengthSq > 1.0e-12f)
                t = std::clamp(
                    dot(position - segment.a, edge) / edgeLengthSq,
                    0.0f, 1.0f);

            const Vec2 closest = segment.a + edge * t;

            if (lengthSq(position - closest) <= wallRangeSq)
            {
                wall_lines[static_cast<std::size_t>(wallCount++)] =
                    makeWallOrcaLine(
                        position, velocity, p_.radius,
                        segment.a, segment.b,
                        p_.horizon_T, p_.dt);
            }
        }
        return wallCount;
    }

    // EXP-014: isti filter u dva koraka.
    //  1) SIMD petlja nad blokom segmenata (SoA, bez grananja: if/clamp postaju
    //     maske/min/max) racuna d2 do najblize tacke u mali bafer na steku;
    //  2) skalarna petlja pravi ORCA liniju samo za segmente u dometu, istim
    //     redom kao stara verzija.
    // Izrazi i redoslijed operacija su isti kao u collect_wall_lines, pa su d2
    // i izbor segmenata identicni (bez FMA kontrakcije; vidi openmp-log EXP-014).
    int Sim::collect_wall_lines_simd(Vec2 position, Vec2 velocity, Line* wall_lines) const
    {
        const float wallRange = p_.radius + p_.v_max * p_.horizon_T;
        const float wallRangeSq = wallRange * wallRange;
        const float px = position.x, py = position.y;
        const int segment_count = static_cast<int>(walls_.ax.size());
        const float* const ax = walls_.ax.data();
        const float* const ay = walls_.ay.data();
        const float* const ex = walls_.ex.data();
        const float* const ey = walls_.ey.data();
        const float* const len2 = walls_.len2.data();
        int wallCount = 0;

        constexpr int B = 64;
        alignas(64) float d2[B];
        for (int s0 = 0; s0 < segment_count; s0 += B)
        {
            const int m = std::min(B, segment_count - s0);
#pragma omp simd
            for (int j = 0; j < m; ++j)
            {
                const int s = s0 + j;
                const float rx = px - ax[s], ry = py - ay[s];
                float t = (rx * ex[s] + ry * ey[s]) / len2[s];
                // = std::clamp(t, 0, 1): max(t,0) = (t<0 ? 0 : t), min(x,1) = (1<x ? 1 : x);
                // ovaj oblik GCC pretvara u vmaxps/vminps (ugnijezdeni ?: ne vektorizira)
                t = std::min(std::max(t, 0.0f), 1.0f);
                const float cx = ax[s] + ex[s] * t, cy = ay[s] + ey[s] * t;
                const float dx = px - cx, dy = py - cy;
                d2[j] = dx * dx + dy * dy;
            }
            for (int j = 0; j < m; ++j)
            {
                if (d2[j] > wallRangeSq) continue;
                const Segment& segment = map_->segments[static_cast<std::size_t>(s0 + j)];
                wall_lines[static_cast<std::size_t>(wallCount++)] =
                    makeWallOrcaLine(position, velocity, p_.radius,
                                     segment.a, segment.b, p_.horizon_T, p_.dt);
            }
        }
        return wallCount;
    }

    void Sim::step(StepTimes* times)
    {
        using clk = std::chrono::steady_clock;

        auto ms = [](clk::time_point a, clk::time_point b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
            };

        const std::size_t n = cur_.size();

        const std::size_t line_buffer_stride = static_cast<std::size_t>(
            lineBufferSize(static_cast<int>(p_.max_neighbors +
                (map_ ? map_->segments.size() : 0))));

        const auto t0 = clk::now();
        grid_.build(cur_.x.data(), cur_.y.data(), n);
        const auto t1 = clk::now();


        // EXP-007: jedna paralelna regija za faze 2 i 3 (niti se ne stvaraju dvaput po koraku).
        //
        // Zasto nema data race-a:
        //  - svaki agent i pise samo svoje neighbor_*[i], next_[i] i cur_.gx[i]/gy[i];
        //    ORCA baferi i zidni scratch pripadaju niti;
        //  - svi citaju cur_ (pozicije/brzine), koji se u koraku ne mijenja
        //    (dvostruko baferovanje), i grid_/map_/nav_ koji su samo za citanje;
        //  - zidna ogranicenja su ranije isla u jedan zajednicki bafer clan klase
        //    -> zidni scratch je podijeljen po niti i ponovo se koristi svaki korak.
        // Zato je rezultat bit-identican serijskom za bilo koji broj niti
        //
        // EXP-008: raspored je schedule(runtime) -> bira se bez rekompajliranja
        // (omp_set_schedule u crowd_bench --schedule, ili OMP_SCHEDULE).
        // Svaka nit mjeri koliko je radila u svakoj petlji (busy_), pa se
        // racuna neravnoteza max/prosjek. Zato petlje imaju "nowait" +
        // eksplicitnu barijeru: vrijeme se uzima PRIJE cekanja na ostale niti.
        //
        // EXP-009: faze 2 i 3 mogu biti SPOJENE u jednu petlju (fused_ = true;
        // podrazumijevano su odvojene jer spajanje nije dalo mjerljivu dobit).
        // ORCA za agenta i treba samo SVOJU listu susjeda i
        // cur_, a ne rezultate faze 2 drugih agenata, pa barijera izmedju faza
        // nije potrebna. Dobit: jedna barijera manje po koraku, lista susjeda se
        // koristi odmah dok je u L1 kesu, udaljenosti (d2) idu u mali bafer po
        // niti umjesto u globalni niz. Rezultat je i dalje bit-identican.
        const float rad = p_.interaction_radius();
        const std::size_t k = p_.max_neighbors;
        auto t2 = t1;
        const std::size_t max_team = static_cast<std::size_t>(max_threads());
        if (busy_.size() < max_team)
            busy_.resize(max_team);
        const std::size_t required_line_buffer_size = max_team * line_buffer_stride;
        if (orca_line_buffers_.size() < required_line_buffer_size)
            orca_line_buffers_.resize(required_line_buffer_size);
        const std::size_t wall_line_stride = map_ ? map_->segments.size() : 0;
        const std::size_t required_wall_line_buffer_size = max_team * wall_line_stride;
        if (wall_line_buffers_.size() < required_wall_line_buffer_size)
            wall_line_buffers_.resize(required_wall_line_buffer_size);
        int team = 1;

#pragma omp parallel
        {
        const int tid = thread_id();
        if (tid == 0) team = team_size();
        Line* const wall_lines = wall_line_stride == 0 ? nullptr :
            wall_line_buffers_.data() + static_cast<std::size_t>(tid) * wall_line_stride;
        Line* const orca_line_buffer = line_buffer_stride == 0 ? nullptr :
            orca_line_buffers_.data() + static_cast<std::size_t>(tid) * line_buffer_stride;
        ThreadBusy& busy = busy_[static_cast<std::size_t>(tid)];

        if (fused_)
        {
            // EXP-009: spojene faze 2 i 3.
            std::vector<float> d2(k);   // udaljenosti susjeda, samo za ovu nit
            busy.topk = 0;
            const double w0 = wtime();
#pragma omp for schedule(runtime) nowait
            for (std::size_t i = 0; i < n; ++i)
            {
                std::int32_t* ids = neighbor_ids_.data() + i * k;
                const std::size_t count = grid_.k_nearest(i, rad, k, ids, d2.data());
                neighbor_counts_[i] = count;
                update_agent(i, ids, count, wall_lines, orca_line_buffer);
            }
            busy.orca = wtime() - w0;
        }
        else
        {
            // Faza 2: k najblizih (EXP-006: obilazak celija od najblize, prag se
            // smanjuje na d2 k-tog susjeda, cijele celije se odsijecaju).
            double w0 = wtime();
#pragma omp for schedule(runtime) nowait
            for (std::size_t i = 0; i < n; ++i)
            {
                neighbor_counts_[i] = grid_.k_nearest(
                    i, rad, k,
                    neighbor_ids_.data() + i * k,
                    neighbor_distances_.data() + i * k);
            }
            busy.topk = wtime() - w0;

            // Sve niti moraju zavrsiti fazu 2 prije faze 3.
#pragma omp barrier
#pragma omp single nowait
            t2 = clk::now();

            // Faza 3: ORCA + pomak
            w0 = wtime();
#pragma omp for schedule(runtime) nowait
            for (std::size_t i = 0; i < n; ++i)
                update_agent(i, neighbor_ids_.data() + i * k, neighbor_counts_[i],
                             wall_lines, orca_line_buffer);
            busy.orca = wtime() - w0;
        }

        } // kraj omp parallel (implicitna barijera)

        const auto t3 = clk::now();

        std::swap(cur_, next_);
        ++steps_;
        double reorder_ms = 0.0;
        if (reorder_interval_ != 0 && steps_ % reorder_interval_ == 0)
        {
            const auto reorder_start = clk::now();
            reorder_by_grid_cell();
            reorder_ms = ms(reorder_start, clk::now());
        }

        if (times)
        {
            times->grid_ms = ms(t0, t1);
            times->topk_ms = fused_ ? 0.0 : ms(t1, t2);
            times->orca_ms = fused_ ? ms(t1, t3) : ms(t2, t3);
            times->reorder_ms = reorder_ms;
            const ThreadTimeStats topk_stats = thread_time_stats(
                busy_, team, [](const ThreadBusy& b) { return b.topk; });
            const ThreadTimeStats orca_stats = thread_time_stats(
                busy_, team, [](const ThreadBusy& b) { return b.orca; });
            times->topk_thread_min_ms = topk_stats.min_ms;
            times->topk_thread_avg_ms = topk_stats.avg_ms;
            times->topk_thread_max_ms = topk_stats.max_ms;
            times->orca_thread_min_ms = orca_stats.min_ms;
            times->orca_thread_avg_ms = orca_stats.avg_ms;
            times->orca_thread_max_ms = orca_stats.max_ms;
            times->topk_imb = fused_ || topk_stats.avg_ms == 0
                ? 1.0 : topk_stats.max_ms / topk_stats.avg_ms;
            times->orca_imb = orca_stats.avg_ms == 0
                ? 1.0 : orca_stats.max_ms / orca_stats.avg_ms;
            times->fused = fused_;
        }
    }

    void Sim::reorder_by_grid_cell()
    {
        const std::size_t n = cur_.size();
        const std::size_t k = p_.max_neighbors;
        // Grid indices still refer to the same agents after the state-buffer swap.
        const std::vector<std::int32_t>& order = grid_.sorted_ids();
        reorder_old_to_new_.resize(n);
        for (std::size_t new_index = 0; new_index < n; ++new_index)
            reorder_old_to_new_[static_cast<std::size_t>(order[new_index])] =
                static_cast<std::int32_t>(new_index);

        reorder_agents_by_grid_order(cur_, order, reorder_float_scratch_);
        reorder_agents_by_grid_order(next_, order, reorder_float_scratch_);
        reorder_by_grid_order(original_ids_, reorder_size_scratch_, order);
        reorder_by_grid_order(goal_x_, reorder_float_scratch_, order);
        reorder_by_grid_order(goal_y_, reorder_float_scratch_, order);
        reorder_by_grid_order(agent_field_, reorder_field_scratch_, order);
        reorder_by_grid_order(neighbor_counts_, reorder_size_scratch_, order);
        reorder_by_grid_order(neighbor_distances_, reorder_distance_scratch_, order, k);
        reorder_by_grid_order(neighbor_ids_, reorder_id_scratch_, order, k);

        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t j = 0; j < neighbor_counts_[i]; ++j)
            {
                std::int32_t& neighbor = neighbor_ids_[i * k + j];
                assert(neighbor >= 0 && static_cast<std::size_t>(neighbor) < n);
                neighbor = reorder_old_to_new_[static_cast<std::size_t>(neighbor)];
            }
    }

    // Faza 3 za jednog agenta: preferirana brzina (navigacijsko polje), zidna
    // i agent-agent ORCA ogranicenja, linearni program, pomak i `blocked`
    // provjera. Pise samo stanje agenta i (next_[i], cur_.gx/gy[i]).
    void Sim::update_agent(std::size_t i, const std::int32_t* ids, std::size_t count,
                           Line* wall_lines, Line* orca_line_buffer)
    {
        const float dt = p_.dt;
        const float vmax = p_.v_max;
        {
            int wallCount = 0;

            if (map_)
            {
                const float look = 3.f * vmax * dt;

                float ox, oy;

                // false: agent je u ciljnoj celiji (ili nema smjera) -> pravo na cilj
                if (!nav_.steer(agent_field_[i], cur_.x[i], cur_.y[i], ox, oy))
                {
                    cur_.gx[i] = goal_x_[i];
                    cur_.gy[i] = goal_y_[i];
                }
                else
                {
                    cur_.gx[i] = cur_.x[i] + ox * look;
                    cur_.gy[i] = cur_.y[i] + oy * look;
                }

                const Vec2 position{ cur_.x[i], cur_.y[i] };
                const Vec2 velocity{ cur_.vx[i], cur_.vy[i] };

                wallCount = simd_walls_
                    ? collect_wall_lines_simd(position, velocity, wall_lines)
                    : collect_wall_lines(position, velocity, wall_lines);
            }

            float vx, vy;

            if (p_.enable_orca)
            {
                // Used constraints are overwritten below; LP3 also writes each scratch prefix.
                Line* line_buffer = (count == 0 && wallCount == 0) ? nullptr :
                    orca_line_buffer;

                const Vec2 velocity = computeNewVelocity(
                    static_cast<int>(i), cur_, ids,
                    static_cast<int>(count),
                    wall_lines, wallCount,
                    line_buffer, p_);

                vx = velocity.x;
                vy = velocity.y;

                next_.x[i] = cur_.x[i] + vx * dt;
                next_.y[i] = cur_.y[i] + vy * dt;
            }
            else
            {
                const float dx = cur_.gx[i] - cur_.x[i];
                const float dy = cur_.gy[i] - cur_.y[i];
                const float distance2 = dx * dx + dy * dy;
                const float stepLength = vmax * dt;

                vx = 0.f;
                vy = 0.f;

                if (distance2 > stepLength * stepLength)
                {
                    const float inverseDistance = vmax / std::sqrt(distance2);

                    vx = dx * inverseDistance;
                    vy = dy * inverseDistance;

                    next_.x[i] = cur_.x[i] + vx * dt;
                    next_.y[i] = cur_.y[i] + vy * dt;
                }
                else
                {
                    next_.x[i] = cur_.gx[i];
                    next_.y[i] = cur_.gy[i];
                }
            }

            if (map_)
            {
                const float wr = 0.9f * p_.radius;
                const float ox = cur_.x[i], oy = cur_.y[i];

                float nx = ox, ny = oy;

                if (!map_->blocked(next_.x[i], oy, wr))
                    nx = next_.x[i];

                if (!map_->blocked(nx, next_.y[i], wr))
                    ny = next_.y[i];

                next_.x[i] = nx;
                next_.y[i] = ny;

                vx = (nx - ox) / dt;
                vy = (ny - oy) / dt;
            }

            next_.vx[i] = vx;
            next_.vy[i] = vy;
            next_.gx[i] = map_ ? goal_x_[i] : cur_.gx[i];
            next_.gy[i] = map_ ? goal_y_[i] : cur_.gy[i];
        }
    }

    std::size_t Sim::reached() const noexcept
    {
        std::size_t c = 0;

        for (std::size_t i = 0; i < cur_.size(); ++i)
            if (cur_.x[i] == cur_.gx[i] &&
                cur_.y[i] == cur_.gy[i])
                ++c;

        return c;
    }
}
