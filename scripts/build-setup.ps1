# Called with a fresh, already deployed Qt tree. No registry or profile is touched.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Distribution,
    [string]$TestRoot=''
)
$ErrorActionPreference = 'Stop'
$Key = 'Clipsapp'
$root = Split-Path -Parent $PSScriptRoot
$Distribution = (Resolve-Path -LiteralPath $Distribution).ProviderPath
$stage = Split-Path -Parent $Distribution
$build = Join-Path $root 'build'
if (!(Test-Path -LiteralPath (Join-Path $Distribution "$Key.exe") -PathType Leaf) -or
    (Split-Path -Leaf $Distribution) -cne $Key -or
    !($stage.StartsWith($build+'\',[StringComparison]::OrdinalIgnoreCase)) -or
    ($stage -match '[$";]') -or
    ((Get-Item -LiteralPath $Distribution -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    (Get-ChildItem -LiteralPath $Distribution -Force -Recurse -Attributes ReparsePoint)) {
    throw 'La préparation doit porter sur une distribution de travail sans lien.'
}
if ($TestRoot) {
    $TestRoot=(Resolve-Path -LiteralPath $TestRoot).ProviderPath
    if ((Split-Path -Parent $TestRoot) -ne (Join-Path $build 'qa-setup') -or
        (Split-Path -Leaf $TestRoot) -notmatch '^test-[0-9a-f]{32}$' -or
        !(Test-Path -LiteralPath (Join-Path $TestRoot 'isolated.txt') -PathType Leaf) -or
        $stage -ne (Join-Path $TestRoot 'stage')) {
        throw 'Dossier de validation du setup incorrect.'
    }
} elseif ((Split-Path -Parent $stage) -ne (Join-Path $build 'windows') -or
    (Split-Path -Leaf $stage) -notmatch '^package-stage-[0-9a-f]{32}$') {
    throw 'Dossier de préparation du setup incorrect.'
}
for ($dir = $stage; $dir -ne $root; $dir = Split-Path -Parent $dir) {
    if ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Lien inattendu dans $dir"
    }
}
$version = [regex]::Match((Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw), 'project\(Clipsapp VERSION ([0-9]+\.[0-9]+\.[0-9]+) ').Groups[1].Value
if (!$version) { throw 'Version introuvable.' }
$compiler = & (Join-Path $PSScriptRoot 'bootstrap-setup.ps1') -Offline
$source = Join-Path $PSScriptRoot 'setup\windows.nsi'
$work = Join-Path $stage 'nsis'
$runtime = Join-Path $Distribution 'runtime'
$manifest = Join-Path $runtime 'manifest.txt'
$catalogue = Join-Path $runtime 'distribution.json'
$remover = Join-Path $Distribution 'Uninstall.exe'
$setup = Join-Path $stage "$Key-Setup-x64.exe"
foreach ($path in $work,$remover,$manifest,$catalogue,$setup) {
    if (Test-Path -LiteralPath $path) { throw "La préparation doit partir d’un dossier neuf. Présent dans $path" }
}
[void][IO.Directory]::CreateDirectory($work)
Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $compiler) 'COPYING') -Destination (Join-Path $runtime 'licenses\NSIS.txt')
$utf8=New-Object Text.UTF8Encoding($false)
$files=@(Get-ChildItem -LiteralPath $Distribution -File -Recurse -Force | ForEach-Object {
    $relative=$_.FullName.Substring($Distribution.Length+1).Replace('\','/')
    # Generated include files must only contain quoted, literal, in-tree package paths.
    if (($relative -notmatch '^[A-Za-z0-9/_.+-]+$') -or $relative.Contains('..') -or
        ($relative -ne "$Key.exe" -and !$relative.StartsWith('runtime/'))) { throw "Fichier de setup inattendu dans $relative" }
    $relative
}) + @('runtime/manifest.txt','runtime/distribution.json','Uninstall.exe')
$files=@($files|Sort-Object -Unique)
[IO.File]::WriteAllLines($manifest,[string[]]$files,$utf8)
$header=@('; Compiled list of files. Do not remove any other file on this PC.')
$folders=@{}
foreach($name in $files) {
    if($name -eq 'Uninstall.exe') { continue }
    $rel=$name.Replace('/','\')
    $header+='Delete "$INSTDIR\'+$rel+'"'
    while ($rel.Contains('\')) {
        $rel=$rel.Substring(0,$rel.LastIndexOf('\'))
        $folders[$rel]=$true
    }
}
$header+='IfErrors locked'
foreach ($folder in @($folders.Keys | Sort-Object -Property Length -Descending)) {
    $header+='RMDir "$INSTDIR\'+$folder+'"'
}
$header+='ClearErrors'
[IO.File]::WriteAllLines((Join-Path $work 'remove-files.nsh'),[string[]]$header,$utf8)
$nsisArgs=@('/V2','/INPUTCHARSET','UTF8','/NOCONFIG','/NOCD',"/DKEY=$Key","/DTITLE=$Key","/DVERSION=$version",
    "/DICON=$root\resources\clipsapp.ico","/DWORK=$work","/DPACKAGE=$Distribution","/DOUTPUT=$setup")
if ($TestRoot) { $nsisArgs+="/DCLIPSAPP_TEST_ROOT=$TestRoot" }
# Keep the tiny uninstaller in the ZIP too, so both delivery paths install
# identical bytes and an in-app update always refreshes its removal list.
& $compiler @nsisArgs /DMAKE_REMOVE $source
$writer=Join-Path $work 'write-remover.exe'
if ($LASTEXITCODE -or !(Test-Path -LiteralPath $writer)) { throw 'Compilation du désinstalleur impossible.' }
$made=Start-Process -FilePath $writer -WorkingDirectory $work -WindowStyle Hidden -PassThru -Wait
if ($made.ExitCode -or !(Test-Path -LiteralPath (Join-Path $work 'Uninstall.exe') -PathType Leaf)) { throw 'Désinstalleur absent.' }
Copy-Item -LiteralPath (Join-Path $work 'Uninstall.exe') -Destination $remover
$hashes=[ordered]@{}
foreach($rel in $files) {
    if($rel -ne 'runtime/distribution.json') {
        $hashes[$rel]=(Get-FileHash -LiteralPath (Join-Path $Distribution $rel) -Algorithm SHA256).Hash.ToLowerInvariant()
    }
}
$info=[ordered]@{schema=1; key=$Key; version=$version; files=$hashes}
[IO.File]::WriteAllText($catalogue,($info|ConvertTo-Json -Depth 4),$utf8)
& $compiler @nsisArgs $source
if ($LASTEXITCODE -or !(Test-Path -LiteralPath $setup -PathType Leaf)) { throw "Compilation de l’assistant impossible." }
Write-Output ("Setup v$version prêt. " + $files.Count + ' fichiers. SHA-256 ' + (Get-FileHash -LiteralPath $setup).Hash)
