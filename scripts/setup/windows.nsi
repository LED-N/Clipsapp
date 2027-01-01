!include "x64.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID zlib
CRCCheck force
SetDatablockOptimize on
Name "${TITLE}"
BrandingText "${TITLE}  ·  ${VERSION}"
Icon "${ICON}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${TITLE}"
VIAddVersionKey "CompanyName" "Clipsapp"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Clipsapp"
VIAddVersionKey "FileDescription" "${TITLE} Setup"
!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"

!ifdef MAKE_REMOVE
!include "MUI2.nsh"
OutFile "${WORK}\write-remover.exe"
SilentInstall silent
!define MUI_UNCONFIRMPAGE_TEXT_TOP "$(un.Prompt)"
!define MUI_UNCONFIRMPAGE_TEXT_LOCATION "$(un.Folder)"
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "French"
LangString un.Prompt 1033 "Remove ${TITLE} from this Windows account? Your clips, screenshots, drafts and preferences will stay on this PC.$\r$\n$\r$\nFirst, quit the app from its icon in the system tray."
LangString un.Prompt 1036 "Retirer ${TITLE} de ce compte Windows ? Vos clips, captures, brouillons et préférences resteront sur le PC.$\r$\n$\r$\nQuittez d’abord l’application depuis son icône près de l’horloge."
LangString un.Folder 1033 "Installation folder"
LangString un.Folder 1036 "Dossier de l’application"
LangString un.Mismatch 1033 "This folder does not contain the installation of ${TITLE} for this Windows account."
LangString un.Mismatch 1036 "Ce dossier n’est pas l’installation de ${TITLE} pour ce compte Windows."
LangString un.Quit 1033 "Quit ${TITLE} and try again. If the problem persists, check the files in the installation folder."
LangString un.Quit 1036 "Quittez ${TITLE} avant de réessayer. Si le problème persiste, vérifiez l’intégrité du dossier du programme."
LangString un.Locked 1033 "An application file is still in use. Close the app and try again."
LangString un.Locked 1036 "Un fichier du programme est encore utilisé. Fermez l’application avant de réessayer."
Section
    WriteUninstaller "$EXEDIR\Uninstall.exe"
    IfErrors 0 +2
    SetErrorLevel 1
SectionEnd

Function un.onInit
    SetShellVarContext current
    SetRegView 64
    SetErrorLevel 0
    StrCpy $LANGUAGE 1033
    !ifndef CLIPSAPP_TEST_ROOT
        ReadRegStr $1 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\${KEY}" "ClipsappLanguage"
        ${If} $1 == "fr"
            StrCpy $LANGUAGE 1036
        ${EndIf}
    !endif
    !ifdef CLIPSAPP_TEST_ROOT
        ; A QA uninstaller is confined to this exact private test tree.
        ; The app additionally checks the full path in its simulated record.
        StrCpy $0 ""
        StrLen $1 "${CLIPSAPP_TEST_ROOT}\"
        StrCpy $2 $INSTDIR $1
        ${If} $2 == "${CLIPSAPP_TEST_ROOT}\"
            StrCpy $0 $INSTDIR
        ${EndIf}
    !else
        ReadRegStr $0 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\${KEY}" "InstallLocation"
    !endif
    ${If} $0 == ""
    ${OrIf} $INSTDIR != $0
        MessageBox MB_OK|MB_ICONSTOP "$(un.Mismatch)" /SD IDOK
        SetErrorLevel 21
        Abort
    ${EndIf}
FunctionEnd

Section "Uninstall"
    SetShellVarContext current
    SetRegView 64
    SetOutPath "$TEMP"
    ClearErrors
    ; Verification runs before the first deletion. Never request that a running
    ; application quit, and never invoke the portable --uninstall entry point.
    !ifdef CLIPSAPP_TEST_ROOT
        ExecWait '"$INSTDIR\${KEY}.exe" --prepare-remove --setup-test-root "${CLIPSAPP_TEST_ROOT}"' $1
    !else
        ExecWait '"$INSTDIR\${KEY}.exe" --prepare-remove' $1
    !endif
    IfErrors refused
    ${If} $1 != 0
        Goto refused
    ${EndIf}
    ; One Delete instruction per known application file, no wildcard or recursion.
    ; Directories that contain anything else are intentionally retained.
    ClearErrors
    !include "${WORK}\remove-files.nsh"
    IfErrors locked
    !ifndef CLIPSAPP_TEST_ROOT
        DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\${KEY}"
    !endif
    ClearErrors
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    SetErrorLevel 0
    Goto done
