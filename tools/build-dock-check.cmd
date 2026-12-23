@echo off
rem Compile-only check of the dock sources (cl /c). Usage: tools\build-dock-check.cmd
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set ROOT=%~dp0..\
set NL=%USERPROFILE%\.nuget\packages\nlohmann.json\3.11.3\build\native\include
if not exist "%ROOT%obj\dock" mkdir "%ROOT%obj\dock"
cl /nologo /std:c++20 /EHsc /O1 /MT /DNDEBUG /DUNICODE /D_UNICODE /utf-8 /permissive- /Zc:__cplusplus /c /I"%NL%" /I"%ROOT%src" ^
 "%ROOT%src\kinds\dock\dock_logic.cpp" "%ROOT%src\kinds\dock\dock_controller.cpp" "%ROOT%src\kinds\dock\dock_os_win.cpp" "%ROOT%src\kinds\dock\dock_register.cpp" /Fo"%ROOT%obj\dock\\" || exit /b 1
echo dock compiled
