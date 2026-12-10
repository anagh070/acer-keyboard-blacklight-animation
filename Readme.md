**Acer Keyboard Backlight Breathing Effect**  
A standalone Windows app that gives your Acer AL15G-52 keyboard the breathing and color-cycling effect that plays at boot, but which Acer never added to Control Center.  
I searched for years for a tool that could control this, without success. So I reverse-engineered Control Center, looked at the DLLs that control the lights and brightness, and built this app with the help of AI. It works the way I needed it to.  
**Requirements**  
- Acer AL15G-52 (`KBType = 6`, `RGB15Color`)  
- Windows 10/11 (x64)  
- Acer Control Center installed, so `InsydeDCHU.dll` is available (see note below)  
- .NET runtime (if you use the framework-dependent build)  
No Administrator rights are needed. The app makes no changes to `ControlCenter\`, drivers, or system files.  
   
<img width="627" height="798" alt="image" src="https://github.com/user-attachments/assets/ac97236b-183c-454d-9c79-327b0ace9eab" />

**Features**  
- **Boot-style effect toggle:** Smoothly cycles zones `0xF0`–`0xF2` around the hue loop (Red → Yellow → Green → Cyan → Blue → Magenta → Red) while the brightness breathes between `20` and `191` in fine steps (`BrightnessStepSize = 8`).  
- **Frame rate pacing:** Targets about 33 fps (`FrameDelayMs = 30`) with at most 3 zone updates per frame. Brightness (`0xF4`) is only sent when the quantized step changes. This respects the hardware's roughly 8–10 ms latency per `SetDCHU_Data` call.  
- **Cycle speed slider:** Adjusts the cycle duration from 3.0 s to 30.0 s (default 12.0 s) live, without hue jumps.  
- **Manual color and brightness controls:** 15 preset swatches, R/G/B sliders (0–255), a fine brightness slider (0–191), and quick brightness buttons (`0, 47, 95, 143, 191`). When the effect is off, these controls are the source of truth.  
- **Snapshot and clean shutdown:**  
  - Reads the saved baseline from `ReadAppSettings(page=2)` on startup (brightness at offset `35`, status at offset `80`, color at offsets `81–83`). If that read fails, it falls back to `(63, 127, 127)` at `191`.  
  - Saves the toggle state and cycle duration across restarts in `%LocalAppData%\AcerAL15G52Backlight\settings.json`.  
  - Stops the animation worker and restores the saved manual color and brightness when the effect is toggled off, the window closes, an unhandled exception occurs, or a hardware command fails.  
**Building**  
```  
dotnet build -c Release  
   
```  
To publish a single self-contained build:  
```  
dotnet publish -c Release -r win-x64 --self-contained true  
   
```  
**Setup Note: InsydeDCHU.dll**  
This app calls `InsydeDCHU.dll`, which comes with Acer Control Center. This repository does not include that file. Copy it from your own Control Center installation into the same folder as the app's `.exe` before running.  
**Tunable Effect Constants**  
These are defined at the top of `Services\BacklightAnimator.cs`:  
- `MinBrightness = 20`: lowest brightness reached at the bottom of each breath.  
- `MaxBrightness = 191`: peak brightness (`0xBF`).  
- `BrightnessStepSize = 8`: fine brightness step size.  
- `FrameDelayMs = 30`: target frame interval in milliseconds (about 33 fps).  
- `DefaultCycleDurationSeconds = 12.0`, `MinCycleDurationSeconds = 3.0`, `MaxCycleDurationSeconds = 30.0`.  
- `BreathsPerCycle = 3`: number of breath pulses per full 360° hue rotation.  
- `HueCycleColors`: RGB color stops (Red → Yellow → Green → Cyan → Blue → Magenta → Red).  
 **Download**  
Get the latest build from the [Releases page.](../../releases "../../releases")  
**Disclaimer**  
This is an unofficial tool, not made by or affiliated with Acer or Clevo. Use it at your own risk. It sends direct commands to your keyboard controller. I tested it only on the Acer AL15G-52.  
**License**  
MIT (or your choice)  
   
