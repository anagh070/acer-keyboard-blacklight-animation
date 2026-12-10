using System.Diagnostics;
using KeyboardBacklightApp.Native;

namespace KeyboardBacklightApp.Services;

/// <summary>
/// Software boot-style color-cycling and breathing brightness animator.
/// </summary>
internal sealed class BacklightAnimator : IDisposable
{
    // === Tunable Effect Constants ===
    public const int MinBrightness = 20;
    public const int MaxBrightness = 191;
    public const int BrightnessStepSize = 8;
    public const int FrameDelayMs = 40; // ~25 fps target pacing (reduces ACPI/WMI CPU overhead)
    public const int MinInterFrameSleepMs = 10; // Always sleep at least 10 ms between frames
    public const int ColorChangeThreshold = 2; // Skip zone writes when R/G/B delta is < 2
    public const int PreviewUpdateIntervalMs = 150; // Throttle UI preview updates (~6.6 fps)
    public const double MinCycleDurationSeconds = 3.0;
    public const double MaxCycleDurationSeconds = 30.0;
    public const double DefaultCycleDurationSeconds = 12.0;
    public const int BreathsPerCycle = 3;

    // Color stops forming a closed hue loop: Red -> Yellow -> Green -> Cyan -> Blue -> Magenta -> Red
    private static readonly (byte R, byte G, byte B)[] HueCycleColors =
    {
        (255, 0, 0),     // Red
        (255, 255, 0),   // Yellow
        (0, 255, 0),     // Green
        (0, 255, 255),   // Cyan
        (0, 0, 255),     // Blue
        (255, 0, 255),   // Magenta
        (255, 0, 0)      // Red (wrap)
    };

    private readonly HardwareBacklightClient _hardware;
    private readonly object _lifecycleLock = new();

    private CancellationTokenSource? _cts;
    private Task? _workerTask;
    private double _cycleDurationSeconds = DefaultCycleDurationSeconds;
    private BacklightState _restoreTarget;
    private bool _disposed;

    public BacklightAnimator(HardwareBacklightClient hardware, BacklightState initialRestoreTarget)
    {
        _hardware = hardware;
        _restoreTarget = initialRestoreTarget;
    }

    public bool IsRunning
    {
        get
        {
            lock (_lifecycleLock)
            {
                return _workerTask is { IsCompleted: false };
            }
        }
    }

    public double CycleDurationSeconds
    {
        get => Volatile.Read(ref _cycleDurationSeconds);
        set => Volatile.Write(ref _cycleDurationSeconds, Math.Clamp(value, MinCycleDurationSeconds, MaxCycleDurationSeconds));
    }

    public void UpdateRestoreTarget(BacklightState state)
    {
        lock (_lifecycleLock)
        {
            _restoreTarget = state;
        }
    }

    public event Action<BacklightState>? FrameApplied;
    public event Action<Exception>? EffectFaulted;

    public void Start()
    {
        lock (_lifecycleLock)
        {
            ObjectDisposedException.ThrowIf(_disposed, this);
            if (_workerTask is { IsCompleted: false })
            {
                return;
            }

            _cts?.Dispose();
            _cts = new CancellationTokenSource();
            CancellationToken token = _cts.Token;
            _workerTask = Task.Factory.StartNew(
                () => RunLoopAsync(token),
                token,
                TaskCreationOptions.LongRunning,
                TaskScheduler.Default).Unwrap();
        }
    }

    public async Task StopAndRestoreAsync(bool restoreHardware = true)
    {
        Task? taskToWait;
        CancellationTokenSource? ctsToCancel;
        BacklightState restore;

        lock (_lifecycleLock)
        {
            ctsToCancel = _cts;
            taskToWait = _workerTask;
            restore = _restoreTarget;
            _cts = null;
            _workerTask = null;
        }

        if (ctsToCancel != null)
        {
            try { ctsToCancel.Cancel(); } catch { /* ignore */ }
        }

        if (taskToWait != null)
        {
            try
            {
                await Task.WhenAny(taskToWait, Task.Delay(1500)).ConfigureAwait(false);
            }
            catch
            {
                // Loop errors are handled via EffectFaulted; ensure clean shutdown continues.
            }
        }

        ctsToCancel?.Dispose();

        if (restoreHardware)
        {
            await Task.Run(() => _hardware.ApplyState(restore)).ConfigureAwait(false);
            FrameApplied?.Invoke(restore);
        }
    }

