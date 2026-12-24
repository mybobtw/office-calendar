@echo off
rem build.bat - MSVC x64 /MT build for office-calendar.
rem Usage: build.bat [test ^| lint ^| audit ^| icon ^| lunar ^| guitest]
rem Optional signing: set SIGN_SHA1=<thumbprint of a certificate in the CurrentUser\My store>
setlocal
cd /d "%~dp0"
set "MODE=%~1"
rem Keep the Visual Studio environment script from starting any telemetry shell.
set "VSCMD_SKIP_SENDTELEMETRY=1"
if defined VSCMD_VER goto env_ok
set "VSDIR="
if not exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" goto novs
pushd "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
for /f "usebackq delims=" %%i in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
popd
if not defined VSDIR goto novs
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto fail
:env_ok
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" echo [error] x64 build environment required.& goto fail
if not exist build\obj mkdir build\obj
set "EXE=build\office-calendar_x64.exe"
set "CF=/nologo /O2 /MT /W4 /WX /sdl /guard:cf /EHsc /utf-8 /std:c++17 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /Ibuild\obj"
if /i "%MODE%"=="audit" goto audit
if /i "%MODE%"=="icon" goto icon
if /i "%MODE%"=="lunar" goto lunar

rem Version stamp YYYYMMDD_HHMMSS (local time). A generated C helper keeps it locale independent.
>build\obj\stamp.c echo #include ^<stdio.h^>
>>build\obj\stamp.c echo #include ^<time.h^>
>>build\obj\stamp.c echo int main(void){time_t t=time(0);struct tm m;int y,o,d,h,n,s;localtime_s(^&m,^&t);
>>build\obj\stamp.c echo y=m.tm_year+1900;o=m.tm_mon+1;d=m.tm_mday;h=m.tm_hour;n=m.tm_min;s=m.tm_sec;
>>build\obj\stamp.c echo printf("#define VER_NUM %%d,%%d,%%d,%%d\n",y,o*100+d,h*100+n,s);
>>build\obj\stamp.c echo printf("#define VER_STR %%c%%04d%%02d%%02d_%%02d%%02d%%02d%%c\n",34,y,o,d,h,n,s,34);
>>build\obj\stamp.c echo printf("#define VER_WSTR L%%c%%04d%%02d%%02d_%%02d%%02d%%02d%%c\n",34,y,o,d,h,n,s,34);return 0;}
cl /nologo /W4 /Fo:build\obj\ /Fe:build\obj\stamp.exe build\obj\stamp.c >nul
if errorlevel 1 goto fail
build\obj\stamp.exe >build\obj\version.h
if errorlevel 1 goto fail

if /i "%MODE%"=="test" goto test
if /i "%MODE%"=="lint" goto lint
if /i "%MODE%"=="guitest" goto guitest
if not "%MODE%"=="" echo [error] unknown mode: %MODE%& goto fail

:app
if exist "%EXE%.sha256" del /q "%EXE%.sha256"
if exist "%EXE%" del /q "%EXE%"
if exist "%EXE%" echo [error] cannot replace %EXE%. Exit the program from the tray icon first.& goto fail
rc /nologo /c65001 /i build\obj /fo build\obj\app.res src\app.rc
if errorlevel 1 goto fail
cl %CF% /Fo:build\obj\ /Fe:%EXE% src\main.cpp src\export.cpp src\calendar.cpp src\preview.cpp src\watermark.cpp src\store.cpp src\ui.cpp build\obj\app.res /link /MACHINE:X64 /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest /MANIFESTUAC:"level='asInvoker' uiAccess='false'" /OPT:REF /OPT:ICF /GUARD:CF
if errorlevel 1 goto fail
if not defined SIGN_SHA1 goto nosign
set "SIGNTOOL="
pushd "%ProgramFiles(x86)%\Windows Kits\10\bin"
for /f "delims=" %%s in ('dir /b /s signtool.exe ^| %SystemRoot%\System32\findstr.exe /i "\\x64\\"') do set "SIGNTOOL=%%s"
popd
if not defined SIGNTOOL echo [error] signtool.exe not found. Install the Windows SDK.& goto fail
"%SIGNTOOL%" sign /sha1 %SIGN_SHA1% /fd SHA256 /d "office-calendar" "%EXE%"
if errorlevel 1 goto fail
echo Signed: %EXE%
:nosign
set "HASH="
for /f "skip=1 tokens=* delims=" %%h in ('%SystemRoot%\System32\certutil.exe -hashfile "%EXE%" SHA256') do if not defined HASH set "HASH=%%h"
if not defined HASH goto fail
set "HASH=%HASH: =%"
>"%EXE%.sha256" <nul set /p "=%HASH% *office-calendar_x64.exe"
echo SHA256: %HASH%
type build\obj\version.h
echo OK: %EXE%
exit /b 0

