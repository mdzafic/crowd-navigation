# Stanje paralelizacije (OpenMP)

Pregled onoga što je urađeno u paralelizaciji i šta slijedi. Detaljna mjerenja su u `optimizacija-log.md`, a plan u `plan-paralelizacija.md`.

**Zadnje ažuriranje:** 2026-11-29 · **Grana:** `openmp` · **Zadnji eksperiment:** EXP-007

## Stanje po fazama koraka (`Sim::step`, `src/sim.cpp`)

| Faza | Udio vremena (1 nit, N = 20000) | Stanje | Kako |
|---|---:|---|---|
| 1. Gradnja mreže (`Grid::build`) | ~1% | ⬜ serijska | planirano EXP-012 (lokalni histogrami po niti + prefix sum) |
| 2. Top-k (`Grid::k_nearest`) | ~65% | ✅ paralelna | `#pragma omp for schedule(static)` po agentima |
| 3. ORCA + pomak | ~34% | ✅ paralelna | `#pragma omp for schedule(static)` po agentima, bafer zidova po niti |
| 4. Zamjena `cur_` ↔ `next_` | ~0% | — serijska | nema potrebe |

Faze 2 i 3 su u **jednoj** `#pragma omp parallel` regiji (niti se ne stvaraju dvaput po koraku). Između njih je implicitna barijera kraja `omp for`.

## Uklonjeni data race-ovi

| Gdje | Problem | Rješenje | Status |
|---|---|---|---|
| `wall_lines_` (član `Sim`) | jedan zajednički bafer zidnih ORCA ograničenja; niti su prepisivale jedna drugoj | lokalni `std::vector<Line> wall_lines` po niti | ✅ EXP-007 |
| `g_cand`, `g_inradius`, `g_inserted` (`CROWD_DIAG`) | globalni brojači koje povećavaju sve niti | `reduction` ili DIAG samo sa 1 niti | ⬜ otvoreno (samo dijagnostički build) |

Zašto ostatak nije race: agent `i` čita samo `cur_` (ne mijenja se tokom koraka) i piše samo svoje `[i]` (`next_`, liste susjeda, `orca_line_buffers_`, `cur_.gx/gy[i]`).

## Ispravnost

- `tests/test_parallel.cpp` (ctest `parallel_bit_identical`): hash pozicija, brzina i susjeda nakon svakog koraka za 1, 2, 4 i 8 niti. Disk N = 5000, `stubovi_mini` i `labirint_mini` N = 1500.
- Stanje: ✅ bit-identično za sve brojeve niti (svih 7 testova prolazi).

## Trenutni rezultati (antipodalni disk, N = 20000)

Napajanje Visoka performansa, punjač, 15 ponavljanja, medijan (`EXP-007` u `results/bench.csv`).

| Niti | 1 | 2 | 3 | 4 | 6 | 8 |
|---|---:|---:|---:|---:|---:|---:|
| ukupno (ms) | 15.14 | 9.20 | 8.10 | 6.43 | 6.28 | 5.51 |
| ubrzanje S | 1.00 | 1.65 | 1.87 | 2.35 | 2.41 | 2.75 |
| efikasnost E | 1.00 | 0.82 | 0.62 | 0.59 | 0.40 | 0.34 |

Po fazama (1 → 4 → 8 niti): top-k 2.55x / 3.27x, ORCA 2.18x / 2.24x.

Glavna zapažanja:
- Hyperthreading pomaže top-k-u (čeka memoriju), a ORCA-i ne (računska, dijeli FP jedinice).
- ORCA skalira slabije od očekivanog, moguća neravnoteža sa `static` (provjera u EXP-008).
- Serijska mreža sa 8 niti čini ~4.5% koraka (Amdahl).

## Alati

- `crowd_bench --threads N`: broj OpenMP niti; CSV ima kolonu `threads`.
- `scripts/run_bench.ps1 -Label X -Repeats 15 -Threads 1,2,4,8 [-Map maps\...]`.
- Napomena: libgomp na Windowsu ne podržava afinitet niti (`OMP_PROC_BIND` nema efekta).

## Eksperimenti

| EXP | Opis | Stanje |
|---|---|---|
| 007 | naivni `parallel for` faza 2 i 3, `static` | ✅ urađeno (disk izmjeren na High performance; mapa još nije mjerena) |
| 008 | `static` / `dynamic` / `guided` × chunk 16/64/256, vrijeme po niti, disk i mapa | ⬜ sljedeće |
| 009 | spajanje faza 2 i 3 u jednu petlju (lokalne liste susjeda) | ⬜ |
| 010 | bafer ORCA linija po niti umjesto po agentu | ⬜ |
| 011 | prostorno sortiranje agenata po ćeliji (lokalnost) | ⬜ |
| 012 | paralelna gradnja mreže | ⬜ |
