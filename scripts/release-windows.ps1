# Default to a fully local build and validation. Only -Publish contacts GitHub.
[CmdletBinding()]
param([switch]$Publish)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$project = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw -Encoding utf8
$version = [regex]::Match($project, 'project\(Clipsapp VERSION ([0-9]+\.[0-9]+\.[0-9]+) ').Groups[1].Value
$repository = [regex]::Match($project, 'set\(CLIPSAPP_UPDATE_REPOSITORY "([^"]*)"\)').Groups[1].Value
if (!$version) { throw 'Version introuvable dans CMakeLists.txt.' }
if ($repository -cne 'LED-N/Clipsapp') { throw 'Dépôt de mise à jour inattendu dans CMakeLists.txt.' }
$tag = "v$version"
$changelog = Get-Content -LiteralPath (Join-Path $root 'CHANGELOG.md') -Raw -Encoding utf8
$section = [regex]::Match($changelog, "(?ms)^## $([regex]::Escape($version))(?=\s)[^\r\n]*\r?\n(.*?)(?=^## |\z)")
if (!$section.Success -or !$section.Groups[1].Value.Trim()) { throw "Ajoutez les notes de la version $version à CHANGELOG.md." }

function Get-ReleaseCommit {
    $tree = git rev-parse --show-toplevel
    if ($LASTEXITCODE -or !$tree -or [IO.Path]::GetFullPath($tree) -ne $root) { throw 'Dépôt local inattendu.' }
    $origin = @(git remote get-url --push --all origin)
    if ($LASTEXITCODE -or $origin.Count -ne 1 -or $origin[0] -notmatch '^(https://github\.com/|git@github\.com:|ssh://git@github\.com/)LED-N/Clipsapp(\.git)?$') {
        throw 'La destination de publication doit être LED-N/Clipsapp.'
    }
    $branch = git branch --show-current
    if ($LASTEXITCODE -or $branch -cne 'main') { throw 'Publication réservée à la branche main.' }
    $changes = git status --porcelain
    if ($LASTEXITCODE -or $changes) { throw 'La publication nécessite un dépôt propre.' }
    $existing = git tag --list $tag
    if ($LASTEXITCODE -or $existing) { throw "Vérifiez le tag local $tag avant publication." }
    $head = git rev-parse --verify HEAD
    if ($LASTEXITCODE -or $head -notmatch '^[0-9a-f]{40,64}$') { throw 'Commit de publication introuvable.' }
    return $head
}

Push-Location -LiteralPath $root
try {
    if ($Publish) {
        foreach ($tool in 'git','gh') { [void](Get-Command $tool -CommandType Application -ErrorAction Stop) }
        $commit = Get-ReleaseCommit
        $remoteTag = git ls-remote --tags --refs origin "refs/tags/$tag"
        if ($LASTEXITCODE -or $remoteTag) { throw "Le tag $tag existe déjà ou le dépôt est inaccessible." }
    }

    & (Join-Path $PSScriptRoot 'build-windows.ps1') -Test -Package
    & (Join-Path $PSScriptRoot 'test-setup.ps1') -Distribution -LegacyCore:$Publish
    $dist = Join-Path $root 'dist'
    $setup = Join-Path $dist 'Clipsapp-Setup-x64.exe'
    $archive = Join-Path $dist 'Clipsapp-windows-x64.zip'
    $checksums = Join-Path $dist 'SHA256.txt'
    $checks = @(Get-Content -LiteralPath $checksums -Encoding utf8)
    $report = Get-Content -LiteralPath (Join-Path $root 'build\qa05\setup\validation.json') -Raw -Encoding utf8 | ConvertFrom-Json
    if ($report.version -cne $version -or $checks.Count -ne 2) { throw 'Version des essais ou empreintes incohérentes.' }
    foreach ($path in $setup,$archive) {
        $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        $expected = if ($path -eq $setup) { $report.setup } else { $report.zip }
        if ($hash -ne $expected -or $checks -notcontains "$hash  $(Split-Path -Leaf $path)") { throw "Fichier différent de la version testée dans $path" }
        Write-Output "$path ($([Math]::Round((Get-Item -LiteralPath $path).Length / 1MB, 1)) Mo)"
    }
    $notes = Join-Path $dist "notes-$version.md"
    if ((Test-Path -LiteralPath $notes) -and ((Get-Item -LiteralPath $notes -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Lien inattendu dans $notes"
    }
    $download = "https://github.com/$repository/releases/download/$tag/Clipsapp-Setup-x64.exe"
    $body = @(
        "**[Download Clipsapp $version for Windows x64]($download)**"
        ''
        'For a new installation, use the Windows installer. If you already use Clipsapp, update from the app. It downloads the ZIP automatically.'
        ''
        "Pour une première installation, utilisez le programme Windows. Si vous avez déjà Clipsapp, lancez la mise à jour dans l’application. Elle récupère elle-même le ZIP."
        ''
    )
    if ($version -ceq '1.0.0') {
        $body += @(
            "## What’s new in 1.0"
            ''
            'A new library, editor and capture controls, now in English and French. Find a moment by game or bookmark, trim it and share it on Discord, GoFile or Catbox. Your recordings stay on your PC until you choose to share them.'
            ''
            '**Upgrading from 0.8.5?** Follow the migration wizard once. Keep your portable folder until migration finishes. Future in-app updates skip the wizard.'
            ''
            "**Depuis la 0.8.5**, suivez l’assistant une seule fois. Gardez votre dossier portable jusqu’à la fin de la migration. Les mises à jour suivantes se feront directement dans Clipsapp."
            ''
        )
    }
    $body += @('## Journal des versions', '', $section.Groups[1].Value.Trim(), '', '## SHA-256', '', '```text') + $checks + @('```','')
    [IO.File]::WriteAllText($notes, ($body -join "`n"), [Text.UTF8Encoding]::new($false))
    Write-Output $notes
    if (!$Publish) {
        Write-Output 'Livraison locale vérifiée. Aucune publication GitHub.'
        return
    }

    if ((Get-ReleaseCommit) -ne $commit) { throw 'Le commit a changé depuis le début de la compilation.' }
    git push origin "${commit}:refs/heads/main"
    if ($LASTEXITCODE) { throw 'Envoi du commit vers GitHub impossible.' }
    gh release create $tag $setup "${archive}#In-app update only - Mise à jour intégrée (ZIP)" --repo $repository --target $commit --title "Clipsapp $version" --notes-file $notes --latest
    if ($LASTEXITCODE) { throw 'Le commit est en ligne. Vérifiez la publication GitHub et ses pièces jointes.' }
    Write-Output "Clipsapp $version publié."
} finally { Pop-Location }
