# Summarize existing local Qt Test logs. This command never starts the application.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)]
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}\z')][string]$Name,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}\z')][string]$Reference
)
$ErrorActionPreference='Stop'
$root=Join-Path (Split-Path -Parent $PSScriptRoot) 'build\qa05'

function Add-ClipsappTiming([Collections.IDictionary]$metrics,[string]$title,[object[]]$times) {
    $sorted=@($times | Sort-Object)
    $middle=[int][math]::Floor($times.Count/2)
    $metrics["$title, médiane (ms)"]=($sorted[$middle]+$sorted[$times.Count-1-$middle])/2
    $metrics["$title, 95e percentile (ms)"]=$sorted[[int][math]::Ceiling($times.Count*.95)-1]
}

function Read-ClipsappRun([string]$id) {
    $file=Join-Path $root ($id+'.txt')
    $log=Get-Content -LiteralPath $file -Encoding utf8 -Raw
    if ($log -notmatch '(?m)^Totals: \d+ passed, 0 failed, 0 skipped, 0 blacklisted' -or
        $log -notmatch 'Finished testing of QuickTests' -or $log -match 'Maximum amount of warnings|BACKGROUND RELEASE false') {
        throw "Relevé incomplet ou en erreur dans $id."
    }
    $run=[ordered]@{Metadata='';Profile='';IsReference=$false;Window=0;Cycles=0;Metrics=[ordered]@{}}
    if ($log -match '(?m)^CLIPSAPP_METRICS 1 (\w+) (\d+) ([01]) ([0-9A-F]{64})\r?$') {
        $run.Metadata=$Matches[1].ToLowerInvariant()+' '+$Matches[2]+' '+$Matches[4]
        $run.Cycles=[int]$Matches[2]
        $run.IsReference=$Matches[3] -eq '1'
    }
    if ($run.Metadata -and $run.IsReference -ne ($log -match 'MEMORY REFERENCE full backdrop')) {
        throw "Le mode exécuté ne correspond pas au relevé $id."
    }
    $log=$log -replace '(?m)^QINFO\s*:\s*QuickTests::\w+\(\)\s*',''
    if ($log -match '(?m)^OPEN (QSize\(\d+, \d+\) \d+ fps \S+) first image' -or
        $log -match '(?m)^(DEVICE [^\r\n]+)') {
        $run.Profile=$Matches[1]
    } else {throw "Seuls les relevés de lecture et de sélection sont comparables. Fichier $id."}
    $mem=@{}
    foreach ($m in [regex]::Matches($log,'(?m)^MEM (\S+) resident-total [\d.]+ resident-private ([\d.]+) commit-private ([\d.]+) MiB')) {
        $key=$m.Groups[1].Value
        $mem[$key]=[double]$m.Groups[2].Value
    }
    $measures=$run.Metrics
    $times=@()
    $frames=[regex]::Matches($log,'(?m)^PLAYBACK (\d+) count (\d+) wall-ms ([\d.]+)')
    if ($frames.Count) {
        $closed=@()
        $count=0L
        $duration=0.0
        foreach ($m in $frames) {
            $i=$closed.Count
            if ($m.Groups[1].Value -ne [string]$i -or !$mem.ContainsKey("closed-$i")) {throw "Cycle $i incomplet dans $id."}
            $closed+=$mem["closed-$i"]
            $duration+=[double]$m.Groups[3].Value
            $count+=[long]$m.Groups[2].Value
        }
        if ($duration -le 0 -or ($run.Cycles -and $frames.Count -ne $run.Cycles)) {throw "Durée ou nombre de cycles incorrect dans $id."}
        $run.Window=if ($duration/$frames.Count -gt 1000) {'full'} else {'short'}
        $measures['Lectures']=$frames.Count
        $measures['Cadence moyenne (i/s)']=1000*$count/$duration
        $n=[Math]::Min(10,$frames.Count)
        $measures["RAM après fermeture, moyenne sur $n (Mio)"]=($closed | Select-Object -Last 10 | Measure-Object -Average).Average
        $times=@([regex]::Matches($log,'(?m)^ACTION select-\d+ first ([\d.]+)') | ForEach-Object {[decimal]::Parse($_.Groups[1].Value,[Globalization.CultureInfo]::InvariantCulture)})
        if ($times.Count -ne $frames.Count) {throw "Temps de sélection incomplets dans $id."}
        $pictures=@([regex]::Matches($log,'(?m)^DECODE \d+ picture-ms ([\d.]+)') | ForEach-Object {[decimal]::Parse($_.Groups[1].Value,[Globalization.CultureInfo]::InvariantCulture)})
        $ready=@([regex]::Matches($log,'(?m)^TRANSPORT \d+ loaded-ms ([\d.]+)') | ForEach-Object {[decimal]::Parse($_.Groups[1].Value,[Globalization.CultureInfo]::InvariantCulture)})
        if (!$pictures.Count -and !$ready.Count) {
            # Older tests waited for deck.ready() by polling. The waits
            # block Qt rendering for 10 ms and skew the first UI frame.
            Write-Warning "Ancien relevé $id. Les délais de sélection mesurés par interrogation périodique sont exclus."
        } else {
            if ($pictures.Count -ne $frames.Count -or $ready.Count -ne $frames.Count) {throw "Temps vidéo incomplets dans $id."}
            Add-ClipsappTiming $measures 'Première image Qt' $times
            Add-ClipsappTiming $measures 'Première image vidéo' $pictures
            Add-ClipsappTiming $measures 'Lecteur prêt' $ready
        }
    } else {
        $times=@([regex]::Matches($log,'(?m)^TIME return-\d+ handler [\d.]+ first ([\d.]+)') | ForEach-Object {[decimal]::Parse($_.Groups[1].Value,[Globalization.CultureInfo]::InvariantCulture)})
        if (!$times.Count -or !$mem.ContainsKey('idle-512') -or !$mem.ContainsKey('preview')) {
            throw "Ce relevé ne mesure pas le retour à un seul clip. Fichier $id."
        }
        $measures['Retours à un clip']=$times.Count
        $measures['RAM pour 512 clips (Mio)']=$mem['idle-512']
        $measures['RAM avec aperçu (Mio)']=$mem['preview']
        if ($run.Metadata -like 'selection *' -and $times.Count -ne 36) {throw "Série de sélections incomplète dans $id."}
        Add-ClipsappTiming $measures 'Première image Qt' $times
    }
    if ($mem.ContainsKey('settled')) {$measures['RAM au repos (Mio)']=$mem['settled']}
    if (!$mem.ContainsKey('hidden') -or !$mem.ContainsKey('restored')) {throw "Retour de fenêtre incomplet dans $id."}
    $measures['RAM dans la zone de notification (Mio)']=$mem['hidden']
    $measures['RAM au retour (Mio)']=$mem['restored']
    return $run
}

