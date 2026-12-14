# Zapisnik paralelizacije (OpenMP): Crowd Navigation (ORCA)

Detaljni zapisi eksperimenata paralelne verzije (grana `openmp`). Plan je u `plan-paralelizacija.md`.

Okruženje (hardver, softver, protokol mjerenja: EXP-000) i serijska polazna verzija (EXP-001..006) su u `optimizacija-log.md`. Polazna tačka za paralelizaciju je serijski kod nakon EXP-006; numeracija eksperimenata se nastavlja (EXP-007 dalje).

## EXP-007 | 2026-11-29 | OpenMP: naivni `parallel for` (faze 2 i 3), `schedule(static)`

**Verzija koda:** grana `openmp`; baseline poređenja je ista verzija sa 1 niti (= serijski kod EXP-006 + jedan bafer zidova po niti). Izmjene: `src/sim.cpp`, `include/sim.hpp`, `src/main.cpp` (`--threads`, kolona `threads` u CSV), `scripts/run_bench.ps1` (`-Threads`, `-Map`), novi `tests/test_parallel.cpp`.

**Hipoteza:** iteracije po agentima u fazi 2 (top-k) i fazi 3 (ORCA) su nezavisne (dvostruko baferovanje, svaki agent piše samo svoje `[i]`), pa jedna `#pragma omp for` po fazi daje ubrzanje blizu broja fizičkih jezgara (4), bez promjene rezultata.

**Promjena:**
- Jedna `#pragma omp parallel` regija oko obje petlje (niti se ne stvaraju dvaput po koraku), u njoj dvije `#pragma omp for schedule(static)`.
- `t2` se uzima u `#pragma omp single nowait` nakon implicitne barijere prve petlje.
- **Data race uklonjen:** zidna ORCA ograničenja su se pisala u jedan zajednički bafer (`wall_lines_`, član klase). Sada svaka nit ima lokalni `std::vector<Line> wall_lines`.
- Faza 1 (mreža) ostaje serijska (<1% vremena sa 1 niti).
- U CSV dodana kolona `threads`; postojeći redovi dobili su `threads = 1`.

**Ispravnost:** `tests/test_parallel.cpp` (ctest `parallel_bit_identical`) hešira pozicije, brzine i liste susjeda nakon **svakog** koraka i poredi 1, 2, 4 i 8 niti: antipodalni disk N = 5000 / 200 koraka, `stubovi_mini` i `labirint_mini` N = 1500 / 150 koraka (sa zidovima). Svi hash-ovi identični → rezultat je bit-identičan serijskom.

**Parametri:** `antipodal_disk`, k = 10, zagrijavanje 20, mjerenje 21..120, **15 ponavljanja**, medijan; Release `-O3 -march=native`; i5-8350U (4 jezgra / 8 niti). **Napajanje: Visoka performansa (High performance)**, punjač priključen → oznaka `EXP-007` u `results/bench.csv`.

**Rezultati (ms/korak, medijan, N = 20000):**

| Niti | mreža | top-k | ORCA | ukupno | S | E = S/p |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 0.154 | 10.133 | 4.854 | 15.135 | 1.00 | 1.00 |
| 2 | 0.178 | 5.960 | 3.068 | 9.200 | 1.65 | 0.82 |
| 3 | 0.222 | 5.060 | 2.815 | 8.098 | 1.87 | 0.62 |
| 4 | 0.227 | 3.970 | 2.224 | 6.429 | 2.35 | 0.59 |
| 6 | 0.225 | 3.623 | 2.436 | 6.279 | 2.41 | 0.40 |
| 8 | 0.245 | 3.095 | 2.170 | 5.510 | 2.75 | 0.34 |

Ubrzanje po fazama (N = 20000): top-k 2.55x (4 niti) / 3.27x (8 niti); ORCA 2.18x (4) / 2.24x (8).

Manji N (ukupno, 1 → 4 → 8 niti): N = 1000: 0.838 → 0.538 → 0.582 ms; N = 5000: 4.095 → 2.272 → 1.662 ms; N = 10000: 7.809 → 4.456 → 2.866 ms. (N = 5000 i 10000 sa 4 niti imaju veliki raspon min–max, 1.80–3.94 i 3.33–5.54 ms, pa je taj medijan nepouzdan.)

**Prethodno mjerenje na Uravnoteženo** (`EXP-007-balanced`, 9 ponavljanja), N = 20000 ukupno: 15.70 / 10.33 / 8.35 / 6.70 / 6.41 / 5.89 ms za 1/2/3/4/6/8 niti (S = 2.34 na 4 niti, 2.67 na 8). Na Visokoj performansi je ukupno 3–11% brže, a ubrzanje gotovo isto; najveća razlika je kod 2 niti (1.52x → 1.65x).

**Zapažanja:**
- **Hyperthreading (4 → 8 niti):** top-k dobija još ~1.28x, ORCA skoro ništa (~1.02x). Top-k čeka memoriju (latencija čitanja kandidata), pa druga nit na istom jezgru popuni čekanje. ORCA je računska (LP) i dvije niti dijele iste FP jedinice. To se slaže s podjelom memory bound / compute bound iz plana.
- **ORCA skalira slabije od očekivanog** (1.58x već sa 2 niti, 2.18x sa 4). Moguć uzrok je neravnoteža posla sa `static`: agenti su u nizu poredani po krugu, a gustoća i broj aktivnih ograničenja nisu jednaki po komadima → provjeriti u EXP-008 (vrijeme po niti, `dynamic`/`guided`).
- **Turbo:** sa 1 niti CPU radi na višem taktu nego sa svim jezgrima, pa su S i E podcijenjeni (posebno 1 → 2).
- **Mreža (serijska)** raste 0.154 → 0.245 ms i sa 8 niti čini ~4.5% koraka (Amdahl). Kandidat za EXP-012.
- **N = 1000:** 8 niti je sporije od 4 (overhead regije i barijera naspram ~0.5 ms posla).
- `OMP_PROC_BIND`/`OMP_PLACES`: libgomp na Windowsu ne podržava afinitet ("Affinity not supported"), pa niti nisu vezane za jezgra.

**Zaključak:** ispravna paralelna verzija; ukupno 2.35x na 4 niti i 2.75x na 8 niti pri N = 20000 (High performance, 15 ponavljanja). Daleko od idealnog 4x: slabije skaliranje ORCA-e, turbo, serijska mreža.

---

## EXP-008 | 2026-11-30 | OpenMP: raspored iteracija (static / dynamic / guided) i neravnoteža niti

**Verzija koda:** grana `openmp`, baseline poređenja EXP-007 (`be21a26`). Izmjene: `src/sim.cpp`, `include/sim.hpp`, `src/main.cpp`, `src/viz_main.cpp`, `scripts/run_bench.ps1`, `tests/test_parallel.cpp`.

**Hipoteza:** ORCA u EXP-007 skalira slabije od top-k (2.2x naspram 2.5x na 4 niti) zbog neravnoteže posla sa `schedule(static)`: komadi agenata nemaju jednak broj susjeda, aktivnih ograničenja i iteracija LP-a, pa jedna nit kasni, a ostale čekaju na barijeri. `dynamic`/`guided` bi to trebali izravnati.

**Promjena:**
- Obje petlje (faza 2 i 3) imaju `schedule(runtime)`; raspored se bira u `crowd_bench --schedule vrsta[,chunk]` (`omp_set_schedule`) bez rekompajliranja. Bez opcije: `static` (libgomp bi za `runtime` inače uzeo `dynamic,1`, provjereno `omp_get_schedule`).
- **Mjerenje neravnoteže:** svaka nit mjeri vrijeme rada u petlji (`omp_get_wtime`). Petlje su `nowait` + eksplicitna `#pragma omp barrier`, pa se vrijeme uzima prije čekanja. Neravnoteža = max / prosjek vremena niti (1.0 = savršeno), prosjek po koraku. Niz `busy_` je `alignas(64)` po niti (bez false sharinga).
- CSV: nove kolone `schedule` (npr. `dynamic:64`), `topk_imb`, `orca_imb`; stari redovi: `static:0` za EXP-007*, prazno za serijske.

**Ispravnost:** `test_parallel` sada poredi i `dynamic,16` (4 niti), `dynamic,1` (8 niti) i `guided,64` (4 niti) sa 1 niti: svi hash-ovi identični (disk N = 5000; mape N = 600, smanjeno sa 1500 jer je serijska izgradnja navigacijskih polja dominirala trajanjem testa).

**Parametri:** `antipodal_disk`, N = 20000, k = 10, zagrijavanje 20, mjerenje 21..120, 15 ponavljanja, medijan; 4 i 8 niti; Visoka performansa + punjač. Oznaka `EXP-008`.

**Rezultati (ms/korak, medijan; neravnoteža = max/prosjek):**

| Niti | Raspored | ukupno | top-k | ORCA | neur. top-k | neur. ORCA |
|---:|---|---:|---:|---:|---:|---:|
| 4 | static | 7.04 | 4.28 | 2.49 | 1.07 | 1.16 |
| 4 | static,64 | 7.79 | 4.59 | 2.96 | 1.06 | 1.09 |
| 4 | dynamic,16 | 7.00 | 4.28 | 2.47 | 1.01 | 1.01 |
| 4 | dynamic,64 | 6.70 | 4.21 | 2.18 | 1.01 | 1.01 |
| 4 | **dynamic,256** | **6.53** | 4.17 | 2.13 | 1.03 | 1.03 |
| 4 | guided,16 | 6.57 | 4.14 | 2.20 | 1.04 | 1.10 |
| 4 | guided,64 | 7.35 | 4.53 | 2.57 | 1.04 | 1.09 |
| 4 | guided,256 | 6.76 | 4.19 | 2.34 | 1.04 | 1.11 |
| 8 | static | 5.12 | 3.00 | 1.88 | 1.08 | 1.14 |
| 8 | static,64 | 5.04 | 2.96 | 1.84 | 1.04 | 1.07 |
| 8 | dynamic,16 | 5.13 | 2.96 | 1.93 | 1.02 | 1.03 |
| 8 | **dynamic,64** | **4.97** | 2.94 | 1.79 | 1.03 | 1.03 |
| 8 | dynamic,256 | 6.00 | 3.51 | 2.17 | 1.12 | 1.12 |
| 8 | guided,16 | 5.26 | 3.07 | 1.92 | 1.06 | 1.09 |
| 8 | guided,64 | 5.06 | 2.98 | 1.83 | 1.04 | 1.07 |
| 8 | guided,256 | 5.02 | 2.97 | 1.80 | 1.05 | 1.07 |

