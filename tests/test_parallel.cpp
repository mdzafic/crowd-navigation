// Test bit-identicnosti paralelne verzije (OpenMP).
//
// Svaki agent u koraku pise samo svoje stanje (next_[i], svoju listu susjeda)
// i cita samo cur_, pa rezultat NE SMIJE zavisiti od broja niti ni od
// rasporeda iteracija. Test pokrece istu simulaciju sa 1, 2, 3, 4, 6, 8 i
// 12 niti i razlicitim rasporedima (static / dynamic / guided, EXP-008),
// ukljucujuci sortiranje za vise K vrijednosti i poredi putanje po ID-u.
// Bilo kakav data race (npr. zajednicki bafer) skoro sigurno mijenja hash.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "map.hpp"
#include "scenario.hpp"
#include "sim.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif

#ifndef CROWD_MAPS_DIR
#define CROWD_MAPS_DIR "maps"
#endif

using namespace crowd;

namespace
{
    // FNV-1a nad bajtovima.
    void fnv(std::uint64_t& h, const void* data, std::size_t bytes)
    {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < bytes; ++i)
        {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    }

    struct Config
    {
        int threads;
        const char* name;   // za ispis
#ifdef _OPENMP
        omp_sched_t kind;
#else
        int kind;
#endif
        int chunk;
        bool fused;         // EXP-009: faze 2 i 3 spojene ili odvojene
        bool simd = false;  // EXP-014/015: SIMD filter zidova + SIMD d2 u k_nearest
    };

    struct RunResult
    {
        std::uint64_t hash;
        bool valid;
    };

    // EXP-006 commit 965164e golden hash: 1 nit, odvojene faze,
    // antipodal_disk N=5000, 200 koraka, using the FNV-1a stream below.
#ifdef _OPENMP
    const Config configs[] = {
        { 1, "static",     omp_sched_static,  0,  false },
        { 2, "static",     omp_sched_static,  0,  false },
        { 3, "static",     omp_sched_static,  0,  false },
        { 4, "static",     omp_sched_static,  0,  false },
        { 6, "static",     omp_sched_static,  0,  false },
        { 8, "static",     omp_sched_static,  0,  false },
        {12, "static",     omp_sched_static,  0,  false },
        { 4, "dynamic,16", omp_sched_dynamic, 16, false },
        { 8, "dynamic,1",  omp_sched_dynamic, 1,  false },
        { 4, "guided,64",  omp_sched_guided,  64, false },
        { 1, "static",     omp_sched_static,  0,  true },
        { 4, "dynamic,64", omp_sched_dynamic, 64, true },
        { 8, "dynamic,1",  omp_sched_dynamic, 1,  true },
        { 1, "static",     omp_sched_static,  0,  false, true },
        { 4, "dynamic,64", omp_sched_dynamic, 64, false, true },
        { 8, "dynamic,1",  omp_sched_dynamic, 1,  true,  true },
    };
#else
    const Config configs[] = {
        { 1, "serijski", 0, 0, false },
        { 1, "serijski", 0, 0, true },
        { 1, "serijski", 0, 0, false, true },
    };
#endif

    // Hash cijele putanje: stanje i susjedi nakon svakog koraka.
    RunResult run(const Scenario& sc, const Params& p, const Map* map,
                  int steps, const Config& cfg, std::size_t reorder_interval = 0,
                  bool grow_team_after_construction = false)
    {
#ifdef _OPENMP
        omp_set_num_threads(grow_team_after_construction ? 1 : cfg.threads);
        omp_set_schedule(cfg.kind, cfg.chunk);
#else
        (void)cfg;
        (void)grow_team_after_construction;
#endif
        Sim sim = map ? Sim(sc.agents, sc.world, p, map) : Sim(sc.agents, sc.world, p);
#ifdef _OPENMP
        if (grow_team_after_construction)
            omp_set_num_threads(cfg.threads);
#endif
        sim.set_fused(cfg.fused);
        sim.set_simd_walls(cfg.simd);
        sim.set_simd_knn(cfg.simd);
        sim.set_reorder_interval(reorder_interval);
        const std::size_t n = sc.agents.size();
        std::uint64_t h = 1469598103934665603ull;
        std::vector<std::size_t> current_by_id(n, n);
        std::vector<std::uint8_t> seen_ids(n, 0);
        for (int s = 0; s < steps; ++s)
        {
            StepTimes step_times;
            sim.step(reorder_interval == 0 ? nullptr : &step_times);
            if (reorder_interval != 0 &&
                ((sim.steps() % reorder_interval == 0) != (step_times.reorder_ms > 0.0)))
                return {h, false};
            const Agents& a = sim.state();
            if (reorder_interval == 0)
            {
                fnv(h, a.x.data(), n * sizeof(float));
                fnv(h, a.y.data(), n * sizeof(float));
                fnv(h, a.vx.data(), n * sizeof(float));
                fnv(h, a.vy.data(), n * sizeof(float));
                for (std::size_t i = 0; i < n; ++i)
                {
                    const std::size_t c = sim.neighbor_count(i);
                    fnv(h, &c, sizeof(c));
                    fnv(h, sim.neighbors(i), c * sizeof(std::int32_t));
                }
                continue;
            }

            std::fill(current_by_id.begin(), current_by_id.end(), n);
            std::fill(seen_ids.begin(), seen_ids.end(), 0);
            for (std::size_t i = 0; i < n; ++i)
            {
                const std::size_t id = sim.original_id(i);
                if (id >= n || seen_ids[id])
                    return {h, false};
                seen_ids[id] = 1;
                current_by_id[id] = i;
            }
            for (std::size_t id = 0; id < n; ++id)
            {
                const std::size_t i = current_by_id[id];
                fnv(h, &a.x[i], sizeof(float));
                fnv(h, &a.y[i], sizeof(float));
                fnv(h, &a.vx[i], sizeof(float));
                fnv(h, &a.vy[i], sizeof(float));
                const std::size_t count = sim.neighbor_count(i);
                fnv(h, &count, sizeof(count));
                const std::int32_t* neighbors = sim.neighbors(i);
                for (std::size_t j = 0; j < count; ++j)
                {
                    const std::int32_t current_neighbor = neighbors[j];
                    if (current_neighbor < 0 ||
                        static_cast<std::size_t>(current_neighbor) >= n)
                        return {h, false};
                    const std::size_t neighbor_id =
                        sim.original_id(static_cast<std::size_t>(current_neighbor));
                    fnv(h, &neighbor_id, sizeof(neighbor_id));
                }
            }
        }
        return {h, true};
    }

