// Baseline: mjeri cijeli Sim::step() po fazama (mreza, top-k, ORCA).
// Opcije: --csv <fajl> (dodaje redove), --label <oznaka eksperimenta>,
//         --n <N>, --threads <broj OpenMP niti>,
//         --schedule <static|dynamic|guided>[,chunk]  (npr. dynamic,64),
//         --fused  (faze 2 i 3 u jednoj petlji, EXP-009; podrazumijevano
//                   su odvojene i mjere se posebno),
//         --reorder <K> (EXP-011; 0 = iskljuceno),
//         --parallel-grid-build (EXP-012; podrazumijevano iskljuceno),
//         --simd-walls (EXP-014: SIMD filter zidova; podrazumijevano iskljuceno),
//         --simd-knn (EXP-015: SIMD d2 u k_nearest; podrazumijevano iskljuceno),
//         --measure-steps <broj> (podrazumijevano 100),
//         --cross-flow (mapa: agenti polaze s obje strane i prelaze prolaz)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "map.hpp"
#include "scenario.hpp"
#include "sim.hpp"
#ifdef _OPENMP
#include <omp.h>
#endif

#ifndef CROWD_COMPILER_ID
#define CROWD_COMPILER_ID "not_recorded"
#endif
#ifndef CROWD_COMPILER_VERSION
#define CROWD_COMPILER_VERSION "not_recorded"
#endif
#ifndef CROWD_BUILD_TYPE
#define CROWD_BUILD_TYPE "not_recorded"
#endif

using namespace crowd;

static std::string env_or(const char* name, const char* fallback)
{
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}

static std::string csv_field(const std::string& value)
{
    if (value.find_first_of(",\"\r\n") == std::string::npos) return value;
    std::string escaped = "\"";
    for (const char c : value)
    {
        if (c == '"') escaped += '"';
        escaped += c;
    }
    escaped += '"';
    return escaped;
}

static bool make_cross_flow_scenario(const Map& map, std::size_t n,
                                     const Params& params, Scenario& out)
{
    const std::size_t left_to_right_count = (n + 1) / 2;
    const std::size_t right_to_left_count = n / 2;
    const float split_x = (map.w / 2) * map.cell;
    const Region left{0, 0, split_x, map.heightWorld()};
    const Region right{split_x + map.cell, 0, map.widthWorld(), map.heightWorld()};
    const Scenario left_to_right = make_region_scenario(
        left_to_right_count, params, left, right, &map, 42);
    const Scenario right_to_left = make_region_scenario(
        right_to_left_count, params, right, left, &map, 43);
    if (left_to_right.agents.size() != left_to_right_count ||
        right_to_left.agents.size() != right_to_left_count)
        return false;

    out.world = left_to_right.world;
    out.agents.resize(n);
    for (std::size_t i = 0; i < left_to_right_count; ++i)
    {
        out.agents.x[i] = left_to_right.agents.x[i];
        out.agents.y[i] = left_to_right.agents.y[i];
        out.agents.gx[i] = left_to_right.agents.gx[i];
        out.agents.gy[i] = left_to_right.agents.gy[i];
    }
    for (std::size_t i = 0; i < right_to_left_count; ++i)
    {
        const std::size_t dst = left_to_right_count + i;
        out.agents.x[dst] = right_to_left.agents.x[i];
        out.agents.y[dst] = right_to_left.agents.y[i];
        out.agents.gx[dst] = right_to_left.agents.gx[i];
        out.agents.gy[dst] = right_to_left.agents.gy[i];
    }
    return true;
}

static double median(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}
static double vmin(const std::vector<double>& v) { return *std::min_element(v.begin(), v.end()); }
static double vmax(const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); }

// Postavlja raspored za petlje sa schedule(runtime) u Sim::step.
// Vraca oznaku za CSV u obliku "vrsta:chunk" (bez zareza, npr. "dynamic:64";
// chunk 0 = podrazumijevani). Prazan spec -> dynamic,64 (EXP-008; libgomp bi za
// schedule(runtime) uzeo dynamic,1).
static bool set_schedule(const std::string& spec, std::string& tag)
{
    std::string kind = spec.empty() ? "dynamic,64" : spec;   // EXP-008: najbolji izbor
    int chunk = 0;
    const auto comma = kind.find(',');
    if (comma != std::string::npos)
    {
        chunk = std::atoi(kind.c_str() + comma + 1);
        kind = kind.substr(0, comma);
    }
#ifdef _OPENMP
    omp_sched_t k;
    if (kind == "static") k = omp_sched_static;
    else if (kind == "dynamic") k = omp_sched_dynamic;
    else if (kind == "guided") k = omp_sched_guided;
    else return false;
    omp_set_schedule(k, chunk);
#else
    if (kind != "static" && kind != "dynamic" && kind != "guided") return false;
#endif
    tag = kind + ":" + std::to_string(chunk);
    return true;
}