**Šum:** raspon min–max po konfiguraciji je velik (npr. 4 niti `static`: 5.30–9.88 ms), a `static` sa 4 niti je ovdje 7.04 ms naspram 6.43 ms u EXP-007 (ista konfiguracija, drugi dan). Razlike u vremenu manje od ~5–10% su unutar šuma. **Neravnoteža je pouzdanija mjera** od apsolutnog vremena, jer je omjer unutar istog koraka i ne zavisi od takta.

**Zapažanja:**
- **Neravnoteža postoji i `dynamic` je uklanja:** ORCA sa `static` 1.14–1.16 (najsporija nit radi ~15% duže od prosjeka), sa `dynamic,16/64` 1.01–1.03. Top-k je i sa `static` skoro ravnomjeran (1.07–1.08).
- **Dobit u vremenu je mala:** 4 niti ORCA 2.49 → 2.13 ms (−15%), ukupno 7.04 → 6.53 ms (−7%); 8 niti ukupno 5.12 → 4.97 ms (−3%, u šumu).
- **Gornja granica dobiti od balansiranja** je očekivano mala: ORCA je ~35% koraka, a ravnoteža može uštedjeti najviše ~1 − 1/1.16 ≈ 14% ORCA-e, tj. ~5% ukupno. **Neravnoteža zato NIJE glavni razlog** što je ubrzanje 2.35x, a ne 4x; ostaju memorija/keš, turbo (niži takt sa više jezgara) i serijska mreža.
- **Prevelik chunk sa više niti:** `dynamic,256` sa 8 niti je najgori (6.00 ms, neravnoteža 1.12): 20000/256 ≈ 78 komada na 8 niti ≈ 10 po niti, pa zadnji komadi ostave niti bez posla. Sa 4 niti (~20 komada po niti) isti chunk je najbolji.
- **`static,64`** (komadi od 64 dijeljeni ukrug) smanjuje neravnotežu sa 8 niti (1.07) jer raspršuje guste dijelove diska na sve niti, bez troška dinamičke dodjele, ali sa 4 niti nije pomogao.
- **`guided`** ne pomaže ORCA-i više od `dynamic` (1.07–1.11): veliki početni komadi zadrže dio neravnoteže.

**Zaključak:** hipoteza djelimično potvrđena. Neravnoteža sa `static` postoji (ORCA ~1.15) i `dynamic` je skoro potpuno uklanja, ali je dobit u vremenu 3–7%, jer neravnoteža čini mali dio gubitka. Kao podrazumijevani raspored usvojen je **`dynamic,64`** (dobar i sa 4 i sa 8 niti, neravnoteža ≤ 1.03, bez rizika prevelikog chunka).

### EXP-008 | 2026-12-14 | Dopuna: `dynamic` sa chunkom manjim od 16 (i5-8350U)

**Pitanje:** u originalnoj matrici najmanji chunk je bio 16. Da li još manji komadi (1, 2, 4, 8) dodatno smanjuju neravnotežu i vrijeme, ili trošak dodjele komada prevlada?

**Parametri:** isti protokol kao original: `antipodal_disk`, N = 20000, k = 10, zagrijavanje 20, mjerenje 21..120, 15 ponavljanja, medijan; 4 i 8 niti; i5-8350U, Visoka performansa + punjač. Oznaka `EXP-008-chunk`. `dynamic,16` i `dynamic,64` su ponovo izmjereni u istom prolazu kao referenca.

**Rezultati (ms/korak, medijan; neravnoteža = max/prosjek):**

| Niti | Raspored | ukupno | top-k | ORCA | neur. top-k | neur. ORCA |
|---:|---|---:|---:|---:|---:|---:|
| 4 | dynamic,1 | 21.27 | 12.00 | 9.05 | 1.002 | 1.002 |
| 4 | dynamic,2 | 12.19 | 7.54 | 4.41 | 1.002 | 1.004 |
| 4 | dynamic,4 | 10.25 | 5.85 | 4.00 | 1.004 | 1.006 |
| 4 | dynamic,8 | 8.65 | 4.93 | 3.45 | 1.005 | 1.007 |
| 4 | dynamic,16 | 7.86 | 4.54 | 2.96 | 1.005 | 1.007 |
| 4 | **dynamic,64** | **6.61** | 4.14 | 2.28 | 1.006 | 1.008 |
| 8 | dynamic,1 | 23.51 | 11.53 | 11.69 | 1.004 | 1.003 |
| 8 | dynamic,2 | 11.83 | 6.02 | 5.33 | 1.008 | 1.008 |
| 8 | dynamic,4 | 7.56 | 4.02 | 3.24 | 1.014 | 1.013 |
| 8 | dynamic,8 | 7.07 | 3.77 | 2.96 | 1.029 | 1.032 |
| 8 | dynamic,16 | 6.29 | 3.44 | 2.57 | 1.041 | 1.040 |
| 8 | **dynamic,64** | **5.93** | 3.38 | 2.29 | 1.038 | 1.036 |

**Zapažanja:**
- **Manji chunk je monotono sporiji.** `dynamic,1` je 3.2x (4 niti) i 4.0x (8 niti) sporiji od `dynamic,64`. Sa 4 niti je čak sporiji od serijskog koda (~15 ms u EXP-007). Razlike su višestruko veće od šuma između ponavljanja, pa je trend pouzdan.
- **Neravnoteža pada, ali to više ništa ne donosi:** sa chunkom 1–2 je ~1.002–1.008, a sa 64 je već ≤ 1.04. Gornja granica dobiti od savršenog balansa je zato ~1–3% ORCA-e, a trošak sitnih komada je višestruko veći.
- **Mogući uzroci troška**: (1) svaka dodjela komada u libgomp je atomsko uzimanje sa zajedničkog brojača. Sa chunkom 1 to je 20000 uzimanja po petlji, dvije petlje po koraku, a sve niti se bore za istu keš liniju. (2) **False sharing na izlaznim nizovima:** agent piše `next_.x/y/vx/vy[i]` i `neighbor_counts_[i]`, pa susjedni indeksi dodijeljeni različitim nitima dijele keš liniju. Komad manji od jedne keš linije elemenata (8–16) to garantuje, što se slaže s naglim skokom ispod chunka 8. (3) Gubi se prostorna lokalnost čitanja (susjedni agenti imaju slične susjede u mreži).

**Zaključak:** chunk manji od 16 ne pomaže. Neravnoteža je sa `dynamic,64` već praktično uklonjena, a sitni komadi dodaju trošak dodjele i (vjerovatno) false sharing, koji brzo nadmaše svaku dobit (do 4x sporije). Potvrđen je izbor **`dynamic,64`** kao podrazumijevanog rasporeda; razuman donji prag chunka je ~16–64.

### EXP-008 | 2026-12-07 | Ponovljena matrica na Ryzen 5 5625U

**Okruženje:** AMD Ryzen 5 5625U with Radeon Graphics, 6 fizičkih jezgara / 12 logičkih niti; GCC 16.2.0, GNU OpenMP 5.2, Release, `-O3 -march=native`, `CROWD_REQUIRE_OPENMP=ON`, bez `CROWD_DIAG`. Zahtijevani brojevi niti: 1, 2, 3, 4, 6, 8, 12; stvarni broj u svim redovima CSV-a jednak je traženom. Postavljeno je `OMP_PROC_BIND=close`, `OMP_PLACES=cores`, a `OMP_NUM_THREADS` je postavljan za svaku konfiguraciju. Libgomp na ovom Windows okruženju ispisuje `Affinity not supported on this configuration`; zato vezivanje niti za jezgra nije potvrđeno i ne treba pretpostaviti da je primijenjeno.

**Metoda:** za svaku konfiguraciju dodatni prvi prolaz je odbačen, zatim je urađeno 5 zabilježenih ponavljanja. Svako ponavljanje ima 20 zagrijavajućih koraka i 100 mjerenih koraka; vrijednosti u tabelama su medijani ukupnog vremena po koraku, a raspon min–max ponavljanja ostaje u `results/bench.csv`. Ispitane su sve kombinacije 3 rasporeda (`static`, `dynamic`, `guided`) × 3 chunka (16, 64, 256) × 7 brojeva niti, zasebno za disk N=20000 i mapu N=460. To je 315 zapisanih redova po scenariju, ukupno 630. CSV za svaki red čuva i min/prosjek/max vremena rada po niti za top-k i ORCA, prosječeno kroz 100 mjerenih koraka, te CPU, jezgra, compiler/build i OMP metapodatke.

**Mapa `maps/vrata.txt`:** pravougaona ASCII mapa 32×20 (`#` zid, `.` slobodna ćelija, `S` i `G` obavezni markeri parsera). Unutrašnji vertikalni zid na x=16 ima otvor od 4 ćelije (redovi 8–11); dodani su i četiri bloka prepreka 2×2. Mapa ima 510 slobodnih ćelija. Benchmark opcija `--cross-flow` koristi postojeći `make_region_scenario`: 230 agenata starta sa svake strane, sa ciljevima na suprotnoj strani, ukupno N=460 (90.2% slobodnih ćelija). Markeri `S/G` ne definišu regione; usmjereni tok je eksplicitno zadat tom opcijom.

