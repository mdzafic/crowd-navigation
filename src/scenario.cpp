#include "scenario.hpp"
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace crowd
{
    Scenario make_antipodal_disk(std::size_t n, const Params& p, float spacing, std::uint64_t seed)
    {
        // Resetka m x m, dovoljno velika da sadrzi n tacaka unutar diska.
        const int m = static_cast<int>(std::ceil(std::sqrt(4.0 * static_cast<double>(n) / 3.14159265358979))) + 3;
        const float half = 0.5f * static_cast<float>(m - 1);

        struct Pt { float x, y, d2; };
        std::vector<Pt> pts;
        pts.reserve(static_cast<std::size_t>(m) * static_cast<std::size_t>(m));
        for (int j = 0; j < m; ++j)
            for (int i = 0; i < m; ++i)
            {
                const float px = (static_cast<float>(i) - half) * spacing;
                const float py = (static_cast<float>(j) - half) * spacing;
                pts.push_back({px, py, px * px + py * py});
            }

        // n tacaka najblizih centru (= disk), deterministicki.
        std::nth_element(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(n), pts.end(),
                         [](const Pt& a, const Pt& b) { return a.d2 < b.d2; });
        pts.resize(n);

        std::mt19937_64 rng(seed);
        std::uniform_real_distribution<float> jit(-0.05f * spacing, 0.05f * spacing);

        Scenario s;
        s.agents.resize(n);
        float rmax = 0.f;
        for (std::size_t i = 0; i < n; ++i)
        {
            const float px = pts[i].x + jit(rng);
            const float py = pts[i].y + jit(rng);
            s.agents.x[i] = px;   s.agents.y[i] = py;
            s.agents.gx[i] = -px; s.agents.gy[i] = -py;
            rmax = std::max(rmax, std::sqrt(px * px + py * py));
        }

        // Svijet = disk + margina.
        const float L = rmax + 2.0f * p.interaction_radius();
        s.world = {-L, -L, L, L};
        return s;
    }
    namespace
    {
        // Mapa sa tacnim zidovima: centar slobodne celije moze biti blizi kosom
        // zidu od radijusa agenta -> agent tu ne moze stajati. (Kod .txt mapa
        // je uvijek false, pa se raspored ne mijenja.)
        bool too_close(const Map& m, int cell, const Params& p)
        {
            if (!m.exact) return false;
            const float x = (cell % m.w + 0.5f) * m.cell, y = (cell / m.w + 0.5f) * m.cell;
            return m.blocked(x, y, p.radius);
        }
    }

    Scenario make_map_scenario(const Map& m, std::size_t n, const Params& p, std::uint64_t seed)
    {
        std::vector<int> free_cells;
        for (int i = 0; i < m.w * m.h; ++i)
            if (!m.wall[i] && !too_close(m, i, p)) free_cells.push_back(i);
        n = std::min(n, free_cells.size());

        std::mt19937_64 rng(seed);
        auto shuffle = [&](std::vector<int>& v) {   // ruèni Fisher-Yates: isti rezultat na svim kompajlerima
            for (std::size_t i = v.size(); i > 1; --i)
                std::swap(v[i - 1], v[rng() % i]);
        };
        std::vector<int> starts = free_cells, goals = free_cells;
        shuffle(starts);
        shuffle(goals);

        if (n == 1)
        {
            for (int i = 0; i < m.w * m.h; ++i) if (m.spawn[i]) { starts[0] = i; break; }
            for (int i = 0; i < m.w * m.h; ++i) if (m.goal[i])  { goals[0]  = i; break; }
        }

        Scenario s;
        s.agents.resize(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            const int sc = starts[i];
            int gc = goals[i];
            if (gc == sc) gc = goals[(i + 1) % goals.size()];
            s.agents.x[i]  = (sc % m.w + 0.5f) * m.cell;
            s.agents.y[i]  = (sc / m.w + 0.5f) * m.cell;
            s.agents.gx[i] = (gc % m.w + 0.5f) * m.cell;
            s.agents.gy[i] = (gc / m.w + 0.5f) * m.cell;
        }
        const float R = p.interaction_radius();
        s.world = {-R, -R, m.widthWorld() + R, m.heightWorld() + R};
        return s;
    }

    Scenario make_spawn_goal_scenario(const Map& m, std::size_t n, const Params& p,
                                      std::uint64_t seed)
    {
        std::vector<int> sc, gc;
        for (int i = 0; i < m.w * m.h; ++i)
        {
            if (m.wall[i] || too_close(m, i, p)) continue;
            if (m.spawn[i]) sc.push_back(i);
            if (m.goal[i])  gc.push_back(i);
        }
        std::mt19937_64 rng(seed);
        auto shuffle = [&](std::vector<int>& v) {   // Fisher-Yates kao u make_map_scenario
            for (std::size_t i = v.size(); i > 1; --i)
                std::swap(v[i - 1], v[rng() % i]);
        };
        shuffle(sc);
        shuffle(gc);
        n = std::min({n, sc.size(), gc.size()});

        Scenario s;
        s.agents.resize(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            int g = gc[i];
            if (g == sc[i] && gc.size() > 1) g = gc[(i + 1) % gc.size()];   // cilj != start
            s.agents.x[i]  = (sc[i] % m.w + 0.5f) * m.cell;
            s.agents.y[i]  = (sc[i] / m.w + 0.5f) * m.cell;
            s.agents.gx[i] = (g % m.w + 0.5f) * m.cell;
            s.agents.gy[i] = (g / m.w + 0.5f) * m.cell;
        }
        const float R = p.interaction_radius();
        s.world = {-R, -R, m.widthWorld() + R, m.heightWorld() + R};
        return s;
    }

    Scenario make_region_scenario(std::size_t n, const Params& p,
                                  Region start, Region goal,
                                  const Map* m, std::uint64_t seed)
    {
        auto norm = [](Region r) {
            if (r.x0 > r.x1) std::swap(r.x0, r.x1);
            if (r.y0 > r.y1) std::swap(r.y0, r.y1);
            return r;
        };
        start = norm(start);
        goal = norm(goal);

        std::mt19937_64 rng(seed);
        std::vector<float> sx, sy, tx, ty;   // startovi i ciljevi

        if (m)
        {
            // slobodne celije ciji centar lezi u oblasti, nasumicnim redom
            auto cells_in = [&](const Region& r) {
                std::vector<int> v;
                for (int cy = 0; cy < m->h; ++cy)
                    for (int cx = 0; cx < m->w; ++cx)
                    {
                        const int i = cy * m->w + cx;
                        const float px = (cx + 0.5f) * m->cell, py = (cy + 0.5f) * m->cell;
                        if (!m->wall[i] && !too_close(*m, i, p) && px >= r.x0 && px <= r.x1 && py >= r.y0 && py <= r.y1)
                            v.push_back(i);
                    }
                for (std::size_t i = v.size(); i > 1; --i)   // Fisher-Yates kao u make_map_scenario
                    std::swap(v[i - 1], v[rng() % i]);
                return v;
            };
            const std::vector<int> sc = cells_in(start);
            std::vector<int> gc = cells_in(goal);
            n = std::min({n, sc.size(), gc.size()});
            for (std::size_t i = 0; i < n; ++i)
            {
                // cilj ne smije biti ista celija kao start (kad se oblasti preklapaju)
                if (gc[i] == sc[i] && gc.size() > 1)
                    std::swap(gc[i], gc[(i + 1) % gc.size()]);
                sx.push_back((sc[i] % m->w + 0.5f) * m->cell);
                sy.push_back((sc[i] / m->w + 0.5f) * m->cell);
                tx.push_back((gc[i] % m->w + 0.5f) * m->cell);
                ty.push_back((gc[i] / m->w + 0.5f) * m->cell);
            }
        }
        else
        {
            // rejection sampling: nova tacka mora biti >= d od svih vec postavljenih
            const float d = 2.0f * p.radius * 1.05f;
            auto scatter = [&](const Region& r, std::vector<float>& xs, std::vector<float>& ys) {
                std::uniform_real_distribution<float> ux(r.x0, r.x1), uy(r.y0, r.y1);
                const std::size_t max_tries = 50 * n + 1000;
                for (std::size_t t = 0; t < max_tries && xs.size() < n; ++t)
                {
                    const float px = ux(rng), py = uy(rng);
                    bool ok = true;
                    for (std::size_t j = 0; j < xs.size() && ok; ++j)
                    {
                        const float dx = xs[j] - px, dy = ys[j] - py;
                        ok = dx * dx + dy * dy >= d * d;
                    }
                    if (ok) { xs.push_back(px); ys.push_back(py); }
                }
            };
            scatter(start, sx, sy);
            scatter(goal, tx, ty);
            n = std::min(sx.size(), tx.size());
        }

        Scenario s;
        s.agents.resize(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            s.agents.x[i] = sx[i];  s.agents.y[i] = sy[i];
            s.agents.gx[i] = tx[i]; s.agents.gy[i] = ty[i];
        }

        const float R = p.interaction_radius();
        if (m)
            s.world = {-R, -R, m->widthWorld() + R, m->heightWorld() + R};
        else
            s.world = {std::min(start.x0, goal.x0) - R, std::min(start.y0, goal.y0) - R,
                       std::max(start.x1, goal.x1) + R, std::max(start.y1, goal.y1) + R};
        return s;
    }
}