@echo off
taskkill /IM widget.exe /F 2>nul
echo Compiling widget...
C:\msys64\ucrt64\bin\windres.exe -F pe-x86-64 src\widget.rc src\widget.o
g++ src\main.cpp src\widget.o -o widget.exe -ld2d1 -ldwrite -ldwmapi -lpdh -ldxgi -luser32 -lkernel32 -ladvapi32 -lole32 -luuid -lwindowscodecs -lwbemuuid -loleaut32 -lwlanapi -mwindows -std=c++17
if %errorlevel% neq 0 (
    echo Compilation failed!
    pause
    exit /b %errorlevel%
)
echo Starting widget...
start widget.exe

