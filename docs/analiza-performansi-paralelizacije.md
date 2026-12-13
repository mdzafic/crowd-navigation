# Analiza performansi OpenMP paralelizacije

## Sažetak

Paralelna verzija na 16 niti je **6,34 puta brža** od serijske za N=5000 i **6,77 puta** za N=20000 (raspored `dynamic,64`). S rasporedom `guided,16` ukupno vrijeme je 0,410 ms i 1,534 ms po koraku.

Skaliranje je dobro do 4 niti, a zatim efikasnost opada. Paralelna izgradnja mreže u sadašnjem obliku usporava program.

VTune pokazuje da su najveći gubici čekanje niti i pogrešno predviđanje grananja, a ne propusnost memorije.

## Okruženje i metodologija

| Stavka | Postavka |
| --- | --- |
| Procesor | Intel i5-13500H: 4 P-jezgra (8 niti) i 8 E-jezgara, ukupno 16 niti |
| Sistem i kompajler | Windows, GCC 16.2.0 (MSYS2 UCRT64) |
| Build | Release, `-O3 -march=native -g`; serijski build bez OpenMP-a i paralelni s OpenMP-om |
| Scenarij | `antipodal_disk`, k=10, N=5000 i N=20000, bez mape i preuređivanja agenata |
| Mjerenje | 20 koraka zagrijavanja, 500 mjerenih koraka, medijana 7 ponavljanja (dodatno prvo odbačeno) |
| Pokretanje | Visoki prioritet procesa, niti nisu pinovane |

Vrijeme je prosjek po koraku simulacije. Ubrzanje je S = T\_serijsko / T\_p, a efikasnost E = S / p.

Prvo probno mjerenje (100 koraka) imalo je do oko 4,7 puta sporija ponavljanja za isti posao, pa nije korišteno u ovom izvještaju. Za mjerenje rada po nitima zatim je uveden `std::chrono::steady_clock`, jer je prethodni tajmer imao pregrub korak.

## Način paralelizacije i provjera korektnosti

Primijenjen je paralelizam po podacima: iteracije po agentima dijele se među OpenMP nitima.

| Dio koraka | Izvršavanje |
| --- | --- |
| Izgradnja mreže | serijski (paralelna varijanta je opciona) |
| Faza 2: k najbližih susjeda | `omp for schedule(runtime)` |
| Faza 3: ORCA i pomak | `omp for schedule(runtime)` |

- Faze 2 i 3 su u istoj paralelnoj regiji, s eksplicitnom barijerom između njih.
- Dvostruko baferovanje (`cur_`, `next_`): agent upisuje rezultate samo na svoj indeks.
- ORCA i zidni baferi su odvojeni po nitima.
- Izgradnja navigacijskih polja (`NavFields`) također je paralelizovana, ali nije mjerena.

Svih 8 testova prošlo je u serijskom i OpenMP buildu. Test `parallel_bit_identical` poredi hash rezultata za 1, 2, 3, 4, 6, 8 i 12 niti i različite rasporede.

Taj test ne pokriva paralelnu izgradnju mreže i ne dokazuje potpuno odsustvo data race-a. Testovi su pokrenuti prije izmjene tajmera.

## Uticaj broja niti

Vrijeme opada sa svakim povećanjem broja niti, ali svaka dodatna nit donosi sve manje.

| Niti | N=5000: ms po koraku | N=5000: efikasnost | N=20000: ms po koraku | N=20000: efikasnost |
| --- | --- | --- | --- | --- |
| serijski | 2,759 | – | 10,620 | – |
| 1 | 2,770 | 100% | 10,651 | 100% |
| 2 | 1,503 | 92% | 5,763 | 92% |
| 4 | 0,837 | 82% | 3,456 | 77% |
| 8 | 0,575 | 60% | 2,232 | 60% |
| 12 | 0,481 | 48% | 1,765 | 50% |
| 16 | 0,435 | 40% | 1,568 | 42% |

&#91;embedded content: Mjerenja s rasporedom dynamic,64; ubrzanje u odnosu na serijski build\]

