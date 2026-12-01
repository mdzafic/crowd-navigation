# Stanje paralelizacije (OpenMP)

Pregled onoga što je urađeno u paralelizaciji i šta slijedi. Detaljna mjerenja su u `optimizacija-log.md`, a plan u `plan-paralelizacija.md`.

**Zadnje ažuriranje:** 2026-12-01 · **Grana:** `openmp` · **Zadnji eksperiment:** EXP-013 (navigacijska polja; EXP-010..012 još nisu urađeni)

## Stanje po fazama koraka (`Sim::step`, `src/sim.cpp`)

| Faza | Udio vremena (1 nit, N = 20000) | Stanje | Kako |
|---|---:|---|---|
| 1. Gradnja mreže (`Grid::build`) | ~1% | ⬜ serijska | planirano EXP-012 (lokalni histogrami po niti + prefix sum) |
| 2. Top-k (`Grid::k_nearest`) | ~65% | ✅ paralelna | `#pragma omp for schedule(runtime)` po agentima |
| 3. ORCA + pomak | ~34% | ✅ paralelna | `#pragma omp for schedule(runtime)` po agentima, bafer zidova po niti |
| 4. Zamjena `cur_` ↔ `next_` | ~0% | — serijska | nema potrebe |

**Van koraka (samo na mapi):** izgradnja navigacijskih polja u `Sim` konstruktoru (`NavFields::build`, `src/navfield.cpp`) je ✅ paralelna od EXP-013: polja su grupisana po blokovima 16×16 (broj polja ne zavisi od N), globalna i lokalna polja se grade u `#pragma omp for schedule(dynamic)`, bafer cijena po niti. `raskrsnica`, N = 10000: 5.65 s (1 nit) → 1.95 s (8 niti), memorija 39 MB (ranije ~22 GB).

Faze 2 i 3 su u **jednoj** `#pragma omp parallel` regiji (niti se ne stvaraju dvaput po koraku). Petlje su `nowait`, a između faza je eksplicitna `#pragma omp barrier` (da bi svaka nit mogla izmjeriti svoje vrijeme rada prije čekanja).

**Raspored:** `schedule(runtime)`, bira se sa `crowd_bench --schedule`. Podrazumijevano je **`dynamic,64`** (rezultat EXP-008) u benchmarku, vizualizatoru i skripti.

**Spojene faze (EXP-009):** postoji i varijanta gdje su faze 2 i 3 jedna petlja bez barijere (`Sim::set_fused(true)`, `crowd_bench --fused`). Nije dala mjerljivu dobit, pa su podrazumijevano faze **odvojene** (mogu se mjeriti posebno). Tijelo faze 3 je u `Sim::update_agent()`.

## Uklonjeni data race-ovi

| Gdje | Problem | Rješenje | Status |
|---|---|---|---|
| `wall_lines_` (član `Sim`) | jedan zajednički bafer zidnih ORCA ograničenja; niti su prepisivale jedna drugoj | lokalni `std::vector<Line> wall_lines` po niti | ✅ EXP-007 |
| `g_cand`, `g_inradius`, `g_inserted` (`CROWD_DIAG`) | globalni brojači koje povećavaju sve niti | `reduction` ili DIAG samo sa 1 niti | ⬜ otvoreno (samo dijagnostički build) |

Zašto ostatak nije race: agent `i` čita samo `cur_` (ne mijenja se tokom koraka) i piše samo svoje `[i]` (`next_`, liste susjeda, `orca_line_buffers_`, `cur_.gx/gy[i]`). Vrijeme rada niti (`busy_`) svaka nit piše u svoj element, poravnat na 64 B (bez false sharinga).

## Ispravnost

- `tests/test_parallel.cpp` (ctest `parallel_bit_identical`): hash pozicija, brzina i susjeda nakon svakog koraka za 1, 2, 4 i 8 niti sa `static`, te `dynamic,16`, `dynamic,1` i `guided,64`, i spojene faze (1, 4, 8 niti). Disk N = 5000, `stubovi_mini` i `labirint_mini` N = 600.
- Stanje: ✅ bit-identično za sve brojeve niti, sve rasporede i obje varijante faza (svih 7 testova prolazi).

## Trenutni rezultati (antipodalni disk, N = 20000)

Napajanje Visoka performansa, punjač, 15 ponavljanja, medijan.

**Skaliranje sa `static` (EXP-007):**

