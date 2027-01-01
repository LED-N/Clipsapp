# Local, opt-in performance measurements. No desktop capture, installer or online access.
[CmdletBinding()]
param(
    [ValidateSet('Playback','Opening','Endurance','Tray','Selection','Browse','Packets','Replay')]
    [string]$Scenario='Playback',
    [switch]$Reference,
    [ValidateRange(0,1200)][int]$Cycles=0,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}$')][string]$Name
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).ProviderPath
$build=Join-Path $root 'build\windows'
$qa=Join-Path $root 'build\qa05'
$exe=Join-Path $build 'clipsapp_quick_tests.exe'
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) {throw "Compilez d’abord la configuration Release de Clipsapp."}
foreach ($p in @($root,(Join-Path $root 'build'),$build,$qa,$exe)) {
    if ((Test-Path -LiteralPath $p) -and ((Get-Item -LiteralPath $p -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Emplacement de test indirect refusé. $p"
    }
}
if ($Reference -and $Scenario -in 'Packets','Replay') {throw 'Ces scénarios isolent le replay et ne possèdent pas de variante témoin.'}
if ($Cycles -and $Scenario -in 'Packets','Replay') {throw 'Le nombre de cycles est fixe pour ce test du replay.'}
if (!$Name) {
    $suffix=if($Reference){'-reference'}else{''}
    $Name=$Scenario.ToLowerInvariant()+$suffix+'-'+(Get-Date -Format 'yyyyMMdd-HHmmss-fff')
}
$file=Join-Path $qa ($Name+'.txt')
if (Test-Path -LiteralPath $file) {throw "Résultats déjà présents. $file"}
if (!$Cycles) {
    $Cycles=@{Playback=80;Opening=24;Endurance=360;Tray=48;Selection=40;Browse=10;Packets=3;Replay=3}[$Scenario]
}
if ($Cycles -lt 3 -or ($Scenario -in 'Selection','Browse' -and $Cycles -gt 60)) {
    throw 'Choisissez 3 à 60 cycles pour la bibliothèque, 3 à 1 200 pour la lecture.'
}
# Pass settings to the child only. Ignore any active recording / measurement
# override in the shell that launched the script.
$start=[Diagnostics.ProcessStartInfo]::new()
$start.FileName=$exe
$start.WorkingDirectory=$build
$start.UseShellExecute=$false
$start.CreateNoWindow=$true
$envTest=$start.EnvironmentVariables
foreach ($key in @($envTest.Keys)) {
    if ($key -like 'CLIPSAPP_*' -or $key -like 'QTEST_*') {$envTest.Remove($key)}
}
$envTest['QT_QPA_PLATFORM']='windows'
$envTest['PATH']="$root\.tools\Tools\mingw1310_64\bin;$root\.tools\bin;$build;"+$envTest['PATH']
$envTest['CLIPSAPP_QUICK_METRICS']='1'
$envTest['CLIPSAPP_QUICK_QHD']='1'
$envTest['CLIPSAPP_QA_MEMORY']='1'
$envTest['CLIPSAPP_QA_CYCLES']=[string]$Cycles
$envTest['CLIPSAPP_QA_NATURAL']='1'
$envTest['QTEST_FUNCTION_TIMEOUT']=[string][math]::Max(600000,$Cycles*8000+200000)
if ($Reference) {$envTest['CLIPSAPP_QA_BEFORE']='1'}
$test='playbackMetrics'
# Listen to the player's signals in every video run. Qt Test's polling
# helper introduces 10 ms stalls in the window whose timing we measure.
if ($Scenario -in 'Playback','Endurance','Opening','Tray') {
    $envTest['CLIPSAPP_QA_FRAME_CLOCK']='1'
}
if ($Scenario -in 'Playback','Endurance') {
    $envTest['CLIPSAPP_QA_EXTRA_IDLE']='6500'
    $envTest['CLIPSAPP_QA_EVERY']='40'
}
switch ($Scenario) {
    'Opening' {
        $envTest['CLIPSAPP_QA_FRESH']='1'
        $envTest['CLIPSAPP_QA_SHORT_RUN']='1'
    }
    'Tray' {
        $envTest['CLIPSAPP_QA_HIDE_EVERY']='12'
        $envTest['CLIPSAPP_QA_SHORT_RUN']='1'
    }
    'Selection' { $test='metrics'; $envTest['CLIPSAPP_QA_SELECTIONS']='36' }
    'Browse' { $test='metrics'; $envTest['CLIPSAPP_QA_BROWSE']=[string]$Cycles }
    'Packets' { $test='metrics'; $envTest['CLIPSAPP_QA_PAGES']='1' }
    'Replay' { $test='recordAndReplay'; $envTest['CLIPSAPP_QA_BUFFER']='1' }
}
[void][IO.Directory]::CreateDirectory($qa)
$work=New-Item -ItemType Directory -Path (Join-Path $qa ('measure-'+[guid]::NewGuid().ToString('N')))
$envTest['TEMP']=$work.FullName
$envTest['TMP']=$work.FullName
$start.Arguments=$test+' -maxwarnings 32000 -o "'+$file+',txt"'
$hash=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
Write-Output "Qt Quick x64  $hash"
Write-Output "$Scenario  $file"
$process=[Diagnostics.Process]::Start($start)
try {
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) {
        if (Test-Path -LiteralPath $file) {Get-Content -LiteralPath $file -Encoding utf8 -Tail 10}
        throw "Échec de la mesure. $file"
    }
} finally {
    $process.Dispose()
    # Do not delete unknown content in case a benchmark failed.
    if ([IO.Directory]::Exists($work.FullName) -and !(Get-ChildItem -LiteralPath $work.FullName -Force)) {
        [IO.Directory]::Delete($work.FullName,$false)
    }
}
if ($hash -ne (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash) {throw 'Le programme de mesure a changé pendant le test.'}
$lines=Get-Content -LiteralPath $file -Encoding utf8
if (!($lines -match 'Totals: .*0 failed, 0 skipped') -or !($lines -match ' MEM ')) {throw "Mesures incomplètes. $file"}
if ($test -eq 'playbackMetrics' -and @($lines -match ' PLAYBACK ').Count -ne $Cycles) {throw 'Mesures de lecture incomplètes.'}
if ($test -eq 'playbackMetrics' -and
    (@($lines -match ' DECODE ').Count -ne $Cycles -or @($lines -match ' TRANSPORT ').Count -ne $Cycles)) {
    throw 'Mesures de première image incomplètes.'
}
if ($Scenario -eq 'Selection' -and @($lines -match ' TIME return-\d+ ').Count -ne 36) {throw 'Mesures de sélection incomplètes.'}
# Keep the executable identity with the actual run so comparisons never mix builds.
$conditions="CLIPSAPP_METRICS 1 $Scenario $Cycles $([int]$Reference.IsPresent) $hash"
[IO.File]::AppendAllText($file,[Environment]::NewLine+$conditions+[Environment]::NewLine,[Text.Encoding]::ASCII)
$lines | Where-Object {$_ -match 'Totals:| MEM (idle-512|ready|settled|hidden|restored|browsed|after-tabs|packets-60|packets-240|buffer-released|before-replay|stop-\d+) '} |
    ForEach-Object {$_ -replace '^QINFO +: QuickTests::[A-Za-z]+\(\) ',''}
