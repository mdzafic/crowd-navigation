# Plan paralelizacije (OpenMP)

Plan za fazu paralelizacije serijske verzije na CPU-u (OpenMP). Vezan je za trenutni kod u `src/sim.cpp` i `src/grid.cpp`.

## 0. Smjernice sa vježbi primijenjene na projekat

| Smjernica | U našem kodu |
|---|---|
| Kod ugniježđenih petlji paralelizuje se vanjska | Vanjska petlja je `for i in 0..n` po agentima, u fazi 2 (top-k) i fazi 3 (ORCA). Unutrašnje petlje (ćelije, susjedi, zidni segmenti, LP) ostaju serijske unutar jedne niti. |
| `static` / `dynamic` | `static` dijeli agente na jednake komade unaprijed. `dynamic` daje komade nitima koje su ranije završile. Agenti u gužvi ili kraj zida rade više posla (više zidnih ograničenja, teži LP), pa se tu `dynamic` može isplatiti. To se dokazuje mjerenjem. |
| Blokovi | (1) chunk size, npr. `schedule(dynamic, 64)` daje niti blok od 64 agenta; (2) prostorni blokovi: agenti iste ćelije obrađuju se zajedno, pa su im susjedi već u kešu. |
| Memory bound / compute bound | Gradnja mreže je memory bound (histogram, scatter): skoro nema računa, samo čitanje i pisanje. Top-k je mješovit. ORCA i LP su compute bound. Očekuje se da ORCA skalira skoro linearno, a mreža i top-k slabije, jer jezgra dijele istu memorijsku magistralu. To je centralni dio analize zašto ubrzanje nije idealno. |

## 1. Infrastruktura (prije prve `#pragma`)

1. **Argument `--threads N`** u `src/main.cpp`, koji poziva `omp_set_num_threads(N)`. U CSV dodati kolone `threads` i `schedule`, a isto i u `scripts/run_bench.ps1` (`-Threads 1,2,4,8`).
2. **Provjera da je OpenMP uključen.** CMake ga već linka (`CROWD_OPENMP`). Na početku benchmarka ispisati `omp_get_max_threads()`.
3. **Test bit-identičnosti.** Svaki agent piše samo svoj `next_[i]` i čita samo `cur_`, pa paralelna verzija mora dati bit-identičan rezultat serijskoj. Dump/hash pozicija iz EXP-006 koristi se kao test: hash nakon 200 koraka mora biti isti za 1, 2, 4 i 8 niti. To je glavni dokaz ispravnosti.
4. **Uslovi mjerenja:** napajanje High performance, punjač priključen, `OMP_PROC_BIND=close`, `OMP_PLACES=cores`. Napomena za izvještaj: s jednom niti CPU radi na višem turbo taktu nego sa svim jezgrima, pa je izmjerena efikasnost malo podcijenjena.

## 2. Data race-ovi koje treba riješiti

| Gdje | Problem | Rješenje |
|---|---|---|
| `wall_lines_` (`src/sim.cpp`, faza 3) | Jedan zajednički bafer u koji svaki agent upisuje svoja zidna ograničenja. Sa više niti to je sigurna greška. | Bafer po niti: lokalni `std::vector<Line>` unutar `#pragma omp parallel` ili `wall_lines_[tid * segs]`. |
| `g_cand`, `g_inserted` (`CROWD_DIAG`) | Globalni brojači koje povećavaju sve niti. | `reduction(+:...)` ili DIAG samo s jednom niti. |
| `cur_.gx[i]` se piše u fazi 3 | ORCA za agenta čita samo vlastiti `gx` (`src/orca.cpp`). | Nije race jer je `[i]` samo njegov. Ostaviti komentar zašto. |
| `neighbor_*`, `orca_line_buffers_` | Indeksirani sa `i`, svaka nit piše svoj dio. | OK, false sharing postoji samo na granicama chunkova i zanemariv je. |

