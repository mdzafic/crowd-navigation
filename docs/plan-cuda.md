# Plan paralelizacije na GPU-u (CUDA, Google Colab)

Okvirni plan za treću fazu projekta: prenos simulacije na NVIDIA GPU pomoću CUDA-e. Laptop nema NVIDIA karticu (Intel UHD 620), pa se kod piše lokalno, a prevodi i pokreće na Google Colabu.

Polazna tačka je OpenMP verzija (`src/sim.cpp`, `src/grid.cpp`). Logika simulacije se ne mijenja. Mijenja se ko izvršava petlje (GPU nit po agentu umjesto CPU niti po komadu petlje) i gdje žive podaci (GPU memorija).

## 0. Ideja: šta se mapira na šta

| OpenMP (sada) | CUDA |
|---|---|
| `#pragma omp for` po agentima `i` | kernel, jedna GPU nit po agentu: `i = blockIdx.x * blockDim.x + threadIdx.x` |
| bafer po niti (`orca_line_buffers_`, `wall_line_buffers_`) | bafer po **agentu** u globalnoj memoriji ili lokalni niz fiksne veličine u kernelu |
| `std::vector` unutar petlje (`d2(k)` u EXP-009) | niz fiksne veličine (`MAX_K` kao konstanta pri prevođenju) |
| implicitna barijera između faza | granica između dva kernel poziva |
| `cur_` / `next_` dvostruko baferovanje | dva skupa GPU nizova, zamjena pokazivača |
| `schedule(dynamic, 64)` | nema ekvivalenta; GPU raspoređuje blokove sam, a parametar je veličina bloka (128, 256, 512) |

## 1. Infrastruktura

1. **Colab notebook** `scripts/colab_cuda.ipynb`:
   - provjera GPU-a (`!nvidia-smi`, `!nvcc --version`),
   - `git clone` repozitorija (grana `cuda`), build, pokretanje benchmarka,
   - montiranje Google Drivea i kopiranje `results/` na Drive (sesija se briše nakon prekida).
2. **CMake opcija `CROWD_CUDA`** (podrazumijevano `OFF`, da lokalni Windows/MinGW build ostane isti):
   - `enable_language(CUDA)`, `CMAKE_CUDA_ARCHITECTURES 75`,
   - nove datoteke `src/cuda/*.cu`, posebna biblioteka `crowd_cuda`,
   - na Colabu build sa `-DCROWD_CUDA=ON -DCROWD_VIZ=OFF -DCROWD_NATIVE=OFF`.
3. **Argument `--backend cpu|cuda`** u `crowd_bench`, sa istim CSV izlazom kao OpenMP verzija, uz dodatne kolone: `backend`, `block_size`, `h2d_ms`, `d2h_ms` (vrijeme kopiranja).
4. **Makro za provjeru grešaka** `CUDA_CHECK(...)` oko svakog CUDA poziva, i `cudaGetLastError()` nakon svakog kernela.
5. **Mjerenje vremena:** `cudaEvent_t` (`cudaEventRecord` / `cudaEventElapsedTime`) po fazi. Kernel poziv se vraća odmah, pa `std::chrono` bez `cudaDeviceSynchronize()` mjeri pogrešno.
6. **Hello world** (sabiranje dva niza) kao prvi korak, da se potvrdi da toolchain na Colabu radi.

## 2. Ispravnost

Bit-identičnost sa CPU verzijom **nije realan cilj**: GPU koristi FMA (`a*b+c` u jednoj instrukciji) i drugačiji redoslijed operacija u float aritmetici, pa se pozicije razlikuju u zadnjim bitovima, a razlika s vremenom raste.

Umjesto hash testa koristi se:
- **poređenje nakon 1 koraka**: maksimalna razlika pozicija i brzina CPU vs GPU mora biti reda `1e-5`,
- **isti broj susjeda** po agentu nakon faze 2 (k-nearest je diskretan, pa se tu očekuje tačno poklapanje, osim kod jednakih udaljenosti),
- **metrike nakon cijele simulacije** (broj stiglih agenata, broj sudara, prosječno vrijeme dolaska) u granicama šuma,
- opcionalno `-fmad=false` u `nvcc` za provjeru da li razlika dolazi samo od FMA.

## 3. Struktura podataka na GPU-u

- Agenti ostaju u SoA obliku (`x, y, vx, vy, gx, gy` kao zasebni nizovi), što odgovara GPU-u (*coalesced* pristup memoriji: susjedne niti čitaju susjedne adrese).
- Mapa, zidni segmenti (`walls_` SoA) i navigacijsko polje računaju se **jednom na CPU-u** i kopiraju na GPU pri inicijalizaciji. Kandidat za `__constant__` memoriju je mali skup parametara (`radius`, `v_max`, `horizon_T`, `dt`).
- **Glavno pravilo:** podaci ostaju na GPU-u kroz sve korake. Kopiranje na CPU samo za metrike (svakih N koraka) ili na kraju.

