using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using KeyboardBacklightApp.Native;
using KeyboardBacklightApp.Services;

namespace KeyboardBacklightApp;

public partial class MainWindow : Window
{
    private static readonly (string Name, byte R, byte G, byte B)[] PresetColors =
    {
        ("Red", 255, 0, 0),
        ("OrangeRed", 255, 64, 0),
        ("Orange", 255, 128, 0),
        ("Amber", 255, 191, 0),
        ("Yellow", 255, 255, 0),
        ("Lime", 128, 255, 0),
        ("Green", 0, 255, 0),
        ("SpringGreen", 0, 255, 127),
        ("Cyan", 0, 255, 255),
        ("SkyBlue", 0, 128, 255),
        ("Blue", 0, 0, 255),
        ("Indigo", 75, 0, 255),
        ("Purple", 148, 0, 255),
        ("Magenta", 255, 0, 255),
        ("White", 255, 255, 255),
    };

    private readonly HardwareBacklightClient _hardware = new();
    private readonly object _manualQueueLock = new();
    private readonly SolidColorBrush _previewBrush = new(Color.FromRgb(63, 127, 127));

    private BacklightAnimator? _animator;
    private PersistedSettings _settings = new();
    private BacklightState _savedSnapshot = new(63, 127, 127, 191);
    private BacklightState _manualState = new(63, 127, 127, 191);

    private Task? _manualApplyTask;
    private BacklightState? _pendingManualState;
    private bool _isInitializingUi = true;
    private bool _isToggling;
    private bool _isShuttingDown;

    public MainWindow()
    {
        InitializeComponent();
        LiveColorPreview.Background = _previewBrush;
        BuildPresetSwatches();
        Loaded += MainWindow_Loaded;
    }

    private void MainWindow_Loaded(object sender, RoutedEventArgs e)
    {
        if (!HardwareBacklightClient.EnsureRuntimePresent(out string runtimeMsg))
        {
            ShowError(runtimeMsg);
            EffectToggleSwitch.IsEnabled = false;
            ManualControlsCard.IsEnabled = false;
            HardwareInfoText.Text = "InsydeDCHU.dll missing";
            return;
        }

        try
        {
            _savedSnapshot = _hardware.InitializeAndReadSnapshot();
            _manualState = _savedSnapshot;
            HardwareInfoText.Text = $"Acer AL15G-52 • {_hardware.StatusSummary}";
        }
        catch (Exception ex)
        {
            ShowError($"Failed to query hardware state: {ex.Message}");
        }

        _settings = AppSettingsStore.Load();

        _animator = new BacklightAnimator(_hardware, _manualState);
        _animator.CycleDurationSeconds = _settings.CycleDurationSeconds;
        _animator.FrameApplied += Animator_FrameApplied;
        _animator.EffectFaulted += Animator_EffectFaulted;

        _isInitializingUi = true;
        CycleDurationSlider.Value = _settings.CycleDurationSeconds;
        CycleDurationValueText.Text = $"{_settings.CycleDurationSeconds:F1} s";
        SyncManualControlsToState(_manualState);
        UpdateLivePreview(_manualState);
        EffectToggleSwitch.IsChecked = _settings.EffectEnabled;
        _isInitializingUi = false;

        if (_settings.EffectEnabled)
        {
            StartEffect();
        }
        else
        {
            // Restore Control Center's saved snapshot at startup when starting in manual mode.
            ApplyManualStateImmediateSafe(_manualState);
            FooterStatusText.Text = $"Manual mode active • Restored snapshot ({_savedSnapshot.R},{_savedSnapshot.G},{_savedSnapshot.B}) @ {_savedSnapshot.Brightness}";
        }
    }

    private void BuildPresetSwatches()
    {
        PresetSwatchesPanel.Children.Clear();
        foreach (var (name, r, g, b) in PresetColors)
        {
            var btn = new Button
            {
                Width = 26,
                Height = 26,
                Margin = new Thickness(0, 0, 6, 6),
                ToolTip = $"{name} ({r}, {g}, {b})",
                Tag = Color.FromRgb(r, g, b),
                Background = new SolidColorBrush(Color.FromRgb(r, g, b)),
                BorderBrush = new SolidColorBrush(Color.FromRgb(71, 85, 105)),
                BorderThickness = new Thickness(1),
                Cursor = System.Windows.Input.Cursors.Hand
            };

            var template = new ControlTemplate(typeof(Button));
            var borderFactory = new FrameworkElementFactory(typeof(Border));
            borderFactory.SetBinding(Border.BackgroundProperty, new System.Windows.Data.Binding("Background") { RelativeSource = System.Windows.Data.RelativeSource.TemplatedParent });
            borderFactory.SetBinding(Border.BorderBrushProperty, new System.Windows.Data.Binding("BorderBrush") { RelativeSource = System.Windows.Data.RelativeSource.TemplatedParent });
            borderFactory.SetBinding(Border.BorderThicknessProperty, new System.Windows.Data.Binding("BorderThickness") { RelativeSource = System.Windows.Data.RelativeSource.TemplatedParent });
            borderFactory.SetValue(Border.CornerRadiusProperty, new CornerRadius(5));
            template.VisualTree = borderFactory;
            btn.Template = template;

            btn.Click += PresetSwatch_Click;
            PresetSwatchesPanel.Children.Add(btn);
        }
    }

