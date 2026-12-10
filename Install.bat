@echo off
setlocal
set "SRC=%~dp0publish\KeyboardBacklightApp.exe"
if not exist "%SRC%" set "SRC=%~dp0KeyboardBacklightApp.exe"
if not exist "%SRC%" (
    echo ERROR: Could not find KeyboardBacklightApp.exe.
    echo Run "dotnet publish -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:DebugType=none -p:DebugSymbols=false -o publish" first.
    pause
    exit /b 1
)

set "DEST_DIR=%LocalAppData%\Programs\KeyboardBacklightApp"
set "DEST_EXE=%DEST_DIR%\KeyboardBacklightApp.exe"
set "SHORTCUT=%AppData%\Microsoft\Windows\Start Menu\Programs\Acer AL15G-52 Keyboard Backlight.lnk"

if not exist "%DEST_DIR%" mkdir "%DEST_DIR%"
copy /Y "%SRC%" "%DEST_EXE%" >nul
if errorlevel 1 (
    echo Failed to copy executable to %DEST_DIR%.
    pause
    exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -Command "$ws = New-Object -ComObject WScript.Shell; $s = $ws.CreateShortcut('%SHORTCUT%'); $s.TargetPath = '%DEST_EXE%'; $s.WorkingDirectory = '%DEST_DIR%'; $s.Description = 'Acer AL15G-52 Keyboard Backlight Controller'; $s.Save()"

echo Installed to: %DEST_EXE%
echo Start Menu shortcut created: %SHORTCUT%
pause
