# Acer Keyboard Breathing Effect (AL15G-52) - Keyboard Backlight Animation App

A simple Windows app that gives your Acer AL15G-52 keyboard the **breathing effect** and **RGB color cycling** you see at boot, but that Acer Control Center doesn't let you use inside Windows.

Download it, run it, and turn the effect on or off with one switch. No installation or building needed.

I searched for years for a way to control this, without success. So I reverse-engineered Control Center, studied the DLLs that handle the keyboard lights and brightness, and built this app with the help of AI. It works the way I needed it to.


<img width="627" height="798" alt="image" src="https://github.com/user-attachments/assets/ac97236b-183c-454d-9c79-327b0ace9eab" />


## Requirements

- **Windows 10 or 11** (x64)
- **Acer Control Center** or **Clevo Control Center** installed, so `InsydeDCHU.dll` is available (see setup note)
- Tested on the **Acer AL15G-52** (`KBType = 6`, `RGB15Color`)

No Administrator rights are needed. The app makes no changes to Control Center, drivers, or system files.

## Download and Run

1. Go to the [Releases](../../releases) page and download the latest `.exe`.
2. Copy `InsydeDCHU.dll` from your Control Center installation into the same folder as the `.exe` (see setup note).
3. Run the app and flip the **Breathing Effect** switch.

## Features

- **Breathing effect toggle:** Smoothly cycles the keyboard's three zones through the hue loop (Red → Yellow → Green → Cyan → Blue → Magenta → Red) while brightness breathes between 20 and 191.
- **Cycle speed slider:** 3 to 30 seconds per cycle (default 12 seconds), adjustable live.
- **Manual color and brightness:** 15 preset colors, R/G/B sliders, a fine brightness slider, and quick brightness buttons. These take over whenever the effect is off.
- **Safe restore:** Your last saved color and brightness come back when you turn the effect off, close the app, or if a hardware command fails.
- **Remembers your settings:** Toggle state and speed are saved in `%LocalAppData%\AcerAL15G52Backlight\settings.json`.

## Setup: InsydeDCHU.dll

This repository does not include `InsydeDCHU.dll`, because it belongs to Acer/Clevo. Copy it from your own Control Center installation into the app's folder. If the app can't find it, it will show an error on startup.

## Keywords

Acer keyboard backlight, Acer AL15G-52 RGB, Acer keyboard breathing effect, keyboard animation, keyboard color cycling, Acer Control Center alternative, Clevo keyboard backlight, RGB keyboard control, keyboard brightness fade, Windows keyboard LED control.

## Compatibility

Only the Acer AL15G-52 has been tested. Other Acer ALG-series or Clevo-based laptops that use the same Insyde DCHU controller might work, but this is not guaranteed. If you try it on another model, please open an issue and share what happened.

## Disclaimer

Unofficial tool, not made by or affiliated with Acer or Clevo. It sends direct commands to your keyboard controller. Use at your own risk.

## License

MIT. See [LICENSE](LICENSE) for details.

## Version 1 had high cpu overload, thats optimized in version 1.1
