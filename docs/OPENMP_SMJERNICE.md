# OpenMP smjernice – pregled foldera i vodič za paralelizaciju "Crowd navigation"

Ovaj dokument sažima sve što je prikazano u folderu `OpenMP` (18 primjera u `src/openmp_examples.h`)
i pretvara to u praktične smjernice za paralelizaciju simulacije kretanja masa (crowd navigation).
Na kraju se nalazi gotov **prompt** koji se može koristiti pri radu sa AI asistentom.

---

## 1. Struktura foldera

| Fajl | Sadržaj |
|---|---|
| `CMakeLists.txt` | Build konfiguracija: C++17, zahtijeva g++ ili clang++ (ne MSVC frontend), OpenMP ≥ 4.5. Na Windowsu sa Clangom ručno traži `libomp.lib`, linkuje sa `lld` i kopira potrebne DLL-ove (`libomp.dll`, `libgomp-1.dll`, ...) pored izvršnog fajla. |
| `src/main.cpp` | Samo poziva `example01()` … `example18()` redom. |
| `src/openmp_examples.h` | Pomoćni alati (mjerenje vremena, provjera rezultata, čuvanje OpenMP stanja) + 18 primjera. |

### Kako kompajlirati vlastiti projekat na isti način
```cmake
find_package(OpenMP 4.5 REQUIRED COMPONENTS CXX)
target_link_libraries(MojProjekat PRIVATE OpenMP::OpenMP_CXX)
```
Ručno: `g++ -O2 -fopenmp main.cpp` (ili `clang++ -fopenmp ...`). Uvijek mjeriti sa uključenom optimizacijom (`-O2`/`-O3`, Release build).

U kodu je zaštita da se ne zaboravi `-fopenmp`:
```cpp
#ifndef _OPENMP
#error OpenMP mora biti ukljucen
#endif
```

---

## 2. Pomoćna infrastruktura (vrijedi je preuzeti u svoj projekat)

| Alat | Šta radi | Zašto je koristan |
|---|---|---|
| `configureThreads()` | `omp_set_dynamic(0)` (isključuje automatsko mijenjanje broja niti) i postavlja broj niti na `min(16, omp_get_max_threads())` ako `OMP_NUM_THREADS` nije zadan. | Ponovljiva mjerenja. |
| `require(cond, msg)` | Prekida program ako uslov nije ispunjen. | Svaka paralelna verzija se **uvijek provjerava** naspram sekvencijalne. |
| `near(a, b, tol)` | Relativno poređenje `double` vrijednosti. | Paralelne redukcije mijenjaju redoslijed sabiranja → mala odstupanja u floating-point rezultatima su normalna. |
| `measureMedianBatch / measureMedian` | Ponavlja funkciju dok batch ne traje ≥ 0.2 s, mjeri više puta i vraća **medijan** vremena po pozivu (`steady_clock`). | Pouzdano mjerenje i kratkih funkcija; medijan otporan na šum. |
| `verifyValues(actual, reference)` | Poredi dva vektora element po element. | Automatska verifikacija. |
| `gigaFlops(ops, s)` | Računa GFLOPS. | Poređenje efikasnosti varijanti. |
| `ExampleContext` (RAII) | Na početku pamti broj niti, dynamic, max active levels, schedule; na kraju ih vraća. | Jedan eksperiment ne "kvari" postavke drugog. |

**Pravilo iz foldera:** za svaku paralelizaciju postoji (1) sekvencijalna referenca, (2) paralelna verzija, (3) provjera ispravnosti, (4) mjerenje medijana vremena, (5) ubrzanje = `T_seq / T_par` i efikasnost = `ubrzanje / broj_niti`.

---

## 3. Pregled primjera i koncepata

### Primjer 1 – Uvod (`parallel for`, data-sharing klauzule)
```cpp
#pragma omp parallel for default(none) shared(input, parallel) firstprivate(size)
for (int i = 0; i < size; ++i) parallel[i] = 2 * input[i] + 1;
```
- `parallel for` – formira tim niti i dijeli iteracije petlje.
- Iteracije su **nezavisne** jer svaka piše u svoj element → nema data race.
- `default(none)` – prisiljava eksplicitno navođenje svake varijable (preporučeno: kompajler javlja ako nešto zaboravite).
- `shared` – sve niti dijele istu memoriju; `firstprivate` – svaka nit dobija kopiju inicijalizovanu početnom vrijednošću.