    public void StopAndRestoreBlocking(int timeoutMs = 1500)
    {
        Task? taskToWait;
        CancellationTokenSource? ctsToCancel;
        BacklightState restore;

        lock (_lifecycleLock)
        {
            ctsToCancel = _cts;
            taskToWait = _workerTask;
            restore = _restoreTarget;
            _cts = null;
            _workerTask = null;
        }

        if (ctsToCancel != null)
        {
            try { ctsToCancel.Cancel(); } catch { /* ignore */ }
        }

        if (taskToWait != null)
        {
            try { taskToWait.Wait(timeoutMs); } catch { /* ignore */ }
        }

        ctsToCancel?.Dispose();

        try
        {
            _hardware.ApplyState(restore);
        }
        catch
        {
            // Best-effort restore during shutdown / crash handling.
        }
    }

    private async Task RunLoopAsync(CancellationToken ct)
    {
        double phase = 0.0;
        var stopwatch = Stopwatch.StartNew();
        long lastTicks = stopwatch.ElapsedTicks;

        (byte R, byte G, byte B)? lastRgb = null;
        byte? lastBrightness = null;
        long lastPreviewTicks = 0;

        try
        {
            while (!ct.IsCancellationRequested)
            {
                long frameStartTicks = stopwatch.ElapsedTicks;
                double dtSeconds = (frameStartTicks - lastTicks) / (double)Stopwatch.Frequency;
                lastTicks = frameStartTicks;

                double duration = Math.Clamp(CycleDurationSeconds, MinCycleDurationSeconds, MaxCycleDurationSeconds);
                phase = (phase + dtSeconds / duration) % 1.0;

                var (r, g, b) = InterpolateHueColor(phase);
                byte bri = ComputeBreathingBrightness(phase);

                bool colorChanged = lastRgb is null
                    || Math.Abs(lastRgb.Value.R - r) >= ColorChangeThreshold
                    || Math.Abs(lastRgb.Value.G - g) >= ColorChangeThreshold
                    || Math.Abs(lastRgb.Value.B - b) >= ColorChangeThreshold;

                if (colorChanged)
                {
                    _hardware.ApplyZoneColor(r, g, b);
                    lastRgb = (r, g, b);
                }

                if (lastBrightness is null || lastBrightness.Value != bri)
                {
                    _hardware.ApplyBrightness(bri);
                    lastBrightness = bri;
                }

                double sincePreviewMs = (frameStartTicks - lastPreviewTicks) * 1000.0 / Stopwatch.Frequency;
                if (sincePreviewMs >= PreviewUpdateIntervalMs)
                {
                    lastPreviewTicks = frameStartTicks;
                    FrameApplied?.Invoke(new BacklightState(r, g, b, bri));
                }

                double frameElapsedMs = (stopwatch.ElapsedTicks - frameStartTicks) * 1000.0 / Stopwatch.Frequency;
                int remainingMs = Math.Max(MinInterFrameSleepMs, FrameDelayMs - (int)Math.Round(frameElapsedMs));
                await Task.Delay(remainingMs, ct).ConfigureAwait(false);
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            // Expected on toggle-off or shutdown.
        }
        catch (Exception ex)
        {
            BacklightState restore;
            lock (_lifecycleLock)
            {
                restore = _restoreTarget;
                _cts = null;
                _workerTask = null;
            }

            try
            {
                _hardware.ApplyState(restore);
                FrameApplied?.Invoke(restore);
            }
            catch
            {
                // Ignore secondary failure during fault recovery.
            }

            EffectFaulted?.Invoke(ex);
        }
    }

    private static (byte R, byte G, byte B) InterpolateHueColor(double phase)
    {
        int segmentCount = HueCycleColors.Length - 1;
        double scaled = phase * segmentCount;
        int idx = Math.Clamp((int)Math.Floor(scaled), 0, segmentCount - 1);
        double t = scaled - idx;

        var c0 = HueCycleColors[idx];
        var c1 = HueCycleColors[idx + 1];

        byte r = (byte)Math.Round(c0.R + (c1.R - c0.R) * t);
        byte g = (byte)Math.Round(c0.G + (c1.G - c0.G) * t);
        byte b = (byte)Math.Round(c0.B + (c1.B - c0.B) * t);
        return (r, g, b);
    }

    private static byte ComputeBreathingBrightness(double phase)
    {
        // Smooth raised-cosine wave [0..1] synchronized with the hue wheel.
        double wave = 0.5 * (1.0 - Math.Cos(2.0 * Math.PI * phase * BreathsPerCycle));
        double raw = MinBrightness + (MaxBrightness - MinBrightness) * wave;

        // Quantize to fine hardware step increments while preserving exact endpoints.
        int offset = (int)Math.Round((raw - MinBrightness) / BrightnessStepSize) * BrightnessStepSize;
        int quantized = Math.Clamp(MinBrightness + offset, MinBrightness, MaxBrightness);
        return (byte)quantized;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        StopAndRestoreBlocking();
    }
}