## 3. Plan eksperimenata (zapisi u `docs/openmp-log.md`)

### EXP-007: naivni `parallel for`, `schedule(static)`

```cpp
#pragma omp parallel
{
    std::vector<Line> wall_local(map_ ? map_->segments.size() : 0);

    #pragma omp for schedule(static)
    for (std::ptrdiff_t i = 0; i < (std::ptrdiff_t)n; ++i) { /* faza 2 */ }
    // implicitna barijera -> ovdje mjerenje t2 (omp single / master)

    #pragma omp for schedule(static)
    for (std::ptrdiff_t i = 0; i < (std::ptrdiff_t)n; ++i) { /* faza 3, wall_local umjesto wall_lines_ */ }
}
```

- Jedna paralelna regija oko obje petlje, da se niti ne stvaraju dvaput po koraku.
- Mjeri se s 1, 2, 3, 4, 6 i 8 niti, za N = 1k, 5k, 10k i 20k. Računa se `S = T1/Tp` i `E = S/p` po fazama.
- Očekivanje: dobar rast do 4 niti, a od 4 do 8 (hyperthreading) mali dobitak.

### EXP-008: raspored (`static` / `dynamic` / `guided`) × chunk (16, 64, 256)

- Pokreće se na disku (ravnomjerno) i na mapi s uskim prolazom (`maps/vrata.txt`, gužva i mnogo zidova).
- Mjeri se vrijeme svake niti (`omp_get_wtime` po niti). Neravnoteža = max/avg. Tako se dokazuje *zašto* je neki raspored bolji, a ne samo *da* jeste.
- Hipoteza: na disku je `static` najbolji (nema overhead-a), a na mapi pobjeđuje `dynamic`/`guided`.

### EXP-009: spajanje faza 2 i 3 u jednu petlju

- ORCA za agenta `i` treba samo *njegovu* listu susjeda i `cur_`, a ne rezultate drugih agenata iz faze 2. Zato se faze mogu spojiti.
- Liste susjeda postaju lokalni niz od k elemenata po niti, umjesto globalnih nizova (20k × 10). To znači manje memorijskog saobraćaja i jednu barijeru manje.
- Direktan eksperiment o memory bound naspram compute bound: računu se dodaje lokalnost i top-k se pomjera prema compute bound.
- Mana: gubi se odvojeno mjerenje faza. Stara varijanta ostaje iza prekidača.

### EXP-010: bafer ORCA linija po niti

- `orca_line_buffers_` je sada `N × stride` linija, što je za 20k agenata i mapu sa mnogo segmenata ogromno.
- Bafer po niti staje u L1/L2 keš.

### EXP-011: prostorno sortiranje agenata (blokovi)

- Svakih K koraka (npr. 10) SoA nizovi agenata preuređuju se po indeksu ćelije. Tada susjedni `i` u petlji imaju i prostorno bliske susjede, pa niti dobijaju kompaktne regije.
- Pažnja: ovo mijenja redoslijed, pa se hash poredi sa serijskom verzijom koja radi isto sortiranje.

**Stanje (2026-12-07):** implementirano kroz `Sim::set_reorder_interval(K)` i benchmark opciju `--reorder K`. Preuređivanje je isključeno sa `K=0` po defaultu; stabilni ID-evi i sve zavisne SoA/neighbor strukture se permutuju ili remapiraju. `test_parallel` potvrđuje serijsku/paralelnu bit-identičnost za K=10, 50 i 200. Puna matrica N={1000, 5000, 20000}, K={0, 10, 50, 200}, niti={1, 2, 3, 4, 6, 8, 12} završena je sa pet mjerenih ponavljanja; sirovi rezultati i trošak sortiranja su u `results/bench.csv`, analiza u `docs/openmp-log.md`. Rezultati zavise od N i broja niti, zato se K=0 zadržava kao zadana vrijednost.

### EXP-012: paralelna gradnja mreže

