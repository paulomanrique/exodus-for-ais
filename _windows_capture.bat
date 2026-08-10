@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b %errorlevel%

build-windows\Release\exodus-probe.exe --frames 2 --no-mkdir ^
  --trace-dump windows.trace ^
  --trace-device "Main 68000" ^
  "Data/Modules/Sega Mega Drive 1600.xml"
exit /b %errorlevel%