### Primjer 2 – OpenMP okruženje
- `omp_get_num_procs()` – logički procesori; `omp_get_max_threads()` – max niti za sljedeću regiju;
  `omp_get_num_threads()` – stvarni broj niti u timu (pozvati **unutar** regije).
- `omp_get_wtime()` / `omp_get_wtick()` – OpenMP sat i njegova rezolucija.
- `#pragma omp single` – blok izvršava jedna nit, **implicitna barijera na kraju**.

### Primjer 3 – Paralelna regija
- `#pragma omp parallel` – svaka nit izvršava cijeli blok.
- `omp_get_thread_num()` – ID niti (0 … n-1); koristi se za indeksiranje per-thread podataka.
- Ispis unutar regije ima nepredvidiv redoslijed → ispisivati **nakon** regije.

### Primjer 4 – Raspodjela petlje (ručno vs. `omp for`)
- Ručna podjela: `begin = size*id/count`, `end = size*(id+1)/count`.
- `#pragma omp for` unutar postojeće `parallel` regije radi isto automatski.
- Ručna podjela je korisna kada treba kontrolisati koja nit dobija koji kontinuirani blok podataka.

### Primjer 5 – Opseg podataka (data scoping)
- `private(x)` – zasebna, **neinicijalizovana** kopija po niti.
- `firstprivate(x)` – zasebna kopija inicijalizovana originalom.
- `lastprivate(x)` – nakon petlje original dobija vrijednost iz **posljednje logičke iteracije**.
- Izvorne varijable (`original`, `temporary`) ostaju nepromijenjene nakon regije.
- `schedule(dynamic, 1)` – prvi susret sa rasporedima.

### Primjer 6 – Redukcija
- `atomic update` – ispravno, ali sve niti udaraju u istu memorijsku lokaciju → sporo.
- `reduction(+:sum, dot)` – svaka nit ima privatnu parcijalnu sumu, spajaju se na kraju → brzo i ispravno.
- **Neispravna verzija:** `shared(wrongSum)` i `wrongSum += a[i]` → **data race** (read-modify-write nije atomski).

### Primjer 7 – Sinhronizacija
- `atomic` – štiti jednu jednostavnu operaciju (`++x`, `x += y`).
- `critical(ime)` – štiti cijeli blok; samo jedna nit istovremeno (imenovane sekcije su nezavisne).
- `nowait` – uklanja implicitnu barijeru na kraju `omp for`.
- `barrier` – sve niti čekaju; ovdje neophodno jer druga petlja čita **susjedne** elemente (`a[i+1]`) koje je možda pisala druga nit.

### Primjer 8 – Rasporedi iteracija (schedule)
- `static` – iteracije unaprijed podijeljene; najmanji overhead, idealno za ujednačen posao.
- `dynamic, chunk` – niti uzimaju nove komade kad završe; za **neujednačen** posao (npr. provjera prostih brojeva – veći brojevi su skuplji).
- `guided, chunk` – dinamički, komadi se postepeno smanjuju.
- `schedule(runtime)` + `omp_set_schedule(...)` ili env `OMP_SCHEDULE` – raspored se bira bez rekompajliranja (super za eksperimente).

### Primjer 9 – `single` i `sections`
- `single` za inicijalizaciju zajedničkih podataka (sa implicitnom barijerom).
- `sections` / `section` – različiti, nezavisni blokovi koda izvršavaju različite niti (task paralelizam sa fiksnim brojem poslova).

### Primjer 10 – Petlje i ugniježdene regije
- Jedna `parallel` regija sa više uzastopnih `omp for` petlji (izbjegava ponovno stvaranje tima).
- `collapse(2)` – spaja dvije ugniježdene petlje u jedan prostor iteracija; korisno kada vanjska petlja ima **malo** iteracija (ovdje `rows = 3`).
- Ugniježđene paralelne regije: `omp_set_max_active_levels(1)` → unutrašnja regija se serijalizuje (1 nit). Ugniježđeni paralelizam je obično loša ideja.
- `num_threads(n)` – broj niti za konkretnu regiju.