**Rezultati – antipodalni disk, N=20000 (medijan ukupno ms/korak):**

| Raspored/chunk | 1 | 2 | 3 | 4 | 6 | 8 | 12 |
|---|---:|---:|---:|---:|---:|---:|---:|
| static,16 | 16.383 | 8.269 | 5.812 | 4.540 | 3.474 | 2.736 | 2.258 |
| static,64 | 15.667 | 8.176 | 5.516 | 4.489 | 3.433 | 2.634 | 2.188 |
| static,256 | 15.760 | 8.148 | 5.539 | 4.594 | 3.292 | 2.708 | 2.506 |
| dynamic,16 | 15.661 | 8.208 | 5.685 | 4.502 | 3.512 | 2.508 | 2.009 |
| **dynamic,64** | 15.779 | **7.948** | 5.480 | **4.286** | **3.070** | **2.399** | **1.949** |
| dynamic,256 | 15.507 | 7.957 | **5.475** | 4.336 | 3.074 | 2.476 | 2.135 |
| guided,16 | 15.473 | 8.018 | 5.574 | 4.262 | 3.104 | 2.415 | 2.014 |
| guided,64 | 15.541 | 8.083 | 5.664 | 4.335 | 3.097 | 2.442 | 2.021 |
| guided,256 | **15.444** | 8.217 | 5.625 | 4.330 | 3.136 | 2.477 | 1.999 |

**Rezultati – uski prolaz, N=460, dvosmjerni tok (medijan ukupno ms/korak):**

| Raspored/chunk | 1 | 2 | 3 | 4 | 6 | 8 | 12 |
|---|---:|---:|---:|---:|---:|---:|---:|
| static,16 | 1.211 | 0.516 | 0.364 | 0.292 | 0.288 | 0.256 | 0.254 |
| static,64 | 1.229 | 0.564 | 0.428 | 0.312 | 0.318 | 0.251 | 0.265 |
| static,256 | 1.253 | 0.538 | 0.572 | 0.562 | 0.596 | 0.595 | 0.612 |
| dynamic,16 | 1.229 | 0.490 | 0.377 | 0.300 | **0.259** | **0.225** | **0.203** |
| dynamic,64 | 1.231 | 0.541 | 0.397 | 0.305 | 0.298 | 0.239 | 0.241 |
| dynamic,256 | 1.214 | 0.535 | 0.520 | 0.522 | 0.576 | 0.561 | 0.580 |
| guided,16 | 1.254 | **0.485** | 0.394 | **0.281** | 0.259 | 0.231 | 0.231 |
| guided,64 | **0.902** | 0.550 | **0.362** | 0.331 | 0.285 | 0.241 | 0.241 |
| guided,256 | 0.921 | 0.523 | 0.531 | 0.557 | 0.605 | 0.589 | 0.594 |

**Neravnoteža i vremena po niti:** kompletne min/prosjek/max vrijednosti top-k i ORCA nalaze se u odgovarajućim kolonama za svih pet ponavljanja svakog od 126 konfiguracija u CSV-u. Za `dynamic,64` na disku, omjer max/prosjek pri 1/4/6/8/12 niti je top-k 1.000/1.010/1.018/1.015/1.159, ORCA 1.000/1.011/1.039/1.068/1.177. Za `dynamic,16` na prolazu, isti omjeri su top-k 1.000/1.003/1.064/1.010/1.064 i ORCA 1.000/1.037/1.052/1.036/1.177. Na 12 niti vrijeme rada po niti postaje vidljivo nejednako, iako ukupno vrijeme i dalje opada.

**Zapažanja i odluka:**
- Na disku `dynamic,64` je najbrži pri 2, 4, 6, 8 i 12 niti; razlike prema najbližoj konfiguraciji su male (npr. 3 niti: 5.480 naspram 5.475 ms), pa je `dynamic,64` zadržan kao opšti zadani raspored. Pri 6→12 niti vrijeme se smanjuje 3.070→1.949 ms (1.58×), ali rezultat nije dokaz da je afinitet uspješno podešen.
- Na mapi se `dynamic,16` najbolje ponaša od 6 do 12 niti; `guided,16` je malo brži pri 2 i 4. Za 12 niti `dynamic,16` daje 0.203 ms, a `dynamic,64` 0.241 ms. Ovo je specifično za mali, gusto popunjen prolaz i nije dovoljno da opravda promjenu globalnog defaulta.
- Chunk 256 je loš izbor za prolaz: sa 12 niti `static,256` traje 0.612 ms, a `dynamic,256` 0.580 ms, naspram 0.203 ms za `dynamic,16`. Premalo velikih komada ostavlja znatno manje posla za raspodjelu.
- U prolazu je prosjek susjeda 10.00, svi agenti dosežu prag `k=10`, a nakon 120 mjerenih koraka još nijedan nije stigao na cilj. To potvrđuje gustu gužvu, ali i znači da ovaj rezultat mjeri zagušen prolaz, ne protok kroz već stabilizovano stanje.
- Vrijeme prolaza je vrlo kratko (oko 0.2–1.3 ms); raspon ponavljanja je relativno veći nego za disk, naročito na 12 niti (0.197–0.262 ms za `dynamic,16`). Zaključke o razlikama od nekoliko procenata treba tretirati kao indikativne.
- Nepotpuni probni rezultati iz dijagnostičkog builda nisu korišteni; svi gore navedeni redovi su ponovljeni u Release buildu bez `CROWD_DIAG`, jer atomska dijagnostika bi mijenjala trošak vruće petlje.

**Provjera:** Release build je uspješan; svih 8 CTest testova prolazi. Smoke pokretanje je potvrdilo učitavanje mape i cross-flow scenarij. Vrijednosti i puni protokol su u `results/bench.csv`; stariji redovi imaju `not_recorded` za historijske metapodatke koji ranije nisu bili prikupljani.

---

## EXP-009 | 2026-12-01 | OpenMP: spajanje faza 2 i 3 u jednu petlju (NEUTRALAN REZULTAT)

**Verzija koda:** grana `openmp`, baseline poređenja EXP-008 (`fd27d1c`). Izmjene: `src/sim.cpp`, `include/sim.hpp`, `src/main.cpp`, `scripts/run_bench.ps1`, `tests/test_parallel.cpp`.

**Hipoteza:** ORCA za agenta `i` treba samo njegovu listu susjeda i `cur_`, a ne rezultate faze 2 drugih agenata, pa se faze 2 i 3 mogu spojiti u jednu petlju. Očekivana dobit: (1) jedna barijera manje po koraku (niti ne čekaju najsporiju nit usred koraka), (2) lista susjeda se koristi odmah dok je u L1 kešu, (3) udaljenosti susjeda idu u mali bafer po niti umjesto u globalni niz 20000 × 10. Procjena unaprijed: umjerena dobit (3–10%), jer globalne liste (~1.6 MB) ionako staju u L3 (6 MB).

**Promjena:**
- Tijelo faze 3 izdvojeno u `Sim::update_agent(i, ids, count, wall_lines, stride)`; koriste ga obje varijante.
- `Sim::set_fused(bool)`: spojena varijanta je jedna `omp for` petlja (`k_nearest` + `update_agent` za istog agenta); odvojena je kao u EXP-008 (dvije petlje + barijera).
- Liste susjeda (`neighbor_ids_`, `neighbor_counts_`) se i u spojenoj varijanti pišu globalno, jer ih koriste benchmark (`avg_nb`), testovi i vizualizator.
- U spojenoj varijanti top-k i ORCA se ne mogu mjeriti odvojeno: `topk_ms = 0`, `orca_ms` = obje faze.
- `crowd_bench --fused`, `run_bench.ps1 -Fused`, CSV kolona `fused` (stari redovi: 0).

**Ispravnost:** `test_parallel` poredi i spojenu varijantu (1 nit `static`, 4 niti `dynamic,64`, 8 niti `dynamic,1`) sa referencom (1 nit, odvojene): svih 30 kombinacija na disku i dvije mape ima isti hash → bit-identično.

**Parametri:** `antipodal_disk`, N = 20000, `dynamic,64`, 15 ponavljanja, medijan; 1, 4 i 8 niti; Visoka performansa + punjač. Varijante mjerene **naizmjenično** (odvojene, spojene) u dva bloka da se izbjegne drift takta. Oznaka `EXP-009` (kolona `fused` razlikuje varijante).

**Rezultati (ukupno ms/korak, medijan po bloku):**

| Niti | odvojene (blok 1 / 2) | spojene (blok 1 / 2) | prosjek odv. | prosjek spoj. | razlika |
|---:|---:|---:|---:|---:|---:|
| 1 | 16.25 / 15.36 | 16.27 / 15.59 | 15.80 | 15.93 | +0.8% |
| 4 | 6.68 / 6.33 | 6.66 / 7.10 | 6.50 | 6.88 | +5.8% |
| 8 | 5.26 / 5.06 | 5.05 / 5.02 | 5.16 | 5.04 | −2.4% |

Razlika istih konfiguracija između blokova je do ~12% (4 niti spojene: 6.66 → 7.10 ms; max pojedinačnog ponavljanja 12.9 ms), dakle veća od razlike između varijanti.

Usput (odvojene faze, `dynamic,64`, isti dan): ubrzanje 2.43x na 4 niti i **3.06x na 8 niti** u odnosu na 1 nit (EXP-007 sa `static`: 2.35x / 2.75x).

