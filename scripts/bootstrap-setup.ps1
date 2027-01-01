# Windows installer compiler, private to this build. Never register NSIS on the host.
[CmdletBinding()]
param([switch]$Offline)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$tools = Join-Path $root '.tools'
$cache = Join-Path $tools 'archives'
$archive = Join-Path $cache 'nsis-3.11.zip'
$homeDir = Join-Path $tools 'nsis-3.11'
$sha256 = 'c7d27f780ddb6cffb4730138cd1591e841f4b7edb155856901cdf5f214394fa1'
foreach ($dir in $tools,$cache,$homeDir,$archive) {
    if ((Test-Path -LiteralPath $dir) -and ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Lien inattendu pour le compilateur NSIS dans $dir"
    }
}
New-Item -ItemType Directory -Force -Path $cache | Out-Null
if (!(Test-Path -LiteralPath $archive)) {
    if ($Offline) { throw 'Exécutez scripts/bootstrap-setup.ps1 pour télécharger NSIS.' }
    $base = 'https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11.zip'
    $tmp = Join-Path $cache ('nsis-' + [guid]::NewGuid().ToString('N') + '.part')
    try {
        Invoke-WebRequest -UseBasicParsing -Uri $base -OutFile $tmp -TimeoutSec 90
        if ((Get-FileHash -LiteralPath $tmp -Algorithm SHA256).Hash -ne $sha256) {
            $page = Get-Content -LiteralPath $tmp -Raw -Encoding utf8
            $address = [Net.WebUtility]::HtmlDecode([regex]::Match($page, '<meta http-equiv="refresh" content="[0-9]+; url=([^"]+)"').Groups[1].Value)
            if (!$address.StartsWith($base + '?ts=',[StringComparison]::Ordinal)) { throw 'Lien de téléchargement de NSIS inattendu.' }
            Invoke-WebRequest -UseBasicParsing -Uri $address -OutFile $tmp -TimeoutSec 90
        }
        if ((Get-FileHash -LiteralPath $tmp -Algorithm SHA256).Hash -ne $sha256) { throw 'Empreinte de NSIS incorrecte.' }
        Move-Item -LiteralPath $tmp -Destination $archive
    } finally {
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
    }
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $sha256) { throw "Archive NSIS invalide dans $archive" }
Add-Type -AssemblyName System.IO.Compression.FileSystem
if (!(Test-Path -LiteralPath $homeDir)) {
    [IO.Compression.ZipFile]::ExtractToDirectory($archive,$tools)
}
# Check the actual toolchain too. A changed include or plug-in changes the output.
$zip = [IO.Compression.ZipFile]::OpenRead($archive)
try {
    foreach ($entry in $zip.Entries) {
        if (!$entry.Name) { continue }
        $file = [IO.Path]::GetFullPath([IO.Path]::Combine($tools,$entry.FullName))
        if (!$file.StartsWith($homeDir+'\',[StringComparison]::OrdinalIgnoreCase)) { throw "Entrée inattendue dans NSIS" }
        $inputStream = $entry.Open()
        try {
            if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne (Get-FileHash -InputStream $inputStream -Algorithm SHA256).Hash) {
                throw "Outil NSIS modifié dans $file"
            }
        } finally { $inputStream.Dispose() }
    }
} finally { $zip.Dispose() }
Join-Path $homeDir 'makensis.exe'
