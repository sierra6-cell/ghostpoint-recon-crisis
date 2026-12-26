# Copies what the campaign needs to run into one folder, to try it on another PC.
# Run again after every build: only what changed is copied, and what is gone is removed.
#   powershell -ExecutionPolicy Bypass -File update-portable.ps1 -Build <dist\x64-win-rwdi> -Mod <packages\GhostRecon> -Out <folder>
param(
    [Parameter(Mandatory)] [string]$Build,
    [Parameter(Mandatory)] [string]$Mod,
    [Parameter(Mandatory)] [string]$Out,
    # more mod folders the game reads (the graphics build's loose relief maps and
    # water: data, o, eden, water, ...)
    [string[]]$Extra = @()
)
$ErrorActionPreference = 'Stop'
# (from a .bat with -File, "-Extra a,b,c" arrives as one string)
$Extra = @($Extra | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
foreach ($part in $Extra) {
    if (-not (Test-Path -LiteralPath "$Mod\$part")) { throw "Not found: $Mod\$part" }
}

if (Get-Process PoseidonTools -ErrorAction SilentlyContinue) { throw 'A mod build may be running. Wait until it has finished.' }
foreach ($need in "$Build\PoseidonGame.exe", "$Mod\AddOns\gr.pbo", "$Mod\bin\config.bin") {
    if (-not (Test-Path -LiteralPath $need)) { throw "Not found: $need" }
}
$marker = Join-Path $Out 'README.txt'
if ((Test-Path -LiteralPath $Out) -and (Get-ChildItem -LiteralPath $Out -Force) -and
    -not ((Test-Path -LiteralPath $marker) -and (Select-String -LiteralPath $marker -Pattern 'portable folder' -Quiet))) {
    throw "$Out already holds something else."
}

function Copy-Folder([string]$From, [string]$To, [string[]]$More) {
    robocopy $From $To /NJH /NJS /NDL /NP /R:2 /W:2 @More
    if ($LASTEXITCODE -ge 8) { throw "Copying $From failed ($LASTEXITCODE)" }
}

New-Item -ItemType Directory -Force "$Out\game", "$Out\mods\GhostRecon" | Out-Null
Copy-Folder $Build "$Out\game" @('PoseidonGame.exe', 'OpenAL32.dll', 'OpenAL-Soft.LICENSE.txt')

# the Visual C++ runtime, next to the exe
$runtime = 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'
$vs = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT",
                    "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory -ErrorAction SilentlyContinue |
    Sort-Object { [version](Split-Path (Split-Path (Split-Path $_.FullName)) -Leaf) } | Select-Object -Last 1
if (-not $vs) { throw 'No Visual C++ runtime found to copy.' }
Copy-Folder $vs.FullName "$Out\game" $runtime

# What the game reads. The rest of the mod folder (models, sights, textures...) is only for building it.
$parts = @('AddOns', 'bin', 'Dta', 'gr', 'icons', 'islands', 'missions', 'Sounds') + $Extra
foreach ($part in $parts) {
    if (Test-Path -LiteralPath "$Mod\$part") { Copy-Folder "$Mod\$part" "$Out\mods\GhostRecon\$part" @('/MIR', '/XF', '*.before-*', '*.new') }
}
Copy-Item -LiteralPath "$PSScriptRoot\Start.bat", "$PSScriptRoot\README.txt" -Destination $Out -Force

# check: the same files, sizes and times
$bad = 0
foreach ($part in $parts) {
    if (-not (Test-Path -LiteralPath "$Mod\$part")) { continue }
    $root = (Resolve-Path -LiteralPath "$Mod\$part").Path
    Get-ChildItem -LiteralPath $root -Recurse -File | Where-Object { $_.Name -notlike '*.before-*' -and $_.Name -notlike '*.new' } | ForEach-Object {
        $copy = Get-Item -LiteralPath ("$Out\mods\GhostRecon\$part" + $_.FullName.Substring($root.Length)) -ErrorAction SilentlyContinue
        if (-not $copy -or $copy.Length -ne $_.Length) { $bad++; "Differs: $($_.FullName)" }
    }
}
if ($bad) { throw "$bad files differ." }
$all = Get-ChildItem -LiteralPath $Out -Recurse -File | Measure-Object Length -Sum
'Done: {0} files, {1:N0} MB in {2}' -f $all.Count, ($all.Sum / 1MB), $Out
exit 0
