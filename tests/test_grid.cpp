// Provjera: susjedi iz mreze (3x3 celije + filtar d <= R) moraju biti
// IDENTICNI skupu iz brute-force O(N^2) pretrage.
#include <algorithm>
#include <cstdio>
#include <vector>
#include "grid.hpp"
#include "scenario.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif

using namespace crowd;

static bool check(std::size_t n, float spacing, bool shuffle_to_edges)
{
    Params p;
    Scenario s = make_antipodal_disk(n, p, spacing);
    Agents& a = s.agents;
    const float R = p.interaction_radius();

    if (shuffle_to_edges)
    {
        // Rubni slucaj: dio agenata van granica svijeta -> clamp mora raditi.
        for (std::size_t i = 0; i < n; i += 7) { a.x[i] += 3.0f * s.world.max_x; a.y[i] -= 3.0f * s.world.max_y; }
    }

    Grid grid(s.world, R, n);
    grid.build(a.x.data(), a.y.data(), n);

    std::size_t pairs = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        std::vector<int> from_grid, brute;
        grid.for_each_neighbor(i, a.x.data(), a.y.data(), R,
                               [&](int j) { from_grid.push_back(j); });
        for (std::size_t j = 0; j < n; ++j)
        {
            if (j == i) continue;
            const float dx = a.x[j] - a.x[i], dy = a.y[j] - a.y[i];
            if (dx * dx + dy * dy <= R * R) brute.push_back(static_cast<int>(j));
        }
        std::sort(from_grid.begin(), from_grid.end());
        if (from_grid != brute)
        {
            std::printf("GRESKA: agent %zu, grid=%zu brute=%zu susjeda\n", i, from_grid.size(), brute.size());
            return false;
        }
        pairs += brute.size();
    }

    // k_nearest: za k = 1, 10, 64 i subdiv = 1..4 udaljenosti moraju biti iste
    // kao k najmanjih iz brute-force pretrage, sortirane, bez samog agenta.
    for (int subdiv = 1; subdiv <= 4; ++subdiv)
    {
        Grid g(s.world, R, n, subdiv);
        g.build(a.x.data(), a.y.data(), n);
        for (std::size_t k : { std::size_t{ 1 }, std::size_t{ 10 }, std::size_t{ 64 } })
        {
            std::vector<std::int32_t> ids(k);
            std::vector<float> d2s(k);
            for (std::size_t i = 0; i < n; ++i)
            {
                std::vector<float> brute;
                for (std::size_t j = 0; j < n; ++j)
                {
                    if (j == i) continue;
                    const float dx = a.x[j] - a.x[i], dy = a.y[j] - a.y[i];
                    const float d2 = dx * dx + dy * dy;
                    if (d2 <= R * R) brute.push_back(d2);
                }
                std::sort(brute.begin(), brute.end());
                if (brute.size() > k) brute.resize(k);

                const std::size_t c = g.k_nearest(i, R, k, ids.data(), d2s.data());
                bool ok = c == brute.size();
                for (std::size_t t = 0; ok && t < c; ++t)
                {
                    const std::size_t j = static_cast<std::size_t>(ids[t]);
                    const float dx = a.x[j] - a.x[i], dy = a.y[j] - a.y[i];
                    ok = j != i && d2s[t] == brute[t] && dx * dx + dy * dy == d2s[t];
                }
                if (!ok)
                {
                    std::printf("GRESKA k_nearest: agent %zu, k=%zu subdiv=%d (dobijeno %zu, ocekivano %zu)\n",
                                i, k, subdiv, c, brute.size());
                    return false;
                }
            }
        }
    }

    // Svaki agent mora biti u sorted_ids tacno jednom.
    std::vector<int> seen(n, 0);
    for (std::int32_t id : grid.sorted_ids()) if (id >= 0 && static_cast<std::size_t>(id) < n) ++seen[id];
    for (std::size_t i = 0; i < n; ++i)
        if (seen[i] != 1) { std::printf("GRESKA: agent %zu zastupljen %d puta\n", i, seen[i]); return false; }

    std::printf("OK  n=%zu spacing=%.1f edges=%d  (ukupno %zu parova)\n", n, spacing, shuffle_to_edges, pairs);
    return true;
}

static bool check_parallel_build()
{
    Params p;
    Scenario s = make_antipodal_disk(800, p, 0.6f);
    const std::size_t n = s.agents.size();
    const float radius = p.interaction_radius();

    Grid serial(s.world, radius, n);
    serial.build(s.agents.x.data(), s.agents.y.data(), n);

#ifdef _OPENMP
    omp_set_dynamic(0);
    const int thread_counts[] = {1, 2, 3, 4, 6, 8, 12};
#else
    const int thread_counts[] = {1};
#endif

    std::vector<std::int32_t> serial_ids(p.max_neighbors), parallel_ids(p.max_neighbors);
    std::vector<float> serial_d2(p.max_neighbors), parallel_d2(p.max_neighbors);
    for (const int threads : thread_counts)
    {
#ifdef _OPENMP
        omp_set_num_threads(threads);
#endif
        Grid parallel(s.world, radius, n);
        parallel.set_parallel_build(true);
        parallel.build(s.agents.x.data(), s.agents.y.data(), n);
        if (parallel.cell_start() != serial.cell_start() ||
            parallel.sorted_ids() != serial.sorted_ids())
        {
            std::printf("GRESKA: parallel grid histogram/scatter differs at %d threads\n",
                        threads);
            return false;
        }

        for (std::size_t i = 0; i < n; ++i)
        {
            const std::size_t serial_count = serial.k_nearest(
                i, radius, p.max_neighbors, serial_ids.data(), serial_d2.data());
            const std::size_t parallel_count = parallel.k_nearest(
                i, radius, p.max_neighbors, parallel_ids.data(), parallel_d2.data());
            if (parallel_count != serial_count ||
                !std::equal(serial_ids.begin(), serial_ids.begin() + serial_count,
                            parallel_ids.begin()) ||
                !std::equal(serial_d2.begin(), serial_d2.begin() + serial_count,
                            parallel_d2.begin()))
            {
                std::printf("GRESKA: parallel grid neighbor order differs at %d threads, agent %zu\n",
                            threads, i);
                return false;
            }
        }
        std::printf("OK  parallel_grid_build threads=%d (stable cell and agent order)\n",
                    threads);
    }
    return true;
}

int main()
{
    bool ok = true;
    ok &= check(1, 1.2f, false);
    ok &= check(50, 1.2f, false);
    ok &= check(800, 1.2f, false);
    ok &= check(800, 0.6f, false);   // vrlo gusto
    ok &= check(800, 3.0f, false);   // rijetko
    ok &= check(800, 1.2f, true);    // agenti van granica
    ok &= check_parallel_build();
    std::puts(ok ? "SVI TESTOVI PROSLI" : "TESTOVI PAO");
    return ok ? 0 : 1;
}
