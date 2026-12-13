# Paralelna simulacija navigacije gomile (Crowd Navigation)

> Projekat iz predmeta Paralelni računarski sistemi | Elektrotehnički fakultet Sarajevo | akademska 2026/27. godina

Cilj projekta je implementirati simulaciju kretanja velikog broja agenata (lokalno izbjegavanje sudara uz pronalaženje susjeda pomoću prostorne mreže), a zatim je paralelizovati i optimizovati na **CPU-u (OpenMP)** i na **grafičkoj kartici (CUDA)**. Težište nije na vizuelnom kvalitetu simulacije, nego na efikasnoj paralelizaciji, mjerenju ubrzanja i objašnjenju zašto ubrzanje nije idealno.

## Opis problema

Svaki agent ima poziciju, brzinu i cilj kretanja. Njegovo ponašanje mora uzeti u obzir statičke prepreke (zidove, granice prostora) i druge agente. Lokalno izbjegavanje sudara oslanja se na pronalaženje susjeda u neposrednoj okolini agenta, pa se umjesto poređenja svakog agenta sa svim ostalima (O(N²)) koristi **prostorna mreža** (Uniform Grid) koja smanjuje broj provjera.

Centralna poteškoća za paralelizaciju je **neravnomjerna raspodjela posla**: u gustim skupinama agent ima mnogo susjeda i radi znatno više posla nego agent u rijetko naseljenom dijelu. Ovo utiče na balans opterećenja niti na CPU-u i na divergenciju warp-ova na GPU-u.

## Ciljevi projekta

1. Odabir teme i pregled literature.
2. Sekvencijalna implementacija (referenca ispravnosti i performansi).
3. Paralelizacija na CPU-u (OpenMP), uz optimizaciju, a ne samo ispravan rad.
4. Paralelizacija na GPU-u (CUDA), uz analizu iskorištenja hardvera.
5. 2D vizualizacija kojom se pokazuje da algoritam radi ispravno.
6. Mjerenje i analiza: ubrzanje, efikasnost, skaliranje, uticaj gustine agenata.

## Izgled simulacije

2D vizualizacija prikazuje mapu sa zidovima, agente (obojene tačke) i panel za nasumično generisanje rasporeda startova i ciljeva po oblastima.

**Mapa sa pravilnim rasporedom prepreka, N = 10 agenata:**

![Simulacija sa 10 agenata na mapi sa pravilnim rasporedom prepreka](docs/images/image1.png)

**Mapa sa hodnicima, N = 100 agenata:**

![Simulacija sa 100 agenata na mapi sa hodnicima](docs/images/image2.png)

## Dokumentacija

Folder `docs/` sadrži naučne radove, bilješke i linkove relevantne za projekat.

**`model/`**: radovi o modelima kretanja i izbjegavanja sudara.

**`paralelizacija/`**: radovi o paralelnoj obradi simulacije gomile.

**`prostorno-indeksiranje/`**: radovi o prostornim strukturama i traženju susjeda.

**`linkovi-implementacije.md`**: linkovi na implementacije, dokumentaciju (OpenMP, CUDA, Thrust/CUB) i alate za profilisanje.

> Napomena: dio radova opisuje modele i tehnike drugačije od naše implementacije. Koriste se kao literatura za razumijevanje paralelizacije, balansa opterećenja i prostornih struktura, a ne kao direktna implementacijska osnova za sve dijelove projekta.

## Model kretanja

Za izbjegavanje sudara koristi se **ORCA** (Optimal Reciprocal Collision Avoidance, van den Berg et al.). Za svakog susjeda agent dobija jedno linearno ograničenje u prostoru brzina, a nova brzina se bira rješavanjem linearnog programa tako da bude što bliža preferiranoj brzini ka cilju. Isti model koristi se u sekvencijalnoj, OpenMP i CUDA verziji, jer bi se u suprotnom ubrzanje od paralelizacije miješalo sa razlikom u količini posla, a ispravnost se ne bi mogla provjeriti poređenjem rezultata. Mijenja se samo implementacija prilagođena hardveru, ne matematika.
 
### Šta je implementirano
 
