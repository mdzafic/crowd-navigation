# Pokrece crowd_bench i dopisuje rezultate u results\bench.csv.
#   -Label    oznaka eksperimenta (kolona label)
#   -Repeats  broj ponavljanja (uzima se medijan)
#   -Threads  lista brojeva OpenMP niti; za svaki se radi poseban prolaz
#   -Map      opcionalno: ASCII mapa (npr. maps\stubovi.txt); bez nje antipodalni disk
# Primjer: .\scripts\run_bench.ps1 -Label EXP-007 -Repeats 15 -Threads 1,2,4,8
# Sa -Map se koriste 4 podrazumijevane velicine i 7 ponavljanja (vidi main.cpp).
param(
    [string]$Label = "EXP-001",
    [int]$Repeats = 15,
    [int[]]$Threads = @(1),
    [string]$Map = ""
)
$exe = "$PSScriptRoot\..\build\crowd_bench.exe"
$csv = "$PSScriptRoot\..\results\bench.csv"
New-Item -ItemType Directory -Force "$PSScriptRoot\..\results" | Out-Null

# Napomena: OMP_PROC_BIND/OMP_PLACES se ne postavljaju -- libgomp na Windowsu
# ne podrzava afinitet niti ("Affinity not supported on this configuration").

foreach ($t in $Threads) {
    if ($Map -ne "") {
        & $exe --map $Map --csv $csv --label $Label --threads $t
    } else {
        & $exe $Repeats --csv $csv --label $Label --threads $t
    }
}
