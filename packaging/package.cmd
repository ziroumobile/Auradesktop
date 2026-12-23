@echo off
rem Step 6 packaging: Release build -> dist\Auradesktop.exe (portable, UI embedded) + dist\Auradesktop-<ver>.zip. No signing, no install.
setlocal enabledelayedexpansion
set VS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set WV=%USERPROFILE%\.nuget\packages\microsoft.web.webview2\1.0.3485.44\build\native
set SDKV=10.0.26100.0
for %%i in ("%~dp0..") do set ROOT=%%~fi\
set PK=%~dp0
if not exist "%ROOT%obj" mkdir "%ROOT%obj"
if not exist "%ROOT%dist" mkdir "%ROOT%dist"
for /f %%v in ('powershell -NoProfile -ExecutionPolicy Bypass -File "%PK%genver.ps1"') do set VER=%%v
echo version %VER%
rem 1. pack ui\ into ui.pak (embedded as the UIPACK resource)
cl /nologo /std:c++20 /EHsc /O1 /MT /DUNICODE /D_UNICODE /utf-8 "%ROOT%tools\packui.cpp" /Fo"%ROOT%obj\\" /Fe"%ROOT%obj\packui.exe" /link user32.lib >nul || exit /b 1
"%ROOT%obj\packui.exe" "%ROOT%ui" "%PK%ui.pak" || exit /b 1
rem 2. resources: icon, version, manifest (asInvoker, PerMonitorV2, long paths, UTF-8), UIPACK
pushd "%PK%"
rc /nologo /I. /fo "%ROOT%obj\Auradesktop.res" Auradesktop.rc || (popd & exit /b 1)
popd
rem 3. sources: every .cpp under src\ (steps add theirs there) except tests
set SRCS=
for /r "%ROOT%src" %%f in (*.cpp) do set SRCS=!SRCS! "%%f"
cl /nologo /std:c++20 /EHsc /O1 /Os /GL /MT /DNDEBUG /DUNICODE /D_UNICODE /utf-8 /permissive- /Zc:__cplusplus ^
 /I"%ROOT%src" /I"%WV%\include" /I"C:\Program Files (x86)\Windows Kits\10\Include\%SDKV%\cppwinrt" ^
 !SRCS! /Fo"%ROOT%obj\\" /Fe"%ROOT%dist\Auradesktop.exe" /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF /MANIFEST:NO "%ROOT%obj\Auradesktop.res" ^
 "%WV%\x64\WebView2LoaderStatic.lib" user32.lib gdi32.lib dwmapi.lib shlwapi.lib ole32.lib windowscodecs.lib shell32.lib CoreMessaging.lib runtimeobject.lib advapi32.lib oleaut32.lib version.lib dbghelp.lib || exit /b 1
rem 4. portable zip (the exe alone is the product; the zip adds nothing but the exe + a note)
powershell -NoProfile -Command "Compress-Archive -Force -Path '%ROOT%dist\Auradesktop.exe' -DestinationPath '%ROOT%dist\Auradesktop-%VER%.zip'" || exit /b 1
echo packaged dist\Auradesktop.exe  dist\Auradesktop-%VER%.zip
