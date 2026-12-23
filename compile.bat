@echo off
setlocal
cd /d "%~dp0"
set "PATH=C:\msys64\ucrt64\bin;%PATH%"

echo Compiling widget...
windres -F pe-x86-64 src\widget.rc src\widget.o || goto :failed
g++ -std=c++17 -O2 -s -static -mwindows src\main.cpp src\sensors.cpp src\widget.o -o widget_new.exe -ldwrite -lgdiplus -lpdh -ldxgi -lole32 -luuid -lwbemuuid -loleaut32 -lwlanapi -lsetupapi -lcfgmgr32 -lgdi32 -luser32 -ladvapi32 -lshell32 || goto :failed

rem The running widget is only closed once the new one has compiled.
taskkill /IM "Resource Monitor.exe" /F >nul 2>&1
rem Older versions were called widget.exe.
taskkill /IM widget.exe /F >nul 2>&1
timeout /t 1 /nobreak >nul 2>&1
move /y widget_new.exe "Resource Monitor.exe" >nul 2>&1
if exist widget_new.exe (
    echo Compiled, but the old widget is still running and could not be replaced.
    echo Close it, or right-click compile.bat and choose "Run as administrator".
    pause
    exit /b 1
)
if exist widget.exe del widget.exe
echo Starting widget...
start "" "Resource Monitor.exe"
exit /b 0

:failed
echo Compilation failed! The current widget was left as it is.
pause
exit /b 1
