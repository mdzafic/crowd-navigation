
#include "sim.hpp"
#include <cmath>
#include <utility>
#include <chrono>
#include <vector>
#include <algorithm>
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
    inline double wtime() { return omp_get_wtime(); }
#else
    inline int thread_id() { return 0; }
    inline int team_size() { return 1; }
    inline int max_threads() { return 1; }
    inline double wtime()
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
#endif

    // Neravnoteza = max / prosjek vremena rada niti (1.0 = savrseno).
    template <class Get>
    double imbalance(const std::vector<crowd::ThreadBusy>& b, int team, Get get)
    {
        double mx = 0, sum = 0;
        for (int t = 0; t < team; ++t)
        {
            const double v = get(b[static_cast<std::size_t>(t)]);
            mx = std::max(mx, v);
            sum += v;
        }
        return sum > 0 ? mx / (sum / team) : 1.0;
    }
}

#ifdef CROWD_DIAG
namespace crowd
{
    unsigned long long g_cand = 0;
    unsigned long long g_inradius = 0;
    unsigned long long g_inserted = 0;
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
        orca_line_buffers_(cur_.size()* p.max_neighbors * 2)
    {
        next_ = cur_;
    }

    Sim::Sim(Agents initial, World world, const Params& p, const Map* map)
        : Sim(std::move(initial), world, p)
    {
        if (!map) return;
        map_ = map;
        goal_x_ = cur_.gx;
        goal_y_ = cur_.gy;
        agent_field_ = nav_.build(*map_, goal_x_, goal_y_, p_.radius);
        orca_line_buffers_.resize(cur_.size() *
            static_cast<std::size_t>(lineBufferSize(
                static_cast<int>(p_.max_neighbors + map_->segments.size()))));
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
        //  - svaki agent i pise samo svoje: neighbor_*[i], orca_line_buffers_[i],
        //    next_[i] i cur_.gx[i]/gy[i] (ORCA cita gx/gy samo za samog agenta);
        //  - svi citaju cur_ (pozicije/brzine), koji se u koraku ne mijenja
        //    (dvostruko baferovanje), i grid_/map_/nav_ koji su samo za citanje;
        //  - zidna ogranicenja su ranije isla u jedan zajednicki bafer clan klase
        //    -> sada svaka nit ima svoj lokalni bafer wall_lines.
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
        if (busy_.size() < static_cast<std::size_t>(max_threads()))
            busy_.resize(static_cast<std::size_t>(max_threads()));
        int team = 1;

#pragma omp parallel
        {
        const int tid = thread_id();
        if (tid == 0) team = team_size();
        std::vector<Line> wall_lines(map_ ? map_->segments.size() : 0);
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
                update_agent(i, ids, count, wall_lines.data(), line_buffer_stride);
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
                             wall_lines.data(), line_buffer_stride);
            busy.orca = wtime() - w0;
        }

        } // kraj omp parallel (implicitna barijera)

        const auto t3 = clk::now();

        std::swap(cur_, next_);
        ++steps_;

        if (times)
        {
            times->grid_ms = ms(t0, t1);
            times->topk_ms = fused_ ? 0.0 : ms(t1, t2);
            times->orca_ms = fused_ ? ms(t1, t3) : ms(t2, t3);
            times->topk_imb = fused_ ? 1.0 :
                imbalance(busy_, team, [](const ThreadBusy& b) { return b.topk; });
            times->orca_imb = imbalance(busy_, team, [](const ThreadBusy& b) { return b.orca; });
            times->fused = fused_;
        }
    }

    // Faza 3 za jednog agenta: preferirana brzina (navigacijsko polje), zidna
    // i agent-agent ORCA ogranicenja, linearni program, pomak i `blocked`
    // provjera. Pise samo stanje agenta i (next_[i], cur_.gx/gy[i]).
    void Sim::update_agent(std::size_t i, const std::int32_t* ids, std::size_t count,
                           Line* wall_lines, std::size_t line_buffer_stride)
    {
        const float dt = p_.dt;
        const float vmax = p_.v_max;
        {
            int wallCount = 0;

            if (map_)
            {
                const float cell = map_->cell;
                const int cx = static_cast<int>(std::floor(cur_.x[i] / cell));
                const int cy = static_cast<int>(std::floor(cur_.y[i] / cell));

                const NavField& f = nav_.at(agent_field_[i]);
                const float look = 3.f * vmax * dt;

                float ox, oy;

                if (cy * map_->w + cx == f.goal_cell ||
                    !f.sample(cur_.x[i], cur_.y[i], ox, oy))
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

                const float wallRange = p_.radius + p_.v_max * p_.horizon_T;
                const float wallRangeSq = wallRange * wallRange;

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
            }

            float vx, vy;

            if (p_.enable_orca)
            {
                Line* line_buffer = (count == 0 && wallCount == 0) ? nullptr :
                    orca_line_buffers_.data() + i * line_buffer_stride;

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
