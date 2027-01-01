@echo off
setlocal
pushd "%~dp0"
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x86" (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars32.bat" >nul
    if errorlevel 1 exit /b 1
)
if not exist build mkdir build
pushd build
python -B ..\..\C-Player\make_bank.py generated_bank.inc || exit /b 1
set "cc=cl /nologo /std:c11 /Gd /O2 /W4 /WX /MT /utf-8 /fp:precise /I..\..\C-Player /I."
%cc% /LD /DUNICODE /D_UNICODE /DMFM_MONITOR /DMFM_LISTENING ..\in_mfm.c ..\..\C-Player\mfm.c user32.lib gdi32.lib /Fe:in_mfm.dll /link /MACHINE:X86 /Brepro || exit /b 1
dumpbin /exports /dependents in_mfm.dll || exit /b 1
%cc% ..\test.c user32.lib /Fe:test.exe || exit /b 1
test.exe || exit /b 1
%cc% ..\..\C-Player\test_adpcm.c /Fe:test_adpcm.exe || exit /b 1
test_adpcm.exe || exit /b 1
%cc% ..\..\C-Player\test_api.c mfm.obj /Fe:test_api.exe || exit /b 1
test_api.exe || exit /b 1
%cc% /DMFM_LISTENING ..\..\C-Player\test_headroom.c /Fe:test_headroom.exe || exit /b 1
test_headroom.exe || exit /b 1
%cc% ..\test_level.c /Fe:test_level.exe || exit /b 1
test_level.exe || exit /b 1
python -B ..\..\C-Player\test_monitor.py || exit /b 1
popd
popd
