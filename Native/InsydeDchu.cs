using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Media;

namespace KeyboardBacklightApp.Native;

/// <summary>
/// P/Invoke declarations matching CLEVOCO.LedKeyboardSetting (InsydeAcpiProt -> InsydeDCHU.dll).
/// Verified from KeyboardBacklightProbe against ACPI\CLV0001 on Acer AL15G-52.
/// </summary>
internal static class InsydeDchuNative
{
    private const string DllName = "InsydeDCHU.dll";

    [DllImport(DllName, CallingConvention = CallingConvention.Winapi, SetLastError = true)]
    public static extern int GetDCHU_Data_Integer(int command, ref int data);

    [DllImport(DllName, CallingConvention = CallingConvention.Winapi, SetLastError = true)]
    public static extern int SetDCHU_Data(int command, byte[] buffer, int length);

    [DllImport(DllName, CallingConvention = CallingConvention.Winapi, SetLastError = true)]
    public static extern int GetDCHU_Data_Buffer(int command, ref byte buffer);

    [DllImport(DllName, CallingConvention = CallingConvention.Winapi, SetLastError = true)]
    public static extern int ReadAppSettings(int page, int offset, int length, ref byte buffer);
}

internal readonly record struct BacklightState(byte R, byte G, byte B, byte Brightness)
{
    public Color ToWpfColor() => Color.FromRgb(R, G, B);
}

/// <summary>
/// Thread-safe hardware controller for Acer AL15G-52 3-zone RGB keyboard backlight.
/// </summary>
internal sealed class HardwareBacklightClient
{
    public const int MaxHardwareBrightness = 191;
    private const int DchuKeyboardCommand = 103;
    private const int AppSettingsPage = 2;
    private const int OffsetBrightness = 35;
    private const int OffsetStatus = 80;
    private const int OffsetAllColor = 81;

    private static readonly byte[] PresetBrightnessLevels = { 0, 47, 95, 143, 191 };

    private readonly object _ioLock = new();

    public int KbType { get; private set; } = 6;
    public bool IsConnected { get; private set; }
    public string StatusSummary { get; private set; } = "Not initialized";

    public static bool EnsureRuntimePresent(out string message)
    {
        if (NativeLibrary.TryLoad("InsydeDCHU.dll", typeof(InsydeDchuNative).Assembly, null, out IntPtr handle))
        {
            NativeLibrary.Free(handle);
            message = "InsydeDCHU.dll loaded.";
            return true;
        }

        string dllPath = Path.Combine(AppContext.BaseDirectory, "InsydeDCHU.dll");
        message = $"Unable to load InsydeDCHU.dll (checked embedded bundle and {dllPath}).";
        return false;
    }

    /// <summary>
    /// Reads keyboard type (_wmi13[15]) and Control Center's saved color/brightness via ReadAppSettings(page=2).
    /// Falls back safely to (63, 127, 127) and brightness 191 if ReadAppSettings fails.
    /// </summary>
    public BacklightState InitializeAndReadSnapshot()
    {
        lock (_ioLock)
        {
            var wmi13 = new byte[256];
            int trigger = 90;
            int rc70 = InsydeDchuNative.GetDCHU_Data_Integer(70, ref trigger);
            int rc13 = InsydeDchuNative.GetDCHU_Data_Buffer(13, ref wmi13[0]);

            if (rc13 > 0)
            {
                byte rawType = wmi13[15];
                KbType = (rawType == 3 || rawType == 19 || rawType == 35 || rawType == 51 || rawType == 243) ? 3 : rawType;
                IsConnected = true;
                StatusSummary = $"Connected (KBType={KbType}, rc70={rc70})";
            }
            else
            {
                IsConnected = false;
                StatusSummary = $"Warning: GetDCHU_Data_Buffer(13) returned {rc13}; defaulting KBType=6";
            }

            byte[] briBuf = new byte[1];
            byte[] statusBuf = new byte[1];
            byte[] colorBuf = new byte[3];

            int rcBri = InsydeDchuNative.ReadAppSettings(AppSettingsPage, OffsetBrightness, 1, ref briBuf[0]);
            int rcStatus = InsydeDchuNative.ReadAppSettings(AppSettingsPage, OffsetStatus, 1, ref statusBuf[0]);
            int rcColor = InsydeDchuNative.ReadAppSettings(AppSettingsPage, OffsetAllColor, 3, ref colorBuf[0]);

            byte brightness = 191;
            if (rcBri > 0)
            {
                if (rcStatus > 0 && statusBuf[0] == 0)
                {
                    brightness = 0;
                }
                else
                {
                    int idx = Math.Clamp((int)briBuf[0], 0, PresetBrightnessLevels.Length - 1);
                    brightness = PresetBrightnessLevels[idx];
                }
            }

            byte r = 63, g = 127, b = 127;
            if (rcColor > 0)
            {
                r = colorBuf[0];
                g = colorBuf[1];
                b = colorBuf[2];
            }

            return new BacklightState(r, g, b, brightness);
        }
    }

    public void ApplyState(BacklightState state)
    {
        lock (_ioLock)
        {
            SendZonesUnsafe(state.R, state.G, state.B);
            SendBrightnessUnsafe(state.Brightness);
        }
    }

    public void ApplyZoneColor(byte r, byte g, byte b)
    {
        lock (_ioLock)
        {
            SendZonesUnsafe(r, g, b);
        }
    }

    public void ApplyBrightness(byte level)
    {
        lock (_ioLock)
        {
            SendBrightnessUnsafe(level);
        }
    }

    private void SendZonesUnsafe(byte r, byte g, byte b)
    {
        byte hwB = b;
        if (KbType == 6 || KbType == 22)
        {
            if (r == 0 && g == 255 && b == 127)
            {
                hwB = 0x46;
            }
        }
        else
        {
            hwB = (byte)Math.Round(0.784313725490196 * b);
        }

        uint payload = ((uint)hwB << 16) | ((uint)r << 8) | g;
        SendCommand103Unsafe((0xF0u << 24) | payload, "ZoneLeft");
        SendCommand103Unsafe((0xF1u << 24) | payload, "ZoneMid");
        SendCommand103Unsafe((0xF2u << 24) | payload, "ZoneRight");
    }

    private void SendBrightnessUnsafe(byte level)
    {
        byte clamped = Math.Min(level, (byte)MaxHardwareBrightness);
        SendCommand103Unsafe(0xF4000000u + clamped, "Brightness");
    }

    private static void SendCommand103Unsafe(uint value, string label)
    {
        byte[] buf = BitConverter.GetBytes(value);
        int rc = InsydeDchuNative.SetDCHU_Data(DchuKeyboardCommand, buf, 4);
        if (rc <= 0)
        {
            int err = Marshal.GetLastWin32Error();
            throw new IOException($"SetDCHU_Data(103, 0x{value:X8}) [{label}] failed with rc={rc}, win32Err={err}.");
        }
    }
}
