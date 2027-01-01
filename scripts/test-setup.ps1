# Exercise the self-contained Windows bootstrap, QML, real files, isolated
# startup preferences and native uninstaller without installing on this account.
[CmdletBinding()]
param([switch]$Distribution,[switch]$LocalSetup,[switch]$SkipBootstrapVerification,[switch]$LegacyCore)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root=(Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).ProviderPath
$key='Clipsapp'
$package=Join-Path $root 'build\windows\package-check\installer'
if ($LocalSetup -and $Distribution) { throw 'Choisissez un seul dossier de distribution.' }
if ($Distribution) { $package=Join-Path $root 'dist' }
if ($LocalSetup) { $package=Join-Path $root 'dist\setup' }
$archive=Join-Path $package "$key-windows-x64.zip"
$realSetup=Join-Path $package "$key-Setup-x64.exe"
$tests=Join-Path $root 'build\qa-setup'
$evidence=Join-Path $root 'build\qa05\setup'
if ($LocalSetup) { $evidence=Join-Path $root 'build\qa05\setup-local' }
$lab=Join-Path $tests ('test-'+[Guid]::NewGuid().ToString('N'))
$program=Join-Path $lab "Programs\$key"
$exe=Join-Path $program "$key.exe"
$remover=Join-Path $program 'Uninstall.exe'
$ini=Join-Path $lab 'Uninstall.ini'
$login=Join-Path $lab 'Login.ini'
$shortcut=Join-Path $lab 'Menu\Clipsapp.lnk'
$settings=Join-Path $lab 'Profile\settings.json'
$stage=Join-Path $lab 'stage'
$payload=Join-Path $stage $key
$qaSetup=Join-Path $stage "$key-Setup-x64.exe"
$utf8=New-Object Text.UTF8Encoding($false)
$marker=Join-Path $lab 'isolated.txt'
$cases=[Collections.Generic.List[string]]::new()
function Assert-SetupPath([string]$Path) {
    $target=[IO.Path]::GetFullPath($Path)
    if (!$target.StartsWith($root+'\',[StringComparison]::OrdinalIgnoreCase)) {throw "Chemin inattendu $target"}
    while($target -and $target -ne $root) {
        if ((Test-Path -LiteralPath $target) -and ((Get-Item -LiteralPath $target -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Lien inattendu $target"
        }
        $target=Split-Path -Parent $target
    }
}
function Assert-SetupLab {
    $checked=(Resolve-Path -LiteralPath $lab).ProviderPath
    Assert-SetupPath $checked
    if ($checked -ne $lab -or (Split-Path -Parent $checked) -ne $tests -or
        (Split-Path -Leaf $checked) -notmatch '^test-[0-9a-f]{32}$' -or
        (Get-Content -LiteralPath $marker -Raw).Trim() -ne 'Clipsapp installer integration test' -or
        @(Get-ChildItem -LiteralPath $checked -Recurse -Attributes ReparsePoint -Force).Count) { throw 'Environnement de test non valide.' }
}
function Confirm-SetupTest([bool]$Condition,[string]$Label) {
    if (!$Condition) {throw "Échec du contrôle $Label"}
    $cases.Add($Label)
    Write-Output "OK   $Label"
}
function Get-SetupFileHash([string]$Path) {
    if (Test-Path -LiteralPath $Path -PathType Leaf) {return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash}
    return ''
}
# Check the local build pair before starting anything and again before
# recording the result. These checks do not authenticate downloads.
function Assert-SetupDelivery {
    $list=Join-Path $package 'SHA256.txt'
    Assert-SetupPath $list
    $lines=@(Get-Content -LiteralPath $list -Encoding utf8)
    if ($lines.Count -ne 2) { throw 'Empreintes du setup ou du ZIP manquantes.' }
    if ($LocalSetup) {
        $record=Join-Path $package 'Validation.json'
        Assert-SetupPath $record
        $proof=Get-Content -LiteralPath $record -Raw -Encoding utf8|ConvertFrom-Json
        if ($proof.mode -cne 'isolated' -or $proof.realAccount -ne $false -or
            $proof.version -cne (Get-Item -LiteralPath $realSetup).VersionInfo.FileVersion) {
            throw 'Dossier de livraison incomplet ou autre version.'
        }
    }
    foreach ($path in $realSetup,$archive) {
        $hash=Get-SetupFileHash $path
        if (!$hash -or $lines -notcontains ($hash+'  '+(Split-Path -Leaf $path))) {
            throw "Empreinte de livraison non conforme. $path"
        }
        if ($LocalSetup) {
            $expected=if ($path -eq $realSetup) { $proof.setup } else { $proof.zip }
            if ($hash -ne $expected) { throw "Le fichier ne correspond pas au test initial. $path" }
        }
    }
}
function Get-UserSetupState {
    # Query only this edition's own values. Do not copy any personal settings.
    $registration=Get-ItemProperty -LiteralPath "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$key" -ErrorAction SilentlyContinue
    $run=(Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name $key -ErrorAction SilentlyContinue).$key
    $link=Join-Path ([Environment]::GetFolderPath('Programs')) 'Clipsapp.lnk'
    return (@($registration.InstallLocation,$registration.DisplayVersion,$registration.UninstallString,$run,
           (Get-SetupFileHash $link),(Get-SetupFileHash (Join-Path $env:LOCALAPPDATA "Programs\$key\$key.exe"))) -join '|')
}
function Invoke-SetupCheck([string]$ProgramPath,[string[]]$Arguments,[int]$Expected=0) {
    Assert-SetupLab
    Assert-SetupPath $ProgramPath
    if ($ProgramPath -eq $realSetup) {
        if ($Arguments.Count -ne 1 -or $Arguments[0] -cne '/VERIFY') { throw 'Seul /VERIFY est admis pour le fichier final.' }
    } elseif (!$ProgramPath.StartsWith($lab+'\',[StringComparison]::OrdinalIgnoreCase)) { throw "Exécutable en dehors du test. $ProgramPath" }
    $options=@{FilePath=$ProgramPath; WindowStyle='Hidden'; PassThru=$true; Wait=$true;
        WorkingDirectory=(Split-Path -Parent $ProgramPath); RedirectStandardOutput=(Join-Path $lab 'stdout.log');
        RedirectStandardError=(Join-Path $lab 'stderr.log')}
    if ($Arguments.Count) {$options.ArgumentList=$Arguments}
    $process=Start-Process @options
    if ($process.ExitCode -ne $Expected) {
        Get-Content -LiteralPath (Join-Path $lab 'stderr.log') -Tail 10|Write-Output
        throw "$ProgramPath a renvoyé $($process.ExitCode), code attendu $Expected. Dossier de vérification $lab"
    }
}
function Save-SetupViews([string]$Name,[switch]$Cancelled) {
    $list=@('choices')
    if (!$Cancelled) { $list+=@('selection','result') }
    foreach ($phase in $list) {
        $shot=Join-Path $lab "$phase.png"
        $copy=Join-Path $evidence "$Name-$phase.png"
        Assert-SetupPath $shot
        Assert-SetupPath $copy
        if (!(Test-Path -LiteralPath $shot) -or (Get-Item -LiteralPath $shot).Length -lt 4096) {throw "Image absente $shot"}
        Copy-Item -LiteralPath $shot -Destination $copy -Force
        Remove-Item -LiteralPath $shot
    }
}
function Set-SetupScenario([hashtable]$Choices) {
    [IO.File]::WriteAllText((Join-Path $lab 'scenario.json'),($Choices|ConvertTo-Json),$utf8)
}
function Test-SetupRuntime([string]$Directory) {
    $info=Get-Content -LiteralPath (Join-Path $Directory 'runtime\distribution.json') -Raw -Encoding utf8|ConvertFrom-Json
    $list=@(Get-Content -LiteralPath (Join-Path $Directory 'runtime\manifest.txt') -Encoding utf8)
    if ($info.key -cne $key -or $list.Count -lt 40 -or $list -match '\.bat$' -or
        $list -notcontains 'Uninstall.exe' -or $list -notcontains "$key.exe" -or $list -notcontains 'runtime/distribution.json') {
        throw 'Distribution incomplète.'
    }
    foreach ($entry in $info.files.PSObject.Properties) {
        $path=Join-Path $Directory $entry.Name
        Assert-SetupPath $path
        if ($list -notcontains $entry.Name -or (Get-SetupFileHash $path) -ne $entry.Value) {throw "Contenu différent pour $path"}
    }
    return $info.version
}

foreach ($p in $package,$realSetup,$archive,$tests,$lab,$evidence) {Assert-SetupPath $p}
if (!(Test-Path -LiteralPath $realSetup) -or !(Test-Path -LiteralPath $archive)) {throw 'Construisez en premier avec -CheckPackage -Setup.'}
Assert-SetupDelivery
$initialPair=Get-SetupFileHash (Join-Path $package 'SHA256.txt')
if ($LegacyCore) { $core=& (Join-Path $root 'tests\legacy-core.ps1') }
$before=Get-UserSetupState
[void][IO.Directory]::CreateDirectory($lab)
[void][IO.Directory]::CreateDirectory($evidence)
[IO.File]::WriteAllText($marker,'Clipsapp installer integration test',$utf8)
$oldTemp=$env:TEMP; $oldTmp=$env:TMP; $oldPath=$env:PATH; $oldQpa=$env:QT_QPA_PLATFORM
try {
    $scratch=Join-Path $lab 'tmp'
    [void][IO.Directory]::CreateDirectory($scratch)
    $env:TEMP=$scratch; $env:TMP=$scratch; $env:QT_QPA_PLATFORM='windows'
    $env:PATH="$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"
    if (!$SkipBootstrapVerification) {
        Invoke-SetupCheck $realSetup @('/VERIFY')
        Confirm-SetupTest (!(Test-Path -LiteralPath $program)) 'Setup final en lecture seule et contrôle du démarrage avec ses propres DLL'
    }
    Assert-SetupLab
    [IO.Compression.ZipFile]::ExtractToDirectory($archive,$stage)
    $version=Test-SetupRuntime $payload
    Confirm-SetupTest (![string]::IsNullOrWhiteSpace($version)) 'ZIP de transition complet et empreintes conformes'
    foreach ($name in 'Uninstall.exe','runtime\manifest.txt','runtime\distribution.json') {
        $path=Join-Path $payload $name
        Assert-SetupPath $path
        Remove-Item -LiteralPath $path
    }
    & (Join-Path $PSScriptRoot 'build-setup.ps1') -Distribution $payload -TestRoot $lab
    if ((Test-SetupRuntime $payload) -ne $version) {throw 'Compilation QA différente du paquet final.'}
    $isolated=@('--setup-test-root',('"{0}"' -f $lab))
    $legacyArgs=$isolated+@('--updated-from','0.8.5')
    $migrationExe=Join-Path $payload "$key.exe"
    $defaults=$program
    $group=Join-Path $lab 'Jeux été'
    $custom=Join-Path $group 'Clipsapp perso'
    $neighbor=Join-Path $group 'À garder.txt'
    $child=Join-Path $group $key
    foreach ($path in $group,$custom,$neighbor,$child) { Assert-SetupPath $path }
    [void][IO.Directory]::CreateDirectory($custom)
    [IO.File]::WriteAllText($neighbor,'unrelated application data',$utf8)
    $neighborHash=Get-SetupFileHash $neighbor
    Set-SetupScenario @{action='cancel';folder=$group;via='setupFolderPath'}
    Invoke-SetupCheck $qaSetup @() 1
    Save-SetupViews 'annulation' -Cancelled
    Confirm-SetupTest (!(Test-Path -LiteralPath $exe) -and !(Test-Path -LiteralPath $settings) -and
                       !(Test-Path -LiteralPath $shortcut) -and !(Test-Path -LiteralPath $ini)) 'Annulation sans installation ni préférences'
    Confirm-SetupTest (!(Test-Path -LiteralPath $child) -and (Get-SetupFileHash $neighbor) -eq $neighborHash) 'Clic sur le chemin puis annulation sans créer le dossier proposé'
    Set-SetupScenario @{action='install';folder=$group;via='setupBrowse';reset=$true;login=$true;shortcut=$true;replay='launch';updates='auto'}
    Invoke-SetupCheck $qaSetup @()
    Save-SetupViews 'installation'
    $user=Get-Content -LiteralPath $settings -Raw -Encoding utf8|ConvertFrom-Json
    $record=Get-Content -LiteralPath $ini -Raw -Encoding utf8
    Confirm-SetupTest ((Test-SetupRuntime $program) -eq $version -and $record.Contains('Uninstall.exe') -and
        $record.Contains("DisplayVersion=$version") -and $record.Contains('InstallLocation=')) 'Installation complète et fiche de désinstallation isolée'
    Confirm-SetupTest ((Test-Path -LiteralPath $exe) -and !(Test-Path -LiteralPath $child) -and
        $record.Contains($program.Replace('\','\\'))) 'Parcourir puis rétablir le dossier par défaut avant installation'
    Confirm-SetupTest ($user.startup.atLogin -and $user.startup.autoReplay -eq 'launch' -and
        $user.checkUpdates -and $user.installUpdatesOnExit -and $user.startMenuShortcut -and
        (Test-Path -LiteralPath $shortcut) -and (Get-Content -LiteralPath $login -Raw).Contains('--autostart')) 'Choix de session, replay, mises à jour automatiques et menu Démarrer'
    # Keep one readable dependency open without sharing delete access.
    # Removal must fail before touching even the shortcut and login options.
    $locked=Join-Path $program 'runtime\licenses\NSIS.txt'
    Assert-SetupPath $locked
    $beforeLock=@($ini,$login,$shortcut,$settings | ForEach-Object {Get-SetupFileHash $_})
    $stream=[IO.File]::Open($locked,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try { Invoke-SetupCheck $exe ($isolated+@('--prepare-remove')) 22 } finally { $stream.Dispose() }
    $afterLock=@($ini,$login,$shortcut,$settings | ForEach-Object {Get-SetupFileHash $_})
    Confirm-SetupTest (($afterLock -join '|') -ceq ($beforeLock -join '|') -and
        (Test-SetupRuntime $program) -eq $version) 'Refus de désinstallation avec un fichier en cours de lecture et raccourcis intacts'
    # Reinstallation must preserve unrelated contents and honour a change of mind.
    $personal=Join-Path $program 'Mon fichier à garder.txt'
    [IO.File]::WriteAllText($personal,'personal file',$utf8)
    $personalHash=Get-SetupFileHash $personal
    Set-SetupScenario @{action='install';language='fr';login=$false;shortcut=$false;replay='off';updates='manual'}
    Invoke-SetupCheck $qaSetup @()
    Save-SetupViews 'reinstallation'
    $manual=Get-Content -LiteralPath $settings -Raw -Encoding utf8|ConvertFrom-Json
    Confirm-SetupTest ($user.language -eq 'en' -and $manual.language -eq 'fr') "Langue anglaise à l’installation et française à la réinstallation"
    Confirm-SetupTest (!$manual.startup.atLogin -and !$manual.checkUpdates -and !$manual.installUpdatesOnExit -and
        !$manual.startMenuShortcut -and $manual.startup.autoReplay -eq 'off' -and !(Test-Path -LiteralPath $shortcut) -and
        (Get-SetupFileHash $personal) -eq $personalHash) 'Réinstallation et retour au mode manuel'
    $saved=Get-SetupFileHash $settings
    Invoke-SetupCheck $remover @('/S')
    Confirm-SetupTest (!(Test-Path -LiteralPath $exe) -and !(Test-Path -LiteralPath $remover) -and
        !(Test-Path -LiteralPath (Join-Path $program 'runtime')) -and (Get-SetupFileHash $personal) -eq $personalHash -and
        (Get-SetupFileHash $settings) -eq $saved) 'Désinstallation native avec conservation du profil et du fichier personnel'
    Assert-SetupLab
    Remove-Item -LiteralPath $personal

    # A new empty directory chosen explicitly is used verbatim, even with
    # a custom name. The next run must find it without another selection.
    $program=$custom
    $exe=Join-Path $program "$key.exe"
    $remover=Join-Path $program 'Uninstall.exe'
    Set-SetupScenario @{action='install';folder=$program;via='setupFolderIcon';login=$true;shortcut=$true;replay='launch';updates='auto'}
    Invoke-SetupCheck $qaSetup @()
    Save-SetupViews 'personnalisee'
    $record=Get-Content -LiteralPath $ini -Raw -Encoding utf8
    Confirm-SetupTest ((Test-SetupRuntime $program) -eq $version -and $record.Contains($program.Replace('\','\\')) -and
        (Get-Content -LiteralPath $login -Raw -Encoding utf8).Contains($exe.Replace('\','\\')) -and
        (Test-Path -LiteralPath $shortcut) -and !(Test-Path -LiteralPath (Join-Path $defaults "$key.exe")) -and
        !(Test-Path -LiteralPath (Join-Path $custom $key))) 'Clic sur le dossier et installation exacte dans un chemin vide avec espaces et accents'
    Set-SetupScenario @{action='install';login=$false;shortcut=$false;replay='off';updates='manual'}
    Invoke-SetupCheck $qaSetup @()
    Save-SetupViews 'mise-a-jour'
    Confirm-SetupTest ((Test-SetupRuntime $program) -eq $version -and
        (Get-Content -LiteralPath $ini -Raw -Encoding utf8).Contains($program.Replace('\','\\')) -and
        !(Test-Path -LiteralPath $shortcut) -and !(Test-Path -LiteralPath (Join-Path $defaults "$key.exe"))
        ) 'Réouverture du setup et mise à jour dans le dossier personnalisé sans seconde copie'
    Invoke-SetupCheck $remover @('/S')
    Confirm-SetupTest (!(Test-Path -LiteralPath $exe) -and !(Test-Path -LiteralPath $remover) -and
        !(Test-Path -LiteralPath (Join-Path $program 'runtime')) -and
        (Get-SetupFileHash $neighbor) -eq $neighborHash -and (Test-Path -LiteralPath $settings)
        ) 'Désinstallation native du chemin personnalisé sans toucher au dossier voisin'

    # A drive or nonempty collection gets its own product subdirectory.
    $program=$child
    $exe=Join-Path $program "$key.exe"
    $remover=Join-Path $program 'Uninstall.exe'
    if ($LegacyCore) {
        # Compile the verified v0.8.5 updater into the temporary portable fixture.
        Assert-SetupPath $core
        $oldCode=Join-Path $core 'update.cpp'
        $originalHash=Get-SetupFileHash $oldCode
        if (!$originalHash -or !(Test-Path -LiteralPath (Join-Path $core 'update.h'))) {throw 'Ancien moteur de mise à jour absent.'}
        $portable=Join-Path $lab 'portable'
        $new=Join-Path $portable '.update\new'
        $target=Join-Path $new $key
        $runtime=Join-Path $portable 'runtime'
        $probe=Join-Path $portable "$key.exe"
        $loader=Join-Path $root 'tests\legacy_update_probe.cpp'
        $sdk=Join-Path $root '.tools'
        $compiler=Join-Path $sdk 'Tools\mingw1310_64\bin\g++.exe'
        foreach ($path in $portable,$new,$target,$runtime,$probe,$payload,$loader,$compiler) {Assert-SetupPath $path}
        if (Test-Path -LiteralPath $portable) {throw 'Le dossier portable de test doit être vierge.'}
        [void][IO.Directory]::CreateDirectory($new)
        [void][IO.Directory]::CreateDirectory($runtime)
        [void][IO.Directory]::CreateDirectory((Join-Path $portable '.update\download'))
        [IO.File]::WriteAllText((Join-Path $portable 'Desinstaller Clipsapp.bat'),'@rem Fixture',$utf8)
        [IO.File]::WriteAllLines((Join-Path $runtime 'manifest.txt'),[string[]]@("$key.exe",
            'Desinstaller Clipsapp.bat','runtime/manifest.txt'),$utf8)
        $savePath=$env:PATH
        try {
            $env:PATH="$(Split-Path -Parent $compiler);$sdk\bin;$savePath"
            & $compiler '-std=c++17' '-O1' "-I$core" "-I$sdk\include" "-I$sdk\include\QtCore" $loader $oldCode "-L$sdk\lib" '-lQt6Core' '-o' $probe
            if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $probe)) { throw 'Compilation de la sonde de compatibilité impossible.' }
            # Reuse the QA distribution, without copying the complete tree.
            Assert-SetupLab
            $source=(Resolve-Path -LiteralPath $payload).ProviderPath
            if ($source -ne (Join-Path $lab "stage\$key") -or $target -ne (Join-Path $lab "portable\.update\new\$key") -or
                (Test-Path -LiteralPath $target)) {throw 'Dossier de migration de test incorrect.'}
            Move-Item -LiteralPath $source -Destination $target
            $payload=$portable
            $migrationExe=$probe
            Invoke-SetupCheck $probe @()
        } finally { $env:PATH=$savePath }
        $old=@(Get-ChildItem -LiteralPath (Join-Path $portable '.update') -Directory -Filter 'old-*')
        Confirm-SetupTest ($old.Count -eq 1 -and (Test-Path -LiteralPath (Join-Path $old[0].FullName "$key.exe")) -and
            (Test-Path -LiteralPath (Join-Path $old[0].FullName 'Desinstaller Clipsapp.bat')) -and
            (Test-SetupRuntime $payload) -eq $version -and (Get-SetupFileHash $oldCode) -eq $originalHash) 'Ancien moteur intact, ZIP choisi avant le setup et remplacement de son propre exécutable en cours'
    }
    # The old updater starts the new executable out of its ZIP with --updated-from.
    # A nested library, bookmarks, draft and custom settings must stay in place.
    [void][IO.Directory]::CreateDirectory((Join-Path $payload 'runtime\qml\QtQuick\Dialogs\quickimpl'))
    $media=Join-Path $payload 'Mes clips'
    [void][IO.Directory]::CreateDirectory($media)
    $clip=Join-Path $media 'Mardi.mp4'
    $labels=Join-Path $lab 'Profile\library-tags.json'
    $draft=Join-Path $lab 'Profile\drafts.json'
    $image=Join-Path $media 'Capture.png'
    [IO.File]::WriteAllText($clip,'Original de test',$utf8)
    [IO.File]::WriteAllText($image,'Capture de test',$utf8)
    [IO.File]::WriteAllText($labels,'{"tags":["favori"]}',$utf8)
    [IO.File]::WriteAllText($draft,'{"draft":"Essai"}',$utf8)
    $userFiles=@{}
    foreach ($path in $clip,$labels,$draft,$image) { $userFiles[$path]=Get-SetupFileHash $path }
    $manual.libraryPath=$media.Replace('\','/')
    $manual.checkUpdates=$true
    $manual.startup.games=@('JeuTemoin.exe')
    $manual.startup.autoReplay='games'
    $manual.theme.accent='#b293fa'
    $manual|Add-Member -NotePropertyName 'customFutureField' -NotePropertyValue 'à conserver'
    [IO.File]::WriteAllText($settings,($manual|ConvertTo-Json -Depth 50),$utf8)
    $saved=Get-SetupFileHash $settings
    Set-SetupScenario @{action='cancel'}
    Invoke-SetupCheck $migrationExe $legacyArgs 1
    Save-SetupViews 'portable-annulee' -Cancelled
    Confirm-SetupTest ((Get-SetupFileHash $settings) -eq $saved -and !(Test-Path -LiteralPath $exe) -and
        (Test-SetupRuntime $payload) -eq $version) 'Refus de migration, édition portable inchangée'
    Set-SetupScenario @{action='install';folder=$group;via='setupBrowse';login=$true;shortcut=$true;replay='off';updates='notify'}
    Invoke-SetupCheck $migrationExe $legacyArgs
    Save-SetupViews 'migration'
    $receipt=Join-Path $lab 'Profile\migration.json'
    $proof=Join-Path $payload 'runtime\migration.json'
    $profile=Get-Content -LiteralPath $settings -Raw -Encoding utf8|ConvertFrom-Json
    Confirm-SetupTest ((Test-Path -LiteralPath $migrationExe) -and (Test-Path -LiteralPath $receipt) -and
        (Get-SetupFileHash $receipt) -eq (Get-SetupFileHash $proof) -and (Test-SetupRuntime $program) -eq $version -and
        $profile.libraryPath -eq $manual.libraryPath -and $profile.activeProfileId -eq $manual.activeProfileId -and
        $profile.checkUpdates -and !$profile.installUpdatesOnExit -and $profile.customFutureField -eq 'à conserver') 'Migration, notifications, profil repris et ancienne copie conservée avant le premier démarrage'
    Confirm-SetupTest ((Get-SetupFileHash $neighbor) -eq $neighborHash -and !(Test-Path -LiteralPath (Join-Path $defaults "$key.exe")) -and
        (Get-Content -LiteralPath $ini -Raw -Encoding utf8).Contains($program.Replace('\','\\')) -and
        (Get-Content -LiteralPath $login -Raw -Encoding utf8).Contains($exe.Replace('\','\\'))) 'Migration dans un sous-dossier dédié du dossier non vide choisi'
    Confirm-SetupTest ($profile.theme.accent -eq '#b293fa' -and $profile.startup.games -contains 'JeuTemoin.exe' -and
        $profile.startup.autoReplay -eq 'off' -and $profile.startup.atLogin -and $profile.startMenuShortcut) 'Contrôles QML, thème restauré et liste des jeux préservée malgré la désactivation du replay'
    $locked=Join-Path $payload 'runtime\licenses\NSIS.txt'
    Assert-SetupPath $locked
    $stream=[IO.File]::Open($locked,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try { Invoke-SetupCheck $exe ($isolated+@('--finish-test-migration')) 24 } finally { $stream.Dispose() }
    Confirm-SetupTest ((Test-SetupRuntime $payload) -eq $version -and (Test-SetupRuntime $program) -eq $version -and
        (Test-Path -LiteralPath $receipt) -and (Get-SetupFileHash $receipt) -eq (Get-SetupFileHash $proof)
        ) 'Migration suspendue sur fichier verrouillé avec les deux versions intactes'
    Invoke-SetupCheck $exe ($isolated+@('--finish-test-migration'))
    Confirm-SetupTest (!(Test-Path -LiteralPath $migrationExe) -and !(Test-Path -LiteralPath $receipt) -and
        !(Test-Path -LiteralPath $proof) -and !(Test-Path -LiteralPath (Join-Path $payload 'runtime')) -and
        !(Test-Path -LiteralPath (Join-Path $payload 'Uninstall.exe'))) 'Retrait de la partie portable après démarrage vérifié'
    if ($LegacyCore) {
        Confirm-SetupTest (!(Test-Path -LiteralPath (Join-Path $payload '.update')) -and
            !(Test-Path -LiteralPath (Join-Path $payload 'Desinstaller Clipsapp.bat'))) 'Anciennes dépendances et ancien désinstalleur retirés après validation'
    }
    $saved=Get-SetupFileHash $settings
    Invoke-SetupCheck $remover @('/S')
    Confirm-SetupTest (!(Test-Path -LiteralPath $program) -and !(Test-Path -LiteralPath $shortcut) -and
        ([IO.File]::ReadAllText($ini) -notmatch 'InstallLocation') -and
        ([IO.File]::ReadAllText($login) -notmatch 'autostart') -and
        (Get-SetupFileHash $settings) -eq $saved) 'Désinstallation après migration avec retrait du raccourci et du démarrage isolés'
    foreach ($path in $userFiles.Keys) {
        if ((Get-SetupFileHash $path) -ne $userFiles[$path]) {throw "Fichier personnel modifié dans $path"}
    }
    Confirm-SetupTest ((Get-SetupFileHash $neighbor) -eq $neighborHash -and (Test-Path -LiteralPath $group)) 'Dossier parent non vide et fichier voisin conservés après la désinstallation'
    Confirm-SetupTest ($before -ceq (Get-UserSetupState)) 'Clips, capture, brouillon et tags intacts. Entrées Windows de ce compte inchangées'
    Assert-SetupDelivery
    if ($initialPair -ne (Get-SetupFileHash (Join-Path $package 'SHA256.txt'))) {
        throw 'La livraison a changé pendant le test.'
    }
    $report=[ordered]@{version=$version; setup=(Get-SetupFileHash $realSetup); zip=(Get-SetupFileHash $archive);
        timeUtc=[DateTime]::UtcNow.ToString('o'); cases=$cases; realAccount=$false; mode='isolated'}
    Assert-SetupPath (Join-Path $evidence 'validation.json')
    [IO.File]::WriteAllText((Join-Path $evidence 'validation.json'),($report|ConvertTo-Json -Depth 4),$utf8)
} finally {
    $env:PATH=$oldPath; $env:TEMP=$oldTemp; $env:TMP=$oldTmp; $env:QT_QPA_PLATFORM=$oldQpa
}
Assert-SetupLab
Remove-Item -LiteralPath $lab -Recurse -Force
Write-Output "Validation terminée. $($cases.Count) contrôles. Résultats dans $evidence"
