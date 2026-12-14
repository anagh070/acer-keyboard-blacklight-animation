# Acer Keyboard Breathing Effect (AL15G-52) - Keyboard Backlight Animation App

A simple Windows app that gives your Acer AL15G-52 keyboard the **breathing effect** and **RGB color cycling** you see at boot, but that Acer Control Center doesn't let you use inside Windows.

Download it, run it, and turn the effect on or off with one switch. No installation or building needed.

I searched for years for a way to control this, without success. So I reverse-engineered Control Center, studied the DLLs that handle the keyboard lights and brightness, and built this app with the help of AI. It works the way I needed it to.

<img width="774" height="577" alt="image" src="https://github.com/user-attachments/assets/9fad53c4-8c6b-4502-9360-4f2c2ec5c2e3" />
<img width="384" height="339" alt="image" src="https://github.com/user-attachments/assets/9445c668-03fe-49bc-bf36-6abf8a1a9782" />



## Requirements

- **Windows 10 (Build 19041+) or Windows 11** (x64; Mica backdrop enabled on Windows 11 22H2+)
- **Acer Control Center** or **Clevo Control Center** installed with `CCDCHUService` running, so `InsydeDCHU.dll` is found automatically (see setup note)
- Tested on the **Acer AL15G-52** (`KBType = 6`, `RGB15Color`)

No Administrator rights are needed. The app makes no changes to Control Center, drivers, or system files.

## Build and Run

1. Run `build.bat` (Visual Studio Build Tools MSVC x64, statically linked `/MT`) to build both apps:
   - `KeyboardBacklightNative_v2.exe` (Classic Win32 UI, lowest RAM)
   - `KeyboardBacklightNative_d2d.exe` (Modern Direct2D UI)
2. Or download either `.exe` from the [Releases](../../releases) page.
3. Run your preferred `.exe`, pick an effect, and click **Start Effect**.

## Features

- **14 single-zone effects:** Static, Breathing, Spectrum Cycling, Smooth Blink, Custom Blink, Sequence, Sunrise, Lightning (Warm, Cold, Purple, Green), Sparkle Fade, Police (Red/Blue), Random Color, Ambient (Screen), Audio Reactive, and Ambient + Audio.
- **Ambient & Audio controls:** Saturation Boost, Beat Sensitivity, Beat Release, and Minimum Brightness sliders.
- **Manual color and brightness:** 8 preset colors, a full color picker, and a fine brightness slider (0–191).
- **Reset & Safe restore:** **Reset to Default** resets only the selected effect's settings; clicking **Stop Effect**, **Restore Saved**, or closing the app restores your original saved color and brightness from `ReadAppSettings(page=2)`.

## Setup: InsydeDCHU.dll

This repository does not include `InsydeDCHU.dll`, because it belongs to Acer/Clevo. The app locates it automatically from your installed Control Center or system directory. If the service or DLL is missing, it shows an error on startup and sends no hardware commands.

## Keywords

Acer keyboard backlight, Acer AL15G-52 RGB, Acer keyboard breathing effect, keyboard animation, keyboard color cycling, Acer Control Center alternative, Clevo keyboard backlight, RGB keyboard control, keyboard brightness fade, Windows keyboard LED control.

## Compatibility

Only the Acer AL15G-52 has been tested. Other Acer ALG-series or Clevo-based laptops that use the same Insyde DCHU controller might work, but this is not guaranteed. If you try it on another model, please open an issue and share what happened.

## Disclaimer

Unofficial tool, not made by or affiliated with Acer or Clevo. It sends direct commands to your keyboard controller. Use at your own risk.

## License

MIT. See [LICENSE](LICENSE) for details.

## Version 1 had high cpu overload, thats optimized in version 1.1
## furter optimization and feature addition in version 1.2, two new releases one included classic look and modern look, classic has lower resources allocation modern looks better.