**Zašto nema dobiti:**
- **Barijera je postala jeftina** nakon EXP-008: sa `dynamic,64` neravnoteža je ~1.01–1.04, pa niti na barijeri između faza čekaju svega ~1–4% vremena faze. Uklanjanje barijere ne može dati više od toga.
- **Liste susjeda su ionako u kešu:** 20000 × 10 × (4 + 4) B ≈ 1.6 MB staje u L3 (6 MB), pa ponovno čitanje u fazi 3 nije skupo.
- **Sa 1 niti** (nema barijere) razlika je +0.8%, tj. sama promjena redoslijeda rada ne mijenja ništa.

**Zaključak:** hipoteza nije potvrđena: razlika je unutar šuma (−2.4% do +5.8%). Kao podrazumijevane su **zadržane odvojene faze**, jer omogućavaju mjerenje top-k i ORCA posebno; spojena varijanta ostaje kao opcija (`--fused`) i u testu. Ovo potvrđuje zaključak EXP-008: preostali gubitak u ubrzanju nije u sinhronizaciji niti, nego u samoj memoriji/taktu jezgara.

---

## EXP-010 | 2026-12-07 | ORCA bafer linija po niti

**Verzija koda:** `src/sim.cpp`, `include/sim.hpp`, `tests/test_parallel.cpp`. Poredjenje je uradjeno nad istim radnim stablom: baseline vraca raniji bafer `N x stride` i indeksiranje po agentu, a nova verzija koristi `max_threads x stride` i bafer trenutne niti. Ostali kod je isti.

**Hipoteza:** velicina ORCA bafera treba da zavisi od broja niti, a ne broja agenata. Svaka nit moze serijski ponovo koristiti svoj slice za vise agenata, bez promjene rezultata. Ocekivana glavna dobit je manji radni skup memorije; ubrzanje nije garantovano.

**Promjena:**
- `Sim` alocira `lineBufferSize(max_neighbors + broj_segmenata_mape)` linija po maksimalnoj OpenMP ekipi.
- `step()` prosiruje bafer prije paralelne regije ako se maksimalna velicina ekipe povecala nakon konstrukcije `Sim`.
- Svaka nit bira svoj slice jednom po paralelnoj regiji. Ogranicenja ORCA-e se popunjavaju iznova za svakog agenta; LP3 prepisuje scratch prefiks koji koristi.
- `test_parallel` provjerava bit-identicnost na disku, mapama sa zidovima i pri promjeni ekipe sa 1 na 12 niti.

**Metoda:** AMD Ryzen 5 5625U (6 fizickih jezgara, 12 logickih procesora), GCC/GNU 16.2.0, GNU OpenMP 5.2, Release, `-O3 -march=native`, OpenMP obavezan. Napajanje: Balanced, punjac prikljucen. `CROWD_DIAG` je bio iskljucen; izlazi benchmarka nisu imali `DIAG ukupno`. Raspored `dynamic,64`; niti 1, 2, 3, 4, 6, 8, 12. Stvarni broj niti se podudarao sa trazenim. 8 i 12 niti prelaze granicu od 6 fizickih jezgara (SMT).

Za svaku kombinaciju verzije, scenarija i broja niti: 20 zagrijavajucih koraka, 100 mjerenih koraka, 5 mjerenih ponavljanja; prvo cijelo ponavljanje odbaceno. Scenariji: `antipodal_disk`, N=20000; `maps/vrata.txt`, N=460. Vrijeme je medijan ukupnog vremena koraka; zagrade su min/max pet mjerenih ponavljanja. Memorija je Windows `PeakWorkingSet64` tokom procesa (peak working set, MB), ukljucujuci inicijalizaciju i ponavljanja.

Prethodni top-k pre-check (`antipodal_disk`, N=20000, `dynamic,64`):

| Niti | Top-k medijan (ms/korak) | Min-max (ms) |
|---:|---:|---:|
| 1 | 7.487 | 7.475-7.497 |
| 6 | 1.566 | 1.550-1.581 |

Top-k skalira oko 4.78x od 1 do 6 niti. `libgomp` je prijavio `Affinity not supported on this configuration`; `OMP_PROC_BIND=close` i `OMP_PLACES=cores` su postavljeni i zabiljezeni, ali runtime ih nije primijenio. Ovo ogranicava kontrolu pinninga i treba uzeti u obzir pri tumacenju.

**Rezultati:**

| Scenarij | Niti | Prije ukupno ms (medijan; min-max) | Poslije ukupno ms (medijan; min-max) | Promjena | Peak working set prije -> poslije (MB) |
|---|---:|---:|---:|---:|---:|
| Disk N=20000 | 1 | 12.154 (11.835-12.821) | 11.677 (11.570-11.761) | -3.93% | 14.00 -> 7.90 |
| Disk N=20000 | 2 | 6.226 (6.132-6.280) | 6.057 (6.033-6.075) | -2.71% | 14.08 -> 7.98 |
| Disk N=20000 | 3 | 4.550 (4.521-4.737) | 4.408 (4.393-4.431) | -3.12% | 14.12 -> 8.02 |
| Disk N=20000 | 4 | 3.620 (3.587-3.639) | 3.569 (3.549-3.578) | -1.40% | 14.12 -> 8.03 |
| Disk N=20000 | 6 | 2.746 (2.720-2.786) | 2.680 (2.675-2.716) | -2.39% | 14.18 -> 8.06 |
| Disk N=20000 | 8 | 2.363 (2.311-2.443) | 2.293 (2.269-2.316) | -2.96% | 14.20 -> 8.12 |
| Disk N=20000 | 12 | 1.956 (1.893-2.028) | 1.915 (1.885-1.974) | -2.09% | 14.27 -> 8.12 |
| Vrata N=460 | 1 | 0.684 (0.675-0.692) | 0.679 (0.678-0.742) | -0.81% | 7.16 -> 4.70 |
| Vrata N=460 | 2 | 0.410 (0.406-0.414) | 0.408 (0.403-0.411) | -0.51% | 7.29 -> 4.82 |
| Vrata N=460 | 3 | 0.337 (0.329-0.341) | 0.340 (0.324-0.592) | +1.02% | 7.38 -> 4.97 |
| Vrata N=460 | 4 | 0.260 (0.257-0.305) | 0.262 (0.259-0.275) | +0.89% | 7.44 -> 5.00 |
| Vrata N=460 | 6 | 0.279 (0.246-0.631) | 0.261 (0.252-0.270) | -6.45% | 7.54 -> 5.09 |
| Vrata N=460 | 8 | 0.226 (0.220-0.232) | 0.225 (0.218-0.242) | -0.56% | 7.64 -> 5.32 |
| Vrata N=460 | 12 | 0.231 (0.228-0.246) | 0.228 (0.226-0.237) | -1.40% | 7.87 -> 5.52 |

Radni skup je manji za oko 43% na disku (priblizno 6.1 MB) i 30-34% na mapi (priblizno 2.4 MB). Vremenske razlike su male: na disku 1.4-3.9% brze, a na mapi uglavnom unutar oko 1%; rezultat mape sa 6 niti ima veliki outlier u baseline-u. Nema dovoljno dokaza da se tvrdi opste ubrzanje.

**Ispravnost:** svih 8 CTest testova prolazi i u baseline i u novoj verziji; `parallel_bit_identical` prolazi ukljucujuci fiksni EXP-006 hash, zidne mape i rast OpenMP ekipe 1->12. AddressSanitizer nije dostupan u ovom MinGW toolchain-u (`cannot find -lasan`), pa sanitizer provjera nije obavljena.

**Zakljucak / odluka:** zadrzati bafer po niti. Potvrdjena je znacajna usteda memorije bez narusavanja bit-identicnosti; promjenu ne predstavljati kao optimizaciju brzine. Sirovi redovi ponavljanja, fazna vremena i hardverski/OpenMP metapodaci dodani su u `results/bench.csv`.

---

## EXP-011 | 2026-12-07 | Periodicno prostorno preuredjivanje SoA agenata

**Verzija koda:** `src/sim.cpp`, `include/sim.hpp`, `src/main.cpp`, `scripts/run_bench.ps1`, `tests/test_parallel.cpp`.

**Hipoteza:** preuredjivanje agenata po celiji moze poboljsati lokalnost pristupa stanju i susjedima u top-k i ORCA petljama. Dobit zavisi od velicine simulacije i moze biti manja od troska permutacije.

**Promjena:**
- `Sim::set_reorder_interval(K)` i benchmark opcija `--reorder K` / `-ReorderInterval K`; `K=0` iskljucuje preuredjivanje i ostaje zadano ponasanje.
- Nakon svakih K zavrsenih koraka, SoA nizovi oba bafera preuredjuju se prema `Grid::sorted_ids()`.
- Preuredjuju se stabilni originalni ID-evi, ciljevi, indeksi navigacijskih polja, brojevi/udaljenosti/susjedi; indeksi susjeda se remapiraju na novi redoslijed. `Sim::original_id()` omogucava korisnicima i testovima da prate identitet agenta.
- Scratch baferi se pripremaju prije mjerenja. CSV biljezi `reorder_event_ms` (prosjek po dogadjaju) i `reorder_step_ms` (amortizovani trosak po koraku); `total_ms` ukljucuje amortizovani trosak preuredjivanja. `grid_ms` ukljucuje postojecu gradnju mreze koja daje sortirani indeksni niz.

**Ispravnost:** `test_parallel` poredi sortirane simulacije po originalnom ID-u sa serijskom referencom koja koristi isti K, ukljucujuci stanje i liste susjeda poslije svakog koraka. Provjeravaju se K=10, 50 i 200 na disku, te K=10, 50 i 200 na mapi vrata; provjeravaju se i vise brojeva niti i rast ekipe 1->12. Fiksni EXP-006 hash za nesortirani K=0 ostaje nepromijenjen.

