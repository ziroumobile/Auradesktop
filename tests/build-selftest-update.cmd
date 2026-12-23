@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set ROOT=%~dp0..
if not exist "%ROOT%\obj\upd_t" mkdir "%ROOT%\obj\upd_t"
cl /nologo /std:c++20 /EHsc /O1 /MT /DUNICODE /D_UNICODE /DNOMINMAX /utf-8 /permissive- /Zc:__cplusplus /I"%ROOT%\third_party" /I"%ROOT%\src" "%ROOT%\tests\selftest_update.cpp" "%ROOT%\src\update\updater.cpp" /Fo"%ROOT%\obj\upd_t\\" /Fe"%ROOT%\dist\selftest_update.exe" /link /SUBSYSTEM:CONSOLE ws2_32.lib winhttp.lib bcrypt.lib shell32.lib user32.lib || exit /b 1
