; Bộ cài Minh PDF: cài cho người dùng hiện tại, không cần quyền quản trị.
; Tham số: /S cài im lặng, /RELAUNCH mở lại phần mềm sau khi cập nhật.
Unicode true
SetCompressor /SOLID lzma
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!define APP "Minh PDF"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MinhPDF"
Name "${APP}"
OutFile "..\dist\MinhPDF-${VERSION}-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\MinhPDF"
InstallDirRegKey HKCU "Software\MinhPDF" "InstallDir"
RequestExecutionLevel user
ManifestDPIAware true
BrandingText "${APP} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Minh"
!define MUI_ICON "..\res\app.ico"
!define MUI_UNICON "..\res\app.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\MinhPDF.exe"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Vietnamese"
!insertmacro MUI_LANGUAGE "English"
LangString S_MAIN ${LANG_VIETNAMESE} "Phần mềm (bắt buộc)"
LangString S_MAIN ${LANG_ENGLISH} "Application (required)"
LangString S_DESK ${LANG_VIETNAMESE} "Biểu tượng trên màn hình nền"
LangString S_DESK ${LANG_ENGLISH} "Desktop shortcut"
LangString M_CLOSE ${LANG_VIETNAMESE} "Minh PDF đang mở. Hãy lưu tài liệu, đóng phần mềm rồi bấm Thử lại."
LangString M_CLOSE ${LANG_ENGLISH} "Minh PDF is running. Save your documents, close it, then click Retry."
LangString M_X64 ${LANG_VIETNAMESE} "Phần mềm cần Windows 10 trở lên, bản 64-bit."
LangString M_X64 ${LANG_ENGLISH} "This app needs 64-bit Windows 10 or later."

!macro WaitClosed un
Function ${un}WaitClosed
  StrCpy $1 0
  loop:
    FindWindow $0 "MinhPDFMain"
    ${If} $0 <> 0
      IntOp $1 $1 + 1
      Sleep 250
      IntCmp $1 40 0 loop 0
      IfSilent 0 +3
        SetErrorLevel 2
        Abort
      MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(M_CLOSE)" IDRETRY retry
      Abort
      retry:
      StrCpy $1 36
      Goto loop
    ${EndIf}
  ; Tiến trình cần thêm chút thời gian để nhả file sau khi đóng cửa sổ.
  StrCpy $1 0
  free:
    IfFileExists "$INSTDIR\MinhPDF.exe" 0 done
    ClearErrors
    FileOpen $0 "$INSTDIR\MinhPDF.exe" a
    ${If} ${Errors}
      IntOp $1 $1 + 1
      Sleep 250
      IntCmp $1 40 done free done
    ${EndIf}
    FileClose $0
  done:
FunctionEnd
!macroend
!insertmacro WaitClosed ""
!insertmacro WaitClosed "un."

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "$(M_X64)" /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

Section "$(S_MAIN)" SecMain
  SectionIn RO
  Call WaitClosed
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "..\build\MinhPDF.exe"
  File "${PDFIUM}\bin\pdfium.dll"
  File "..\build\ocr.exe"
  File "..\build\vie.traineddata"
  File "..\THIRD_PARTY.txt"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "Software\MinhPDF" "InstallDir" "$INSTDIR"
  CreateShortcut "$SMPROGRAMS\Minh PDF.lnk" "$INSTDIR\MinhPDF.exe"
  ; Đăng ký vào danh sách "Mở bằng" và Ứng dụng mặc định
  WriteRegStr HKCU "Software\Classes\MinhPDF.Document" "" "PDF"
  WriteRegStr HKCU "Software\Classes\MinhPDF.Document\DefaultIcon" "" "$INSTDIR\MinhPDF.exe,0"
  WriteRegStr HKCU "Software\Classes\MinhPDF.Document\shell\open\command" "" '"$INSTDIR\MinhPDF.exe" "%1"'
  WriteRegStr HKCU "Software\Classes\.pdf\OpenWithProgids" "MinhPDF.Document" ""
  WriteRegStr HKCU "Software\MinhPDF\Capabilities" "ApplicationName" "${APP}"
  WriteRegStr HKCU "Software\MinhPDF\Capabilities" "ApplicationDescription" "PDF"
  WriteRegStr HKCU "Software\MinhPDF\Capabilities\FileAssociations" ".pdf" "MinhPDF.Document"
  WriteRegStr HKCU "Software\RegisteredApplications" "MinhPDF" "Software\MinhPDF\Capabilities"
  WriteRegStr HKCU "${UNKEY}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNKEY}" "Publisher" "Minh"
  WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\MinhPDF.exe"
  WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "${UNKEY}" "EstimatedSize" "$0"
  System::Call 'shell32::SHChangeNotify(i 0x8000000, i 0, p 0, p 0)'
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/RELAUNCH" $R1
  ${IfNot} ${Errors}
    Exec '"$INSTDIR\MinhPDF.exe"'
  ${EndIf}
SectionEnd

Section "$(S_DESK)" SecDesk
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/RELAUNCH" $R1
  ${If} ${Errors}   ; khi cập nhật thì không tạo lại biểu tượng đã bị người dùng xoá
    CreateShortcut "$DESKTOP\Minh PDF.lnk" "$INSTDIR\MinhPDF.exe"
  ${EndIf}
SectionEnd

Section "Uninstall"
  Call un.WaitClosed
  Delete "$INSTDIR\MinhPDF.exe"
  Delete "$INSTDIR\pdfium.dll"
  Delete "$INSTDIR\ocr.exe"
  Delete "$INSTDIR\vie.traineddata"
  Delete "$INSTDIR\THIRD_PARTY.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Minh PDF.lnk"
  Delete "$DESKTOP\Minh PDF.lnk"
  DeleteRegKey HKCU "Software\Classes\MinhPDF.Document"
  DeleteRegValue HKCU "Software\Classes\.pdf\OpenWithProgids" "MinhPDF.Document"
  DeleteRegValue HKCU "Software\RegisteredApplications" "MinhPDF"
  DeleteRegKey HKCU "Software\MinhPDF"
  DeleteRegKey HKCU "${UNKEY}"
  System::Call 'shell32::SHChangeNotify(i 0x8000000, i 0, p 0, p 0)'
SectionEnd
