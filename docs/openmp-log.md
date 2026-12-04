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

## EXP-013 | 2026-12-01 | Navigacijska polja grupisana po blokovima ciljeva + paralelna izgradnja; HUD preko mreže

(Brojevi EXP-010 do EXP-012 su rezervisani u `plan-paralelizacija.md`.)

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

