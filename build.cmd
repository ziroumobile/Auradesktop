@echo off
rem Builds integrated dist\Auradesktop.exe (Steps 1-6) and dist\selftest_step1.exe (Step 1 core only).
setlocal
rem ---- find any Visual Studio (Community / Professional / BuildTools) that has the C++ tools
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio not found. Install it with "Desktop development with C++". && exit /b 1
set "VS="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo No Visual Studio with the C++ x64 tools found. && exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem ---- vcvars picks the newest installed Windows SDK
if not defined WindowsSDKVersion echo Windows SDK not found. Add it in the Visual Studio Installer. && exit /b 1
set "WV=%USERPROFILE%\.nuget\packages\microsoft.web.webview2\1.0.3485.44\build\native"
if not exist "%WV%\include\WebView2.h" echo WebView2 SDK missing: install NuGet package Microsoft.Web.WebView2 1.0.3485.44 && exit /b 1
set ROOT=%~dp0
for %%d in (obj obj\core obj\plat obj\dock obj\mb obj\isl obj\wall obj\wd obj\set obj\lp obj\auto obj\upd dist) do if not exist "%ROOT%%%d" mkdir "%ROOT%%%d"

set CF=/nologo /std:c++20 /EHsc /O1 /Os /MT /DNDEBUG /DUNICODE /D_UNICODE /DNOMINMAX /utf-8 /permissive- /Zc:__cplusplus /Zc:char8_t- /DDGN_INTEGRATED
set INC=/I"%ROOT%third_party" /I"%ROOT%src" /I"%WV%\include" /I"%WindowsSdkDir%Include\%WindowsSDKVersion%cppwinrt"
set LIBS="%WV%\x64\WebView2LoaderStatic.lib" d3d11.lib d3dcompiler.lib dcomp.lib user32.lib gdi32.lib dwmapi.lib shlwapi.lib ole32.lib windowscodecs.lib shell32.lib CoreMessaging.lib runtimeobject.lib advapi32.lib oleaut32.lib version.lib wtsapi32.lib shcore.lib wlanapi.lib wbemuuid.lib imm32.lib dbghelp.lib winhttp.lib pdh.lib dxgi.lib bcrypt.lib

rem ---- pack UI and compile resources (manifest + version + icon + UIPACK)
cl /nologo /std:c++20 /EHsc /O1 /MT /DUNICODE /D_UNICODE /DNOMINMAX /utf-8 "%ROOT%tools\packui.cpp" /Fo"%ROOT%obj\\" /Fe"%ROOT%obj\packui.exe" /link user32.lib >nul || exit /b 1
"%ROOT%obj\packui.exe" "%ROOT%ui" "%ROOT%packaging\ui.pak" || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%packaging\genver.ps1" >nul
pushd "%ROOT%packaging"
rc /nologo /I. /fo "%ROOT%obj\Auradesktop.res" Auradesktop.rc || (popd & exit /b 1)
popd

