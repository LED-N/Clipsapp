# Package only the fresh build tree. Never update an installed or extracted copy.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Stage, [switch]$VerifyStage)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build\windows'
$Stage = (Resolve-Path -LiteralPath $Stage).ProviderPath
$payload = Join-Path $Stage 'Clipsapp'
$archive = 'Clipsapp-windows-x64.zip'
$setup = 'Clipsapp-Setup-x64.exe'
$files = @($archive, $setup, 'SHA256.txt')

function Assert-PackagePath([string]$Path) {
    if ((Test-Path -LiteralPath $Path) -and ((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Lien ou jonction inattendu dans $Path"
    }
}
function Assert-PackageStage {
    if ((Split-Path -Parent $Stage) -ne $build -or (Split-Path -Leaf $Stage) -notmatch '^package-stage-[0-9a-f]{32}$') {
        throw 'Dossier de préparation inattendu.'
    }
    foreach ($path in (Join-Path $root 'build'),$build,$Stage) { Assert-PackagePath $path }
    if ((Get-ChildItem -LiteralPath $Stage -Force -Recurse -Attributes ReparsePoint)) { throw 'Lien dans la distribution.' }
}
Assert-PackageStage
$layout = @(Get-ChildItem -LiteralPath $Stage -Force | ForEach-Object Name | Sort-Object)
if (($layout -join '|') -cne ((@('Clipsapp','nsis',$setup) | Sort-Object) -join '|') -or
    !(Test-Path -LiteralPath (Join-Path $Stage 'nsis') -PathType Container) -or
    !(Test-Path -LiteralPath (Join-Path $Stage $setup) -PathType Leaf)) { throw 'Préparation incomplète du setup.' }

# Match the actual files with both formats consumed by existing and new clients.
$catalogue = Get-Content -LiteralPath (Join-Path $payload 'runtime\distribution.json') -Raw -Encoding utf8 | ConvertFrom-Json
$manifest = @(Get-Content -LiteralPath (Join-Path $payload 'runtime\manifest.txt') -Encoding utf8)
if ($catalogue.schema -ne 1 -or $catalogue.key -cne 'Clipsapp' -or $catalogue.version -notmatch '^\d+\.\d+\.\d+$') {
    throw 'Catalogue Clipsapp invalide.'
}
$hashes = @{}
foreach ($file in Get-ChildItem -LiteralPath $payload -Recurse -File -Force) {
    $name = $file.FullName.Substring($payload.Length+1).Replace('\','/')
    if ($name -cnotin $manifest -or ($name -cnotin 'Clipsapp.exe','Uninstall.exe' -and !$name.StartsWith('runtime/'))) {
        throw "Fichier inattendu dans le paquet $name"
    }
    $hashes[$name] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
}
foreach ($name in 'Clipsapp.exe','Uninstall.exe','runtime/distribution.json','runtime/manifest.txt') {
    if (!$hashes.ContainsKey($name)) { throw "Fichier absent du paquet $name" }
}
$entries = @($catalogue.files.PSObject.Properties)
if ($hashes.Count -ne $manifest.Count -or $hashes.Count -ne $entries.Count+1) { throw 'Paquet incomplet.' }
foreach ($entry in $entries) {
    if ($entry.Name -eq 'runtime/distribution.json' -or $entry.Name -cnotin $manifest -or $hashes[$entry.Name] -ne $entry.Value) {
        throw "Écart dans le catalogue pour $($entry.Name)"
    }
}

# Include a single top-level folder and file entries only. Validate every stored byte.
$zipPath = Join-Path $Stage $archive
$zip = [IO.Compression.ZipFile]::Open($zipPath, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($name in $manifest) {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $payload $name), "Clipsapp/$name", [IO.Compression.CompressionLevel]::Fastest)
    }
} finally { $zip.Dispose() }
$zip = [IO.Compression.ZipFile]::OpenRead($zipPath)
try {
    foreach ($name in $manifest) {
        $entry = $zip.GetEntry("Clipsapp/$name")
        if (!$entry) { throw "Fichier absent du ZIP $name" }
        $stream = $entry.Open()
        try {
            if ((Get-FileHash -InputStream $stream -Algorithm SHA256).Hash -ne $hashes[$name]) { throw "Écart dans le ZIP pour $name" }
        } finally { $stream.Dispose() }
    }
} finally { $zip.Dispose() }
$checksums = foreach ($name in $archive,$setup) {
    (Get-FileHash -LiteralPath (Join-Path $Stage $name) -Algorithm SHA256).Hash.ToLowerInvariant() + '  ' + $name
}
[IO.File]::WriteAllLines((Join-Path $Stage 'SHA256.txt'),[string[]]$checksums,[Text.UTF8Encoding]::new($false))
if ($VerifyStage) { return }

# Limit replacement to an existing verified pair. Ignore every other item in dist.
$dist = Join-Path $root 'dist'
Assert-PackagePath $dist
[void][IO.Directory]::CreateDirectory($dist)
$current = @($files | Where-Object { Test-Path -LiteralPath (Join-Path $dist $_) })
if ($current.Count) {
    foreach ($name in $files) {
        $path = Join-Path $dist $name
        Assert-PackagePath $path
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Livraison précédente incomplète. Vérifiez $dist avant de la remplacer." }
    }
    $previous = @(Get-Content -LiteralPath (Join-Path $dist 'SHA256.txt') -Encoding utf8)
    foreach ($name in $archive,$setup) {
        $hash = (Get-FileHash -LiteralPath (Join-Path $dist $name) -Algorithm SHA256).Hash
        if ($previous.Count -ne 2 -or $previous -notcontains "$hash  $name") { throw "Livraison précédente modifiée dans $dist." }
    }
}
$retired = Join-Path $Stage 'retired'
[void][IO.Directory]::CreateDirectory($retired)
$undo = [Collections.Stack]::new()
function Move-PackageFile([string]$From, [string]$To) {
    [IO.File]::Move($From,$To)
    $undo.Push(@($To,$From))
}
try {
    foreach ($name in $current) { Move-PackageFile (Join-Path $dist $name) (Join-Path $retired $name) }
    foreach ($name in $files) { Move-PackageFile (Join-Path $Stage $name) (Join-Path $dist $name) }
} catch {
    while ($undo.Count) {
        $pair = $undo.Pop()
        [IO.File]::Move($pair[0],$pair[1])
    }
    throw
}
Assert-PackageStage
Remove-Item -LiteralPath $Stage -Recurse -Force
