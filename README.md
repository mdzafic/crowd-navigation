# Paralelna simulacija navigacije gomile (Crowd Navigation)

> Projekat iz predmeta Paralelni računarski sistemi | Elektrotehnički fakultet Sarajevo | akademska 2026/27. godina

Cilj projekta je simulirati kretanje velikog broja agenata uz lokalno izbjegavanje sudara i pronalaženje susjeda pomoću prostorne mreže, a zatim je paralelizovati i optimizovati na CPU-u (OpenMP) i na grafičkoj kartici (CUDA).

## Opis problema

Svaki agent ima poziciju, brzinu i cilj kretanja. Njegovo ponašanje mora uzeti u obzir statičke prepreke (zidove, granice prostora) i druge agente. Lokalno izbjegavanje sudara oslanja se na pronalaženje susjeda u neposrednoj okolini agenta, pa se umjesto poređenja svakog agenta sa svim ostalima (O(N²)) koristi prostorna mreža (Uniform Grid) koja smanjuje broj provjera.

Centralna poteškoća za paralelizaciju je neravnomjerna raspodjela posla: u gustim skupinama agent ima mnogo susjeda i radi znatno više posla nego agent u rijetko naseljenom dijelu.

## Ciljevi projekta

1. Odabir teme i pregled literature.
2. Sekvencijalna implementacija (referenca ispravnosti i performansi).
3. Paralelizacija na CPU-u (OpenMP), uz optimizaciju, a ne samo ispravan rad.
4. Paralelizacija na GPU-u (CUDA), uz analizu iskorištenja hardvera.
5. 2D vizualizacija kojom se pokazuje da algoritam radi ispravno.
6. Mjerenje i analiza: ubrzanje, efikasnost, skaliranje, uticaj gustine agenata.

## Izgled simulacije

2D vizualizacija prikazuje mapu sa zidovima, agente (obojene tačke) i panel za nasumično generisanje rasporeda startova i ciljeva po oblastima.

**Mapa sa hodnicima, N = 100 agenata:**

![Simulacija sa 100 agenata na mapi sa hodnicima](docs/images/image1.png)

**Mapa sa pravilnim rasporedom prepreka, N = 100 agenata:**

![Simulacija sa 100 agenata na mapi sa pravilnim rasporedom prepreka](docs/images/image2.png)

**Primjer crtanja vlastite mape:** U editoru se slobodan prostor zadaje plavim poligonom, a prepreke narandžastim poligonima.

![Primjer poligonske mape nacrtane u editoru: plavi poligon označava prostor, a narandžasti prepreke](docs/images/image3.png)

## Dokumentacija

Folder `docs/` sadrži naučne radove, bilješke i linkove relevantne za projekat.

**`model/`**: radovi o modelima kretanja i izbjegavanja sudara.

**`paralelizacija/`**: radovi o paralelnoj obradi simulacije gomile.

**`prostorno-indeksiranje/`**: radovi o prostornim strukturama i traženju susjeda.

**`linkovi-implementacije.md`**: linkovi na implementacije, dokumentaciju i alate za profilisanje. Materijali o CUDA-i su referentna literatura, ne opis trenutne implementacije.

> Napomena: dio radova opisuje modele i tehnike drugačije od naše implementacije. Koriste se kao literatura za razumijevanje paralelizacije, balansa opterećenja i prostornih struktura, a ne kao direktna implementacijska osnova za sve dijelove projekta.

## Model kretanja

Za izbjegavanje sudara koristi se **ORCA** (Optimal Reciprocal Collision Avoidance, van den Berg et al.). Za svakog susjeda agent dobija jedno linearno ograničenje u prostoru brzina, a nova brzina se bira rješavanjem linearnog programa tako da bude što bliža preferiranoj brzini ka cilju. Sekvencijalni režim sa jednom niti služi kao referenca za OpenMP režim; koristi se isti model i scenariji, pa se doprinos paralelizacije može porediti bez promjene matematike.
 
### Šta je implementirano
 
- **Navigacijsko polje:** Dijkstra sa 8 susjeda daje preferirani smjer prema cilju i penalizuje ćelije blizu zida.
- **Agent-agent ORCA ograničenja** za `k` najbližih susjeda, uz rješavanje linearnog programa za novu brzinu (validirano testovima).
- **Zidovi:** mapa se pretvara u segmente, a za segmente u dometu agenta generišu se statička ORCA ograničenja prije agent-agent ograničenja.
- **Sigurnosna mreža:** nakon ORCA integracije ostaje geometrijska provjera `blocked`; ona nije zamjena za zidna ograničenja.
 
## Implementacija
 
Projekat je napisan u C++20 uz CMake, sa zajedničkom jezgrom za benchmark i vizualizator. Paralelno računanje faza po agentima koristi OpenMP; benchmark sa jednom niti služi kao serijska referenca.
 
