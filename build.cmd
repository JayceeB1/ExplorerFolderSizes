@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 2
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo >nul || exit /b 2
if not exist build mkdir build
cd build
set "flags=/nologo /std:c++20 /utf-8 /permissive- /EHsc /O2 /GL /Gy /MT /W4 /WX /DNOMINMAX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /guard:cf"
set "libs=ole32.lib oleaut32.lib uuid.lib shell32.lib user32.lib gdi32.lib advapi32.lib uiautomationcore.lib shlwapi.lib"
if "%1"=="test" (
 cl %flags% /DTEST_APP ..\test.cpp %libs% /link /subsystem:console /LTCG /opt:ref /opt:icf /guard:cf /out:Test.exe
) else (
 rc /nologo /fo app.res ..\app.rc || exit /b 1
 cl %flags% ..\main.cpp app.res %libs% /link /subsystem:windows /LTCG /opt:ref /opt:icf /guard:cf /out:ExplorerFolderSizes.exe
)
exit /b %errorlevel%