- Stara procjena EXP-007 bila je oko 0.06 od 13 ms. Ponovljena mjerenja pokazuju da udio zavisi od N i niti (oko 0.6–6.2%); vidi rezultate u `docs/openmp-log.md`.
- Korak 1 (`cell_of_`) je trivijalan `parallel for`.
- Histogram: lokalni histogram po niti, pa prefix sum preko (ćelija, nit). Svaka nit tako dobije svoj početni offset u svakoj ćeliji.
- Scatter: isti `schedule(static)` kao u histogramu, pa je redoslijed identičan serijskom i rezultat je ponovo bit-identičan.
- Klasičan memory bound primjer: očekuje se slabo skaliranje, do 2 ili 3 niti.

**Stanje (2026-12-07):** implementirano kao eksperimentalna opcija `--parallel-grid-build`, isključena po defaultu. `test_grid` potvrđuje isti `cell_start`, `sorted_ids` i `k_nearest` rezultat za 1, 2, 3, 4, 6, 8 i 12 niti. Benchmark poređenje (N=1000/5000/20000, pet mjerenih ponavljanja) pokazalo je da je paralelna `Grid::build()` sporija u svim konfiguracijama i uglavnom povećava ukupno vrijeme koraka; zato se opcija ne preporučuje za normalne simulacije. Metoda, puna matrica i odluka su u `docs/openmp-log.md`, sirovi podaci u `results/bench.csv`.

## 4. Analiza za izvještaj

- **Strong scaling:** isti N, raste broj niti. **Weak scaling:** N = 5000 × p.
- **Karp–Flatt metrika** `e = (1/S − 1/p) / (1 − 1/p)` procjenjuje serijski udio iz izmjerenog ubrzanja. Ako `e` raste s p, problem je overhead ili memorija, a ne serijski kod.
- **VTune → Threading:** spin time i neravnoteža po nitima, uz EXP-008.
- **VTune → Memory Access** (ili Intel Advisor → Roofline) po fazama pokazuje gdje je koja faza: mreža na lijevoj, memorijskoj strani, ORCA na desnoj, računskoj.
- **Histogram broja zidnih ograničenja i susjeda po agentu** kao uzrok neravnoteže, uz `dynamic`.

## Redoslijed rada

1. Infrastruktura (odjeljak 1).
2. Data race-ovi (odjeljak 2).
3. EXP-007 → EXP-008: nakon ovoga postoji ispravna i izmjerena OpenMP verzija.
4. EXP-009 do EXP-012: optimizacije koje pokazuju da se nije stalo na "radi".

## Faza 7: kontrolisano ponovljeno skaliranje i lokalne optimizacije

EXP-007 je ponovljen na AMD Ryzen 5 5625U (6 fizickih / 12 logickih procesora), `schedule(static)`, N=20000 i matrici niti 1, 2, 3, 4, 6, 8, 12. Medijan je 12.6945 ms sa 1 niti, 2.8746 ms sa 6 niti i 2.2415 ms sa 12 niti; 6→12 daje 1.282x ubrzanje kroz SMT. Stari rezultati sa i5-8350U nisu direktno uporedivi. Metoda i svi brojevi su u `docs/openmp-log.md` i `results/bench.csv`.

`Sim::step()` sada ponovo koristi wall ORCA scratch prostor po niti umjesto alokacije vektora u svakom koraku. Bit-identicnost je sacuvana. A/B medijani na `labirint_mini` i `vrata` su bili nizi u svim ispitivanim konfiguracijama, ali varijabilnost i pomaci u drugim fazama ne daju pouzdan dokaz velicine ubrzanja; detalji su zabiljezeni kao indikativni, ne konacna tvrdnja.

Spajanje kolinearnih wall segmenata nije zadrzano: prototip je promijenio hash simulacije na postojecim mapama, pa zahtjev za istim rezultatom nije ispunjen. TODO u `src/map.cpp` ostaje otvoren dok ne postoji pristup koji cuva ORCA ogranicenja i hash.