### Stanje simulacije
 
- **Agenti:** pozicija, brzina, cilj, radijus i željena brzina, pohranjeni kao SoA (zasebni nizovi `x`, `y`, `vx`, `vy`, `gx`, `gy`). Stanje se drži u dva primjerka (trenutno i sljedeće), pa svi agenti u jednom koraku čitaju isti ulaz i redoslijed obrade ne mijenja rezultat.
- **Prepreke:** zidovi i granice prostora kao skup dužina, učitani iz ASCII mapa.
- **Prostorna mreža:** agenti su u nizu indeksa sortiranom po ćelijama, uz zaseban niz početaka ćelija, pa je pretraga susjeda niz sekvencijalnih čitanja. Veličina ćelije zavisi od parametra podjele (`subdiv`, trenutno 3).
### Korak simulacije
 
1. izgradnja mreže,
2. traženje `k` najbližih susjeda za svakog agenta (top-k),
3. ORCA: statička ograničenja zidova, pa agent-agent ograničenja, pa rješavanje linearnog programa za novu brzinu,
4. integracija pozicija uz ograničenje maksimalne brzine i `blocked` provjeru.
Računanje brzine je izdvojeno u zasebnu funkciju, pa se model može zamijeniti bez dodira mreže i paralelizacije.
 
### Paralelizacija na CPU-u

OpenMP paralelizuje računanje top-k susjeda i ORCA ažuriranje agenata. Raspored se može birati između `static`, `dynamic` i `guided`; podrazumijevani raspored je `dynamic,64`. Izgradnja prostorne mreže ostaje serijska po defaultu, jer mjerenja pokazuju da eksperimentalna paralelna gradnja uglavnom usporava benchmark. Preuređivanje agenata, paralelna gradnja mreže, spojene faze i SIMD opcije dostupne su kao eksperimentalni prekidači, ali nisu sve uključene podrazumijevano. Detalji i rezultati su u [docs/openmp-log.md](docs/openmp-log.md).


## Struktura repozitorija
 
| Folder / fajl | Sadržaj |
|---|---|
| `include/` | headeri (`agents`, `grid`, `map`, `metrics`, `navfield`, `orca`, `params`, `scenario`, `sim`; `.hpp`) |
| `src/` | implementacija (`grid`, `map`, `metrics`, `navfield`, `orca`, `main`; `.cpp`) |
| `tests/` | testovi: mreža, mapa, ORCA, simulacija i validacija |
| `maps/` | ASCII mape (`.txt`) i mape zadane poligonima (`.poly`) za benchmark i vizualizaciju |
| `scripts/` | pomoćne skripte; `run_bench.ps1` pokreće benchmark i dopisuje rezultate u CSV |
| `results/` | sirovi rezultati benchmarka, prvenstveno `bench.csv` |
| `openmp_mjerenja/` | lokalni izlazi profilisanja Intel VTune-a |
| `docs/` | literatura, slike i zapisnici eksperimenata |
| `CMakeLists.txt` | build konfiguracija |
 
Generisani folderi (`build/`, `build-prof/`, `build-diag/`, `.vs/`) i izlaz alata za profilisanje (Intel VTune) nisu dio repozitorija i nalaze se u `.gitignore`.
 
## Izgradnja i pokretanje
 
Zahtjevi: GCC/MinGW kompajler sa podrškom za C++23 i OpenMP, CMake i PowerShell. Raylib za vizualizaciju CMake preuzima sam.
 
```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCROWD_REQUIRE_OPENMP=ON
cmake --build build --config Release -j
```
 
### Testovi
 
```powershell
ctest --test-dir build --output-on-failure
```
 
### Benchmark
 
Za brzo pokretanje benchmarka bez mape koristi se antipodalni disk; broj iza programa je broj ponavljanja:
 
```powershell
.\build\crowd_bench.exe
.\build\crowd_bench.exe 10 --n 20000 --threads 4 --schedule dynamic,64
```
 
### Ponavljanje OpenMP eksperimenata
 
Skripta ispod pokreće `crowd_bench.exe` za kombinacije niti i rasporeda. Primjeri odgovaraju glavnim vrstama eksperimenata iz `docs/openmp-log.md`:

```powershell
# EXP-007: skaliranje po broju niti, schedule(static), N=20000
.\scripts\run_bench.ps1 -Label EXP-007 -Repeats 15 -Threads 1,2,3,4,6,8 -Schedules static -N 20000

# EXP-008: poređenje rasporeda i chunk veličina
.\scripts\run_bench.ps1 -Label EXP-008 -Repeats 15 -Threads 4,8 `
  -Schedules "static","static,64","dynamic,16","dynamic,64","dynamic,256","guided,16","guided,64","guided,256" -N 20000