$trial=Read-ClipsappRun $Name
if ($Reference) {
    $before=Read-ClipsappRun $Reference
    if (!$trial.Metadata -or !$before.Metadata -or !$before.IsReference -or $trial.IsReference) {
        throw 'Fournissez un essai optimisé et un témoin produits par test-memory.ps1 avec leurs conditions de mesure.'
    }
    if ($trial.Metadata -cne $before.Metadata -or $trial.Profile -cne $before.Profile -or
        $trial.Window -ne $before.Window -or
        ($trial.Metrics.Keys -join '|') -cne ($before.Metrics.Keys -join '|') -or
        $trial.Metrics[0] -ne $before.Metrics[0]) {
        throw 'Comparaison refusée. Vérifiez le scénario, le programme, le rendu et le nombre de cycles.'
    }
}
# Identical results in Windows PowerShell and PowerShell 7 at midpoints.
function Round-ClipsappMetric([decimal]$value) {
    return [math]::Round($value,2,[MidpointRounding]::AwayFromZero)
}
foreach ($key in $trial.Metrics.Keys) {
    $value=$trial.Metrics[$key]
    $row=[ordered]@{Mesure=$key}
    if ($Reference) { $row['Témoin']=Round-ClipsappMetric $before.Metrics[$key] }
    $row['Essai']=Round-ClipsappMetric $value
    if ($Reference) { $row['Écart']=Round-ClipsappMetric ([decimal]$value-[decimal]$before.Metrics[$key]) }
    [pscustomobject]$row
}
