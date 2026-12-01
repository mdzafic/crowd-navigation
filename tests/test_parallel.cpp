// Test bit-identicnosti paralelne verzije (OpenMP).
//
// Svaki agent u koraku pise samo svoje stanje (next_[i], svoju listu susjeda)
// i cita samo cur_, pa rezultat NE SMIJE zavisiti od broja niti ni od
// rasporeda iteracija. Test pokrece istu simulaciju sa 1, 2, 4 i 8 niti i
// razlicitim rasporedima (static / dynamic / guided, EXP-008) i poredi hash
// pozicija, brzina i lista susjeda nakon svakog koraka.
// Bilo kakav data race (npr. zajednicki bafer) skoro sigurno mijenja hash.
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
    };

    // Referenca: 1 nit, odvojene faze (= serijski algoritam iz EXP-006).
#ifdef _OPENMP
    const Config configs[] = {
        { 1, "static",     omp_sched_static,  0,  false },   // referenca
        { 2, "static",     omp_sched_static,  0,  false },
        { 4, "static",     omp_sched_static,  0,  false },
        { 8, "static",     omp_sched_static,  0,  false },
        { 4, "dynamic,16", omp_sched_dynamic, 16, false },
        { 8, "dynamic,1",  omp_sched_dynamic, 1,  false },
        { 4, "guided,64",  omp_sched_guided,  64, false },
        { 1, "static",     omp_sched_static,  0,  true },
        { 4, "dynamic,64", omp_sched_dynamic, 64, true },
        { 8, "dynamic,1",  omp_sched_dynamic, 1,  true },
    };
#else
    const Config configs[] = {
        { 1, "serijski", 0, 0, false },
        { 1, "serijski", 0, 0, true },
    };
#endif

    // Hash cijele putanje: stanje i susjedi nakon svakog koraka.
    std::uint64_t run(const Scenario& sc, const Params& p, const Map* map,
                      int steps, const Config& cfg)
    {
#ifdef _OPENMP
        omp_set_num_threads(cfg.threads);
        omp_set_schedule(cfg.kind, cfg.chunk);
#else
        (void)cfg;
#endif
        Sim sim = map ? Sim(sc.agents, sc.world, p, map) : Sim(sc.agents, sc.world, p);
        sim.set_fused(cfg.fused);
        const std::size_t n = sc.agents.size();
        std::uint64_t h = 1469598103934665603ull;
        for (int s = 0; s < steps; ++s)
        {
            sim.step();
            const Agents& a = sim.state();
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
        }
        return h;
    }

    bool check(const char* name, const Scenario& sc, const Params& p,
               const Map* map, int steps)
    {
        std::uint64_t ref = 0;
        bool ok = true;
        bool first = true;
        for (const Config& cfg : configs)
        {
            const std::uint64_t h = run(sc, p, map, steps, cfg);
            if (first) { ref = h; first = false; }
            const bool same = (h == ref);
            ok = ok && same;
            std::printf("%-20s N=%-6zu niti=%d %-11s %-8s hash=%016llx  %s\n", name,
                        sc.agents.size(), cfg.threads, cfg.name,
                        cfg.fused ? "spojene" : "odvojene",
                        static_cast<unsigned long long>(h),
                        same ? "OK" : "RAZLICITO od 1 niti!");
        }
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
        ok = check("antipodal_disk", sc, p, nullptr, 200) && ok;
    }

    // Mapa: ukljucuje zidna ORCA ogranicenja (bafer zidova po niti).
    for (const char* file : { "stubovi_mini.txt", "labirint_mini.txt" })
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
        // 600 agenata: Sim konstruktor gradi jedno Dijkstra polje po cilju
        // (serijski, skupo), a test pravi 7 simulacija po mapi.
        const Scenario sc = make_map_scenario(m, 600, p);
        ok = check(file, sc, p, &m, 150) && ok;
    }

    std::puts(ok ? "PROSLO" : "PALO");
    return ok ? 0 : 1;
}