### Primjer 11 – Zadaci (tasks) i merge sort
- `task` – jedinica posla koju može izvršiti bilo koja nit tima.
- Obrazac: `parallel` → `single` (jedna nit kreira zadatke) → ostale niti ih izvršavaju.
- `taskwait` – čeka direktnu djecu; `taskgroup` – čeka sve zadatke kreirane unutar grupe.
- **Cutoff** (2048): mali podproblemi se rješavaju sekvencijalno – inače overhead zadataka pojede dobit.
- Rekurzija + zadaci = prirodan način za stabla, quad-tree, divide-and-conquer.

### Primjer 12 – Zavisnosti zadataka
- `depend(out: a[0:n])`, `depend(in: ...)`, `depend(inout: ...)` – graf zavisnosti između zadataka na osnovu memorijskih opsega.
- Nezavisni zadaci (popunjavanje `a` i `b`) idu paralelno, zavisni čekaju.
- Korisno za **pipeline** faza simulacije koje dijelom mogu ići paralelno.

### Primjer 13 – SIMD
- `#pragma omp simd reduction(+:s)` – vektorizacija unutar jedne niti (ne stvara niti).
- `parallel for simd` – niti + SIMD istovremeno.
- SIMD voli kontinuiranu memoriju i jednostavne petlje bez grananja (→ Structure of Arrays).

### Primjer 14 – Mjerenje performansi (skaliranje)
- Mjeri se za N = 1 000 i N = 1 000 000 sa 1, 2, 4, 8, … niti.
- Za **mali N** paralelizacija se ne isplati (overhead formiranja tima > posao).
- Tabela: tražene niti, stvarne niti, vrijeme, ubrzanje, efikasnost.

### Primjer 15 – Memorija i false sharing
- Obilazak matrice **po redovima** (uzastopne adrese) je mnogo brži od obilaska **po kolonama** (veliki skokovi kroz memoriju) – razlika raste sa N kad podaci izađu iz keša.
- **False sharing**: brojači različitih niti u istoj liniji keša (64 B) → linija se stalno poništava između jezgri.
  Rješenje: `struct alignas(64) PaddedCounter { ... };` ili, još bolje, lokalna varijabla pa jedan upis na kraju.
- `omp_get_proc_bind()`, `omp_get_num_places()` – vezivanje niti za jezgre (`OMP_PROC_BIND`, `OMP_PLACES`).

### Primjer 16 – Množenje matrica
- `ijk` sekvencijalno → `omp for` po redovima → `collapse(2)` → `ikj` redoslijed (bolja lokalnost) → `ikj` + `omp simd`.
- Pouka: **promjena redoslijeda petlji / pristupa memoriji često donosi više nego dodavanje niti**; najbolje je kombinovati lokalnost + niti + SIMD.
- Svaka nit piše u svoje redove izlaza → nema potrebe za atomic.

### Primjer 17 – Jacobi metoda (iterativni solver) – **najvažniji obrazac za simulacije**
- Dva vektora: `previous` (stara iteracija, samo se čita) i `next` (nova, samo se piše) → **double buffering**, svi redovi nezavisni. Na kraju iteracije `previous.swap(next)` (bez kopiranja).
- Četiri varijante:
  1. `seq` – sekvencijalno.
  2. `omp_for_po_iteraciji` – nova `parallel for` regija u svakoj iteraciji (overhead stvaranja/buđenja tima svaki put).
  3. `omp_jedan_tim` – **perzistentni tim**: jedna `parallel` regija oko cijele `while` petlje; unutra `omp for`, `single` za swap/brojač/provjeru konvergencije; zastavica `finished` vidljiva svima nakon implicitne barijere `single`.
  4. `omp_jedan_tim_fused` – računanje i redukcija norme **spojeni u jednu petlju** (manje barijera, manje prolazaka kroz memoriju).
- Svaka barijera košta – spajanje petlji (fusion) i perzistentni tim smanjuju sinhronizaciju.

### Primjer 18 – SpMV (rijetka matrica u CSR formatu)
- CSR: `rowStart`, `column`, `value` (+ pomoćni `rowIndex`).
- Varijante:
  - `omp_static` – po redovima, statički; dobro kad su redovi ujednačeni.
  - `omp_rucno` – ručna podjela na kontinuirane intervale.
  - `omp_dynamic` (`schedule(dynamic,16)`) – kada su redovi **neuravnoteženi** (prva 1/16 redova ima ~16× više elemenata).
  - `omp_atomic` – raspodjela po elementima, upis u `y[row]` sa `atomic` (više niti piše u isti red) → ispravno ali sporo.
  - `omp_thread_local` – svaka nit akumulira u **svoj dio scratch niza** (`scratch[tid*rows + row]`), pa se u drugoj `omp for` petlji parcijalni rezultati saberu. Bez atomic-a, ali troši `threads × rows` memorije.