- Trošak OpenMP-a na jednoj niti je ispod 0,5%.
- Pad efikasnosti je očekivan na hibridnom procesoru: E-jezgra su sporija, a dvije niti na P-jezgru dijele resurse.
- Linija S = p je samo orijentir, jer 16 logičkih procesora nije 16 jednakih jezgara. Niti nisu pinovane, pa se ne zna na kojim su jezgrima radile.

## Analiza vremena po fazama

Pretraga susjeda (top-k) je najskuplja faza i skalira bolje od ORCA faze. Vremena su u ms po koraku.

| N | Faza | Serijski | 4 niti | 8 niti | 16 niti | Ubrzanje na 16 |
| --- | --- | --- | --- | --- | --- | --- |
| 5000 | mreža | 0,024 | 0,026 | 0,027 | 0,031 | 0,77x |
| 5000 | top-k | 1,882 | 0,510 | 0,334 | 0,223 | 8,44x |
| 5000 | ORCA | 0,849 | 0,302 | 0,214 | 0,180 | 4,72x |
| 20000 | mreža | 0,107 | 0,112 | 0,119 | 0,129 | 0,83x |
| 20000 | top-k | 7,501 | 2,144 | 1,318 | 0,854 | 8,78x |
| 20000 | ORCA | 3,012 | 1,189 | 0,796 | 0,586 | 5,14x |

Serijska mreža nosi oko 1% vremena serijske verzije, a na 16 niti 7% (N=5000) i 8% (N=20000). Njen udio raste jer se ostale faze ubrzavaju.

**Neravnoteža niti** (najduže / prosječno vrijeme rada, 1,00 je idealno), raspored `dynamic,64`:

| Niti | N=5000: top-k | N=5000: ORCA | N=20000: top-k | N=20000: ORCA |
| --- | --- | --- | --- | --- |
| 4 | 1,03 | 1,02 | 1,01 | 1,01 |
| 8 | 1,04 | 1,06 | 1,02 | 1,02 |
| 12 | 1,07 | 1,13 | 1,03 | 1,03 |
| 16 | 1,13 | 1,21 | 1,05 | 1,06 |

Neravnoteža raste s brojem niti i izraženija je kod manjeg problema.

## Raspored i paralelna izgradnja mreže

`guided,16` daje najniže vrijeme, s jasnijom prednošću samo kod N=5000. Sva mjerenja su na 16 niti; u zagradi su najmanje i najveće ponavljanje.

| Konfiguracija | N=5000: ms po koraku | N=20000: ms po koraku |
| --- | --- | --- |
| `static` | 0,523 (0,501–0,662) | 1,535 (1,504–1,588) |
| `dynamic,16` | 0,434 (0,432–0,437) | 1,596 (1,542–1,636) |
| `dynamic,64` | 0,432 (0,430–0,440) | 1,541 (1,491–1,586) |
| `guided,16` | 0,410 (0,406–0,422) | 1,534 (1,486–1,564) |
| `dynamic,64` + paralelna mreža | 1,109 (1,097–1,161) | 2,025 (1,974–2,091) |

- Kod N=5000 `static` je oko 21% sporiji od `dynamic,64`. Vjerovatan razlog je nejednaka brzina P i E jezgara.
- Kod N=20000 razlike između `static`, `dynamic,64` i `guided,16` su unutar rasipanja mjerenja.
- `guided,16` u odnosu na serijsku verziju daje ubrzanje 6,73x (N=5000) i 6,92x (N=20000). Serijsko vrijeme je iz prethodne serije mjerenja.
- `guided,16` je mjeren samo na 16 niti.

Puna paralelizacija nije uvijek brža: vrijeme izgradnje mreže raste s 0,031 na 0,611 ms (N=5000) i s 0,127 na 0,668 ms (N=20000). Ukupno je program 2,6 puta, odnosno 31% sporiji. Uzrok nije analiziran; mogući su trošak sinhronizacije i spajanja podataka po nitima.

## VTune Hotspots

Najveći hotspot je `Grid::k_nearest`, a gotovo trećina CPU vremena je čekanje niti. Profil: N=20000, 16 niti, `guided,16`, 3000 koraka.

| Ukupni pokazatelj | Vrijednost |
| --- | --- |
| Elapsed Time | 6,332 s |
| CPU Time (zbir svih niti) | 62,578 s |
| Effective Time | 43,103 s |
| Spin Time | 19,475 s (31%) |

