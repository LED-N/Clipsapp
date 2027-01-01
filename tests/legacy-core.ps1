# Local-only fixture for the portable updater. No checkout or network access.
# Run before configuring CMake to also enable the interactive setup rehearsal.
[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).ProviderPath
$build=Join-Path $root 'build'
$fixture=Join-Path $build 'compat-0.8.5'
$core=Join-Path $fixture 'src\core'
$files=@{
    'update.cpp'='DED28DF278546D0684FA6D2B33956A9D42F9863C4B811107D40318347E93239C'
    'update.h'='DF99572E2946EFBE3ACD053F763E71223D7E9BFC51DC732B629A7BE2ED98FCD6'
}
foreach ($dir in $build,$fixture,(Join-Path $fixture 'src'),$core) {
    if ((Test-Path -LiteralPath $dir) -and
        ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected link at $dir"
    }
}
if (!(Test-Path -LiteralPath $fixture)) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [void][IO.Directory]::CreateDirectory($build)
    $zip=Join-Path $build ('compat-'+[Guid]::NewGuid().ToString('N')+'.zip')
    if (Test-Path -LiteralPath $zip) { throw 'Unexpected extraction target.' }
    try {
        # Scope the worktree ownership exception to this exact repository and command.
        & git -c "safe.directory=$($root.Replace('\','/'))" -C $root archive --format=zip "--output=$zip" refs/tags/v0.8.5 -- src/core/update.cpp src/core/update.h
        if ($LASTEXITCODE -ne 0) { throw 'The local Git tag v0.8.5 is required for the legacy updater test.' }
        [IO.Compression.ZipFile]::ExtractToDirectory($zip,$fixture)
    } finally {
        if (Test-Path -LiteralPath $zip -PathType Leaf) { Remove-Item -LiteralPath $zip }
    }
}
foreach ($name in $files.Keys) {
    $file=Join-Path $core $name
    if (!(Test-Path -LiteralPath $file -PathType Leaf) -or
        ((Get-Item -LiteralPath $file -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -cne $files[$name]) {
        throw "The legacy source does not match Clipsapp v0.8.5 at $file"
    }
}
$core