- **Navigacijsko polje:** Dijkstra sa 8 susjeda daje preferirani smjer prema cilju i penalizuje ćelije blizu zida.
- **Agent-agent ORCA ograničenja** za `k` najbližih susjeda, uz rješavanje linearnog programa za novu brzinu (validirano testovima).
- **Zidovi:** mapa se pretvara u segmente, a za segmente u dometu agenta generišu se statička ORCA ograničenja prije agent-agent ograničenja.
- **Sigurnosna mreža:** nakon ORCA integracije ostaje geometrijska provjera `blocked`; ona nije zamjena za zidna ograničenja.
- **Referenca ispravnosti:** RVO2 biblioteka koristi se isključivo za provjeru rezultata.
Pretraga segmenata je trenutno linearna kroz segmente mape. Za velike mape sljedeći korak je prostorni indeks segmenata po ćelijama, ali to ne mijenja model ograničenja.
 
## Implementacija
 
Projekat se piše u C++20 uz CMake kao jedna zajednička jezgra sa tri izvršna dijela: sekvencijalnim, OpenMP i CUDA. Sva tri koriste isti model, iste scenarije i isti format izlaza, pa se rezultati i vremena mogu direktno porediti.
 
### Stanje simulacije
 
- **Agenti:** pozicija, brzina, cilj, radijus i željena brzina, pohranjeni kao SoA (zasebni nizovi `x`, `y`, `vx`, `vy`, `gx`, `gy`). Stanje se drži u dva primjerka (trenutno i sljedeće), pa svi agenti u jednom koraku čitaju isti ulaz i redoslijed obrade ne mijenja rezultat.
- **Prepreke:** zidovi i granice prostora kao skup dužina, učitani iz ASCII mapa.
- **Prostorna mreža:** agenti su u nizu indeksa sortiranom po ćelijama, uz zaseban niz početaka ćelija, pa je pretraga susjeda niz sekvencijalnih čitanja. Veličina ćelije zavisi od parametra podjele (`subdiv`, trenutno 3, vidi EXP-005). <!-- TODO: provjeriti tačan opis parametra subdiv -->
### Korak simulacije
 
1. izgradnja mreže,
2. traženje `k` najbližih susjeda za svakog agenta (top-k),
3. ORCA: statička ograničenja zidova, pa agent-agent ograničenja, pa rješavanje linearnog programa za novu brzinu,
4. integracija pozicija uz ograničenje maksimalne brzine i `blocked` provjeru.
Računanje brzine je izdvojeno u zasebnu funkciju, pa se model može zamijeniti bez dodira mreže i paralelizacije.
 
### Planirano
 
**OpenMP:**
- paralelna petlja po agentima i paralelna izgradnja mreže (lokalni histogrami po nitima, pa prefix sum),
- poređenje `static`, `dynamic` i `guided` rasporeda na rijetkim i gustim scenarijima,
- sortiranje agenata po ćeliji radi lokalnosti keša, uz kontrolu false sharinga,
- opcionalno vektorizacija (`omp simd`, AVX2).
**CUDA:**
- kernel za ćeliju svakog agenta, sortiranje po ćeliji (Thrust ili CUB), kernel za granice ćelija, kernel za top-k i ORCA,
- podaci ostaju na GPU-u, a kopiranje na CPU služi samo za izlaz,
- analiza veličine bloka, coalescing-a, divergencije u gustim ćelijama i occupancy-ja, uz profilisanje alatom Nsight.


## Struktura repozitorija
 
| Folder / fajl | Sadržaj |
|---|---|
| `include/` | headeri (`agents`, `grid`, `map`, `metrics`, `navfield`, `orca`, `params`, `scenario`, `sim`; `.hpp`) |
| `src/` | implementacija (`grid`, `map`, `metrics`, `navfield`, `orca`, `main`; `.cpp`) |
| `tests/` | testovi: mreža, mapa, ORCA, simulacija i validacija |
| `maps/` | ASCII mape (`.txt`) i mape zadane poligonima (`.poly`) za benchmark i vizualizaciju |
| `scripts/` | pomoćne skripte (`run_bench.ps1` pokreće benchmark i dopisuje rezultate u CSV) |
| `results/` | rezultati mjerenja (`bench.csv`) |
| `docs/` | literatura, bilješke i slike |
| `CMakeLists.txt` | build konfiguracija |
 
