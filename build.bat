@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo Failed to initialize MSVC x64 environment.
    exit /b 1
)

echo Building KeyboardBacklightNative_v2.exe (Classic Win32)...
cl.exe /nologo /O2 /MT /EHsc /std:c++17 /DNOMINMAX /DUNICODE /D_UNICODE /DUI_BASIC ^
    src\main.cpp src\DchuClient.cpp src\Effects.cpp src\AmbientCapturer.cpp src\AudioCapturer.cpp ^
    user32.lib gdi32.lib comdlg32.lib comctl32.lib ole32.lib advapi32.lib shell32.lib d2d1.lib dwrite.lib dwmapi.lib ^
    /Fe:KeyboardBacklightNative_v2.exe ^
    /link /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

echo Building KeyboardBacklightNative_d2d.exe (Modern Direct2D)...
cl.exe /nologo /O2 /MT /EHsc /std:c++17 /DNOMINMAX /DUNICODE /D_UNICODE ^
    src\main.cpp src\DchuClient.cpp src\Effects.cpp src\AmbientCapturer.cpp src\AudioCapturer.cpp ^
    user32.lib gdi32.lib comdlg32.lib comctl32.lib ole32.lib advapi32.lib shell32.lib d2d1.lib dwrite.lib dwmapi.lib ^
    /Fe:KeyboardBacklightNative_d2d.exe ^
    /link /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

echo Both executables built successfully.