rem ---- compile each module into its own obj subfolder (avoids register.obj collision)
cl /c %CF% %INC% "%ROOT%src\bootstrap.cpp" "%ROOT%src\core\bridge.cpp" "%ROOT%src\core\config.cpp" "%ROOT%src\core\log.cpp" "%ROOT%src\core\shell.cpp" "%ROOT%src\core\zfilter.cpp" /Fo"%ROOT%obj\core\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\platform\desktop_icons.cpp" "%ROOT%src\platform\dg_shim.cpp" "%ROOT%src\platform\displays.cpp" "%ROOT%src\platform\glass.cpp" "%ROOT%src\platform\liquid.cpp" "%ROOT%src\platform\platform.cpp" "%ROOT%src\platform\taskbar_accent.cpp" "%ROOT%src\platform\tray.cpp" "%ROOT%src\platform\watchdog.cpp" "%ROOT%src\platform\win32_backend.cpp" "%ROOT%src\platform\window.cpp" "%ROOT%src\platform\wm.cpp" /Fo"%ROOT%obj\plat\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\dock\apps.cpp" "%ROOT%src\kinds\dock\dock_logic.cpp" "%ROOT%src\kinds\dock\dock_controller.cpp" "%ROOT%src\kinds\dock\dock_os_win.cpp" "%ROOT%src\kinds\dock\dock_register.cpp" "%ROOT%src\kinds\dock\jumplist.cpp" /Fo"%ROOT%obj\dock\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\menubar\adapter.cpp" "%ROOT%src\kinds\menubar\mbctl.cpp" "%ROOT%src\kinds\menubar\media.cpp" "%ROOT%src\kinds\menubar\privacy.cpp" "%ROOT%src\kinds\menubar\register.cpp" "%ROOT%src\kinds\menubar\services.cpp" "%ROOT%src\kinds\menubar\sysaudio.cpp" "%ROOT%src\kinds\menubar\sysinfo.cpp" /Fo"%ROOT%obj\mb\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\island\islandctl.cpp" "%ROOT%src\kinds\island\register.cpp" /Fo"%ROOT%obj\isl\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\wallpaper\fit.cpp" "%ROOT%src\wallpaper\wallpaper.cpp" "%ROOT%src\wallpaper\live_wallpaper.cpp" /Fo"%ROOT%obj\wall\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\widgets\extras.cpp" "%ROOT%src\kinds\widgets\store.cpp" "%ROOT%src\kinds\widgets\widgets.cpp" /Fo"%ROOT%obj\wd\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\settings\deps.cpp" "%ROOT%src\kinds\settings\pagehost.cpp" "%ROOT%src\kinds\settings\settings.cpp" "%ROOT%src\kinds\settings\wallcapture.cpp" /Fo"%ROOT%obj\set\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\kinds\launchpad\launchpad.cpp" "%ROOT%src\kinds\launchpad\startpanel.cpp" "%ROOT%src\kinds\alttab\alttab.cpp" /Fo"%ROOT%obj\lp\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\update\updater.cpp" "%ROOT%src\update\update_channels.cpp" /Fo"%ROOT%obj\upd\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\autostart\autostart.cpp" "%ROOT%src\autostart\crash.cpp" "%ROOT%src\autostart\uipack.cpp" /Fo"%ROOT%obj\auto\\" || exit /b 1
cl /c %CF% %INC% "%ROOT%src\main.cpp" /Fo"%ROOT%obj\main.obj" || exit /b 1

rem ---- link integrated dist\Auradesktop.exe
link /nologo /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:"%ROOT%dist\Auradesktop.exe" ^
  "%ROOT%obj\Auradesktop.res" "%ROOT%obj\main.obj" ^
  "%ROOT%obj\core\*.obj" "%ROOT%obj\plat\*.obj" "%ROOT%obj\dock\*.obj" "%ROOT%obj\mb\*.obj" "%ROOT%obj\isl\*.obj" "%ROOT%obj\wall\*.obj" "%ROOT%obj\wd\*.obj" "%ROOT%obj\set\*.obj" "%ROOT%obj\lp\*.obj" "%ROOT%obj\auto\*.obj" "%ROOT%obj\upd\*.obj" ^
  %LIBS% || exit /b 1

rem ---- build Step 1 core-only selftest
cl /c %CF% %INC% "%ROOT%src\selftest.cpp" /Fo"%ROOT%obj\selftest.obj" || exit /b 1
link /nologo /SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF /OUT:"%ROOT%dist\selftest_step1.exe" ^
  "%ROOT%obj\selftest.obj" "%ROOT%obj\core\*.obj" "%ROOT%obj\plat\*.obj" %LIBS% || exit /b 1

xcopy /E /I /Y /Q "%ROOT%ui" "%ROOT%dist\ui" >nul
echo built integrated Auradesktop.exe and selftest_step1.exe