| Niti | 1 | 2 | 3 | 4 | 6 | 8 |
|---|---:|---:|---:|---:|---:|---:|
| ukupno (ms) | 15.14 | 9.20 | 8.10 | 6.43 | 6.28 | 5.51 |
| ubrzanje S | 1.00 | 1.65 | 1.87 | 2.35 | 2.41 | 2.75 |
| efikasnost E | 1.00 | 0.82 | 0.62 | 0.59 | 0.40 | 0.34 |

Po fazama (1 → 4 → 8 niti): top-k 2.55x / 3.27x, ORCA 2.18x / 2.24x.

**Raspored (EXP-008), isti dan, `static` naspram najboljeg:**

| Niti | static | najbolji | dobit | neravnoteža ORCA static → najbolji |
|---:|---:|---:|---:|---|
| 4 | 7.04 ms | 6.53 ms (`dynamic,256`) | −7% | 1.16 → 1.03 |
| 8 | 5.12 ms | 4.97 ms (`dynamic,64`) | −3% (u šumu) | 1.14 → 1.03 |

**Trenutna podrazumijevana verzija (`dynamic,64`, odvojene faze; EXP-009, isti dan):** 1 nit 15.80 ms → 4 niti 6.50 ms (**2.43x**) → 8 niti 5.16 ms (**3.06x**).

**Spojene faze (EXP-009):** razlika prema odvojenim −2.4% do +5.8%, unutar šuma. Barijera je nakon EXP-008 jeftina (neravnoteža ~1.01–1.04), a liste susjeda (~1.6 MB) ionako staju u L3.

Glavna zapažanja:
- Hyperthreading pomaže top-k-u (čeka memoriju), a ORCA-i ne (računska, dijeli FP jedinice).
- Neravnoteža sa `static` postoji (ORCA ~1.15), `dynamic` je uklanja, ali dobit je samo 3–7%. **Neravnoteža nije glavni razlog** što je ubrzanje ~2.4x, a ne 4x: ostaju memorija/keš, turbo i serijska mreža.
- Prevelik chunk (`dynamic,256` sa 8 niti) pogoršava ravnotežu: premalo komada po niti.
- Serijska mreža sa 8 niti čini ~4.5% koraka (Amdahl).
- Šum između dana je ~10% (isti `static`, 4 niti: 6.43 ms u EXP-007, 7.04 ms u EXP-008); porediti samo mjerenja iz istog pokretanja.

## Alati

- `crowd_bench --threads N --schedule vrsta[,chunk] [--fused]`; CSV kolone `threads`, `schedule`, `topk_imb`, `orca_imb`, `fused`; ispis ima kolone neravnoteže `neur.tk`, `neur.orca`.
- `scripts/run_bench.ps1 -Label X -Repeats 15 -Threads 4,8 -Schedules static,"dynamic,64" [-N 20000] [-Map maps\...] [-Fused]`.
- Napomena: libgomp na Windowsu ne podržava afinitet niti (`OMP_PROC_BIND` nema efekta).
- Napomena: priprema na mapi više nije usko grlo (EXP-013): `stubovi_mini`, N = 17475: ~1 min → ~1 s po ponavljanju (8 niti).

## Eksperimenti

| EXP | Opis | Stanje |
|---|---|---|
| 007 | naivni `parallel for` faza 2 i 3, `static` | ✅ disk urađen; mapa: samo 1 nit (`EXP-007-map`, prekinuto) |
| 008 | `static` / `dynamic` / `guided` × chunk 16/64/256, neravnoteža niti | ✅ disk urađen, usvojen `dynamic,64`; mapa nije mjerena |
| 009 | spajanje faza 2 i 3 u jednu petlju (lokalne liste susjeda) | ✅ urađeno, neutralan rezultat; zadržane odvojene faze, spojene kao opcija `--fused` |
| 010 | bafer ORCA linija po niti umjesto po agentu | ⬜ |
| 011 | prostorno sortiranje agenata po ćeliji (lokalnost) | ⬜ |
| 012 | paralelna gradnja mreže | ⬜ |
| 013 | navigacijska polja po blokovima ciljeva + paralelna izgradnja; HUD preko mreže | ✅ urađeno; putevi na mapi do ~2% duži, step-vrijeme na mapi treba izmjeriti po protokolu |

## Otvoreno

- [ ] EXP-007/008 na mapi (priprema ubrzana u EXP-013, sada izvodljivo).
- [ ] `test_parallel`: N na mapama vratiti sa 600 na 1500.
- [ ] `CROWD_DIAG` brojači thread-safe.
