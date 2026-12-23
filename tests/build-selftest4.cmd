@echo off
rem Builds and runs tests\selftest_step4.exe into obj\.
rem Uses real nlohmann/json via NLOHMANN_INC if set or D:\deskglass-native\third_party if present, else falls back to tests\fakes.
setlocal
set VS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set WV=%USERPROFILE%\.nuget\packages\microsoft.web.webview2\1.0.3485.44\build\native
set ROOT=%~dp0..
if not exist "%ROOT%\obj" mkdir "%ROOT%\obj"
if not defined NLOHMANN_INC (
  if exist "D:\deskglass-native\third_party\nlohmann\json.hpp" (
    set NLOHMANN_INC=D:\deskglass-native\third_party
  ) else (
    set NLOHMANN_INC=%ROOT%\tests\fakes
  )
)
echo NLOHMANN_INC=%NLOHMANN_INC%
cl /nologo /std:c++20 /EHsc /O1 /MT /DUNICODE /D_UNICODE /DNOMINMAX /utf-8 /permissive- /Zc:__cplusplus ^
  /I"%NLOHMANN_INC%" /I"%ROOT%\src" /I"%ROOT%\tests" /I"%WV%\include" ^
  "%ROOT%\tests\selftest_step4.cpp" ^
  "%ROOT%\tests\fakes\fakes.cpp" ^
  "%ROOT%\src\wallpaper\fit.cpp" ^
  "%ROOT%\src\wallpaper\wallpaper.cpp" ^
  "%ROOT%\src\kinds\widgets\store.cpp" ^
  "%ROOT%\src\kinds\widgets\widgets.cpp" ^
  /Fo"%ROOT%\obj\\" /Fe"%ROOT%\obj\selftest_step4.exe" ^
  /link /SUBSYSTEM:CONSOLE "%WV%\x64\WebView2LoaderStatic.lib" ^
  user32.lib gdi32.lib ole32.lib oleaut32.lib windowscodecs.lib shlwapi.lib advapi32.lib shell32.lib || exit /b 1
echo built selftest_step4.exe
"%ROOT%\obj\selftest_step4.exe"
exit /b %ERRORLEVEL%