**Metoda:** AMD Ryzen 5 5625U, 6 fizickih jezgara / 12 logickih procesora; GCC/GNU 16.2.0, GNU OpenMP 5.2, Release, `-O3 -march=native`, OpenMP ukljucen. `CROWD_DIAG` je iskljucen; nijedan benchmark izlaz nema `DIAG ukupno`. Raspored `dynamic,64`; stvarni broj niti se podudarao sa trazenim. `OMP_PROC_BIND=close` i `OMP_PLACES=cores` su postavljeni, ali libgomp prijavio je `Affinity not supported on this configuration`; pinning nije potvrdjen. 8 i 12 niti koriste SMT iznad 6 fizickih jezgara.

Izmjerene su sve kombinacije N={1000, 5000, 20000}, K={0, 10, 50, 200} i niti={1, 2, 3, 4, 6, 8, 12}: 84 konfiguracione grupe. Svaka grupa ima 5 mjerenih ponavljanja, uz odbacivanje prvog punog prolaza; svaki prolaz ima 20 zagrijavajucih i 250 mjerenih koraka. To daje 420 redova u `results/bench.csv`. Mjerenje od 250 koraka obuhvata 25/5/1 dogadjaj za K=10/50/200.

**Rezultati (medijan ukupno ms/korak; K=0, 10, 50, 200):**

N=1000:

| Niti | K=0 | K=10 | K=50 | K=200 |
|---:|---:|---:|---:|---:|
| 1 | 0.767 | 0.650 | 0.622 | 0.622 |
| 2 | 0.359 | 0.370 | 0.358 | 0.362 |
| 3 | 0.277 | 0.293 | 0.265 | 0.265 |
| 4 | 0.226 | 0.290 | 0.223 | 0.220 |
| 6 | 0.190 | 0.313 | 0.202 | 0.183 |
| 8 | 0.182 | 0.247 | 0.179 | 0.178 |
| 12 | 0.173 | 0.321 | 0.175 | 0.169 |

N=5000:

| Niti | K=0 | K=10 | K=50 | K=200 |
|---:|---:|---:|---:|---:|
| 1 | 3.600 | 3.069 | 3.083 | 3.119 |
| 2 | 1.663 | 1.637 | 1.717 | 1.650 |
| 3 | 1.282 | 1.212 | 1.298 | 1.211 |
| 4 | 1.259 | 1.023 | 1.023 | 0.982 |
| 6 | 1.106 | 0.793 | 0.802 | 0.799 |
| 8 | 0.872 | 0.747 | 0.686 | 0.649 |
| 12 | 0.538 | 0.785 | 0.676 | 0.535 |

N=20000:

| Niti | K=0 | K=10 | K=50 | K=200 |
|---:|---:|---:|---:|---:|
| 1 | 12.452 | 12.235 | 12.204 | 12.969 |
| 2 | 6.478 | 6.390 | 6.384 | 6.436 |
| 3 | 4.657 | 4.624 | 4.621 | 4.653 |
| 4 | 3.898 | 3.715 | 3.684 | 3.703 |
| 6 | 2.949 | 2.798 | 2.765 | 2.765 |
| 8 | 2.529 | 2.408 | 2.369 | 2.353 |
| 12 | 2.194 | 2.011 | 2.001 | 1.959 |

**Trosak permutacije za N=20000 (medijan; dogadjaj ms / amortizovano ms po koraku):**

| K | 1 nit | 6 niti | 12 niti |
|---:|---:|---:|---:|
| 10 | 0.483 / 0.0483 | 0.428 / 0.0428 | 0.405 / 0.0405 |
| 50 | 0.546 / 0.0109 | 0.462 / 0.0092 | 0.554 / 0.0111 |
| 200 | 0.535 / 0.0021 | 0.548 / 0.0022 | 0.579 / 0.0023 |

Pet mjerenih ponavljanja i njihov min/max raspon sacuvani su po konfiguraciji u CSV-u. Rezultati su osjetljivi na velicinu i broj niti: pri N=20000 i 4-12 niti K=10/50/200 uglavnom smanjuju medijan za oko 4.7-10.7%; kod 1-3 niti dobit je mala ili je nema, a K=200 na jednoj niti je 4.2% sporiji. Pri N=1000 K=10 je sporiji za 28.5-86.0% na 4-12 niti. Pri N=5000, K=10 i K=50 na 12 niti imaju medijane 45.9% i 25.6% sporije od K=0; raspon za K=10 je 0.752-1.433 ms naspram 0.535-0.574 ms za K=0. Ovi rasponi, zajedno s nepotvrdjenim pinningom, zahtijevaju oprez u tumacenju.

**Zakljucak / odluka:** implementacija je funkcionalna i bit-identicna kada se serijska i paralelna referenca porede uz isti K, ali hipoteza o opstem ubrzanju nije potvrdjena za sve velicine. K=50 ili K=200 izgledaju korisno za N=20000, dok manji scenariji i pojedine kombinacije niti mogu nazadovati. Zadrzati `K=0` kao zadanu vrijednost; omoguciti ukljucivanje po potrebi i ponoviti kontrolisana mjerenja prije preporuke za produkcijski workload. Build je uspjesan, svih 8 CTest testova prolazi. Sirovi podaci i metapodaci nalaze se u `results/bench.csv`.

---

## EXP-012 | 2026-12-07 | Paralelna gradnja prostorne mreze (bez koristi)

**Polazno mjerenje:** udio serijskog `Grid::build()` racunat je iz pet zadrzanih ponavljanja EXP-012, kao odnos srednjih `grid_ms` i `total_ms` za isti N i broj niti. Vrijednosti za reprezentativne brojeve niti:

| N | 1 nit | 4 niti | 6 niti | 8 niti | 12 niti |
|---:|---:|---:|---:|---:|---:|
| 1000 | 0.6% | 2.5% | 3.2% | 3.4% | 3.6% |
| 5000 | 0.7% | 2.7% | 3.6% | 4.4% | 5.4% |
| 20000 | 1.0% | 3.3% | 4.2% | 5.2% | 6.2% |

Gradnja mreze je mali dio koraka za vecinu konfiguracija, ali raste na oko 5-6% pri vecem N i broju niti. Zato je implementiran opt-in eksperiment; paralelna gradnja nije ukljucena po defaultu.

**Promjena:** `Grid::set_parallel_build(true)` i `Sim::set_parallel_grid_build(true)` ukljucuju EXP-012. `crowd_bench --parallel-grid-build` / `run_bench.ps1 -ParallelGridBuild` bira varijantu; zadano ostaje serijska gradnja. Paralelni put paralelno racuna `cell_of_`, pravi lokalni histogram po niti, racuna prefiksne pomake po celiji i radi scatter. Statički kontinuirani blokovi ulaza i pomaci u redoslijedu niti cuvaju identican red agenata unutar celije. Radni histogram je `max_threads × cell_count` elemenata i alocira se samo kad je opcija ukljucena. CSV dobija kolonu `parallel_grid_build`; raniji redovi imaju vrednost 0.

**Ispravnost:** `test_grid` poredi `cell_start` i `sorted_ids` bajt-po-bajt izmedju serijske i paralelne gradnje za 1, 2, 3, 4, 6, 8 i 12 niti. Za svakog agenta dodatno se porede tacni ID-evi i udaljenosti `k_nearest`. Svi testovi prolaze; stabilan redoslijed je time provjeren direktno, ne samo preko ukupnog hash-a simulacije.

**Metoda:** AMD Ryzen 5 5625U, 6 fizickih jezgara / 12 logickih procesora; GCC/GNU 16.2.0, GNU OpenMP 5.2, Release, `-O3 -march=native`, `CROWD_REQUIRE_OPENMP=ON`. `CROWD_DIAG` iskljucen i nijedan izlaz nema `DIAG ukupno`. Raspored top-k/ORCA `dynamic,64`; niti 1, 2, 3, 4, 6, 8, 12; 8/12 koriste SMT. Postavljeno je `OMP_PROC_BIND=close`, `OMP_PLACES=cores`, a stvarni broj niti se podudarao sa trazenim. Libgomp prijavio je da affinity nije podrzan. Poredjene su serijska i paralelna gradnja na disku za N={1000, 5000, 20000}, 5 mjerenih ponavljanja nakon odbacivanja prvog punog prolaza, 20 zagrijavajucih i 250 mjerenih koraka. Ukupno 42 grupe i 210 redova u `results/bench.csv`.

**Rezultati:** medijani po koraku u ms. `Grid S/P` = samo gradnja mreze, serijska/paralelna; `Ukupno S/P` = cijeli korak; `Δ` = promjena ukupnog vremena paralelne varijante prema serijskoj.

N=1000:

| Niti | Grid S | Grid P | Ukupno S | Ukupno P | Δ |
|---:|---:|---:|---:|---:|---:|
| 1 | 0.0046 | 0.0122 | 0.702 | 0.634 | −9.7% |
| 2 | 0.0051 | 0.1070 | 0.360 | 0.463 | +28.7% |
| 3 | 0.0055 | 0.1519 | 0.277 | 0.433 | +56.6% |
| 4 | 0.0054 | 0.1901 | 0.219 | 0.415 | +89.6% |
| 6 | 0.0061 | 0.2563 | 0.194 | 0.427 | +119.9% |
| 8 | 0.0059 | 0.3455 | 0.172 | 0.508 | +195.7% |
| 12 | 0.0059 | 0.5024 | 0.165 | 0.666 | +304.6% |

N=5000:

