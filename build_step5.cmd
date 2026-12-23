@echo off
rem Builds dist5\selftest_step5.exe (settings window + launchpad, with fakes for steps 1/2/4/6).
setlocal
set VS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set WV=%USERPROFILE%\.nuget\packages\microsoft.web.webview2\1.0.3485.44\build\native
set NJ=%USERPROFILE%\.nuget\packages\nlohmann.json\3.11.3\build\native\include
set ROOT=%~dp0
if not exist "%ROOT%obj5" mkdir "%ROOT%obj5"
if not exist "%ROOT%dist5" mkdir "%ROOT%dist5"
cl /nologo /std:c++20 /EHsc /O1 /MT /DNDEBUG /DUNICODE /D_UNICODE /utf-8 /permissive- /Zc:__cplusplus ^
 /I"%ROOT%tests\fakes" /I"%ROOT%src" /I"%WV%\include" /I"%NJ%" ^
 "%ROOT%tests\selftest_step5.cpp" "%ROOT%tests\fakes\fakes.cpp" "%ROOT%src\kinds\settings\pagehost.cpp" "%ROOT%src\kinds\settings\deps.cpp" "%ROOT%src\kinds\settings\wallcapture.cpp" "%ROOT%src\kinds\settings\settings.cpp" "%ROOT%src\kinds\launchpad\launchpad.cpp" ^
 /Fo"%ROOT%obj5\\" /Fe"%ROOT%dist5\selftest_step5.exe" /link /SUBSYSTEM:CONSOLE /MANIFEST:EMBED /MANIFESTINPUT:"%ROOT%src\app.manifest" ^
 "%WV%\x64\WebView2LoaderStatic.lib" user32.lib gdi32.lib dwmapi.lib shlwapi.lib ole32.lib windowscodecs.lib shell32.lib advapi32.lib oleaut32.lib version.lib || exit /b 1
echo built