- Pouka: **raspodjela po izlazu (owner computes)** je najčistija; ako to nije moguće, koristiti thread-local akumulaciju + redukciju umjesto atomic-a.

---

## 4. Brzi podsjetnik (cheat sheet)

| Potreba | Konstrukcija |
|---|---|
| Nezavisna petlja | `#pragma omp parallel for default(none) shared(...) firstprivate(...)` |
| Suma / min / max | `reduction(+:x)`, `reduction(min:x)`, `reduction(max:x)` |
| Neujednačen posao po iteraciji | `schedule(dynamic, chunk)` ili `schedule(guided, chunk)` |
| Eksperimentisanje sa rasporedom | `schedule(runtime)` + `OMP_SCHEDULE="dynamic,32"` |
| Više faza po koraku simulacije | jedna `parallel` regija, više `omp for` unutar nje |
| Nešto mora uraditi samo jedna nit | `single` (ima barijeru) / `masked`/`master` (nema barijeru) |
| Kratka zaštićena operacija | `atomic update` |
| Duži zaštićeni blok | `critical(ime)` – izbjegavati u vrućim petljama |
| Ukloniti nepotrebnu barijeru | `nowait` (samo ako sljedeća faza ne čita tuđe rezultate!) |
| Dvije male ugniježđene petlje | `collapse(2)` |
| Rekurzija / stablo / nepravilan posao | `task` + `taskwait`/`taskgroup` + cutoff |
| Faze sa zavisnostima | `task depend(in/out/inout: ...)` |
| Vektorizacija unutrašnje petlje | `#pragma omp simd` / `parallel for simd` |
| Per-thread brojači | lokalne varijable ili `alignas(64)` struct |

### Najčešće greške
1. **Data race** – više niti piše u istu varijablu bez `reduction`/`atomic`/`critical`.
2. Čitanje podataka koje u istom koraku mijenja druga nit (riješiti double bufferingom ili barijerom).
3. `nowait` tamo gdje je barijera potrebna.
4. `private` varijabla korištena prije inicijalizacije.
5. `atomic`/`critical` u najtoplijoj petlji → serijalizacija.
6. False sharing na per-thread nizovima.
7. Paralelizacija premalih petlji (overhead > korist).
8. Stvaranje nove paralelne regije u svakom malom koraku umjesto perzistentnog tima.
9. Ugniježđeni `parallel` bez potrebe.
10. Mjerenje u Debug buildu ili bez ponavljanja/medijana.

---

## 5. Primjena na "Crowd navigation"

Tipičan korak simulacije (po vremenskom koraku `dt`):
1. (Re)izgradnja prostorne strukture (uniformni grid / cell list, k-d stablo, quad-tree).
2. Pretraga susjeda za svakog agenta.
3. Računanje željene brzine (cilj, flow field, putanja – A*, Dijkstra).
4. Izbjegavanje sudara / socijalne sile (Social Force, RVO/ORCA, …) sa susjedima i preprekama.
5. Integracija: nova brzina i pozicija.
6. Provjere (stigao na cilj, statistike, ispis/render).

### 5.1 Mapiranje koncepata iz foldera na korake simulacije