| Niti | Grid S | Grid P | Ukupno S | Ukupno P | Δ |
|---:|---:|---:|---:|---:|---:|
| 1 | 0.0214 | 0.0350 | 3.158 | 3.127 | −1.0% |
| 2 | 0.0227 | 0.1037 | 1.649 | 1.721 | +4.4% |
| 3 | 0.0250 | 0.1350 | 1.180 | 1.284 | +8.9% |
| 4 | 0.0262 | 0.1709 | 0.975 | 1.083 | +11.0% |
| 6 | 0.0282 | 0.2650 | 0.783 | 0.939 | +20.1% |
| 8 | 0.0278 | 0.3418 | 0.635 | 0.917 | +44.3% |
| 12 | 0.0289 | 0.5152 | 0.528 | 1.002 | +89.9% |

N=20000:

| Niti | Grid S | Grid P | Ukupno S | Ukupno P | Δ |
|---:|---:|---:|---:|---:|---:|
| 1 | 0.1213 | 0.1487 | 12.339 | 12.334 | 0.0% |
| 2 | 0.1616 | 0.1664 | 6.933 | 6.444 | −7.1% |
| 3 | 0.1119 | 0.1781 | 4.577 | 4.573 | −0.1% |
| 4 | 0.1213 | 0.2104 | 3.843 | 3.768 | −1.9% |
| 6 | 0.1144 | 0.2706 | 2.750 | 2.857 | +3.9% |
| 8 | 0.1195 | 0.3581 | 2.350 | 2.537 | +8.0% |
| 12 | 0.1218 | 0.5453 | 1.968 | 2.294 | +16.5% |

**Zakljucak / odluka:** paralelna varijanta je sporija u samoj fazi `Grid::build()` za svih 21 konfiguracija; na 12 niti je, zavisno od N, oko 4.5-85 puta sporija. Ukupno vrijeme uglavnom raste, dramaticno za manje N i vise niti. Neka mala ukupna smanjenja (npr. N=20000, 2 niti) nisu uvjerljiva jer mjerenja nisu bila uparena, rasponi serijske i paralelne varijante se razlikuju, a mjerena grid faza je i dalje sporija. Dense histogram po niti obradjuje sve celije, ukljucujuci prazne, i uvodi vise barijera; trosak nadmasuje paralelni rad. Zadrzati implementaciju iskljucivo kao eksperimentalni prekidac, ne ukljucivati je u normalne benchmarke ili simulacije. Svih 8 CTest testova prolazi. CSV sadrzi svih 210 redova i hardverske/OMP metapodatke.

---

## EXP-013 | 2026-12-01 | Navigacijska polja grupisana po blokovima ciljeva + paralelna izgradnja; HUD preko mreže

**Verzija koda:** grana `openmp`, baseline EXP-009 (`e8c1113`). Izmjene: `include/navfield.hpp`, `src/navfield.cpp` (prepisano), `src/sim.cpp` (`update_agent` koristi `NavFields::steer`), `include/metrics.hpp` + `src/metrics.cpp` (`pairStats`), `src/viz_main.cpp` (HUD, strelice polja), novi `tests/test_navfield.cpp` (ctest `navfield_blocks`).

**Problem:** `NavFields::build` je pravio jedno polje (Dijkstra preko cijele mape + tri `float` niza veličine mape) za **svaku jedinstvenu ciljnu ćeliju**. Nasumični ciljevi skoro nikad ne dijele ćeliju, pa je broj polja ≈ N:

| Mapa | ćelija | memorija po polju | N = 1000 | N = 10000 |
|---|---:|---:|---|---|
| `*_mini` (200×100) | 20 000 | 0.24 MB | ~240 MB, ~3.4 s | — |
| `raskrsnica` (600×300) | 180 000 | 2.2 MB | ~2.2 GB, ~15 s | **~22 GB**, ~150 s (procjena) |

Vizualizator sa N = 10000 na `raskrsnica` je zato prestajao reagovati (swap), a benchmark na mapi je imao ~15–18 s pripreme po ponavljanju (`stubovi_mini`, N = 4368; vidi EXP-008 „Nije urađeno“). Dodatno je HUD vizualizatora svaki frame računao `overlapCount` i `minPairDistance` brute force, O(N²) (~10⁸ parova za N = 10000).

**Promjena (dvije razine polja):**
- Mapa je podijeljena na blokove 16×16 ćelija (`NavFields::BLOCK`). Slobodne ćelije bloka povezane **unutar** bloka čine *komponentu* (tanak zid može presjeći blok na više komponenti).
- **Globalno polje po komponenti** koja sadrži neki cilj: Dijkstra sa svim ćelijama komponente kao izvorima (cijena 0). Vodi agenta do komponente; dijele ga svi agenti čiji je cilj u njoj. Broj polja zavisi od mape, ne od N (najviše ≈ broj blokova).
- **Lokalno polje po ciljnoj ćeliji**: Dijkstra samo po ćelijama komponente (≤ 256). Unutar komponente vodi tačno do cilja, pa agent ne zapinje za zid koji se završava usred bloka. U ciljnoj ćeliji agent ide pravo na cilj (kao ranije).
- Smjer se čuva kao `int8` (×127) i samo za slobodne ćelije (zid/nedostižno = −128). Bilinearno izglađivanje i penalizacija blizu zida su isti kao ranije.
- **Izgradnja je paralelna** (OpenMP): globalna i lokalna polja su nezavisna, svako se piše u svoj element, `schedule(dynamic,1)` / `(dynamic,16)`, bafer cijena po niti. Rezultat ne zavisi od broja niti.
- HUD: novi `pairStats` (uniformna mreža, O(N)) umjesto `overlapCount` + `minPairDistance`. Brute force verzije su ostale (testovi ih koriste kao referencu).

**Ispravnost:**
- `test_navfield`: kinematička tačka (bez ORCA-e) prati `steer` od nasumičnog starta do cilja: 3400 putanja na `labirint_mini`, `stubovi_mini`, `raskrsnica_mini` i sintetičkoj mapi sa zidom koji se završava usred bloka (start i cilj u istoj komponenti, pravac između njih siječe zid) → 0 neuspjelih. `pairStats` = brute force za N ∈ {0, 1, 2, 50, 3000} i tri gustine.
- `test_parallel` (bit-identičnost 1/2/4/8 niti, svi rasporedi, spojene faze) i dalje prolazi; svih 8 testova prolazi.
- Putanje na mapama **nisu** iste kao prije (agent prati polje bloka, ne polje svoje ćelije), pa raniji rezultati na mapama nisu direktno uporedivi. Mjerenja na disku (EXP-001..009) ovo ne dira.

**Rezultati: priprema (`Sim` konstruktor)** (Uravnoteženo napajanje, jedno pokretanje; staro = `e8c1113`):

| Mapa, N | staro | novo, 1 nit | novo, 8 niti | polja staro → novo | memorija staro → novo |
|---|---:|---:|---:|---:|---:|
| `stubovi_mini`, 1000 | 3.4 s | — | 0.14 s | ~1000 → 90 | ~240 MB → 3.5 MB |
| `stubovi_mini`, 4368 | 18.0 s | 1.41 s | 0.46 s | ~4368 → 91 | ~1.05 GB → 5.1 MB |
| `stubovi_mini`, 17475 | ~1 min (EXP-008) | 2.58 s | 1.06 s | ~17475 → 91 | ~4.2 GB → 11.1 MB |
| `raskrsnica`, 300 | 4.4 s | — | 0.88 s | ~300 → 182 | ~660 MB → 23 MB |
| `raskrsnica`, 10000 | ~150 s / ~22 GB (procjena, nije pokretano) | 5.65 s | 1.95 s | ~10000 → 274 | ~22 GB → 39 MB |

Kod `raskrsnica` sa N = 10000: 1 → 4 → 8 niti = 5.65 → 2.88 → 1.95 s (2.9x na 8 niti).

**Rezultati: ponašanje agenata** (prosječan korak dolaska na cilj, 10000 koraka max; `arrive` program u scratch-u):

| Mapa | N | seed | staro | novo (blok 16) | blok 8 |
|---|---:|---:|---:|---:|---:|
| `labirint_mini` | 100 | 1 / 2 / 3 | 924 / 936 / 977 | 927 / 939 / 981 | 926 / 938 / 979 |
| `lkoridor_mini` | 100 | 1 / 2 / 3 | 313 / 312 / 311 | 318 / 318 / 314 | 315 / 315 / 313 |
| `labirint_mini` | 1000 | 1 / 2 | 1079 / 1446 | 1274 / 1603 | 1281 / 1442 |
| `stubovi_mini` | 1000 | 1 / 2 | 329 / 326 | 336 / 332 | — |

- Bez gužve (N = 100) put je duži za **0.3–2%**: globalno polje vodi do *najbliže* ćelije ciljnog bloka, a ne do samog cilja. Blok 8 smanjuje to na 0.1–1%, ali daje ~4x više polja; zadržan blok 16.
- Sa N = 1000 u lavirintu razlika je veća (+11–18%) ali nedosljedna (blok 8, seed 2 = staro), dakle dominira haotičnost gužve u uskim hodnicima, ne dužina puta. Na `stubovi_mini` +2%.
- Broj agenata koji nikad ne stignu (N = 1000, seed 1–3, `labirint_mini` / `raskrsnica_mini` / `stubovi_mini`, 10000 koraka): staro 2 od 9 pokretanja sa 998/1000 (oba `raskrsnica_mini`), novo 3 od 9 sa 999/1000, 999/1000 i 998/1000. U svim pregledanim slučajevima agent stoji ~3 jedinice od cilja, a ispred njega, uz zid, stoji agent koji je već na svom cilju: ORCA mrtva tačka (željena brzina vodi pravo kroz stacionarnog agenta), ne greška polja (smjer polja pokazuje tačno ka cilju). Javlja se i u staroj verziji; koji agent zapne zavisi od putanja.