int main(int argc, char** argv)
{
    // Izdvoji opcije benchmarka; ostalo su pozicioni argumenti.
    std::string csv_path, label = "none";
    std::size_t force_n = 0;
    std::size_t reorder_interval = 0;
    int measure_steps = 100;
    int threads = 0; // 0 = podrazumijevano (OMP_NUM_THREADS ili sva jezgra)
    int requested_threads = 0;
    int actual_threads = 1;
    const char* build_mode = "OpenMP";
    std::string schedule_spec; // prazno = dynamic,64 (EXP-008)
    bool fused = false;        // EXP-009: faze 2 i 3 spojene (--fused)
    bool discard_first = false;
    bool cross_flow = false;
    bool parallel_grid_build = false;
    bool simd_walls = false;   // EXP-014
    bool simd_knn = false;     // EXP-015
    std::vector<std::string> a;
    a.push_back(argv[0]);
    for (int i = 1; i < argc; ++i)
    {
        const std::string s = argv[i];
        if (s == "--csv" && i + 1 < argc)
            csv_path = argv[++i];
        else if (s == "--label" && i + 1 < argc)
            label = argv[++i];
        else if (s == "--n" && i + 1 < argc)
            force_n = std::strtoull(argv[++i], nullptr, 10);
        else if (s == "--reorder" && i + 1 < argc)
            reorder_interval = static_cast<std::size_t>(
                std::strtoull(argv[++i], nullptr, 10));
        else if (s == "--measure-steps" && i + 1 < argc)
            measure_steps = std::atoi(argv[++i]);
        else if (s == "--threads" && i + 1 < argc)
            threads = std::atoi(argv[++i]);
        else if (s == "--schedule" && i + 1 < argc)
            schedule_spec = argv[++i];
        else if (s == "--fused")
            fused = true;
        else if (s == "--separate")   // staro ime opcije iz EXP-009 mjerenja
            fused = false;
        else if (s == "--discard-first")
            discard_first = true;
        else if (s == "--cross-flow")
            cross_flow = true;
        else if (s == "--parallel-grid-build")
            parallel_grid_build = true;
        else if (s == "--simd-walls")
            simd_walls = true;
        else if (s == "--simd-knn")
            simd_knn = true;
        else
            a.push_back(s);
    }
    const int ac = static_cast<int>(a.size());
    if (measure_steps <= 0)
    {
        std::fprintf(stderr, "--measure-steps mora biti pozitivan.\n");
        return 2;
    }

#ifdef _OPENMP
    omp_set_dynamic(0);
    if (threads > 0) omp_set_num_threads(threads);
    requested_threads = omp_get_max_threads();
#pragma omp parallel
    {
#pragma omp single
        actual_threads = omp_get_num_threads();
    }
    if (actual_threads != requested_threads)
        std::fprintf(stderr,
            "Upozorenje: trazeno je %d OpenMP niti, runtime je pokrenuo %d.\n",
            requested_threads, actual_threads);
#else
    const char* omp_num_threads = std::getenv("OMP_NUM_THREADS");
    const int env_threads = omp_num_threads ? std::atoi(omp_num_threads) : 0;
    requested_threads = threads > 0 ? threads : std::max(env_threads, 1);
    build_mode = "serial build / OpenMP off";
    if (requested_threads != actual_threads)
        std::fprintf(stderr,
            "Upozorenje: serial build / OpenMP off; trazeno je %d niti, stvarno je %d.\n",
            requested_threads, actual_threads);
#endif
#ifndef _OPENMP
    if (parallel_grid_build)
    {
        std::fprintf(stderr, "--parallel-grid-build zahtijeva OpenMP build.\n");
        return 2;
    }
#endif
    std::string schedule;
    if (!set_schedule(schedule_spec, schedule))
    {
        std::fprintf(stderr, "Nepoznat raspored '%s' (static|dynamic|guided[,chunk]).\n",
            schedule_spec.c_str());
        return 2;
    }

    bool map_mode = false;
    Map map;
    std::string map_path;
    std::size_t map_agents = 0;
    int repeats = 7;

    if (ac > 1 && a[1] == "--map")
    {
        if (ac < 3)
        {
            std::fprintf(stderr, "Upotreba: crowd_bench --map <fajl> [N] [ponavljanja] [--csv f] [--label x]\n");
            return 2;
        }
        map_mode = true;
        map_path = a[2];
        if (ac > 3) map_agents = std::strtoull(a[3].c_str(), nullptr, 10);
        if (ac > 4) repeats = std::atoi(a[4].c_str());
        if (repeats <= 0 || (ac > 3 && map_agents == 0))
        {
            std::fprintf(stderr, "N i broj ponavljanja moraju biti pozitivni.\n");
            return 2;
        }
        std::string err;
        if (!Map::load(map_path, map, err))
        {
            std::fprintf(stderr, "Greska pri ucitavanju mape: %s\n", err.c_str());
            return 1;
        }
    }
    if (cross_flow && !map_mode)
    {
        std::fprintf(stderr, "--cross-flow zahtijeva --map.\n");
        return 2;
    }
    if (!map_mode)
    {
        if (ac > 1) repeats = std::atoi(a[1].c_str());
        if (repeats <= 0)
        {
            std::fprintf(stderr, "Broj ponavljanja mora biti pozitivan.\n");
            return 2;
        }
    }

    const int warmup_steps = 20;
    const std::string cpu_name = env_or("CROWD_CPU_NAME", "not_recorded");
    const std::string physical_cores = env_or("CROWD_PHYSICAL_CORES", "not_recorded");
    const std::string logical_processors = env_or("CROWD_LOGICAL_PROCESSORS", "not_recorded");
    const std::string compiler = CROWD_COMPILER_ID;
    const std::string compiler_version = CROWD_COMPILER_VERSION;
    const std::string build_type = CROWD_BUILD_TYPE;
    const std::string omp_num_threads_env = env_or("OMP_NUM_THREADS", "not_set");
    const std::string omp_proc_bind = env_or("OMP_PROC_BIND", "not_set");
    const std::string omp_places = env_or("OMP_PLACES", "not_set");

    std::vector<std::size_t> sizes;
    if (map_mode)
    {
        const std::size_t free_cells = static_cast<std::size_t>(
            std::count(map.wall.begin(), map.wall.end(), std::uint8_t{ 0 }));
        const std::vector<std::size_t> requested = ac > 3
            ? std::vector<std::size_t>{map_agents}
        : std::vector<std::size_t>{
            std::max<std::size_t>(1, free_cells / 8),
            std::max<std::size_t>(1, free_cells / 4),
            std::max<std::size_t>(1, free_cells / 2),
            free_cells };
        for (const std::size_t ra : requested)
        {
            const std::size_t actual = std::min(ra, free_cells);
            if (actual > 0 && std::find(sizes.begin(), sizes.end(), actual) == sizes.end())
                sizes.push_back(actual);
        }
    }
    else
    {
        sizes = { 1000, 5000, 10000, 20000 };
    }

    if (force_n > 0)
        sizes = { force_n };

    const std::string scen_name = map_mode
        ? map_path + (cross_flow ? ":cross-flow" : "")
        : "antipodal_disk";

    // CSV: zaglavlje samo ako je fajl prazan/nov.
    std::FILE* csv = nullptr;
    if (!csv_path.empty())
    {
        const char* csv_header =
            "label,scenario,k,warmup,steps,N,repeat,grid_ms,topk_ms,orca_ms,"
            "total_ms,us_per_agent,avg_neighbors,frac_at_k,reached,"
            "requested_threads,actual_threads,schedule,topk_imb,orca_imb,fused,build_mode,"
            "topk_thread_min_ms,topk_thread_avg_ms,topk_thread_max_ms,"
            "orca_thread_min_ms,orca_thread_avg_ms,orca_thread_max_ms,"
            "cpu_name,physical_cores,logical_processors,compiler,compiler_version,"
            "build_type,omp_num_threads_env,omp_proc_bind,omp_places,sim_init_ms,"
            "reorder_interval,reorder_event_ms,reorder_step_ms,parallel_grid_build";
        csv = std::fopen(csv_path.c_str(), "ab+");
        if (!csv) { std::fprintf(stderr, "Ne mogu otvoriti %s\n", csv_path.c_str()); return 1; }
        std::fseek(csv, 0, SEEK_END);
        if (std::ftell(csv) == 0)
            std::fprintf(csv, "%s\n", csv_header);
        else
        {
            std::rewind(csv);
            char existing_header[1024];
            if (!std::fgets(existing_header, sizeof(existing_header), csv))
            {
                std::fprintf(stderr, "Ne mogu procitati CSV zaglavlje iz %s\n", csv_path.c_str());
                std::fclose(csv);
                return 1;
            }
            existing_header[std::strcspn(existing_header, "\r\n")] = '\0';
            if (std::strcmp(existing_header, csv_header) != 0)
            {
                std::fprintf(stderr,
                    "CSV zaglavlje u %s nije kompatibilno; redovi nisu dopisani.\n",
                    csv_path.c_str());
                std::fclose(csv);
                return 1;
            }
            std::fseek(csv, 0, SEEK_END);
        }
    }

    std::printf("label=%s scenarij=%s, k=%zu, zagrijavanje %d koraka, mjereni koraci %d..%d, "
        "%d ponavljanja (medijana)%s, trazeno niti=%d, stvarno niti=%d, build=%s, "
        "raspored=%s, faze 2+3=%s, reorder K=%zu, parallel_grid_build=%s, "
        "simd_walls=%s, simd_knn=%s\n"
        "hardware: CPU=%s, fizicka_jezgra=%s, logicki_procesori=%s; "
        "compiler=%s %s; build_type=%s; OMP_NUM_THREADS=%s, "
        "OMP_PROC_BIND=%s, OMP_PLACES=%s\n",
        label.c_str(), scen_name.c_str(), Params{}.max_neighbors,
        warmup_steps, warmup_steps + 1, warmup_steps + measure_steps, repeats,
        discard_first ? " (prvo ponavljanje odbaceno)" : "",
        requested_threads, actual_threads, build_mode, schedule.c_str(),
        fused ? "spojene" : "odvojene", reorder_interval,
        parallel_grid_build ? "on" : "off",
        simd_walls ? "on" : "off", simd_knn ? "on" : "off",
        cpu_name.c_str(), physical_cores.c_str(),
        logical_processors.c_str(), compiler.c_str(), compiler_version.c_str(),
        build_type.c_str(), omp_num_threads_env.c_str(), omp_proc_bind.c_str(),
        omp_places.c_str());
    if (fused)
        std::printf("(spojene faze: top-k se ne mjeri odvojeno, kolona ORCA = top-k + ORCA)\n");
    std::printf("%7s %10s %10s %10s %10s %10s %10s %10s %8s %8s %8s %8s %10s %10s\n",
        "N", "init ms", "mreza ms", "top-k ms", "ORCA ms", "ukupno ms", "min", "max",
        "us/agent", "avg_nb", "neur.tk", "neur.orca", "sort/event", "sort/step");

    for (std::size_t n : sizes)
    {
        std::vector<double> init, grid, topk, orca, total, avgnb, timb, oimb;
        std::vector<double> reorder_event_times, reorder_step_times;
        const int total_repeats = repeats + (discard_first ? 1 : 0);
        for (int r = 0; r < total_repeats; ++r)
        {
            Params p;
            Scenario sc;
            if (cross_flow)
            {
                if (!make_cross_flow_scenario(map, n, p, sc))
                {
                    std::fprintf(stderr,
                        "Mapa nema dovoljno slobodnih celija za %zu agenata u cross-flow scenariju.\n",
                        n);
                    if (csv) std::fclose(csv);
                    return 2;
                }
            }
            else
                sc = map_mode ? make_map_scenario(map, n, p)
                              : make_antipodal_disk(n, p);
            const auto init_start = std::chrono::steady_clock::now();
            Sim sim = map_mode
                ? Sim(sc.agents, sc.world, p, &map)
                : Sim(sc.agents, sc.world, p);
            sim.set_reorder_interval(reorder_interval);
            sim.set_parallel_grid_build(parallel_grid_build);
            sim.set_simd_walls(simd_walls);
            sim.set_simd_knn(simd_knn);
            const auto init_end = std::chrono::steady_clock::now();
            const double init_ms = std::chrono::duration<double, std::milli>(
                init_end - init_start).count();
            sim.set_fused(fused);

            for (int s = 0; s < warmup_steps; ++s) sim.step();

            double g = 0, t = 0, o = 0, ti = 0, oi = 0;
            double reorder_total = 0;
            std::size_t reorder_events = 0;
            double tk_min = 0, tk_avg = 0, tk_max = 0;
            double orca_min = 0, orca_avg = 0, orca_max = 0;
            StepTimes st;
            for (int s = 0; s < measure_steps; ++s)
            {
                sim.step(&st);
                g += st.grid_ms; t += st.topk_ms; o += st.orca_ms;
                reorder_total += st.reorder_ms;
                if (reorder_interval != 0 && sim.steps() % reorder_interval == 0)
                    ++reorder_events;
                ti += st.topk_imb; oi += st.orca_imb;
                tk_min += st.topk_thread_min_ms;
                tk_avg += st.topk_thread_avg_ms;
                tk_max += st.topk_thread_max_ms;
                orca_min += st.orca_thread_min_ms;
                orca_avg += st.orca_thread_avg_ms;
                orca_max += st.orca_thread_max_ms;
            }
            if (discard_first && r == 0) continue;
            const double gm = g / measure_steps, tm = t / measure_steps, om = o / measure_steps;
            const double reorder_step_ms = reorder_total / measure_steps;
            const double reorder_event_ms = reorder_events == 0
                ? 0.0 : reorder_total / static_cast<double>(reorder_events);
            init.push_back(init_ms);
            grid.push_back(gm); topk.push_back(tm); orca.push_back(om);
            total.push_back(gm + tm + om + reorder_step_ms);
            reorder_event_times.push_back(reorder_event_ms);
            reorder_step_times.push_back(reorder_step_ms);
            // prosjecna neravnoteza niti po koraku (max/prosjek vremena rada)
            const double tim = ti / measure_steps, oim = oi / measure_steps;
            timb.push_back(tim); oimb.push_back(oim);

            // Opterecenje na kraju mjerenja (stanje nakon posljednjeg koraka).
            double sum_nb = 0; std::size_t at_k = 0;
            for (std::size_t i = 0; i < n; ++i)
            {
                const std::size_t c = sim.neighbor_count(i);
                sum_nb += static_cast<double>(c);
                if (c >= p.max_neighbors) ++at_k;
            }
            const double nb = sum_nb / static_cast<double>(n);
            const double fk = static_cast<double>(at_k) / static_cast<double>(n);
            avgnb.push_back(nb);

            if (csv)
                std::fprintf(csv,
                    "%s,%s,%zu,%d,%d,%zu,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.3f,%.4f,%zu,%d,%d,%s,%.4f,%.4f,%d,%s,"
                    "%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%s,%s,%s,%s,%s,%s,%s,%s,%s,%.6f,%zu,%.6f,%.6f,%d\n",
                    label.c_str(), scen_name.c_str(), p.max_neighbors, warmup_steps,
                    measure_steps, n, r - (discard_first ? 1 : 0), gm, tm, om,
                    gm + tm + om + reorder_step_ms,
                    (gm + tm + om + reorder_step_ms) * 1000.0 / static_cast<double>(n), nb, fk, sim.reached(),
                    requested_threads, actual_threads, schedule.c_str(), tim, oim,
                    fused ? 1 : 0, build_mode,
                    tk_min / measure_steps, tk_avg / measure_steps, tk_max / measure_steps,
                    orca_min / measure_steps, orca_avg / measure_steps, orca_max / measure_steps,
                    csv_field(cpu_name).c_str(), csv_field(physical_cores).c_str(),
                    csv_field(logical_processors).c_str(), csv_field(compiler).c_str(),
                    csv_field(compiler_version).c_str(), csv_field(build_type).c_str(),
                    csv_field(omp_num_threads_env).c_str(), csv_field(omp_proc_bind).c_str(),
                    csv_field(omp_places).c_str(), init_ms, reorder_interval,
                    reorder_event_ms, reorder_step_ms, parallel_grid_build ? 1 : 0);
        }
        const double tot = median(total);
        std::printf("%7zu %10.3f %10.3f %10.3f %10.3f %10.3f %10.3f %10.3f %8.3f %8.2f %8.3f %8.3f %10.3f %10.3f\n",
            n, median(init), median(grid), median(topk), median(orca), tot, vmin(total), vmax(total),
            tot * 1000.0 / static_cast<double>(n), median(avgnb), median(timb), median(oimb),
            median(reorder_event_times), median(reorder_step_times));
    }
    if (csv) std::fclose(csv);

#ifdef CROWD_DIAG
    std::printf("DIAG ukupno: kandidata=%llu, u_radijusu=%llu, ubaceno=%llu\n",
        g_cand.load(std::memory_order_relaxed),
        g_inradius.load(std::memory_order_relaxed),
        g_inserted.load(std::memory_order_relaxed));
#endif

    return 0;
}