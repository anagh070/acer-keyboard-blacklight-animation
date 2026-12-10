# Acer AL15G-52 Keyboard Backlight Controller

Standalone C# .NET WPF utility (`net11.0-windows`, `x64`) for the Acer AL15G-52 (`KBType = 6`, `RGB15Color`) providing a toggleable software "boot-style" color-cycling + breathing brightness effect alongside manual RGB and fine brightness controls.

Does **not** require Administrator privileges and makes **no** changes to `ControlCenter\`, drivers, or system files.

## Features

- **Boot-Style Effect Toggle**: Smoothly cycles zones `0xF0`–`0xF2` across the closed hue loop (`Red → Yellow → Green → Cyan → Blue → Magenta → Red`) while breathing brightness between `20` and `191` in fine steps (`BrightnessStepSize = 8`).
- **Frame Rate Pacing**: Targets ~33 fps (`FrameDelayMs = 30`) with at most 3 zone updates (`0xF0`–`0xF2`) per frame (plus brightness `0xF4` only when the quantized brightness step changes), respecting the hardware's ~8–10 ms per `SetDCHU_Data` call latency.
- **Cycle Speed Slider**: Adjusts cycle duration (`3.0 s` to `30.0 s`, default `12.0 s`) live without hue jumps.
- **Manual Color & Brightness Controls**: 15 preset swatches, R/G/B sliders (`0–255`), and fine brightness slider (`0–191`) plus quick preset buttons (`0, 47, 95, 143, 191`). Manual controls remain the source of truth when the effect is off.
- **Snapshot & Clean Shutdown**:
  - Reads the saved baseline from `ReadAppSettings(page=2)` on startup (brightness offset `35`, status offset `80`, color offset `81..83`; falls back to `(63, 127, 127)` at `191`).
  - Persists toggle state and cycle duration across restarts in `%LocalAppData%\AcerAL15G52Backlight\settings.json`.
  - Cancels the single animation worker and restores the saved manual color & brightness on toggle-off, window close, unhandled exception, or hardware command failure.

## Tunable Effect Constants

Defined at the top of `Services\BacklightAnimator.cs`:

- `MinBrightness = 20` — lowest brightness reached during the breath trough.
- `MaxBrightness = 191` — peak brightness (`0xBF`).
- `BrightnessStepSize = 8` — fine brightness step increment.
- `FrameDelayMs = 30` — target frame interval in milliseconds (~33 fps).
- `DefaultCycleDurationSeconds = 12.0` (`MinCycleDurationSeconds = 3.0`, `MaxCycleDurationSeconds = 30.0`).
- `BreathsPerCycle = 3` — number of breath pulses per full 360° hue rotation.
- `HueCycleColors` — RGB color stops (`Red → Yellow → Green → Cyan → Blue → Magenta → Red`).

## Build & Run

### Standalone Single-File Executable (No .NET Installation Required)

From `KeyboardBacklightApp`:

```powershell
dotnet publish -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:DebugType=none -p:DebugSymbols=false -o publish
```

This creates a single self-contained executable:

- `publish\KeyboardBacklightApp.exe` (bundles the .NET runtime, WPF, and `InsydeDCHU.dll` inside one `.exe`).
- You can copy `publish\KeyboardBacklightApp.exe` directly to any compatible Windows x64 device and run it, or run `Install.bat` to copy it to `%LocalAppData%\Programs\KeyboardBacklightApp` and create a Start Menu shortcut (no Administrator rights needed).

### Target Device Requirement

- The software runtime is 100% self-contained (`InsydeDCHU.dll` only uses built-in Windows DLLs), so no `.NET` or VC++ redistributable install is needed.
- On the target laptop, the OEM `AcpiBridge` (`ACPI\CLV0001`) kernel driver and `CCDCHUService` must be present for hardware backlight commands to reach the keyboard controller.

### Framework-Dependent Build

```powershell
dotnet build -c Release
.\bin\Release\net11.0-windows\win-x64\KeyboardBacklightApp.exe
```

## Hardware & Risk Notes

- **Command scope (`103`)**: Only keyboard lighting sub-commands on `SetDCHU_Data(103, ..., 4)` are sent (`0xF0` Left zone, `0xF1` Mid zone, `0xF2` Right zone, `0xF4` Brightness `0..191`). Firmware built-in `0x33010000` (Cycle) and `0x1002A000` (Breath) are **not** used because they produced no visible effect on this laptop, and command `121` (`OverrideBootEffect` / WMI reset) is never written.
- **Non-keyboard settings**: Fan curves, power modes, GPU/CPU overclocking, and Control Center's persisted `AppSettings` (`WriteAppSettings`) are untouched; `ReadAppSettings(page=2)` is called read-only.
- **Concurrent Control Center UI**: Running OEM Control Center's LED page at the same time as the software effect loop is running may overwrite zones/brightness on the next manual click in either app.
