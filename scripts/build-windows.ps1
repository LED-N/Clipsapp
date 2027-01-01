[CmdletBinding()]
# Local only. -CheckPackage -Setup writes under build, -Package writes to dist.
param([switch]$Test, [switch]$Package, [switch]$CheckPackage, [switch]$Setup)
if ($Setup -and !$CheckPackage -and !$Package) { throw 'Utilisez -Setup avec -CheckPackage ou -Package.' }
if ($Package -and $CheckPackage) { throw 'Choisissez -Package ou -CheckPackage.' }
$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path -Parent $PSScriptRoot
$taskCmake = Join-Path $taskRoot '.tools\bin\cmake.exe'
$taskCompilerBin = Join-Path $taskRoot '.tools\Tools\mingw1310_64\bin'
$taskQtBin = Join-Path $taskRoot '.tools\bin'
$taskFfmpegRoot = Join-Path $taskRoot '.tools\ffmpeg\ffmpeg-n9.0.2-24-gfd5d616c29-win64-lgpl-shared-9.0'
$taskPreset = 'windows-local'
$taskBuild = Join-Path $taskRoot 'build\windows'
$taskName = 'Clipsapp'
$taskUninstallName = 'Uninstall.exe'
foreach ($dir in (Join-Path $taskRoot 'build'),$taskBuild) {
    if ((Test-Path -LiteralPath $dir) -and ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Lien inattendu dans $dir"
    }
}
function Clear-BuildCheck([string]$Path) {
    if (!(Test-Path -LiteralPath $Path)) { return }
    $resolved = (Resolve-Path -LiteralPath $Path).ProviderPath
    if ($resolved -ne $Path -or (Split-Path -Parent $resolved) -ne $taskBuild -or
        (Split-Path -Leaf $resolved) -notmatch '^(smoke|package-check|distribution-check|package-stage-[0-9a-f]{32})$' -or
        ((Get-Item -LiteralPath $resolved -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Get-ChildItem -LiteralPath $resolved -Force -Recurse -Attributes ReparsePoint)) {
        throw "Dossier de test inattendu dans $Path"
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
if (-not (Test-Path -LiteralPath $taskCmake)) { throw 'Lancez scripts/bootstrap-windows.ps1 pour préparer les outils locaux.' }
$taskPreviousPath = $env:PATH
$taskPreviousQpa = $env:QT_QPA_PLATFORM
Push-Location -LiteralPath $taskRoot
try {
    $env:PATH = "$taskCompilerBin;$taskQtBin;$taskFfmpegRoot\bin;$taskPreviousPath"
    # In a restricted environment a compiler subprocess may not inherit PATH.
    # Run preflight without modal system error dialogs. Use only bundled DLLs.
    if (-not ('ClipsappBuild' -as [type])) {
        Add-Type -TypeDefinition 'using System.Runtime.InteropServices; public static class ClipsappBuild { [DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode); }'
    }
    $previousMode = [ClipsappBuild]::SetErrorMode(0x8003)
    $compilerHelper = (Get-ChildItem -LiteralPath (Join-Path $taskRoot '.tools\Tools\mingw1310_64\libexec') -Recurse -Filter cc1plus.exe | Select-Object -First 1).DirectoryName
    if (!$compilerHelper) { throw 'Compilateur MinGW incomplet.' }
    foreach ($dll in @('libgcc_s_seh-1.dll','libwinpthread-1.dll','libstdc++-6.dll')) {
        foreach ($destination in @($compilerHelper, $taskQtBin)) {
            if (!(Test-Path -LiteralPath (Join-Path $destination $dll))) { Copy-Item -LiteralPath (Join-Path $taskCompilerBin $dll) -Destination $destination }
        }
    }
    & $taskCmake --preset $taskPreset
    if ($LASTEXITCODE -ne 0) { throw 'Configuration CMake échouée.' }
    $targets = @('clipsapp')
    if ($Test) {
        $targets += @('clipsapp_core_tests','clipsapp_install_tests','clipsapp_distribution_tests','clipsapp_media_tests','clipsapp_audio_tests','clipsapp_editor_tests','clipsapp_hotkey_tests','clipsapp_quick_tests')
        foreach ($dll in @('libgcc_s_seh-1.dll','libwinpthread-1.dll','libstdc++-6.dll','Qt6Core.dll','Qt6Gui.dll','Qt6Network.dll','Qt6Widgets.dll','Qt6Test.dll','Qt6Qml.dll','Qt6QmlMeta.dll','Qt6QmlModels.dll','Qt6QmlWorkerScript.dll','Qt6Quick.dll','Qt6QuickShapes.dll','Qt6Svg.dll')) {
            Copy-Item -LiteralPath (Join-Path $taskQtBin $dll) -Destination $taskBuild -Force
        }
        foreach ($plugin in @('platforms','imageformats')) {
            Copy-Item -LiteralPath (Join-Path $taskRoot ".tools\plugins\$plugin") -Destination $taskBuild -Recurse -Force
        }
    }
    & $taskCmake --build --preset $taskPreset --parallel 3 --target @targets
    if ($LASTEXITCODE -ne 0) { throw 'Compilation échouée.' }
    if ($Test) {
        & (Join-Path $taskQtBin 'ctest.exe') --preset windows-local
        if ($LASTEXITCODE -ne 0) { throw 'Tests du moteur échoués.' }
        $env:QT_QPA_PLATFORM = 'windows'
        # A fresh folder each time: the first-launch page is part of what is checked.
        $taskSmokeRoot = Join-Path $taskBuild 'smoke'
        Clear-BuildCheck $taskSmokeRoot
        $taskDataDirectory = Join-Path $taskSmokeRoot 'config'
        $taskPreviewDirectory = Join-Path $taskSmokeRoot 'previews'
        $taskArguments = @('--smoke-test', '--data-dir', ('"{0}"' -f $taskDataDirectory), '--previews-dir', ('"{0}"' -f $taskPreviewDirectory))
        $taskSmokeProcess = Start-Process -FilePath (Join-Path $taskBuild 'clipsapp.exe') -ArgumentList $taskArguments -WindowStyle Hidden -Wait -PassThru
        if ($taskSmokeProcess.ExitCode -ne 0) { throw 'Vérification du démarrage échouée.' }
        $taskReportPath = Join-Path $taskDataDirectory 'smoke-report.json'
        if (-not (Test-Path -LiteralPath $taskReportPath) -or -not (Get-Content -LiteralPath $taskReportPath -Raw -Encoding utf8 | ConvertFrom-Json).passed) { throw 'Rapport de démarrage absent ou invalide.' }
        Get-Content -LiteralPath $taskReportPath -Encoding utf8
    }
    if ($Package -or $CheckPackage) {
        $stage = Join-Path $taskBuild ('package-stage-' + [guid]::NewGuid().ToString('N'))
        $taskDistribution = Join-Path $stage $taskName
        # The setup and compatibility ZIP have the same executable, remover and runtime.
        $taskRuntime = Join-Path $taskDistribution 'runtime'
        New-Item -ItemType Directory -Path $taskRuntime -Force | Out-Null
        # windeployqt gathers the libraries beside the executable it is given: the executable waits in
        # "runtime" for that, then takes its place at the root.
        Copy-Item -LiteralPath (Join-Path $taskBuild 'clipsapp.exe') -Destination (Join-Path $taskRuntime "$taskName.exe") -Force
        foreach ($taskMediaPattern in @('avcodec-*.dll', 'avformat-*.dll', 'avutil-*.dll', 'swresample-*.dll', 'swscale-*.dll', 'avfilter-*.dll', 'avdevice-*.dll')) {
            Get-ChildItem -LiteralPath (Join-Path $taskFfmpegRoot 'bin') -Filter $taskMediaPattern | Copy-Item -Destination $taskRuntime -Force
        }
        Copy-Item -LiteralPath (Join-Path $taskFfmpegRoot 'bin\ffmpeg.exe') -Destination $taskRuntime -Force
        # The editor reduces the noise of a track: the program, and the Microsoft runtime it needs on a system without it.
        $taskDenoiser = Join-Path $taskRoot '.tools\deep-filter\deep-filter.exe'
        if (-not (Test-Path -LiteralPath $taskDenoiser)) { throw 'DeepFilterNet est absent : lancez scripts/bootstrap-windows.ps1.' }
        Copy-Item -LiteralPath $taskDenoiser -Destination $taskRuntime -Force
        Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\vcruntime140.dll') -Destination $taskRuntime -Force
        & (Join-Path $taskQtBin 'windeployqt.exe') --release --qmldir (Join-Path $taskRoot 'src\quick\qml') --compiler-runtime --no-translations --skip-plugin-types qmltooling,generic,networkinformation --no-system-d3d-compiler --no-system-dxc-compiler (Join-Path $taskRuntime "$taskName.exe")
        if ($LASTEXITCODE -ne 0) { throw 'Préparation de la version portable échouée.' }
        foreach ($required in 'Qt6Quick.dll','Qt6Qml.dll','Qt6QuickShapes.dll','qml\QtQuick\qmldir','qml\QtQuick\Shapes\qmlshapesplugin.dll','qml\QtQml\Models\modelsplugin.dll') {
            if (!(Test-Path -LiteralPath (Join-Path $taskRuntime $required) -PathType Leaf)) { throw "Dépendance Qt Quick manquante : $required" }
        }
        $taskExecutable = Join-Path $taskDistribution "$taskName.exe"
        Move-Item -LiteralPath (Join-Path $taskRuntime "$taskName.exe") -Destination $taskExecutable
        # The update check talks to GitHub through Windows' own TLS (Schannel): the other backends are not shipped.
        $taskDistributionPrefix = [System.IO.Path]::GetFullPath($taskDistribution).TrimEnd('\') + '\'
        foreach ($taskObsoleteName in @('generic', 'networkinformation', 'tls\qopensslbackend.dll', 'tls\qcertonlybackend.dll', 'D3Dcompiler_47.dll')) {
            $taskObsoletePath = Join-Path $taskRuntime $taskObsoleteName
            if (Test-Path -LiteralPath $taskObsoletePath) {
                $taskResolvedObsolete = (Resolve-Path -LiteralPath $taskObsoletePath).Path
                if (-not $taskResolvedObsolete.StartsWith($taskDistributionPrefix, [System.StringComparison]::OrdinalIgnoreCase)) { throw 'Generated dependency outside distribution directory.' }
                Remove-Item -LiteralPath $taskResolvedObsolete -Recurse -Force
            }
        }
        if (-not (Test-Path -LiteralPath (Join-Path $taskRuntime 'tls\qschannelbackend.dll'))) { throw 'Le module TLS de Windows est absent du paquet : la recherche de mises à jour ne fonctionnerait pas.' }
        # Windows looks for the libraries of an executable beside it. Declared as a private assembly in
        # the manifest of the executable, they are found in "runtime" instead; the plugins of Qt are
        # found there by the application itself (src/main.cpp).
        $taskLibraries = @(Get-ChildItem -LiteralPath $taskRuntime -Filter '*.dll' -File | Sort-Object Name | ForEach-Object { "  <file name=`"$($_.Name)`"/>" })
        $taskAssembly = '<assemblyIdentity type="win32" name="runtime" version="1.0.0.0" processorArchitecture="amd64"/>'
        [System.IO.File]::WriteAllText((Join-Path $taskRuntime 'runtime.manifest'), (@('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>', '<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">', "  $taskAssembly") + $taskLibraries + '</assembly>' -join "`r`n") + "`r`n", (New-Object System.Text.UTF8Encoding $false))
        $taskExecutableManifest = @('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>', '<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">',
            '  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>',
            "  <dependency><dependentAssembly>$taskAssembly</dependentAssembly></dependency>", '</assembly>') -join "`r`n"
        # Only the published executable carries it: the one in build\windows runs beside its libraries.
        if (-not ('ClipsappManifest' -as [type])) {
            Add-Type -TypeDefinition @'
using System; using System.ComponentModel; using System.Runtime.InteropServices;
public static class ClipsappManifest {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern IntPtr BeginUpdateResource(string file, bool deleteExisting);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool UpdateResource(IntPtr update, IntPtr type, IntPtr name, ushort language, byte[] data, uint size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool EndUpdateResource(IntPtr update, bool discard);
    // RT_MANIFEST, identifier 1: the manifest Windows reads when it starts the executable.
    public static void Embed(string file, byte[] manifest) {
        IntPtr update = BeginUpdateResource(file, false); if (update == IntPtr.Zero) throw new Win32Exception();
        if (!UpdateResource(update, (IntPtr)24, (IntPtr)1, 0, manifest, (uint)manifest.Length)) { int error = Marshal.GetLastWin32Error(); EndUpdateResource(update, true); throw new Win32Exception(error); }
        if (!EndUpdateResource(update, false)) throw new Win32Exception();
    }
}
'@
        }
        [ClipsappManifest]::Embed([System.IO.Path]::GetFullPath($taskExecutable), [System.Text.Encoding]::UTF8.GetBytes($taskExecutableManifest))
        # The licenses go with the libraries they cover. README and CHANGELOG stay on the project's page:
        # the application shows the notes of a new version from GitHub, not from its folder.
        Copy-Item -LiteralPath (Join-Path $taskRoot 'THIRD_PARTY.md') -Destination $taskRuntime -Force
        $taskNoticesDirectory = Join-Path $taskRuntime 'licenses'
        New-Item -ItemType Directory -Path $taskNoticesDirectory -Force | Out-Null
        Get-ChildItem -LiteralPath (Join-Path $taskRoot 'third_party\licenses') -File | Copy-Item -Destination $taskNoticesDirectory -Force
        foreach ($module in 'qtbase','qtdeclarative','qtsvg','qtshadertools') {
            Copy-Item -LiteralPath (Join-Path $taskRoot ".tools\sbom\$module-6.10.3.spdx.json") -Destination $taskNoticesDirectory -Force
        }
        Copy-Item -LiteralPath (Join-Path $taskFfmpegRoot 'LICENSE.txt') -Destination (Join-Path $taskNoticesDirectory 'FFmpeg-LICENSE.txt') -Force
        $taskBuildconfProcess = Start-Process -FilePath (Join-Path $taskFfmpegRoot 'bin\ffmpeg.exe') -ArgumentList '-buildconf' -RedirectStandardError (Join-Path $taskNoticesDirectory 'FFmpeg-buildconf.txt') -RedirectStandardOutput (Join-Path $taskBuild 'ffmpeg-buildconf-stdout.txt') -WindowStyle Hidden -Wait -PassThru
        if ($taskBuildconfProcess.ExitCode -ne 0) { throw 'Inventaire FFmpeg impossible.' }
        # windeployqt also creates empty modules. Do not distribute empty
        # directory entries that are absent from the per-file manifest.
        $qmlRoot = Join-Path $taskRuntime 'qml'
        if ((Get-Item -LiteralPath $qmlRoot -Force).Attributes -band [IO.FileAttributes]::ReparsePoint -or
            (Get-ChildItem -LiteralPath $qmlRoot -Recurse -Attributes ReparsePoint -Force)) { throw 'Lien QML inattendu.' }
        foreach ($entry in @(Get-ChildItem -LiteralPath $qmlRoot -Directory -Force -Recurse | Sort-Object -Property FullName -Descending)) {
            if (!$entry.FullName.StartsWith($taskDistributionPrefix, [StringComparison]::OrdinalIgnoreCase)) {throw 'Dossier QML inattendu.'}
            if (!(Get-ChildItem -LiteralPath $entry.FullName -Force)) { [IO.Directory]::Delete($entry.FullName,$false) }
        }
        $expectedRoot=@("$taskName.exe",'runtime')
        if ($Package -or $Setup) {
            & (Join-Path $PSScriptRoot 'build-setup.ps1') -Distribution $taskDistribution
            $expectedRoot+=$taskUninstallName
        } else {
            # Lightweight Qt deployment check without the optional NSIS toolchain.
            $taskManifestPath = Join-Path $taskRuntime 'manifest.txt'
            $taskManifest = @(Get-ChildItem -LiteralPath $taskDistribution -Recurse -File | ForEach-Object { $_.FullName.Substring($taskDistributionPrefix.Length).Replace('\', '/') }) + 'runtime/manifest.txt' | Sort-Object -Unique
            [System.IO.File]::WriteAllLines($taskManifestPath, [string[]]$taskManifest, (New-Object System.Text.UTF8Encoding $false))
        }
        $taskRootEntries = @(Get-ChildItem -LiteralPath $taskDistribution -Force | ForEach-Object Name | Sort-Object)
        if (($taskRootEntries -join '|') -ne (($expectedRoot | Sort-Object) -join '|')) { throw "Éléments inattendus à la racine du paquet. $($taskRootEntries -join ', ')" }
        # Started as a user would: from its folder alone, none of the tools of the build on the path.
        $checkFolder = if ($Package) { 'distribution-check' } else { 'package-check' }
        $taskPackageCheck = Join-Path $taskBuild $checkFolder
        Clear-BuildCheck $taskPackageCheck
        $taskBuildPath = $env:PATH; $taskBuildQpa = $env:QT_QPA_PLATFORM
        try {
            $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"; $env:QT_QPA_PLATFORM = 'windows'
            $taskPackageProcess = Start-Process -FilePath $taskExecutable -ArgumentList @('--smoke-test', '--data-dir', ('"{0}"' -f $taskPackageCheck)) -WindowStyle Hidden -Wait -PassThru
        } finally { $env:PATH = $taskBuildPath; $env:QT_QPA_PLATFORM = $taskBuildQpa }
        $taskPackageReport = Join-Path $taskPackageCheck 'smoke-report.json'
        if ($taskPackageProcess.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $taskPackageReport) -or -not (Get-Content -LiteralPath $taskPackageReport -Raw -Encoding utf8 | ConvertFrom-Json).passed) { throw "La version portable ne démarre pas seule (code $($taskPackageProcess.ExitCode))." }
        # Exercise the actual deployed QML plugins, without a Qt SDK on PATH or an installed executable change.
        $taskConfigCheck = Join-Path $taskPackageCheck 'update'
        $taskScreens = Join-Path $taskPackageCheck 'views'
        try {
            $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem"; $env:QT_QPA_PLATFORM = 'windows'
            $testArgs = @('--smoke-test','--updated-from','0.8.5','--data-dir',('"{0}"' -f $taskConfigCheck),'--previews-dir',('"{0}"' -f $taskScreens))
            $updateSmoke = Start-Process -FilePath $taskExecutable -ArgumentList $testArgs -WindowStyle Hidden -Wait -PassThru
            $updateData = Get-Content -LiteralPath (Join-Path $taskConfigCheck 'smoke-report.json') -Raw -Encoding utf8 | ConvertFrom-Json
            if ($updateSmoke.ExitCode -ne 0 -or !$updateData.passed -or $updateData.page -ne 26 -or $updateData.qmlWarnings.Count) {
                throw "Rendu du journal après mise à jour non conforme : $($updateData.error)"
            }
        } finally { $env:PATH = $taskBuildPath; $env:QT_QPA_PLATFORM = $taskBuildQpa }
        if ($CheckPackage) {
            if ($Setup) {
                # Keep the verified test artifacts under build. Never register the application.
                & (Join-Path $PSScriptRoot 'package-windows.ps1') -Stage $stage -VerifyStage
                $verification = Join-Path $taskPackageCheck 'installer'
                [void][IO.Directory]::CreateDirectory($verification)
                foreach ($name in "$taskName-Setup-x64.exe","$taskName-windows-x64.zip",'SHA256.txt') {
                    [IO.File]::Move((Join-Path $stage $name), (Join-Path $verification $name))
                }
            }
            Clear-BuildCheck $stage
            Write-Output 'Qt Quick portable vérifié, aucune installation modifiée.'
        } else {
            & (Join-Path $PSScriptRoot 'package-windows.ps1') -Stage $stage
            Write-Output "Livraison locale vérifiée dans $taskRoot\dist"
        }
    }
} finally {
    if ($null -ne $previousMode) { [void][ClipsappBuild]::SetErrorMode($previousMode) }
    $env:PATH = $taskPreviousPath
    $env:QT_QPA_PLATFORM = $taskPreviousQpa
    Pop-Location
}