| Korak | Obrazac iz foldera | Preporuka |
|---|---|---|
| Petlja po agentima (sile, brzine, pozicije) | Primjer 1, 17 | `omp for` po agentima; svaki agent piše **samo svoje** stanje. |
| Agent čita pozicije susjeda dok se one mijenjaju | Primjer 17 (Jacobi) | **Double buffering**: `posPrev/velPrev` se čitaju, `posNext/velNext` pišu, pa `swap` na kraju koraka. |
| Cijela simulacija (mnogo koraka) | Primjer 17 (`omp_jedan_tim`, `fused`) | Jedna `parallel` regija oko vremenske petlje; `single` za swap, brojač koraka, uslov kraja. Spajati faze gdje je moguće. |
| Različit broj susjeda (gužve vs. prazni dijelovi) | Primjer 8, 18 (`dynamic`) | `schedule(dynamic, 32..256)` ili `guided`; isprobati preko `schedule(runtime)`. |
| Simetrične sile (Newtonov 3. zakon: par i–j mijenja oba agenta) | Primjer 18 (`atomic` vs `thread_local`) | Najbolje: svaki agent računa samo **svoju** silu (dupli račun, ali bez sinhronizacije). Alternativa: thread-local akumulatori + redukcija. `atomic` samo kao zadnja opcija. |
| Statistike (broj sudara, prosječna brzina, broj stiglih) | Primjer 6 | `reduction(+:collisions, arrived) reduction(max:maxSpeed)`. |
| Izgradnja grid-a (ubacivanje agenata u ćelije) | Primjer 7, 15, 18 | Counting sort: per-thread histogram → prefix sum (`single`) → raspoređivanje. Ili sekvencijalno ako je jeftino (izmjeriti!). Izbjegavati `critical` po ubacivanju. |
| Pathfinding po agentu (A*) | Primjer 8, 11 | Nezavisno po agentu → `schedule(dynamic, 1..4)`; svaka nit ima vlastite radne strukture (open list, visited). |
| Flow field za više ciljeva / stablo prostorne pretrage | Primjer 9, 11, 12 | `sections` ili `task` po cilju; `task` + cutoff za rekurzivnu gradnju quad-tree / k-d stabla. |
| Nezavisne faze (npr. update prepreka i update ciljeva) | Primjer 12 | `task depend(...)`. |
| Matematika nad pozicijama/brzinama | Primjer 13, 15, 16 | **Structure of Arrays** (`x[], y[], vx[], vy[]`) umjesto `std::vector<Agent>` za vruće petlje → lokalnost + `omp simd`. |
| Per-thread brojači / bafere | Primjer 15 | Lokalne varijable u regiji; ako mora niz, `alignas(64)`. |
| Ispis, render, logovanje | Primjer 3 | Van paralelnih regija ili u `single`. |
| Slučajni brojevi (šum, inicijalizacija) | – | Jedan RNG **po niti** (npr. `std::mt19937 rng(seed + tid)`); dijeljeni RNG je data race. |

### 5.2 Kostur perzistentnog tima za simulaciju

```cpp
bool finished = false;
int step = 0;
int arrived = 0;   // reduction ne radi nad članom strukture -> obična varijabla
const int agentCount = world.agentCount;

#pragma omp parallel default(none) shared(world, prev, next, finished, step, arrived) firstprivate(agentCount, maxSteps, dt)
{
    while (true)
    {
        // 1) prostorna struktura (npr. grid) – paralelno ili u single
        #pragma omp single
        { buildGrid(world.grid, prev); }

        // 2+3+4+5) spojena faza: susjedi -> sila -> nova brzina/pozicija (fusion)
        #pragma omp for schedule(dynamic, 64) reduction(+:arrived)
        for (int i = 0; i < agentCount; ++i)
        {
            // čita SAMO iz prev, piše SAMO next[i]
            Vec2 f = computeForces(world, prev, i);
            next.vel[i] = integrateVel(prev.vel[i], f, dt);
            next.pos[i] = prev.pos[i] + next.vel[i] * dt;
            arrived += reachedGoal(next.pos[i], world.goal[i]) ? 1 : 0;
        }
        // implicitna barijera: next je kompletan, arrived je sabran

        // 6) swap i kontrola kraja
        #pragma omp single
        {
            std::swap(prev, next);   // ako su std::vector-i, swap ne kopira elemente
            ++step;
            finished = (arrived == agentCount) || step >= maxSteps;
            if (!finished) arrived = 0;
        }
        // implicitna barijera single -> sve niti vide finished
        if (finished) break;
    }
}
```

### 5.3 Preporučeni redoslijed rada
1. Napraviti i sačuvati **sekvencijalnu referencu** (isti seed, isti broj koraka) i funkciju koja poredi stanja (`near` sa tolerancijom – redoslijed sabiranja sila se može promijeniti).
2. Profilisati – pronaći najskuplji dio (obično pretraga susjeda + sile).
3. Uvesti double buffering ako agenti čitaju stanje drugih agenata.
4. Paralelizovati glavnu petlju po agentima (`parallel for`, `default(none)`).
5. Riješiti sve redukcije (`reduction`) i ukloniti race-ove.
6. Isprobati `static` / `dynamic` / `guided` sa različitim chunk-ovima (`schedule(runtime)`).
7. Prebaciti na perzistentni tim i spojiti faze (fusion) gdje je moguće.
8. Poboljšati memoriju: SoA, sortiranje agenata po ćelijama grida (bolja lokalnost), `omp simd`.
9. Mjeriti skaliranje (1, 2, 4, 8, … niti) za više veličina (npr. 100, 1 000, 10 000, 100 000 agenata) – tabela vrijeme / ubrzanje / efikasnost, kao u primjerima 14 i 17.
10. Za male brojeve agenata dodati `if(agentCount > PRAG)` klauzulu na `parallel` da se izbjegne overhead.