**Rezultati: vrijeme koraka.** Samo traženje smjera (mikrobenchmark, 4368 agenata, `stubovi_mini`): staro `NavField::sample` 125–300 ns/agent, novo `NavFields::steer` **54–77 ns/agent** (polja su mala i ostaju u kešu). To je ~0.2 ms po koraku naspram koraka od 10–40 ms, dakle zanemarivo. Cijeli korak (`crowd_bench --map stubovi_mini 4368`, 4 niti, 4 naizmjenična bloka po 5 ponavljanja): staro 13.2 / 12.7 / 11.3 / 10.0 ms, novo 18.6 / 12.8 / 15.4 / 11.8 ms; sa 1 niti staro 41.7 / 39.1, novo 38.5 / 48.6 ms. Razlika je unutar šuma (ista konfiguracija varira do ~30%) i dolazi iz faze ORCA (zidna ograničenja zavise od putanja), ne iz navigacije. **Treba ponoviti po protokolu** (Visoka performansa + punjač, 15 ponavljanja) prije poređenja na mapi.

**Zaključak:** memorija polja više ne raste sa N (22 GB → 39 MB za N = 10000 na `raskrsnica`), priprema je 10–40x brža, a uz to je i paralelizovana. Vizualizator sa 10000 agenata više ne zaglavljuje. Cijena: putevi su do ~2% duži bez gužve. Benchmark i eksperimenti na mapama (EXP-007/008 na mapi) sada su izvodljivi.

### EXP-013 — nova referenca na Intel Core i5-13500H

Mjerenje vremena pripreme i simulacionog koraka ponovljeno je na `13th Gen Intel(R) Core(TM) i5-13500H` (12 fizičkih jezgara / 16 logičkih procesora), GNU 16.2.0, Release, `-O3 -march=native`, OpenMP uključen. Korišteni su `stubovi_mini.txt`, `dynamic:64`, 15 mjerenih ponavljanja nakon odbacivanja prvog punog prolaza, 20 zagrijavajućih i 100 mjerenih koraka. `parallel_grid_build=0`; izgradnja navigacijskih polja ostaje dio inicijalizacije `Sim` i bilježi se u `sim_init_ms`.

| N | Niti | `sim_init_ms` medijan | ukupno ms/korak medijan | min–max ms/korak |
|---:|---:|---:|---:|---:|
| 4.368 | 1 | 395.308 | 15.648 | 15.542–15.785 |
| 4.368 | 4 | 107.086 | 4.158 | 4.103–4.321 |
| 4.368 | 8 | 74.322 | 3.171 | 3.119–3.226 |
| 4.368 | 12 | 61.426 | 2.637 | 2.596–2.883 |
| 17.475 | 1 | 832.632 | 58.591 | 58.100–58.881 |
| 17.475 | 4 | 238.678 | 16.331 | 15.415–16.966 |
| 17.475 | 8 | 161.542 | 12.405 | 12.257–12.500 |
| 17.475 | 12 | 130.758 | 10.135 | 10.086–10.256 |

Za `N=17.475`, prelazak sa 1 na 12 niti smanjuje vrijeme koraka sa 58.591 ms na 10.135 ms, odnosno približno 5.78x ubrzanje. Ovo su nova apsolutna mjerenja za i5-13500H i ne treba ih direktno porediti sa ranijim rezultatima na AMD Ryzen 5 5625U ili drugim CPU-ovima.

Sirovi podaci nalaze se u `results/bench-i5-13500H.csv` i objedinjeni su u `results/bench.csv`. `libgomp` je prijavio `Affinity not supported on this configuration`; zato vezivanje niti na jezgra preko `OMP_PROC_BIND=close` i `OMP_PLACES=cores` nije potvrđeno. Svih 8 CTest testova prolazi nakon ponovljene izgradnje.

---

## EXP-007 ponovljeno + pregled faze 7

### EXP-007: skaliranje na Ryzen 5 5625U

**Metoda:** disk, N=20000, `schedule(static)`, serijska gradnja mreze (`parallel_grid_build=0`), 20 zagrijavajucih i 250 mjerenih koraka, pet mjerenih ponavljanja nakon odbacivanja prvog prolaza. OpenMP build, CROWD_DIAG iskljucen; stvarni broj niti se podudarao sa trazenim. CPU AMD Ryzen 5 5625U (6 fizickih jezgara / 12 logickih procesora), GCC 16.2.0, GNU OpenMP 5.2, Release, `-O3 -march=native`. Postavljeno `OMP_PROC_BIND=close`, `OMP_PLACES=cores`; libgomp javlja da affinity nije podrzan u ovoj konfiguraciji, zato vezivanje niti nije potvrdjeno. Brojevi 8 i 12 koriste SMT.

| Niti | Medijan koraka (ms) | Ubrzanje prema 1 niti | Efikasnost |
|---:|---:|---:|---:|
| 1 | 12.6945 | 1.000x | 100.0% |
| 2 | 6.6644 | 1.905x | 95.2% |
| 3 | 4.7027 | 2.699x | 90.0% |
| 4 | 3.8456 | 3.301x | 82.5% |
| 6 | 2.8746 | 4.416x | 73.6% |
| 8 | 2.5765 | 4.927x | 61.6% |
| 12 | 2.2415 | 5.663x | 47.2% |

Sa 6 na 12 niti vrijeme je smanjeno za 22.0% (1.282x ubrzanje), ali dodatne niti rade preko SMT-a. Ovo je novo mjerenje na drugom CPU-u; apsolutna vremena se ne porede direktno sa starim rezultatima i5-8350U. Sirovi redovi i metapodaci su pod oznakom `EXP-007-repeat-static-N20000` u `results/bench.csv`.

### Ponovna upotreba wall ORCA scratch bafera

**Hipoteza:** ukloniti alokaciju `std::vector<Line>` po niti iz svakog `Sim::step()` poziva na mapama, tako da svaka nit dobije trajni scratch segment. Kapacitet se alocira po broju niti i segmenata, a raste izvan paralelne regije ako se tim poveca.

**Metoda:** A/B buildovi sa istim izvorom osim lifecycle-a wall scratch bafera; `labirint_mini` N=600 i `vrata` N=460, `dynamic,64`, niti 1/6/12, 20 warmup i 250 mjerenih koraka, pet ponavljanja po varijanti nakon odbacivanja prvog prolaza. Redoslijed varijanti je mijenjan izmedju konfiguracija. CROWD_DIAG iskljucen, bez `DIAG ukupno`; stvarni broj niti odgovarao je trazenom. Tabela daje medijan `total_ms` po koraku i raspon pet ponavljanja.

| Mapa / niti | Prije: medijan (min-max) ms | Poslije: medijan (min-max) ms | Promjena medijana |
|---|---:|---:|---:|
| `labirint_mini`, 1 | 3.7587 (3.6182-5.0088) | 3.6062 (3.5695-5.5134) | -4.1% |
| `labirint_mini`, 6 | 1.3608 (1.1949-1.4990) | 0.9228 (0.9032-1.1579) | -32.2% |
| `labirint_mini`, 12 | 1.2598 (1.0630-1.2742) | 1.2234 (0.9754-1.6441) | -2.9% |
| `vrata`, 1 | 1.2732 (1.2015-1.2776) | 0.9795 (0.9523-1.3397) | -23.1% |
| `vrata`, 6 | 0.4103 (0.3749-0.4702) | 0.3881 (0.3833-0.4043) | -5.4% |
| `vrata`, 12 | 0.3454 (0.3313-0.4682) | 0.3296 (0.3190-0.3432) | -4.6% |

**Zakljucak / odluka:** medijani su bili nizi u svih sest konfiguracija, ali rasponi su siroki i mjerenja drugih faza (grid/top-k) su se takodje pomjerala. Zato se ne tvrdi da je prikazana promjena uzrocnim, stabilnim ubrzanjem; korist je moguca, ali nije precizno kvantifikovana. Zadrzana je izmjena kao niskorizicno uklanjanje ponavljanih alokacija: izlazni hash svih mapa ostao je tacno isti prije i poslije, a postojeci `test_parallel` provjerava i promjenu tima nakon konstrukcije simulacije. Svi A/B redovi su sacuvani u CSV-u pod `EXP-007-wallalloc-paired-*`; prva, neuparena serija `EXP-007-wallalloc-before/after-*` pokazuje vremenski pomak i nije koriscena za zakljucak.

### Pregled ostalih kandidata

- False sharing: `ThreadBusy` je vec poravnat na 64 B; agenti se upisuju u kontinuirane chunkove, pa nisu uvedene padding izmjene bez mjerljivog dokaza.
- `std::vector<float> d2(k)` u fused EXP-009 putanji ostaje neizmijenjen: fused rezim nije zadani, a posebna mjerna osnova za ovu alokaciju nije napravljena.
- Spajanje kolinearnih segmenata u `src/map.cpp` je prototipno testirano i odmah uklonjeno. Geometrija zida ostaje ista, ali se broj/redoslijed ORCA ogranicenja mijenja i simulacijski hash na `stubovi_mini` i `labirint_mini` nije odgovarao ranijem hash-u. Zbog zahtjeva za bit-identicnoscu TODO ostaje otvoren; nisu objavljeni benchmark rezultati za tu izmjenu.

**Provjera:** Release OpenMP build uspjesan; svih 8 CTest testova prolazi. Izlaz `test_parallel` nakon konacnih izmjena identican je izlazu prije faze 7 za disk, sortirane scenarije i mape.


---

## EXP-014 | 2026-12-08 | SIMD filter zidova (SoA segmenti + `#pragma omp simd`)

**Verzija koda:** grana `openmp-simd` (iz `openmp-dodatno`, `8b25a59`). Izmjene: `include/sim.hpp`, `src/sim.cpp` (`collect_wall_lines`, `collect_wall_lines_simd`, SoA `walls_`), `src/main.cpp` (`--simd-walls`), `scripts/run_bench.ps1` (`-SimdWalls`), `tests/test_parallel.cpp`, `CMakeLists.txt` (`-fopenmp-simd`). Prekidač je podrazumijevano **isključen**, pa baseline ostaje isti kod.