    private async void EffectToggleSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (_isInitializingUi || _animator is null || _isToggling)
        {
            return;
        }

        bool enabled = EffectToggleSwitch.IsChecked == true;
        _settings.EffectEnabled = enabled;
        AppSettingsStore.Save(_settings);

        if (enabled)
        {
            await WaitForPendingManualApplyAsync();
            StartEffect();
        }
        else
        {
            await StopEffectAsync();
        }
    }

    private void StartEffect()
    {
        if (_animator is null) return;
        ClearError();
        _animator.UpdateRestoreTarget(_manualState);
        _animator.CycleDurationSeconds = CycleDurationSlider.Value;
        _animator.Start();
        ManualHintText.Text = "Saved manual baseline (will be restored when effect turns OFF or app closes)";
        FooterStatusText.Text = $"Boot-style effect running ({CycleDurationSlider.Value:F1} s cycle, brightness {BacklightAnimator.MinBrightness}–{BacklightAnimator.MaxBrightness})";
    }

    private async Task StopEffectAsync()
    {
        if (_animator is null) return;
        _isToggling = true;
        EffectToggleSwitch.IsEnabled = false;
        try
        {
            await _animator.StopAndRestoreAsync(restoreHardware: true);
            ManualHintText.Text = "Source of truth when the effect is OFF (restored automatically on stop or exit)";
            FooterStatusText.Text = $"Stopped effect • Restored manual ({_manualState.R},{_manualState.G},{_manualState.B}) @ {_manualState.Brightness}";
        }
        catch (Exception ex)
        {
            ShowError($"Failed to restore manual backlight state: {ex.Message}");
        }
        finally
        {
            EffectToggleSwitch.IsEnabled = true;
            _isToggling = false;
        }
    }

    private void CycleDurationSlider_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (CycleDurationValueText is null) return;
        double seconds = Math.Round(e.NewValue, 1);
        CycleDurationValueText.Text = $"{seconds:F1} s";

        if (_isInitializingUi) return;

        if (_animator != null)
        {
            _animator.CycleDurationSeconds = seconds;
        }

        _settings.CycleDurationSeconds = seconds;
        AppSettingsStore.Save(_settings);

        if (_animator?.IsRunning == true)
        {
            FooterStatusText.Text = $"Boot-style effect running ({seconds:F1} s cycle, brightness {BacklightAnimator.MinBrightness}–{BacklightAnimator.MaxBrightness})";
        }
    }

    private void PresetSwatch_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: Color c }) return;
        _isInitializingUi = true;
        RedSlider.Value = c.R;
        GreenSlider.Value = c.G;
        BlueSlider.Value = c.B;
        RedValueText.Text = c.R.ToString();
        GreenValueText.Text = c.G.ToString();
        BlueValueText.Text = c.B.ToString();
        _isInitializingUi = false;

        CommitManualStateChange(new BacklightState(c.R, c.G, c.B, _manualState.Brightness));
    }

    private void RgbSlider_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (RedValueText is null || GreenValueText is null || BlueValueText is null) return;

        byte r = (byte)Math.Round(RedSlider.Value);
        byte g = (byte)Math.Round(GreenSlider.Value);
        byte b = (byte)Math.Round(BlueSlider.Value);
        RedValueText.Text = r.ToString();
        GreenValueText.Text = g.ToString();
        BlueValueText.Text = b.ToString();

        if (_isInitializingUi) return;
        CommitManualStateChange(new BacklightState(r, g, b, _manualState.Brightness));
    }

    private void BrightnessSlider_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (BrightnessValueText is null) return;
        byte bri = (byte)Math.Clamp(Math.Round(e.NewValue), 0, HardwareBacklightClient.MaxHardwareBrightness);
        BrightnessValueText.Text = bri.ToString();

        if (_isInitializingUi) return;
        CommitManualStateChange(new BacklightState(_manualState.R, _manualState.G, _manualState.B, bri));
    }

    private void BrightnessPreset_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string raw } || !byte.TryParse(raw, out byte level)) return;
        BrightnessSlider.Value = level;
    }

    private void RestoreSnapshotButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            _savedSnapshot = _hardware.InitializeAndReadSnapshot();
        }
        catch (Exception ex)
        {
            ShowError($"Failed to re-read ReadAppSettings snapshot: {ex.Message}");
            return;
        }

        _isInitializingUi = true;
        SyncManualControlsToState(_savedSnapshot);
        _isInitializingUi = false;
        CommitManualStateChange(_savedSnapshot);
    }

    private void CommitManualStateChange(BacklightState next)
    {
        _manualState = next;
        _animator?.UpdateRestoreTarget(next);

        if (_animator?.IsRunning == true)
        {
            FooterStatusText.Text = $"Updated restore target to ({next.R},{next.G},{next.B}) @ {next.Brightness} (applied when effect stops)";
            return;
        }

        UpdateLivePreview(next);
        EnqueueManualApply(next);
        FooterStatusText.Text = $"Manual mode • Color ({next.R},{next.G},{next.B}) @ Brightness {next.Brightness}";
    }

    private void EnqueueManualApply(BacklightState state)
    {
        lock (_manualQueueLock)
        {
            _pendingManualState = state;
            if (_manualApplyTask is { IsCompleted: false })
            {
                return;
            }

            _manualApplyTask = Task.Run(DrainManualQueue);
        }
    }

    private void DrainManualQueue()
    {
        while (true)
        {
            BacklightState? next;
            lock (_manualQueueLock)
            {
                next = _pendingManualState;
                _pendingManualState = null;
                if (next is null)
                {
                    _manualApplyTask = null;
                    return;
                }
            }

            try
            {
                _hardware.ApplyState(next.Value);
                if (!Dispatcher.HasShutdownStarted && !Dispatcher.HasShutdownFinished)
                {
                    Dispatcher.BeginInvoke(ClearError);
                }
            }
            catch (Exception ex)
            {
                if (!Dispatcher.HasShutdownStarted && !Dispatcher.HasShutdownFinished)
                {
                    Dispatcher.BeginInvoke(() => ShowError($"Hardware command failed: {ex.Message}"));
                }
            }
        }
    }

    private async Task WaitForPendingManualApplyAsync()
    {
        Task? pending;
        lock (_manualQueueLock)
        {
            pending = _manualApplyTask;
        }
        if (pending != null)
        {
            await Task.WhenAny(pending, Task.Delay(500));
        }
    }

    private void ApplyManualStateImmediateSafe(BacklightState state)
    {
        try
        {
            _hardware.ApplyState(state);
            ClearError();
        }
        catch (Exception ex)
        {
            ShowError($"Failed to apply initial backlight state: {ex.Message}");
        }
    }

    private void SyncManualControlsToState(BacklightState state)
    {
        RedSlider.Value = state.R;
        GreenSlider.Value = state.G;
        BlueSlider.Value = state.B;
        BrightnessSlider.Value = state.Brightness;
        RedValueText.Text = state.R.ToString();
        GreenValueText.Text = state.G.ToString();
        BlueValueText.Text = state.B.ToString();
        BrightnessValueText.Text = state.Brightness.ToString();
    }

    private void Animator_FrameApplied(BacklightState state)
    {
        if (_isShuttingDown || Dispatcher.HasShutdownStarted || Dispatcher.HasShutdownFinished)
        {
            return;
        }
        Dispatcher.BeginInvoke(() =>
        {
            if (WindowState != WindowState.Minimized)
            {
                UpdateLivePreview(state);
            }
        });
    }

    private void Animator_EffectFaulted(Exception ex)
    {
        if (_isShuttingDown || Dispatcher.HasShutdownStarted || Dispatcher.HasShutdownFinished)
        {
            return;
        }
        Dispatcher.BeginInvoke(() =>
        {
            _isInitializingUi = true;
            EffectToggleSwitch.IsChecked = false;
            _isInitializingUi = false;
            _settings.EffectEnabled = false;
            AppSettingsStore.Save(_settings);
            ShowError($"Effect stopped due to hardware error and restored manual backlight: {ex.Message}");
            FooterStatusText.Text = "Stopped after error • Restored manual backlight";
        });
    }

    private void UpdateLivePreview(BacklightState state)
    {
        _previewBrush.Color = state.ToWpfColor();
        PreviewHexText.Text = $"#{state.R:X2}{state.G:X2}{state.B:X2}";
        PreviewBriText.Text = $"Bri {state.Brightness}";
    }

    private void ShowError(string message)
    {
        ErrorBannerText.Text = message;
        ErrorBanner.Visibility = Visibility.Visible;
    }

    private void ClearError()
    {
        ErrorBanner.Visibility = Visibility.Collapsed;
        ErrorBannerText.Text = string.Empty;
    }

    private void Window_Closing(object? sender, CancelEventArgs e)
    {
        EmergencyStopAndRestore();
    }

    public void EmergencyStopAndRestore()
    {
        if (_isShuttingDown) return;
        _isShuttingDown = true;

        if (_animator != null)
        {
            _animator.FrameApplied -= Animator_FrameApplied;
            _animator.EffectFaulted -= Animator_EffectFaulted;
            _animator.UpdateRestoreTarget(_manualState);
            _animator.Dispose();
        }
        else
        {
            try { _hardware.ApplyState(_manualState); } catch { /* best-effort */ }
        }
    }
}