---

## 6. Prompt za kasniju upotrebu

> Kopirati i dopuniti dijelove u uglastim zagradama.

```
Radim paralelizaciju mog C++ programa "Crowd navigation" pomoću OpenMP-a (C++17, g++/clang, -fopenmp, CMake sa OpenMP::OpenMP_CXX).
Simulacija ima [N] agenata i [K] vremenskih koraka. Algoritam izbjegavanja sudara: [Social Force / RVO / ORCA / ...].
Prostorna struktura: [uniformni grid / k-d stablo / bez strukture (O(N^2))]. Pathfinding: [A* / flow field / direktno ka cilju].

Prati ove smjernice (iz mog OpenMP materijala):
1. Zadrži sekvencijalnu verziju kao referencu i dodaj provjeru da paralelna daje isti rezultat (relativna tolerancija za double).
2. Koristi `default(none)` i eksplicitno navedi shared/firstprivate/private na svakoj direktivi.
3. Svaki agent piše samo svoje stanje (owner computes); ako agenti čitaju stanje drugih agenata koristi double buffering (prev/next + swap), kao u Jacobi primjeru.
4. Za sume, brojače i min/max koristi `reduction`, ne `atomic`/`critical` u vrućim petljama.
5. Za simetrične interakcije parova radije računaj silu za svakog agenta posebno; alternativno thread-local akumulatori + redukcija; atomic samo kao posljednja opcija.
6. Za neujednačen broj susjeda koristi `schedule(dynamic, chunk)`/`guided` i omogući izbor preko `schedule(runtime)`.
7. Cijelu vremensku petlju stavi u jednu perzistentnu `parallel` regiju; `single` za swap, brojač i uslov kraja; spoji faze gdje je moguće da smanjiš broj barijera. Ne koristi `nowait` ako sljedeća faza čita tuđe rezultate.
8. Izbjegni false sharing (per-thread podaci kao lokalne varijable ili `alignas(64)`), koristi Structure of Arrays i `omp simd` za vruće numeričke petlje.
9. RNG po niti; ispis/render van paralelnih regija.
10. Za rekurzivne strukture (quad-tree, k-d stablo) koristi `task` sa cutoff-om; za nezavisne faze `sections` ili `task depend`.
11. Dodaj mjerenje: medijan više ponavljanja (steady_clock / omp_get_wtime), tabela za 1,2,4,8,... niti: vrijeme, ubrzanje (T_seq/T_par), efikasnost (ubrzanje/niti), za više veličina N.
12. Objasni svaku OpenMP direktivu komentarom i navedi potencijalne data race-ove koje si uklonio.

Evo koda: [zalijepiti relevantne dijelove koda]
Prvo identifikuj najskuplje dijelove i zavisnosti među podacima, zatim predloži plan paralelizacije, pa tek onda kod.
```

---

## 7. Korisne varijable okruženja

| Varijabla | Primjer | Značenje |
|---|---|---|
| `OMP_NUM_THREADS` | `8` | Broj niti. |
| `OMP_SCHEDULE` | `dynamic,64` | Raspored za `schedule(runtime)`. |
| `OMP_PROC_BIND` | `close` / `spread` | Vezivanje niti za jezgre (stabilnija mjerenja). |
| `OMP_PLACES` | `cores` | Definicija mjesta za niti. |
| `OMP_DYNAMIC` | `false` | Isključuje automatsko mijenjanje broja niti. |
| `OMP_DISPLAY_ENV` | `true` | Ispisuje OpenMP postavke na startu. |

PowerShell: `$env:OMP_NUM_THREADS = 8; .\OpenMP_Tut.exe`
Bash: `OMP_NUM_THREADS=8 ./OpenMP_Tut`
