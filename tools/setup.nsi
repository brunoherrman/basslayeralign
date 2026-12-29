; BassLayerAlign installer. /S runs it silently (used by the plugin's own update button)
Unicode true
!include MUI2.nsh
!include x64.nsh
Name "BassLayerAlign ${VERSION}"
OutFile "${OUT}"
!ifdef SANDBOX
RequestExecutionLevel user
!else
RequestExecutionLevel admin
!endif
SetCompressor /SOLID lzma
BrandingText "by Unstop"
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "BassLayerAlign"
VIAddVersionKey CompanyName "Unstop"
VIAddVersionKey FileDescription "BassLayerAlign Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "Unstop"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "PortugueseBR"
!ifdef SANDBOX
!define B "${SANDBOX}\VST3\BassLayerAlign.vst3"
!else
!define B "$COMMONFILES64\VST3\BassLayerAlign.vst3"
!endif
!define U "Software\Microsoft\Windows\CurrentVersion\Uninstall\BassLayerAlign"
Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Windows 64-bit only." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd
Section
  SetOverwrite on
  ; a DAW may have the old file open: it can be renamed, not replaced. The DAW picks up the new one when it restarts
  Delete "${B}\Contents\x86_64-win\*.old"
  ${If} ${FileExists} "${B}\Contents\x86_64-win\BassLayerAlign.vst3"
    System::Call 'kernel32::GetTickCount()i.r1'
    ClearErrors
    Rename "${B}\Contents\x86_64-win\BassLayerAlign.vst3" "${B}\Contents\x86_64-win\$1.old"
    ${If} ${Errors}
      SetErrorLevel 3
      Abort "Could not replace the old version. Close your DAW and try again."
    ${EndIf}
  ${EndIf}
  ClearErrors
  SetOutPath "${B}"
  File /r "${VST}\*.*"
  ${If} ${Errors}
    Rename "${B}\Contents\x86_64-win\$1.old" "${B}\Contents\x86_64-win\BassLayerAlign.vst3"
    SetErrorLevel 4
    Abort "Could not write the plugin."
  ${EndIf}
  Delete /REBOOTOK "${B}\Contents\x86_64-win\$1.old"
  SetRebootFlag false
!ifndef SANDBOX
  SetOutPath "$PROGRAMFILES64\BassLayerAlign"
  WriteUninstaller "$PROGRAMFILES64\BassLayerAlign\Uninstall.exe"
  WriteRegStr HKLM "${U}" DisplayName "BassLayerAlign"
  WriteRegStr HKLM "${U}" DisplayVersion "${VERSION}"
  WriteRegStr HKLM "${U}" Publisher "Unstop"
  WriteRegStr HKLM "${U}" UninstallString '"$PROGRAMFILES64\BassLayerAlign\Uninstall.exe"'
  WriteRegDWORD HKLM "${U}" NoModify 1
  WriteRegDWORD HKLM "${U}" NoRepair 1
!endif
SectionEnd
Section Uninstall
  SetRegView 64
  RMDir /r /REBOOTOK "${B}"
  Delete "$PROGRAMFILES64\BassLayerAlign\Uninstall.exe"
  RMDir "$PROGRAMFILES64\BassLayerAlign"
  DeleteRegKey HKLM "${U}"
SectionEnd
