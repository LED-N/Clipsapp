@echo off
setlocal
set "project=%~dp0.."
set "PATH=%project%\.tools\Tools\mingw1310_64\bin;%project%\.tools\bin;%SystemRoot%\System32;%SystemRoot%"
set "QT_PLUGIN_PATH=%project%\.tools\plugins"
set "QML_IMPORT_PATH=%project%\.tools\qml"
set "QT_QPA_PLATFORM=windows"
if not exist "%project%\build\windows\clipsapp_setup_trial.exe" (
  echo Lancez tests\legacy-core.ps1, configurez le projet et compilez la cible clipsapp_setup_trial.
  pause
  exit /b 1
)
start "" /D "%project%\build\windows" "%project%\build\windows\clipsapp_setup_trial.exe"
