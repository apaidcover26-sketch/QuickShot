@echo off
rem Build QuickShot.exe with MSVC (Visual Studio 2019/2022 or Build Tools, "Desktop development with C++").
rem Run from any prompt; if cl.exe is not on PATH, the newest VS install is located with vswhere.
setlocal
cd /d "%~dp0"
where cl >nul 2>nul && goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found - install Visual Studio Build Tools with the C++ workload & exit /b 1)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo No Visual Studio with the C++ x64 toolset found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
:build
cl /nologo /O2 /MT /utf-8 /EHsc /std:c++17 /W3 /GL /DNDEBUG QuickShot.cpp /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /OUT:QuickShot.exe || exit /b 1
del /q QuickShot.obj 2>nul
echo OK
