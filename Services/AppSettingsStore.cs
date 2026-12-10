using System.IO;
using System.Text.Json;

namespace KeyboardBacklightApp.Services;

internal sealed class PersistedSettings
{
    public bool EffectEnabled { get; set; }
    public double CycleDurationSeconds { get; set; } = BacklightAnimator.DefaultCycleDurationSeconds;
}

internal static class AppSettingsStore
{
    private static readonly string SettingsDir = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "AcerAL15G52Backlight");

    private static readonly string SettingsPath = Path.Combine(SettingsDir, "settings.json");

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true
    };

    public static PersistedSettings Load()
    {
        try
        {
            if (!File.Exists(SettingsPath))
            {
                return new PersistedSettings();
            }

            string json = File.ReadAllText(SettingsPath);
            PersistedSettings? loaded = JsonSerializer.Deserialize<PersistedSettings>(json);
            if (loaded is null)
            {
                return new PersistedSettings();
            }

            loaded.CycleDurationSeconds = Math.Clamp(
                loaded.CycleDurationSeconds,
                BacklightAnimator.MinCycleDurationSeconds,
                BacklightAnimator.MaxCycleDurationSeconds);
            return loaded;
        }
        catch
        {
            return new PersistedSettings();
        }
    }

    public static void Save(PersistedSettings settings)
    {
        try
        {
            Directory.CreateDirectory(SettingsDir);
            string json = JsonSerializer.Serialize(settings, JsonOptions);
            File.WriteAllText(SettingsPath, json);
        }
        catch
        {
            // Non-fatal if disk write fails.
        }
    }
}