| Funkcija | CPU vrijeme | Udio |
| --- | --- | --- |
| `crowd::Grid::k_nearest` | 24,009 s | 38,4% |
| `WaitForMultipleObjects` (čekanje) | 19,192 s | 30,7% |
| `crowd::makeOrcaLine` | 3,882 s | 6,2% |
| `linearProgram1` | 2,558 s | 4,1% |
| `crowd::computeNewVelocity` | 2,343 s | 3,7% |
| ostalo | 10,594 s | 16,9% |

U prosjeku je koristan posao radilo oko 6,8 logičkih procesora (Effective / Elapsed). Mogući izvori čekanja su serijski dijelovi i barijere, ali Hotspots analiza ne razdvaja njihov udio.

Profil ima više koraka od mjerenja vremena i uključuje inicijalizaciju, pa se ne poredi direktno s ranijim tabelama.

## VTune Threading, Memory Access i Microarchitecture Exploration

Najveći gubici su čekanje niti i pogrešno predviđanje grananja, dok memorija nije glavno usko grlo. Sve tri analize koriste istu konfiguraciju kao Hotspots (N=20000, 16 niti, `guided,16`, 3000 koraka).

### Threading

| Pokazatelj | Vrijednost |
| --- | --- |
| Elapsed Time | 5,577 s |
| Effective CPU Utilization | 50,5% (8,08 od 16 logičkih procesora) |
| Spin and Overhead Time | 15,375 s (25,4% CPU vremena) |
| Wait Time uz slabo iskorištenje (zbir niti) | 22,966 s (85,2% ukupnog čekanja) |
| Thread Oversubscription | 0 s |

Najviše se čeka na dva semafora (9,63 s i 9,57 s). Oni vjerovatno pripadaju sinhronizaciji unutar `libgomp`, ali VTune ih ne povezuje s konkretnim OpenMP barijerama. Najveći dio spin vremena je u `WaitForMultipleObjects` (KERNELBASE, 13,99 s).

### Memory Access

| Pokazatelj | P-jezgra | E-jezgra |
| --- | --- | --- |
| L1 Bound (% taktova) | 12,2% | 0,0% |
| L2 Bound (% taktova) | 1,1% | 4,9% |
| L3 Bound (% taktova) | 2,3% | 5,7% |

Memory Bound na P-jezgrima je 4,7%, a DRAM Bound 0,0%. Propusnost DRAM-a u prosjeku je 0,68 GB/s, najviše 7,5 GB/s, uz platformski maksimum 26 GB/s. Za ovu veličinu problema propusnost memorije ne ograničava skaliranje.

### Microarchitecture Exploration

| Udio pipeline slotova | P-jezgra | E-jezgra |
| --- | --- | --- |
| Retiring (koristan rad) | 39,9% | 26,6% |
| Bad Speculation | 34,7% | 40,6% |
| Front-End Bound | 13,5% | 15,7% |
| Back-End Bound | 11,9% | 17,2% |

- Branch Mispredict iznosi 35,7% na P-jezgrima i 38,9% na E-jezgrima.
- Aritmetika s pokretnim zarezom je skoro sva skalarna: na P-jezgrima 20,4% mikrooperacija, a vektorska 0,2%.
- CPI je 0,803 na P-jezgrima i 0,763 na E-jezgrima.
- Iskorištenje fizičkih jezgara je 61,8% (7,42 od 12).

Ove vrijednosti važe za cijeli program. Uslovi u petlji `k_nearest` su mogući izvor pogrešnih predviđanja, ali to nije potvrđeno analizom po funkcijama.

Iskorištenje procesora razlikuje se među analizama jer ga računaju na različite načine. Vremena izvršavanja pod profilerom ne koriste se za ubrzanje.

## Ograničenja i zaključak

OpenMP paralelizacija je isplativa: na 16 niti skraćuje korak simulacije više od šest puta. Visok Bad Speculation je čest kod pretrage susjeda i geometrijskih algoritama s mnogo uslova, kakve imaju k_nearest i ORCA linearni program, što ne znači nužno da je kod pogrešan.


