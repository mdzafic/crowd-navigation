# Pokrece crowd_bench i dopisuje rezultate u results\bench.csv.
#   -Label      oznaka eksperimenta (kolona label)
#   -Repeats    broj ponavljanja (uzima se medijan)
#   -Threads    lista brojeva OpenMP niti
#   -Schedules  lista rasporeda: static, dynamic,64, guided,16 ... (kolona schedule)
#   -N          opcionalno: samo jedna velicina (bez -N: disk 1k/5k/10k/20k, mapa 4 velicine)
#   -Map        opcionalno: ASCII mapa (npr. maps\stubovi_mini.txt); bez nje antipodalni disk
# Za svaku kombinaciju (niti x raspored) radi se poseban prolaz.
# Primjeri:
#   .\scripts\run_bench.ps1 -Label EXP-007 -Repeats 15 -Threads 1,2,4,8
#   .\scripts\run_bench.ps1 -Label EXP-008 -Threads 4,8 -Schedules static,"dynamic,64" -N 20000
#   .\scripts\run_bench.ps1 -Label EXP-008-map -Threads 4 -Map maps\stubovi_mini.txt -N 4368 -Repeats 5
param(
    [string]$Label = "EXP-001",
    [int]$Repeats = 15,
    [int[]]$Threads = @(1),
    [string[]]$Schedules = @("dynamic,64"),   # podrazumijevano od EXP-008
    [int]$N = 0,
    [string]$Map = "",
    [switch]$Fused      # faze 2 i 3 spojene (EXP-009); bez ovoga odvojene
)
$exe = "$PSScriptRoot\..\build\crowd_bench.exe"
$csv = "$PSScriptRoot\..\results\bench.csv"
New-Item -ItemType Directory -Force "$PSScriptRoot\..\results" | Out-Null

# Napomena: OMP_PROC_BIND/OMP_PLACES se ne postavljaju -- libgomp na Windowsu
# ne podrzava afinitet niti ("Affinity not supported on this configuration").

foreach ($t in $Threads) {
    foreach ($s in $Schedules) {
        $common = @("--csv", $csv, "--label", $Label, "--threads", $t, "--schedule", $s)
        if ($Fused) { $common += "--fused" }
        if ($Map -ne "") {
            if ($N -gt 0) {
                & $exe --map $Map $N $Repeats @common
            } else {
                & $exe --map $Map @common   # 4 podrazumijevane velicine, 7 ponavljanja
            }
        } else {
            if ($N -gt 0) { $common += @("--n", $N) }
            & $exe $Repeats @common
        }
    }
}