refused:
    SetErrorLevel 22
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(un.Quit)" /SD IDOK
    Abort
locked:
    SetErrorLevel 23
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(un.Locked)" /SD IDOK
    Abort
done:
SectionEnd
!else
OutFile "${OUTPUT}"
; NSIS provides a self-contained, per-user bootstrapper. All decisions are
; made by the same QML wizard for a fresh setup and for a portable migration.
SilentInstall silent
Section
    SetShellVarContext current
    ${IfNot} ${RunningX64}
        MessageBox MB_OK|MB_ICONSTOP "A 64-bit edition of Windows is required.$\r$\nUne édition 64 bits de Windows est nécessaire." /SD IDOK
        SetErrorLevel 12
        Quit
    ${EndIf}
    ${GetParameters} $R9
    ; Only the updater runs a downloaded setup from .update\<transfer>.
    ; The switch has no destination parameter. Do not use $INSTDIR here.
    StrCpy $0 $R9 6
    ${If} $0 == "/STAGE"
        ${If} $R9 S!= "/STAGE"
        ${OrIf} $EXEFILE S!= "${KEY}-Setup-x64.exe"
            Goto refusedStage
        ${EndIf}
        StrCpy $0 $EXEDIR 2 1
        StrCmp $0 ":\" 0 refusedStage
        ${GetParent} "$EXEDIR" $0
        ${GetFileName} "$0" $1
        StrCmpS $1 ".update" 0 refusedStage
        ${GetFileName} "$EXEDIR" $2
        StrLen $3 $2
        StrCmp $3 6 0 refusedStage
        System::Call 'shlwapi::StrSpnW(w r2, w "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") i.r3'
        StrCmp $3 6 0 refusedStage

        ; Reject junctions and links in the entire chain. Stop at X:.
        StrCpy $2 "$EXEDIR"
        ${Do}
            System::Call 'kernel32::GetFileAttributesW(w r2) i.r3'
            StrCmp $3 -1 refusedStage
            IntOp $3 $3 & 0x400
            StrCmp $3 0 0 refusedStage
            ${GetParent} "$2" $2
            StrLen $3 $2
        ${LoopWhile} $3 > 2
        ; CreateDirectory must fail if another file or directory already
        ; occupies this name, even if it is empty.
        StrCpy $2 "$EXEDIR\p"
        System::Call 'kernel32::CreateDirectoryW(w r2, p 0) i.r3'
        StrCmp $3 1 0 refusedStage
        ClearErrors
        SetOutPath "$EXEDIR\p"
    ${Else}
        InitPluginsDir
        ClearErrors
        SetOutPath "$PLUGINSDIR\programme"
    ${EndIf}
    IfErrors failed
    ClearErrors
    SetOverwrite off
    File /r "${PACKAGE}\*"
    IfErrors failed
    ${If} $R9 S== "/STAGE"
        SetErrorLevel 0
        Goto done
    ${EndIf}
    !ifdef CLIPSAPP_TEST_ROOT
        ExecWait '"$OUTDIR\${KEY}.exe" --setup --setup-test-root "${CLIPSAPP_TEST_ROOT}"' $0
    !else
        ${If} $R9 == "/VERIFY"
            ClearErrors
            ExecWait '"$OUTDIR\${KEY}.exe" --verify-distribution' $0
        ${Else}
            ClearErrors
            ExecWait '"$OUTDIR\${KEY}.exe" --setup' $0
        ${EndIf}
    !endif
    IfErrors failed
    SetErrorLevel $0
    Goto done
refusedStage:
    SetErrorLevel 14
    Goto done
failed:
    SetErrorLevel 13
    StrCmp $R9 "/STAGE" done
    MessageBox MB_OK|MB_ICONSTOP "Couldn’t open setup. Check free disk space or download the installer again.$\r$\nImpossible d’ouvrir l’assistant. Vérifiez l’espace libre ou téléchargez à nouveau l’installateur." /SD IDOK
done:
    SetOutPath "$TEMP"
SectionEnd
!endif