    bool check(const char* name, const Scenario& sc, const Params& p,
               const Map* map, int steps, std::uint64_t expected_hash = 0,
               std::size_t reorder_interval = 0)
    {
        std::uint64_t ref = expected_hash;
        bool ok = true;
        bool first = expected_hash == 0;
        for (const Config& cfg : configs)
        {
            const RunResult result = run(sc, p, map, steps, cfg, reorder_interval);
            const std::uint64_t h = result.hash;
            if (first) { ref = h; first = false; }
            const bool same = (h == ref);
            ok = ok && same && result.valid;
            std::printf("%-20s N=%-6zu K=%-3zu niti=%d %-11s %-8s %-4s hash=%016llx  %s\n", name,
                        sc.agents.size(), reorder_interval, cfg.threads, cfg.name,
                        cfg.fused ? "spojene" : "odvojene", cfg.simd ? "simd" : "",
                        static_cast<unsigned long long>(h),
                        result.valid && same ? "OK" :
                            !result.valid ? "NEISPRAVAN ID/REORDER" :
                            expected_hash ? "RAZLICITO od EXP-006" :
                            "RAZLICITO od serijske sortirane verzije");
        }
#ifdef _OPENMP
        const Config grow_team{12, "dynamic,16", omp_sched_dynamic, 16, false};
        const RunResult grown = run(sc, p, map, steps, grow_team, reorder_interval, true);
        const bool same_after_growth = grown.hash == ref && grown.valid;
        ok = ok && same_after_growth;
        std::printf("%-20s N=%-6zu K=%-3zu niti=1->12 dynamic,16 hash=%016llx  %s\n", name,
                    sc.agents.size(), reorder_interval,
                    static_cast<unsigned long long>(grown.hash),
                    same_after_growth ? "OK" : "RAZLICITO pri promjeni tima!");
#endif
        return ok;
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // ispis i ako test padne
#ifndef _OPENMP
    std::puts("Upozorenje: build bez OpenMP-a, test provjerava samo determinizam.");
#endif
    bool ok = true;

    {
        Params p;
        const Scenario sc = make_antipodal_disk(5000, p);
        constexpr std::uint64_t exp006_hash = 0x45f9f17b86425676ull;
        ok = check("antipodal_disk", sc, p, nullptr, 200, exp006_hash) && ok;
        for (const std::size_t interval : {10, 50, 200})
            ok = check("disk_sorted", sc, p, nullptr,
                       std::max(200, static_cast<int>(interval + 1)), 0, interval) && ok;
    }

    // Mape provjeravaju wall ORCA ogranicenja i ponovnu upotrebu ORCA bafera po niti.
    for (const char* file : { "stubovi_mini.txt", "labirint_mini.txt", "vrata.txt" })
    {
        Map m;
        std::string err;
        const std::string path = std::string(CROWD_MAPS_DIR) + "/" + file;
        if (!Map::load(path, m, err))
        {
            std::printf("GRESKA: ne mogu ucitati %s: %s\n", path.c_str(), err.c_str());
            return 1;
        }
        Params p;
        if (std::strcmp(file, "vrata.txt") == 0)
            p.max_neighbors = 32;
        // Scenario se ogranicava na broj slobodnih celija mape.
        const Scenario sc = make_map_scenario(m, 600, p);
        ok = check(file, sc, p, &m, 150) && ok;
        if (std::strcmp(file, "vrata.txt") == 0)
            for (const std::size_t interval : {10, 50, 200})
                ok = check("vrata_sorted", sc, p, &m,
                           std::max(150, static_cast<int>(interval + 1)), 0,
                           interval) && ok;
    }

    std::puts(ok ? "PROSLO" : "PALO");
    return ok ? 0 : 1;
}
