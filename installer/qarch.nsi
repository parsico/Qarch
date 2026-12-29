Unicode true

!include "MUI2.nsh"
!include "x64.nsh"

!define APP_NAME "Qarch"
!ifndef APP_VERSION
!define APP_VERSION "1.1.0"
!endif
!define APP_EXE "Qarch.exe"
!define APP_PUBLISHER "Qarch"
!ifndef ROOT
!define ROOT ".."
!endif

Name "${APP_NAME}"
OutFile "${ROOT}\dist\QarchDesktop-Setup-${APP_VERSION}.exe"
InstallDir "$PROGRAMFILES64\Qarch Desktop"
InstallDirRegKey HKLM "Software\QarchDesktop" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetCompressorDictSize 64
BrandingText "${APP_NAME} ${APP_VERSION}"

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey "FileDescription" "${APP_NAME} Installer"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (C) 2026 Qarch"

!define MUI_ABORTWARNING
!define MUI_ICON "${ROOT}\resources\qarch.ico"
!define MUI_UNICON "${ROOT}\resources\qarch.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Launch Qarch"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
    ${If} ${RunningX64}
        SetRegView 64
        ReadRegStr $0 HKLM "Software\QarchDesktop" "InstallDir"
        ${If} $0 != ""
            StrCpy $INSTDIR $0
        ${EndIf}
        ${If} $INSTDIR == ""
            StrCpy $INSTDIR "$PROGRAMFILES64\${APP_NAME}"
        ${EndIf}
    ${Else}
        MessageBox MB_OK|MB_ICONSTOP "This application requires a 64-bit version of Windows."
        Abort
    ${EndIf}
FunctionEnd

Function un.onInit
    ${If} ${RunningX64}
        SetRegView 64
    ${EndIf}
FunctionEnd

Function CheckQarchClosed
retry_check:
    System::Call 'kernel32::CreateToolhelp32Snapshot(i 2, i 0) p .r0'
    System::Alloc 556
    Pop $1
    System::Call '*$1(i 556)'
    System::Call 'kernel32::Process32FirstW(p r0, p r1) i .r2'
check_process:
    StrCmp $2 0 finished_check
    System::Call '*$1(i, i, i, p, i, i, i, i, i, &w260 .r3)'
    StrCmp $3 "QarchDesktop.exe" app_running
    StrCmp $3 "قارچ.exe" app_running
    StrCmp $3 "${APP_EXE}" app_running
    System::Call 'kernel32::Process32NextW(p r0, p r1) i .r2'
    Goto check_process
app_running:
    System::Free $1
    System::Call 'kernel32::CloseHandle(p r0)'
    MessageBox MB_RETRYCANCEL|MB_ICONINFORMATION "Please exit Qarch Desktop from its tray menu before installing. Your servers and settings will be kept." /SD IDCANCEL IDRETRY retry_check
    Abort
finished_check:
    System::Free $1
    System::Call 'kernel32::CloseHandle(p r0)'
FunctionEnd

Section "Qarch Desktop" SecMain
    SetShellVarContext all

    Call CheckQarchClosed

    SetOutPath "$INSTDIR"
    SetOverwrite on

    File /oname=${APP_EXE} "${ROOT}\release\QarchDesktop.exe"
    File "${ROOT}\release\QarchCore.exe"
    File "${ROOT}\release\libcronet.dll"
    File "${ROOT}\release\libwinpthread-1.dll"

    SetOutPath "$INSTDIR\assets"
    File "${ROOT}\release\assets\qarch_flags.pak"
    File "${ROOT}\release\assets\flag-icons-LICENSE"

    SetOutPath "$INSTDIR\assets\fonts"
    File "${ROOT}\release\assets\fonts\AppleColorEmoji.ttf"
    File "${ROOT}\release\assets\fonts\YekanBakh-Regular.ttf"
    File "${ROOT}\release\assets\fonts\YekanBakh-SemiBold.ttf"

    SetOutPath "$INSTDIR\assets\iconsax"
    File /r "${ROOT}\release\assets\iconsax\*"

    SetOutPath "$INSTDIR\resources"
    File "${ROOT}\release\resources\*.svg"

    SetOutPath "$INSTDIR"
    ; Installed builds use the existing per-user settings in AppData.
    Delete "$INSTDIR\portable.flag"
    Delete "$INSTDIR\قارچ.exe"
    Delete "$INSTDIR\QarchDesktop.exe"
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\Uninstall Qarch.lnk" "$INSTDIR\Uninstall.exe"
    Delete "$DESKTOP\قارچ.lnk"
    Delete "$SMPROGRAMS\قارچ\قارچ.lnk"
    Delete "$SMPROGRAMS\قارچ\Uninstall Qarch Desktop.lnk"
    RMDir "$SMPROGRAMS\قارچ"
    Delete "$DESKTOP\Qarch Desktop.lnk"
    Delete "$SMPROGRAMS\Qarch Desktop\Qarch Desktop.lnk"
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"

    WriteRegStr HKLM "Software\QarchDesktop" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "Publisher" "${APP_PUBLISHER}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "DisplayIcon" "$INSTDIR\${APP_EXE}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "NoModify" 1
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop" "NoRepair" 1
SectionEnd

Section "Uninstall"
    SetShellVarContext all

    ; Close running instances before removing
    nsExec::Exec 'taskkill /F /IM QarchDesktop.exe /T'
    nsExec::Exec 'taskkill /F /IM ${APP_EXE} /T'
    nsExec::Exec 'taskkill /F /IM QarchCore.exe /T'
    Sleep 500

    Delete "$DESKTOP\${APP_NAME}.lnk"
    Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
    Delete "$SMPROGRAMS\${APP_NAME}\Uninstall Qarch.lnk"
    RMDir "$SMPROGRAMS\${APP_NAME}"

    RMDir /r "$INSTDIR\assets"
    RMDir /r "$INSTDIR\resources"
    Delete "$INSTDIR\قارچ.exe"
    Delete "$INSTDIR\QarchDesktop.exe"
    Delete "$INSTDIR\${APP_EXE}"
    Delete "$INSTDIR\QarchCore.exe"
    Delete "$INSTDIR\libcronet.dll"
    Delete "$INSTDIR\libwinpthread-1.dll"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"

    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QarchDesktop"
    DeleteRegKey HKLM "Software\QarchDesktop"
SectionEnd
