# Tests SMLoader-Setup.exe in silent mode against a fake game folder in %TEMP%. The real game is not touched,
# but the per-user Apps & features entry is rewritten (run Setup on the real game afterwards).
#
#   .\installer\test-setup.ps1 [-Exe build\SMLoader-Setup.exe] [-OldDll <winmm.dll of an older release>]
param(
    [string]$Exe = (Join-Path (Split-Path $PSScriptRoot -Parent) 'build\SMLoader-Setup.exe'),
    [string]$OldDll
)
$ErrorActionPreference = 'Stop'
$payload = Join-Path (Split-Path $PSScriptRoot -Parent) 'build\winmm.dll'
$game = Join-Path $env:TEMP 'SMLoaderSetupTest\Scrap Mechanic'
$rel = Join-Path $game 'Release'
$sm = Join-Path $game 'SMLoader'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SMLoader'
$script:fails = 0

function Reset-Game {
    Remove-Item (Split-Path $game -Parent) -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $rel | Out-Null
    Set-Content (Join-Path $rel 'ScrapMechanic.exe') 'fake game'
}
function Run-Setup([string[]]$SetupArgs) {
    # Windows PowerShell joins -ArgumentList with spaces and no quotes, so quote what has spaces.
    $quoted = $SetupArgs | ForEach-Object { if ($_ -match ' ') { "`"$_`"" } else { $_ } }
    $p = Start-Process -FilePath $Exe -ArgumentList $quoted -Wait -PassThru
    return $p.ExitCode
}
function Check([string]$name, [bool]$ok) {
    if ($ok) { Write-Host "  PASS  $name" } else { Write-Host "  FAIL  $name" -ForegroundColor Red; $script:fails++ }
}
function Same-File($a, $b) { (Test-Path $a) -and (Test-Path $b) -and ((Get-FileHash $a).Hash -eq (Get-FileHash $b).Hash) }
function Wait-Gone($path, $seconds = 10) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Test-Path $path) -and (Get-Date) -lt $end) { Start-Sleep -Milliseconds 200 }
    -not (Test-Path $path)
}

Write-Host 'T1 fresh install'
Reset-Game
$code = Run-Setup @('/S', "/D=$game")
Check 'exit code 0' ($code -eq 0)
Check 'winmm.dll is the payload' (Same-File (Join-Path $rel 'winmm.dll') $payload)
Check 'SMLoader\mods created' (Test-Path (Join-Path $sm 'mods\Put mods here.txt'))
Check 'uninstall.exe copied' (Test-Path (Join-Path $sm 'uninstall.exe'))
$reg = Get-ItemProperty $key -ErrorAction SilentlyContinue
Check 'Apps & features entry points here' ($reg -and $reg.InstallLocation -eq $game -and $reg.DisplayVersion)
Check 'no example mods by default' (@(Get-ChildItem (Join-Path $sm 'mods') -Filter *.dll).Count -eq 0)
Check 'installer.log written' ((Get-Content (Join-Path $sm 'installer.log') -Raw) -match 'Install finished')

Write-Host 'T2 reinstall with examples, pointing /D at the Release folder'
Set-Content (Join-Path $sm 'mods\MyMod.dll') 'user mod'
$code = Run-Setup @('/S', '/examples', "/D=$rel")
Check 'exit code 0' ($code -eq 0)
Check 'example mods copied' (@(Get-ChildItem (Join-Path $sm 'mods') -Filter *.dll).Count -ge 9)
Check 'user mod kept' ((Get-Content (Join-Path $sm 'mods\MyMod.dll')) -eq 'user mod')
Check 'no SMLoader folder inside Release' (-not (Test-Path (Join-Path $rel 'SMLoader')))

if ($OldDll) {
    Write-Host 'T3 update from an older release'
    Copy-Item $OldDll (Join-Path $rel 'winmm.dll') -Force
    $code = Run-Setup @('/S', "/D=$game")
    Check 'exit code 0' ($code -eq 0)
    Check 'winmm.dll updated to the payload' (Same-File (Join-Path $rel 'winmm.dll') $payload)
    Check 'no backup made of an SMLoader release' (-not (Test-Path (Join-Path $rel 'winmm.dll.smloader-backup')))
}

Write-Host 'T4 another winmm.dll is kept and restored'
Reset-Game
Set-Content (Join-Path $rel 'winmm.dll') 'someone else''s proxy'
$code = Run-Setup @('/S', "/D=$game")
Check 'exit code 0' ($code -eq 0)
Check 'foreign dll moved to backup' ((Get-Content (Join-Path $rel 'winmm.dll.smloader-backup')) -eq 'someone else''s proxy')
Check 'winmm.dll is the payload' (Same-File (Join-Path $rel 'winmm.dll') $payload)
$code = Run-Setup @('/uninstall', '/S', "/D=$game")
Check 'uninstall exit code 0' ($code -eq 0)
Check 'foreign dll put back' ((Get-Content (Join-Path $rel 'winmm.dll')) -eq 'someone else''s proxy')
Check 'backup gone' (-not (Test-Path (Join-Path $rel 'winmm.dll.smloader-backup')))
Check 'Apps & features entry removed' (-not (Test-Path $key))

Write-Host 'T5 refuses while the game runs'
Reset-Game
$fakeGame = Join-Path $rel 'ScrapMechanic.exe'
Copy-Item "$env:WINDIR\System32\PING.EXE" $fakeGame -Force
$proc = Start-Process $fakeGame -ArgumentList '-n', '30', '127.0.0.1' -WindowStyle Hidden -PassThru
Start-Sleep -Milliseconds 500
$code = Run-Setup @('/S', "/D=$game")
Check 'exit code 2' ($code -eq 2)
Check 'nothing installed' (-not (Test-Path (Join-Path $rel 'winmm.dll')))
Stop-Process $proc -Force
$proc.WaitForExit()

Write-Host 'T6 uninstall from Apps & features (SMLoader\uninstall.exe), mods kept'
Reset-Game
Run-Setup @('/S', "/D=$game") | Out-Null
Set-Content (Join-Path $sm 'mods\MyMod.dll') 'user mod'
$un = (Get-ItemProperty $key).QuietUninstallString
Check 'QuietUninstallString set' ($un -match 'uninstall\.exe" /uninstall /S$')
$p = Start-Process -FilePath (Join-Path $sm 'uninstall.exe') -ArgumentList '/uninstall', '/S' -Wait -PassThru
Check 'relaunch exit code 0' ($p.ExitCode -eq 0)
Check 'winmm.dll removed' (Wait-Gone (Join-Path $rel 'winmm.dll'))
Check 'uninstall.exe removed' (Wait-Gone (Join-Path $sm 'uninstall.exe'))
Check 'user mod kept' (Test-Path (Join-Path $sm 'mods\MyMod.dll'))
Check 'Apps & features entry removed' (Wait-Gone $key)
$end = (Get-Date).AddSeconds(10)
while ((Get-ChildItem $env:TEMP -Filter 'SMLoader-uninstall-*.exe') -and (Get-Date) -lt $end) { Start-Sleep -Milliseconds 250 }
Check 'temporary uninstaller copy deleted itself' (-not (Get-ChildItem $env:TEMP -Filter 'SMLoader-uninstall-*.exe'))

Write-Host 'T7 uninstall /purge recycles the SMLoader folder'
Reset-Game
Run-Setup @('/S', "/D=$game") | Out-Null
$code = Run-Setup @('/uninstall', '/S', '/purge', "/D=$game")
Check 'exit code 0' ($code -eq 0)
Check 'SMLoader folder gone' (-not (Test-Path $sm))
Check 'winmm.dll removed' (-not (Test-Path (Join-Path $rel 'winmm.dll')))

Write-Host 'T8 wrong folder'
$code = Run-Setup @('/S', "/D=$env:TEMP\SMLoaderSetupTest\nothing here")
Check 'exit code 3' ($code -eq 3)

Remove-Item (Split-Path $game -Parent) -Recurse -Force -ErrorAction SilentlyContinue
if ($script:fails) { Write-Host "$script:fails check(s) failed" -ForegroundColor Red; exit 1 }
Write-Host 'All checks passed'