## 4. Faze prenosa (redoslijed rada)

Svaka faza se mjeri i zapisuje kao poseban eksperiment u `docs/cuda-log.md` (numeracija se nastavlja od EXP-016).

### Faza A: ORCA na GPU-u, grid i k-nearest na CPU-u (hibrid)

- Kernel `update_agents_kernel`: jedna nit po agentu, sadržaj kao `update_agent(i, ...)`.
- Svaki korak: CPU gradi grid i liste susjeda, kopira `neighbor_ids_` i `cur_` na GPU, kernel računa `next_`, kopira se nazad.
- Prepreke: `orca.cpp` funkcije označiti sa `__host__ __device__`; LP (`linearProgram2/3`) bez rekurzije i dinamičke alokacije; bafer ograničenja fiksne veličine.
- **Cilj:** prva verzija koja radi i daje ispravan rezultat. Očekuje se da je spora zbog kopiranja u svakom koraku; to je i prvi mjerni podatak (koliki dio vremena je kopiranje).

### Faza B: k-nearest na GPU-u

- Kernel `k_nearest_kernel`: jedna nit po agentu, obilazi ćelije grida od najbliže (isti algoritam kao EXP-006), top-k u lokalnom nizu `MAX_K`.
- Grid se još gradi na CPU-u i kopira (`cell_start_`, `sorted_ids_`, `sx_`, `sy_`).
- Varijanta: spajanje faza 2 i 3 u jedan kernel (kao EXP-009). Na GPU-u se ovo može više isplatiti jer lista susjeda ne mora ići kroz globalnu memoriju.

### Faza C: gradnja grida na GPU-u

Counting sort u tri koraka, isto kao u `grid.cpp`:
1. kernel: ćelija svakog agenta + histogram sa `atomicAdd`,
2. prefix sum: `cub::DeviceScan::ExclusiveSum` (ili `thrust::exclusive_scan`),
3. kernel: scatter u `sorted_ids_` (`atomicAdd` na kursor ćelije).

Alternativa: sortiranje parova (ćelija, ID) sa `cub::DeviceRadixSort` pa granice ćelija. Jednostavnije je i deterministično, a može biti brže. Porediti obje varijante.

Nakon ove faze **cijeli korak je na GPU-u**, a kopiranje u svakom koraku nestaje.

### Faza D: optimizacije (po izboru, vođeno mjerenjem)

- **Veličina bloka** 64 / 128 / 256 / 512 (pandan izboru chunka kod OpenMP-a).
- **Reorder agenata po ćeliji** (već postoji `reorder_by_grid_cell`): na GPU-u je još važniji, jer niti istog warpa tada čitaju susjedne podatke.
- **Divergencija warpa:** ORCA ima mnogo grananja, a agenti kraj zida rade više posla. Mjeriti efikasnost warpa u Nsight Compute (`ncu`, ako radi na Colabu) ili posredno preko vremena za scenarije sa i bez zidova.
- **Shared memory** za zidne segmente ili susjedne ćelije, ako profiler pokaže da je pristup memoriji usko grlo.
- **Pinned memory** (`cudaMallocHost`) za brže kopiranje metrika nazad.

## 5. Plan mjerenja

| Šta | Vrijednosti |
|---|---|
| Broj agenata N | 1k, 5k, 10k, 20k, 50k, 100k (GPU se očekuje isplativ tek kod velikih N) |
| Scenariji | isti kao kod OpenMP-a (bez zidova, sa mapom) |
| Po fazi | grid, k-nearest, ORCA, kopiranje H2D/D2H, ukupno po koraku |
| Ponavljanja | isti broj kao za OpenMP, uz zagrijavanje (prvi CUDA poziv je spor zbog inicijalizacije konteksta) |

## 6. Rizici i ograničenja Colaba

| Rizik | Mjera |
|---|---|
| Sesija se briše nakon neaktivnosti ili nekoliko sati | rezultati odmah na Google Drive; kod uvijek na GitHubu |
| GPU kvota se potroši | mjerenja ne ostavljati za kraj; prvo kratke probe, puna mjerenja u jednom navratu |
| Nije zagarantovana ista kartica | ispisati `nvidia-smi` u log svakog mjerenja |
| Lokalno nema `nvcc` | CUDA kod iza opcije `CROWD_CUDA`, da lokalni build i testovi rade kao do sada |
| ORCA kod koristi STL/`std::` funkcije koje nisu dostupne na GPU-u | izdvojiti čiste matematičke funkcije u zaglavlje sa `__host__ __device__` |