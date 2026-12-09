# Run the Windows build natively (build/win64/FlatOut2/FlatOut2.exe) from build/run/, as run.sh does on Linux.
#
#   tools/recomp/run-win.ps1 [-Background] [-Seconds N] [-- extra args for the exe]
#
# build/run/gamedata/ must hold the game (run.sh made it on Linux; here a plain copy of the install will do).
# Log: build/run/log.txt (stdout and stderr), the previous one in log.prev.txt.
# Env: as run.sh (FO2_*, NFSU2_*, DXVK_*). FO2_TEXTURE_PACK defaults to build/upscale/pack when it has an index.txt.
#
# -Background: for tests while the user works: muted, windowed, never activated, and the window is pushed behind every
#   other window, outside the visible desktop, as soon as it exists. FO2_FULLSCREEN=0 also writes "windowed" into the
#   game's options.cfg, so the user's options.cfg is saved before and put back afterwards.
# -Seconds N: stop the game after N seconds (0 = wait until it exits).
param([switch]$Background, [int]$Seconds = 0, [Parameter(ValueFromRemainingArguments = $true)][string[]]$GameArgs = @())
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path "$PSScriptRoot/../..").Path
$exe = Join-Path $root 'build/win64/FlatOut2/FlatOut2.exe'
$run = Join-Path $root 'build/run'
if (-not (Test-Path $exe)) { throw "no $exe" }
if (-not (Test-Path "$run/gamedata/FlatOut2.exe")) { throw "no game in $run/gamedata" }
if (-not (Test-Path env:FO2_TEXTURE_PACK) -and (Test-Path "$root/build/upscale/pack/index.txt")) {
    $env:FO2_TEXTURE_PACK = (Resolve-Path "$root/build/upscale/pack").Path
}

$options = "$run/gamedata/Savegame/options.cfg"
$optionsSaved = $null
if ($Background) {
    $env:FO2_FULLSCREEN = '0'
    $env:SDL_WINDOW_ACTIVATE_WHEN_SHOWN = '0'   # SDL3 hint: show without activating
    $env:SDL_AUDIO_DRIVER = 'dummy'             # muted: SDL3's silent audio device
    if (Test-Path $options) { $optionsSaved = "$options.run-win"; Copy-Item $options $optionsSaved -Force }
    if (-not ('Fo2.Win' -as [type])) { Add-Type -Namespace Fo2 -Name Win -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
'@ }
}

Set-Location $run
if (Test-Path log.txt) { Move-Item -Force log.txt log.prev.txt }
"FlatOut 2 (recompiled, Windows x64), $(Get-Date), texture pack: $($env:FO2_TEXTURE_PACK)" | Set-Content log.txt
$argLine = ($GameArgs | ForEach-Object { '"' + $_ + '"' }) -join ' '
# cmd merges stdout and stderr into the log, as run.sh's tee does
$shell = Start-Process cmd -ArgumentList "/c `"`"$exe`" $argLine >> log.txt 2>&1`"" -WorkingDirectory $run -WindowStyle Hidden -PassThru

$game = $null
$hidden = $false
$stopped = $false
$start = Get-Date
try {
    while (-not $shell.HasExited) {
        if (-not $game) { $game = Get-Process FlatOut2 -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Select-Object -First 1 }
        if ($Background -and $game -and -not $hidden) {
            $game.Refresh()
            $h = $game.MainWindowHandle
            if ($h -ne [IntPtr]::Zero) {
                # HWND_BOTTOM, SWP_NOSIZE | SWP_NOACTIVATE; x far right of any monitor
                [void][Fo2.Win]::SetWindowPos($h, [IntPtr]1, 20000, 0, 0, 0, 0x0001 -bor 0x0010)
                $hidden = $true
            }
        }
        if ($Seconds -gt 0 -and ((Get-Date) - $start).TotalSeconds -ge $Seconds) {
            if ($game) { Stop-Process -Id $game.Id -Force -ErrorAction SilentlyContinue }
            $stopped = $true
            break
        }
        Start-Sleep -Milliseconds 50
    }
    $shell.WaitForExit(10000) | Out-Null
    if ($stopped) { "[run-win] stopped after $Seconds s" | Add-Content log.txt }
} finally {
    if ($optionsSaved) { Move-Item -Force $optionsSaved $options }
}