**Problem:** u fazi 3 svaki agent prolazi kroz **sve** segmente mape (najbliža tačka segmenta + provjera dometa). Mape imaju mnogo segmenata (`vrata` 156, `raskrsnica_mini` 494, `stubovi_mini` 1420, `labirint_mini` 1696, `labirint` 6054), pa je to N × S operacija po koraku. Stara petlja se ne vektorizira (`-fopt-info-vec-missed`: *unsupported control flow*): `if (edgeLengthSq > 1e-12)`, `std::clamp` i uslovni upis linije su grananja, a segmenti su AoS (`Segment{a, b}`).

**Hipoteza:** filter je čista aritmetika s nezavisnim iteracijama. Ako se razdvoji od pravljenja ORCA linija i segmenti spreme kao SoA, AVX2 obrađuje 8 segmenata po instrukciji, pa bi ORCA na mapama trebala biti nekoliko puta brža. Rezultat treba ostati bit-identičan.

**Promjena:**
- `walls_` (SoA): `ax, ay, ex, ey, len2` (edge = b − a, len2 = |edge|²), računa se jednom u konstruktoru, istim izrazima kao u staroj petlji.
- Filter u blokovima po 64 segmenta: (1) `#pragma omp simd` petlja računa d² do najbliže tačke u bafer na steku (`alignas(64) float d2[64]`); (2) skalarna petlja pravi `makeWallOrcaLine` samo za segmente u dometu, istim redom kao ranije.
- Da bi GCC vektorizirao: `std::clamp` je zapisan kao `std::min(std::max(t, 0), 1)` (ista semantika za ne-NaN; postaje `vmaxps`/`vminps`). Uslov `len2 > 1e-12 ? t : 0` je izbačen iz petlje: uz podrazumijevani `-ftrapping-math` GCC ga ne pretvara u masku. Degenerisani segment se zato u SoA zapisuje kao `edge = 0`, `len2 = 1`, pa je `t = ±0` i najbliža tačka je `a`, bit-identično staroj grani `t = 0`.
- Provjereno sa `-fopt-info-vec`: `loop vectorized using 32 byte vectors`.

**Ispravnost:** `test_parallel` ima nove konfiguracije sa SIMD-om (1 nit static, 4 niti dynamic,64, 8 niti dynamic,1 + spojene faze) za disk, sortirani disk i sve tri mape. Svih 30 SIMD redova daje isti hash kao skalarni kod (uključujući EXP-006 golden hash na disku). Svih 8 CTest testova prolazi.

**Parametri:** i5-8350U (4 jezgra / 8 niti), punjač priključen, GCC 16.2.0, Release `-O3 -march=native`; `dynamic,64`, zagrijavanje 20, mjerenje 21..120, 5 ponavljanja + 1 odbačeno, **dva kruga ABBA** (off, on, on, off), dakle 10 vrijednosti po varijanti; medijan. Oznake `EXP-014-off` / `EXP-014-on` u `results/bench.csv`.

**Rezultati (ms/korak, medijan od 10):**

| Mapa, N | Niti | ORCA off → on | ukupno off → on | promjena ukupno |
|---|---:|---:|---:|---:|
| `labirint_mini`, 600 | 1 | 5.440 → 1.561 | 5.722 → 1.803 | **−68.5%** (3.17x) |
| `labirint_mini`, 600 | 4 | 2.264 → 0.735 | 2.488 → 0.931 | −62.6% |
| `labirint_mini`, 600 | 8 | 2.066 → 0.752 | 2.281 → 0.971 | −57.4% |
| `stubovi_mini`, 600 | 1 | 3.826 → 1.252 | 4.056 → 1.482 | **−63.5%** (2.74x) |
| `stubovi_mini`, 600 | 4 | 1.821 → 0.624 | 2.033 → 0.821 | −59.6% |
| `stubovi_mini`, 600 | 8 | 1.731 → 0.637 | 1.939 → 0.852 | −56.0% |
| `vrata`, 460 | 1 | 0.833 → 0.622 | 1.148 → 0.952 | −17.1% |
| `vrata`, 460 | 4 | 0.431 → 0.297 | 0.641 → 0.486 | −24.2% |
| `vrata`, 460 | 8 | 0.365 → 0.303 | 0.558 → 0.505 | −9.6% |

Rasponi se ne preklapaju ni u jednoj konfiguraciji `labirint_mini`/`stubovi_mini` (npr. `labirint_mini`, 1 nit: off 5.40–6.71, on 1.68–2.52 ms). Top-k se ne mijenja (razlike ±10% su šum).

**Zapažanja:**
- **Antipodalni disk nije mjeren namjerno:** nema mape (`map_ == nullptr`), a filter zidova je unutar `if (map_)` u `update_agent`, pa se na disku nijedna od dvije verzije ne izvršava i prekidač ne mijenja izvršeni kod. Bit-identičnost na disku je ipak provjerena u `test_parallel` (EXP-006 golden hash), a disk je mjeren u EXP-015.
- Dobitak raste s brojem segmenata: `vrata` (156) ~1.2x, `stubovi_mini` (1420) 2.7x, `labirint_mini` (1696) 3.2x. Na velikim mapama (`labirint` 6054) očekuje se još više.
- Petlja po zidovima je na mini mapama bila **većina** ORCA vremena: nakon SIMD-a ORCA sa 1 niti pada sa 5.4 na 1.6 ms.
- Ubrzanje od niti je sada manje (labirint, 1 → 4 niti: 2.30x → 1.94x): računski dio koji se dobro dijelio među nitima se smanjio, pa veći udio imaju barijere, top-k i memorija.
- Algoritamski je i dalje O(N × S). Sljedeći korak bi bila prostorna struktura za segmente (mreža zidova), pa SIMD samo nad segmentima u blizini.

**Zaključak:** jasna dobit, 2.7–3.2x na `stubovi_mini`/`labirint_mini` sa 1 niti i 2.3–2.5x sa 4–8 niti, bit-identično. Preporuka: uključiti kao podrazumijevano.

---

## EXP-015 | 2026-12-08 | SIMD računanje d² u `k_nearest` (BEZ KORISTI)

**Verzija koda:** grana `openmp-simd`, ista kao EXP-014. Izmjene: `include/grid.hpp` (`k_nearest_impl<Simd>`, `set_simd_knn`), `include/sim.hpp` (`set_simd_knn`), `src/main.cpp` (`--simd-knn`), `scripts/run_bench.ps1` (`-SimdKnn`). Podrazumijevano isključeno.

**Hipoteza:** kandidati jedne ćelije su uzastopni u `sx_`/`sy_`, pa se d² za sve njih može izračunati SIMD petljom, a samo umetanje u top-k ostaje serijsko. Očekivanje je bilo malo ubrzanje top-k faze.

**Promjena:** po ćeliji, u blokovima po 32: (1) `#pragma omp simd` računa `dd[j] = dx*dx + dy*dy` u bafer na steku; (2) serijska petlja radi isti prag/umetanje kao ranije (zajednička lambda `consider`). Ista formula → isti d² → bit-identično. GCC: `loop vectorized using 32 byte vectors`.

**Ispravnost:** isti `test_parallel` SIMD redovi kao EXP-014 (testirani zajedno), svi hash-ovi identični.

**Parametri:** kao EXP-014, `antipodal_disk`, N = 5000 i 20000, 1/4/8 niti, ABBA, 10 vrijednosti po varijanti. Oznake `EXP-015-off` / `EXP-015-on`.

**Rezultati (ms/korak, medijan od 10):**

| N | Niti | top-k off → on | ukupno off → on |
|---:|---:|---:|---:|
| 5000 | 1 | 3.173 → 3.673 (+15.8%) | 4.902 → 5.519 |
| 5000 | 4 | 1.510 → 1.380 (−8.6%) | 2.743 → 2.195 |
| 5000 | 8 | 1.131 → 1.102 (−2.6%) | 2.097 → 1.915 |
| 20000 | 1 | 11.717 → 14.872 (+26.9%) | 17.828 → 21.979 |
| 20000 | 4 | 4.580 → 5.268 (+15.0%) | 7.466 → 8.199 |
| 20000 | 8 | 3.272 → 4.028 (+23.1%) | 5.759 → 6.835 |

**Zapažanja:**
- Šum je velik: ORCA faza, koju ovaj prekidač uopšte ne dira, mijenja se između varijanti za −32% do +16%. Ipak je top-k pri N = 20000 sporiji u sve tri konfiguracije niti (+15% do +27%), a za N = 5000 rezultat je miješan.
- Zašto nema dobiti: ćelije su male (`CROWD_SUBDIV = 3`, ćelija = R/3), pa ćelija ima tipično 1–5 kandidata. SIMD petlja tada radi uglavnom epilog (maskirani/skalarni ostatak), a dodatni prolaz kroz bafer `dd` i odvojena serijska petlja koštaju više od uštede. Stara petlja računa d² i odmah ga poredi s pragom (`d2 > thr → continue`), što je već jeftino i dobro predvidivo.
- Top-k je ograničen memorijom (latencija čitanja ćelija, vidi EXP-007, hyperthreading), a ne aritmetikom, pa SIMD nad aritmetikom ne pogađa usko grlo.

**Zaključak:** bez koristi, vjerovatno blago sporije. Ostaje isključeno (`--simd-knn` samo za poređenje). SIMD bi imao smisla samo s krupnijim ćelijama (`CROWD_SUBDIV = 1`) ili vektorizacijom preko cijelog reda ćelija, ali tada se gubi odsijecanje ćelija iz EXP-006.