Generisani folderi (`build/`, `build-prof/`, `build-diag/`, `.vs/`) i izlaz alata za profilisanje (Intel VTune) nisu dio repozitorija i nalaze se u `.gitignore`.
 
## Izgradnja i pokretanje
 
Zahtjevi: C++ kompajler sa podrškom za C++20 i OpenMP, CMake, CUDA Toolkit (za GPU verziju, kad bude dostupna), Python 3 sa `matplotlib` (za grafikone). Za vizualizaciju se koristi biblioteka raylib, koju CMake preuzima sam. <!-- TODO: potvrditi -->
 
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```
 
Mjerenja imaju smisla samo u **Release** konfiguraciji.
 
### Testovi
 
```bash
ctest --test-dir build --output-on-failure
```
 
<!-- TODO: potvrditi da su testovi registrovani u CMake-u, inače navesti izvršne fajlove -->
 
### Benchmark
 
Benchmark bez mape koristi scenarij antipodalnog diska (broj u argumentu je broj ponavljanja):
 
```bash
./build/crowd_bench
./build/crowd_bench 10
```
 
Benchmark jedne mape (ASCII `.txt` ili poligonske `.poly`) koristi `--map <fajl> [N] [ponavljanja]`:
 
```bash
./build/crowd_bench --map maps/labirint.txt
./build/crowd_bench --map maps/vrata.txt 500 5
```
 
Bez `N` koriste se četiri veličine proporcionalne mapi: `slobodno/8`, `slobodno/4`, `slobodno/2` i `slobodno`. Ako navedeš `N`, benchmarkuje se samo ta jedna veličina. Za svaku mapu pokreće se isti benchmark: 20 koraka zagrijavanja i 100 mjerenih koraka.
 
### Benchmark sa CSV izlazom (Windows, PowerShell)
 
```powershell
.\scripts\run_bench.ps1 -Label "naziv-eksperimenta" -Repeats 7
```
 
Skripta pokreće `build\crowd_bench.exe` i rezultate sprema u `results\bench.csv` uz zadanu oznaku (`--label`). Za svaku optimizaciju koristi drugu oznaku da se rezultati ne miješaju.
 
### Vizualizacija i crtanje mape

Najlakše je pokrenuti program bez argumenata (na Windowsu `.\build\crowd_viz.exe`). Odmah se učitava velika mapa Pravougaonik (700 x 400 m, 10 agenata). Desni panel s mapama otvara se i zatvara tipkom `TAB` (kao lijevi panel tipkom `E`): svaka mapa ima malu (`ime_mini.txt`, 200 x 100) i veliku (`ime.txt`, 700 x 400) verziju (dimenzije su napisane jednom, na vrhu panela), a ispod je dugme **Nacrtaj mapu**. Klik na mapu je učitava u istom prozoru, s brojem agenata iz polja N u lijevom panelu. Trenutna mapa je uokvirena žutom bojom. Nova mapa ubačena u `maps/` sama se pojavi u panelu.

Pojedinačni načini rada mogu se pokrenuti i direktno:

```bash
./build/crowd_viz                          # veliki Pravougaonik, 10 agenata, mape u desnom panelu (TAB)
./build/crowd_viz --sim maps/labirint.txt 200
./build/crowd_viz --draw 300               # odmah crtanje mape 700 x 400 m, 300 agenata
```

Pri crtanju mape (dugme **Nacrtaj mapu** ili `--draw`) oblik prostora se zadaje ručno: klikom se dodaju tačke, svaka nova tačka se spaja linijom sa prethodnom, a `ENTER`, desni klik ili klik na prvu tačku zatvara poligon. Vrsta poligona se bira tipkama:

| Tipka | Poligon | Značenje |
|---|---|---|
| `1` | prostor | unutrašnjost je slobodan prostor (samo jedan poligon po mapi) |
| `2` | prepreka | unutrašnjost je zid (stubovi, pregrade) |

Tačke se poravnavaju na mrežu ćelija. Mapa ima tačno jedan poligon prostora (poslije njega editor sam prelazi na prepreke), a simulacija se ne pokreće ako prepreke podijele prostor na odvojene dijelove, jer agent ne bi mogao stići do cilja u drugom dijelu. `BACKSPACE` poništava zadnju tačku ili poligon, `DEL` briše poligon pod mišem, `N` (dvaput) briše sve, a dugme **Pokreni simulaciju** (ili `SPACE` / `F5`) odmah pokreće simulaciju u istom prozoru. Nacrtana mapa se ne snima u fajl: postoji dok je program otvoren, pa **Nacrtaj mapu** nakon prelaska na drugu mapu nastavlja zadnji crtež. Startovi i ciljevi agenata biraju se u simulaciji, kao i za ostale mape (panel lijevo, `RMB` / `SHIFT+RMB` po mapi). Iz simulacije dugme **Uredi mapu** u gornjoj traci (ili `M`) vraća u editor, pa se mapa može mijenjati i ponovo pokretati bez gašenja programa. Zidovi u simulaciji su tačne nacrtane linije: slobodan prostor je unija poligona prostora bez prepreka, njegove ivice su ORCA zidovi, a provjera sudara sa zidom računa udaljenost od tih linija, pa kosi zid nije stepenast. Mreža ćelija (centar ćelije u slobodnom prostoru = slobodna ćelija) koristi se samo za navigaciona polja (smjer prema cilju) i raspored agenata; tipka `P` u editoru je prikazuje. Postojeće `.txt` mape i dalje imaju zidove iz ćelija i rade kao ranije.

Za benchmark (`crowd_bench --map`) mapa zadana poligonima može se napisati i ručno kao `.poly` fajl (običan tekst):

```text
size 60 40                     # veličina svijeta [m]
cell 1                         # veličina ćelije [m]
space    2 2  58 2  58 14  24 14  16 22  16 38  2 38
obstacle 20 6  23 6  23 9  20 9
```

Koordinate su u metrima, `x` raste udesno, a `y` prema dolje; zadnja tačka poligona se automatski spaja s prvom.

## Mjerenja
 
Veličine skupova:
 
- Broj agenata N ∈ {1.000, 5.000, 10.000, 20.000} u trenutnim mjerenjima; planirano i 100.000, na GPU-u i više, u skladu sa memorijom.
- Broj niti ∈ {1, 2, 4, 8, ...}, u skladu sa dostupnim hardverom.
- Scenariji: antipodalni disk i ASCII mape, uz različite gustine.
Porede se:
 
1. Sekvencijalna naivna verzija.
2. Sekvencijalna verzija sa prostornom mrežom.
3. OpenMP verzije (različiti rasporedi, sa i bez sortiranja agenata po ćeliji).
4. CUDA verzija.
Metrike:
 
- Vrijeme izgradnje mreže, vrijeme top-k pretrage, vrijeme ORCA-e i ukupno vrijeme po koraku.
- Vrijeme po agentu (`us/agent`) i prosječan broj susjeda (`avg_nb`).
- Broj agent-koraka u sekundi.
- Ubrzanje: `S = T_seq / T_par`.
- Paralelna efikasnost: `E = S / broj_niti`.
- Strong scaling (isti N, više niti) i weak scaling (N raste sa brojem niti).
- Na GPU-u: vrijeme kernela i vrijeme prenosa podataka host-device mjere se odvojeno.
- Raspodjela broja susjeda po agentu (histogram) kao pokazatelj neravnomjernosti posla.
Ubrzanje paralelne verzije sa mrežom mjeri se u odnosu na **sekvencijalnu verziju sa mrežom**, kako bi se razdvojio doprinos paralelizacije od doprinosa same prostorne strukture.
 
Mjerenja se ponavljaju više puta (7 ponavljanja), uz zagrijavanje od 20 koraka (mjere se koraci 21 do 120), a uzima se medijan. Mjeri se samo simulacija (bez vizualizacije i učitavanja podataka).