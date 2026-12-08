# Pokrece crowd_bench i dopisuje rezultate u results\bench.csv.
#   -Label      oznaka eksperimenta (kolona label)
#   -Repeats    broj ponavljanja (uzima se medijan)
#   -Threads    lista brojeva OpenMP niti
#   -Schedules  lista rasporeda: static, dynamic,64, guided,16 ... (kolona schedule)
#   -N          opcionalno: samo jedna velicina (bez -N: disk 1k/5k/10k/20k, mapa 4 velicine)
#   -ReorderInterval K (EXP-011: 0 iskljucuje, >0 preuredjuje svakih K koraka)
#   -ParallelGridBuild ukljucuje EXP-012 paralelnu gradnju mreze
#   -SimdWalls  ukljucuje EXP-014 SIMD filter zidova
#   -SimdKnn    ukljucuje EXP-015 SIMD racunanje d2 u k_nearest
#   -MeasureSteps broj mjerenih koraka po ponavljanju (podrazumijevano 100)
#   -Map        opcionalno: ASCII mapa (npr. maps\stubovi_mini.txt); bez nje antipodalni disk
#   -CrossFlow  na mapi usmjerava pola agenata na suprotnu stranu
#   -DiscardFirst odbacuje jedan dodatni puni prolaz kao zagrijavanje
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
    [int]$ReorderInterval = 0,
    [int]$MeasureSteps = 100,
    [string]$Map = "",
    [switch]$CrossFlow,
    [switch]$Fused,      # faze 2 i 3 spojene (EXP-009); bez ovoga odvojene
    [switch]$ParallelGridBuild,
    [switch]$SimdWalls,
    [switch]$SimdKnn,
    [switch]$DiscardFirst,
    [string]$Exe = "$PSScriptRoot\..\build\crowd_bench.exe",
    [string]$Csv = "$PSScriptRoot\..\results\bench.csv"
)
$exe = [System.IO.Path]::GetFullPath($Exe)
$csv = [System.IO.Path]::GetFullPath($Csv)
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw "crowd_bench executable not found: $exe"
}
New-Item -ItemType Directory -Force (Split-Path -Parent $csv) | Out-Null

$processors = @(Get-CimInstance -ClassName Win32_Processor)
if ($processors.Count -eq 0) {
    throw "Unable to query CPU metadata from Win32_Processor."
}
$env:CROWD_CPU_NAME = [string]$processors[0].Name
$env:CROWD_PHYSICAL_CORES = [string](($processors | Measure-Object -Property NumberOfCores -Sum).Sum)
$env:CROWD_LOGICAL_PROCESSORS = [string](($processors | Measure-Object -Property NumberOfLogicalProcessors -Sum).Sum)
$env:OMP_PROC_BIND = "close"
$env:OMP_PLACES = "cores"

foreach ($t in $Threads) {
    $env:OMP_NUM_THREADS = [string]$t
    foreach ($s in $Schedules) {
        $common = @("--csv", $csv, "--label", $Label, "--threads", $t,
                    "--schedule", $s, "--reorder", $ReorderInterval,
                    "--measure-steps", $MeasureSteps)
        if ($CrossFlow) { $common += "--cross-flow" }
        if ($Fused) { $common += "--fused" }
        if ($ParallelGridBuild) { $common += "--parallel-grid-build" }
        if ($SimdWalls) { $common += "--simd-walls" }
        if ($SimdKnn) { $common += "--simd-knn" }
        if ($DiscardFirst) { $common += "--discard-first" }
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
        if ($LASTEXITCODE -ne 0) {
            throw "crowd_bench failed with exit code $LASTEXITCODE (threads=$t, schedule=$s)."
        }
    }
}
