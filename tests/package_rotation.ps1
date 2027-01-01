# Only text fixtures in a new temporary tree. No binaries are launched.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$work = Split-Path -Parent $PSScriptRoot
$parent = (Resolve-Path -LiteralPath $env:TEMP).ProviderPath
$case = Join-Path $parent ('clipsapp-package-' + [guid]::NewGuid().ToString('N'))
if (Test-Path -LiteralPath $case) { throw 'Test directory already exists' }
$dist = Join-Path $case 'dist'
$zipName = 'Clipsapp-windows-x64.zip'
$setupName = 'Clipsapp-Setup-x64.exe'
$setup = Join-Path $dist $setupName
$extra = Join-Path $dist 'Clipsapp\clip.mp4'
$utf8 = [Text.UTF8Encoding]::new($false)

function New-FixtureStage([string]$version) {
    $stage = Join-Path $case ('build\windows\package-stage-' + [guid]::NewGuid().ToString('N'))
    $target = Join-Path $stage 'Clipsapp'
    [void][IO.Directory]::CreateDirectory((Join-Path $target 'runtime'))
    [void][IO.Directory]::CreateDirectory((Join-Path $stage 'nsis'))
    [IO.File]::WriteAllText((Join-Path $stage $setupName), "Setup $version", $utf8)
    [IO.File]::WriteAllText((Join-Path $target 'Clipsapp.exe'), $version, $utf8)
    [IO.File]::WriteAllText((Join-Path $target 'Uninstall.exe'), "Remove $version", $utf8)
    $manifest = @('Clipsapp.exe','Uninstall.exe','runtime/manifest.txt','runtime/distribution.json')
    [IO.File]::WriteAllLines((Join-Path $target 'runtime\manifest.txt'), [string[]]$manifest, $utf8)
    $hashes = @{}
    foreach ($name in $manifest) {
        if ($name -ne 'runtime/distribution.json') {
            $hashes[$name] = (Get-FileHash -LiteralPath (Join-Path $target $name) -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    }
    $catalogue = @{schema=1; key='Clipsapp'; version=$version; files=$hashes}
    [IO.File]::WriteAllText((Join-Path $target 'runtime\distribution.json'), ($catalogue | ConvertTo-Json -Depth 4), $utf8)
    return $stage
}
function Confirm-FixtureRelease([string]$folder, [string]$version) {
    if ([IO.File]::ReadAllText((Join-Path $folder $setupName)) -ne "Setup $version") { throw 'Wrong setup' }
    $zip = [IO.Compression.ZipFile]::OpenRead((Join-Path $folder $zipName))
    try {
        if ($zip.Entries.Count -ne 4) { throw 'Unexpected ZIP contents' }
        $reader = [IO.StreamReader]::new($zip.GetEntry('Clipsapp/Clipsapp.exe').Open())
        try { if ($reader.ReadToEnd() -ne $version) { throw 'Wrong portable version' } }
        finally { $reader.Dispose() }
    } finally { $zip.Dispose() }
    $lines = @(Get-Content -LiteralPath (Join-Path $folder 'SHA256.txt') -Encoding utf8)
    foreach ($name in $zipName,$setupName) {
        $hash = (Get-FileHash -LiteralPath (Join-Path $folder $name)).Hash
        if ($lines.Count -ne 2 -or $lines -notcontains "$hash  $name") { throw 'Checksum mismatch' }
    }
    if ([IO.File]::ReadAllText($extra) -ne 'user data') { throw 'Unexpected loss' }
}
try {
    foreach ($dir in 'scripts','build\windows','dist\Clipsapp') {
        [void][IO.Directory]::CreateDirectory((Join-Path $case $dir))
    }
    [IO.File]::WriteAllText($extra, 'user data', $utf8)
    $package = Join-Path $case 'scripts\package-windows.ps1'
    Copy-Item -LiteralPath (Join-Path $work 'scripts\package-windows.ps1') -Destination $package
    foreach ($version in '1.0.0','1.0.1','1.0.1','1.0.2') {
        & $package -Stage (New-FixtureStage $version)
        Confirm-FixtureRelease $dist $version
    }
    'Replacements preserve the neighboring installation'
    $preview = New-FixtureStage '1.0.3'
    & $package -Stage $preview -VerifyStage
    Confirm-FixtureRelease $preview '1.0.3'
    Confirm-FixtureRelease $dist '1.0.2'
    'Verification leaves the published pair alone'

    # The ZIP moves before the installer. Lock the latter to test rollback.
    $handle = [IO.File]::Open($setup, 'Open', 'Read', 'Read')
    try {
        try { & $package -Stage (New-FixtureStage '1.0.3'); throw 'Ignored locked setup' }
        catch [IO.IOException] { 'Rollback after locked setup' }
    } finally { $handle.Dispose() }
    Confirm-FixtureRelease $dist '1.0.2'

    $stage = New-FixtureStage '1.0.3'
    [IO.File]::WriteAllText((Join-Path $stage 'Clipsapp\Clipsapp.exe'), 'changed', $utf8)
    $rejected = $false
    try { & $package -Stage $stage } catch { $rejected = $true }
    if (!$rejected) { throw 'Accepted modified payload' }
    Confirm-FixtureRelease $dist '1.0.2'
    [IO.File]::WriteAllText($setup, 'changed', $utf8)
    $rejected = $false
    try { & $package -Stage (New-FixtureStage '1.0.3') } catch { $rejected = $true }
    if (!$rejected -or [IO.File]::ReadAllText($setup) -ne 'changed') { throw 'Overwrote modified setup' }
    [IO.File]::WriteAllText($setup, 'Setup 1.0.2', $utf8)
    Confirm-FixtureRelease $dist '1.0.2'
    'Modified source or destination rejected'
} finally {
    $resolved = (Resolve-Path -LiteralPath $case).ProviderPath
    if ($resolved -eq $case -and (Split-Path -Parent $resolved) -eq $parent -and
        (Split-Path -Leaf $resolved) -match '^clipsapp-package-[0-9a-f]{32}$' -and
        !((Get-Item -LiteralPath $resolved -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -and
        !@(Get-ChildItem -LiteralPath $resolved -Recurse -Force -Attributes ReparsePoint).Count) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