# Mapa vrata sa tokovima agenata u suprotnim smjerovima
.\scripts\run_bench.ps1 -Label EXP-008-map -Map maps\vrata.txt -CrossFlow -N 460 `
  -Repeats 15 -Threads 4,8 -Schedules "dynamic,64"

# EXP-009: odvojene faze naspram spojenih faza
.\scripts\run_bench.ps1 -Label EXP-009 -Repeats 15 -Threads 1,4,8 -Schedules "dynamic,64" -N 20000
.\scripts\run_bench.ps1 -Label EXP-009 -Repeats 15 -Threads 1,4,8 -Schedules "dynamic,64" -N 20000 -Fused

# Eksperimentalne opcije korištene u EXP-011/012/014/015
.\scripts\run_bench.ps1 -Label EXP-011-K50 -Repeats 5 -Threads 1,4,8 -Schedules "dynamic,64" `
  -N 20000 -ReorderInterval 50 -MeasureSteps 250 -DiscardFirst
.\scripts\run_bench.ps1 -Label EXP-012 -Repeats 5 -Threads 1,4,8 -Schedules "dynamic,64" `
  -N 20000 -MeasureSteps 250 -DiscardFirst -ParallelGridBuild
.\scripts\run_bench.ps1 -Label EXP-014-off -Map maps\labirint_mini.txt -N 600 -Repeats 5 `
  -Threads 1,4,8 -Schedules "dynamic,64" -DiscardFirst
.\scripts\run_bench.ps1 -Label EXP-014-on -Map maps\labirint_mini.txt -N 600 -Repeats 5 `
  -Threads 1,4,8 -Schedules "dynamic,64" -DiscardFirst -SimdWalls
.\scripts\run_bench.ps1 -Label EXP-015-off -N 20000 -Repeats 5 -Threads 1,4,8 `
  -Schedules "dynamic,64" -DiscardFirst
.\scripts\run_bench.ps1 -Label EXP-015-on -N 20000 -Repeats 5 -Threads 1,4,8 `
  -Schedules "dynamic,64" -DiscardFirst -SimdKnn
```
 
Skripta po defaultu koristi 15 ponavljanja, 100 mjerenih koraka i raspored `dynamic,64`; pojedinačni eksperimenti mogu mijenjati te parametre. Prvi dodatni prolaz može se odbaciti opcijom `-DiscardFirst`. Rezultati se dodaju u `results\bench.csv`, uz oznaku iz `-Label`; predlaže se odabir nove oznake za svako mjerenje kako bi se redovi mogli razlikovati. Dodatni izlazi profilisanja VTune-a nalaze se u `openmp_mjerenja\`.
 
### Vizualizacija i crtanje mape

Vizualna simulacija se može pokretati direktno, bez argumenata:

```powershell
.\build\crowd_viz.exe
```

Program pokreće simulaciju sa podrazumijevanom mapom i 10 agenata. Druge `.txt` mape i broj agenata mogu se zadati direktno:

```powershell
.\build\crowd_viz.exe --sim maps\labirint.txt 200
.\build\crowd_viz.exe --draw 300
```

`--draw [N]` otvara editor za crtanje poligonske mape; `--map` samo prikazuje mapu bez simulacije.

Pri crtanju mape (dugme `Nacrtaj mapu` ili `--draw`) oblik prostora se zadaje ručno: klikom se dodaju tačke, svaka nova tačka se spaja linijom sa prethodnom, a `ENTER`, desni klik ili klik na prvu tačku zatvara poligon. Vrsta poligona se bira tipkama:

| Tipka | Poligon | Značenje |
|---|---|---|
| `1` | prostor | unutrašnjost je slobodan prostor (samo jedan poligon po mapi) |
| `2` | prepreka | unutrašnjost je zid (stubovi, pregrade) |

## Mjerenja

Eksperimenti iz [docs/openmp-log.md](docs/openmp-log.md) koriste antipodalni disk ili ASCII mape, različite brojeve agenata i OpenMP niti, te rasporede `static`, `dynamic` i `guided`. Uobičajeni protokol je 20 koraka zagrijavanja i 100 mjerenih koraka, uz ponavljanja i medijan; pojedinačni eksperimenti mogu koristiti drugačiji broj ponavljanja ili mjerenih koraka. Za svako poređenje ubrzanje OpenMP-a računa se prema istoj simulaciji sa jednom niti.

CSV sadrži vremena izgradnje mreže, top-k pretrage, ORCA-e i cijelog koraka, kao i broj niti, raspored i eksperimentalne opcije. Metrike uključuju vrijeme po agentu (`us/agent`), prosječan broj susjeda (`avg_nb`), ubrzanje `S = T_1 / T_p`, efikasnost `E = S / p` i neravnotežu rada niti. Mjeri se simulacija, bez vremena vizualizacije; sirovi podaci se upisuju u `results\bench.csv`.