:test
cl %CF% /Fo:build\obj\ /Fe:build\calendar_test.exe src\tests\calendar_test.cpp src\calendar.cpp src\export.cpp src\preview.cpp src\watermark.cpp src\store.cpp /link /MACHINE:X64 /SUBSYSTEM:CONSOLE /GUARD:CF
if errorlevel 1 goto fail
build\calendar_test.exe src\tests\data
exit /b %errorlevel%

:lint
if not exist build\obj\lint mkdir build\obj\lint
rem Angle-bracket (SDK) headers are treated as external so their own analyzer notes are not reported.
cl %CF% /analyze /external:anglebrackets /external:W0 /analyze:external- /c /Fo:build\obj\lint\ src\main.cpp src\export.cpp src\calendar.cpp src\preview.cpp src\watermark.cpp src\store.cpp src\ui.cpp src\tools\make_ico.cpp src\tests\calendar_test.cpp src\tests\gui_test.cpp
if errorlevel 1 goto fail
echo lint ok
exit /b 0

:guitest
if not exist "%EXE%" echo [error] build the program first.& goto fail
cl %CF% /Fo:build\obj\ /Fe:build\gui_test.exe src\tests\gui_test.cpp src\calendar.cpp src\export.cpp src\preview.cpp src\watermark.cpp src\store.cpp /link /MACHINE:X64 /SUBSYSTEM:CONSOLE /GUARD:CF
if errorlevel 1 goto fail
build\gui_test.exe "%CD%\%EXE%" "%CD%\build" "%CD%\src\tests\data\2027.csv"
exit /b %errorlevel%

:audit
if not exist "%EXE%" echo [error] build the program first.& goto fail
dumpbin /nologo /headers "%EXE%" | %SystemRoot%\System32\findstr.exe /c:"8664 machine (x64)" >nul
if errorlevel 1 echo [audit] FAIL: not an x64 image& goto fail
dumpbin /nologo /imports "%EXE%" >build\imports.txt
if errorlevel 1 goto fail
%SystemRoot%\System32\findstr.exe /i /c:"KERNEL32.dll" build\imports.txt >nul
if errorlevel 1 echo [audit] FAIL: import list unreadable& goto fail
%SystemRoot%\System32\findstr.exe /i /c:"vcruntime" /c:"msvcp" /c:"msvcr" /c:"ucrtbase" /c:"api-ms-win-crt" build\imports.txt
if not errorlevel 1 echo [audit] FAIL: dynamic CRT& goto fail
%SystemRoot%\System32\findstr.exe /i /c:"ws2_32" /c:"wsock32" /c:"winhttp" /c:"wininet" /c:"urlmon" /c:"dnsapi" /c:"iphlpapi" /c:"CreateRemoteThread" /c:"WriteProcessMemory" /c:"VirtualAllocEx" /c:"SetWindowsHookEx" /c:"GetAsyncKeyState" build\imports.txt
if not errorlevel 1 echo [audit] FAIL: forbidden import& goto fail
echo audit ok: x64, static CRT, no network or injection imports
exit /b 0

:icon
cl %CF% /Fo:build\obj\ /Fe:build\make_ico.exe src\tools\make_ico.cpp /link /MACHINE:X64 /SUBSYSTEM:CONSOLE /GUARD:CF
if errorlevel 1 goto fail
build\make_ico.exe src\logo.webp src\app.ico build
exit /b %errorlevel%

:lunar
rem C++/CLI build tool (needs the C++/CLI support component); not part of the program.
set "CLR=/nologo /clr /EHa /O2 /MD /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX"
rem mscoree.lib ships with the .NET Framework SDK; make a small import library so that SDK is not required.
>build\obj\mscoree.def echo LIBRARY mscoree.dll
>>build\obj\mscoree.def echo EXPORTS
>>build\obj\mscoree.def echo _CorExeMain
lib /nologo /machine:x64 /def:build\obj\mscoree.def /out:build\obj\mscoree.lib >nul
if errorlevel 1 goto fail
cl %CLR% /Fo:build\obj\ /Fe:build\gen_lunar.exe src\tools\gen_lunar.cpp /link /LIBPATH:build\obj
if errorlevel 1 goto fail
build\gen_lunar.exe src\lunar_table.inc
if errorlevel 1 goto fail
cl %CLR% /DLUNAR_CHECK /Fo:build\obj\ /Fe:build\gen_lunar_check.exe src\tools\gen_lunar.cpp src\calendar.cpp /link /LIBPATH:build\obj
if errorlevel 1 goto fail
build\gen_lunar_check.exe --check
exit /b %errorlevel%

:novs
echo [error] MSVC x64 toolchain not found. Install:
echo   winget install Microsoft.VisualStudio.2022.BuildTools --override "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --passive"
:fail
exit /b 1
