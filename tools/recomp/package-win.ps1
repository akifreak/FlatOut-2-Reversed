# Pack the Windows build as one zip to install elsewhere (e.g. LANCommander): unzip, run FlatOut2.exe.
#
#   pwsh tools/recomp/package-win.ps1 [-TexturePack] [-GameData <folder>] [-Out <file.zip>]
#
# The zip holds, at its top level:
#   FlatOut2.exe, its DLLs and fo2recomp/   from build/win64/FlatOut2 (run build-win64.sh first)
#   gamedata/                                the game (default build/run/gamedata), with an empty Savegame/:
#                                            every player starts with their own profile and settings
#   texturepack/                             with -TexturePack: the HD pack (build/upscale/pack, ~21 GB)
# The exe finds gamedata/ and texturepack/ in its working directory, which is the install folder when it is started
# from there (LANCommander's default for an action).
param([switch]$TexturePack, [string]$GameData = '', [string]$Out = '')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

$root = (Resolve-Path "$PSScriptRoot/../..").Path
$bin = Join-Path $root 'build/win64/FlatOut2'
if (-not $GameData) { $GameData = Join-Path $root 'build/run/gamedata' }
if (-not $Out) { $Out = Join-Path $root ('build/FlatOut2-recomp-win64' + $(if ($TexturePack) { '-hd' } else { '' }) + '.zip') }
$pack = Join-Path $root 'build/upscale/pack'
if (-not (Test-Path "$bin/FlatOut2.exe")) { throw "no $bin/FlatOut2.exe: run tools/recomp/build-win64.sh" }
if (-not (Test-Path "$GameData/FlatOut2.exe") -or -not (Test-Path "$GameData/data.bfs")) { throw "no game in $GameData" }
if ($TexturePack -and -not (Test-Path "$pack/index.txt")) { throw "no texture pack in $pack" }

# what goes in: zip path -> file
$files = [System.Collections.Generic.List[object]]::new()
function Add-Tree([string]$dir, [string]$prefix, [scriptblock]$skip) {
    $base = (Resolve-Path $dir).Path.TrimEnd('\', '/')
    Get-ChildItem -LiteralPath $base -Recurse -File -Force | ForEach-Object {
        $rel = $_.FullName.Substring($base.Length + 1).Replace('\', '/')
        if (-not ($skip -and (& $skip $rel))) { $files.Add([pscustomobject]@{ Name = $prefix + $rel; File = $_ }) }
    }
}
# logs of earlier runs stay out
Add-Tree $bin '' { param($r) $r -like '*.log' }
Add-Tree $GameData 'gamedata/' { param($r) $r -like 'Savegame/*' -or $r -like '*.log' }
if ($TexturePack) { Add-Tree $pack 'texturepack/' $null }

$total = ($files | ForEach-Object { $_.File.Length } | Measure-Object -Sum).Sum   # Windows PowerShell 5.1 too
"{0} files, {1:N1} GB -> {2}" -f $files.Count, ($total / 1GB), $Out
$tmp = "$Out.part"
if (Test-Path $tmp) { Remove-Item $tmp -Force }
$zip = [System.IO.Compression.ZipFile]::Open($tmp, 'Create')
try {
    [void]$zip.CreateEntry('gamedata/Savegame/')   # the folder the game writes its profiles to
    $done = 0; $shown = -1
    foreach ($f in $files) {
        # the big archives and the BC7 textures hardly shrink: stored, the rest compressed
        $ext = $f.File.Extension.ToLowerInvariant()
        $level = if ($ext -in '.bfs', '.dds' -or $f.File.Length -gt 256MB) { 'NoCompression' } else { 'Optimal' }
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.File.FullName, $f.Name, $level)
        $done += $f.File.Length
        $pct = [int](100 * $done / $total)
        if ($pct -ne $shown -and $pct % 10 -eq 0) { $shown = $pct; "  $pct %" }
    }
} finally { $zip.Dispose() }
Move-Item -Force $tmp $Out
"done: {0} ({1:N1} GB)" -f $Out, ((Get-Item $Out).Length / 1GB)
