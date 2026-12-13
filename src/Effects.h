#pragma once
#include <cstdint>
#include "DchuClient.h"

enum class EffectType : int
{
    Static = 0,
    Breathing,
    SpectrumCycling,
    SmoothBlink,
    CustomBlink,
    Sequence,
    Sunrise,
    Lightning,
    SparkleFade,
    Police,
    RandomColor,
    Ambient,
    AudioReactive,
    AmbientAudio
};

inline const wchar_t* EffectName(EffectType t)
{
    switch (t)
    {
    case EffectType::Static: return L"Static (Manual)";
    case EffectType::Breathing: return L"Breathing";
    case EffectType::SpectrumCycling: return L"Spectrum Cycling";
    case EffectType::SmoothBlink: return L"Smooth Blink";
    case EffectType::CustomBlink: return L"Custom Blink";
    case EffectType::Sequence: return L"Sequence";
    case EffectType::Sunrise: return L"Sunrise";
    case EffectType::Lightning: return L"Lightning";
    case EffectType::SparkleFade: return L"Sparkle Fade";
    case EffectType::Police: return L"Police (Red/Blue)";
    case EffectType::RandomColor: return L"Random Color";
    case EffectType::Ambient: return L"Ambient (Screen)";
    case EffectType::AudioReactive: return L"Audio Reactive";
    case EffectType::AmbientAudio: return L"Ambient + Audio";
    default: return L"Unknown";
    }
}

class TimedEffectEngine
{
public:
    static constexpr int FrameDelayMs = 40; // ~25 fps target
    static constexpr int MinSleepMs = 10;
    static constexpr int ColorThreshold = 2;
    static constexpr int BrightnessStep = 8;

    void Reset(EffectType type, const BacklightState& baseColor);
    BacklightState Step(EffectType type, double dtSec, double speedNorm, const BacklightState& baseColor, int lightningStyle = 0);

    static const wchar_t* LightningStyleName(int style)
    {
        switch (style)
        {
        case 0: return L"Warm";
        case 1: return L"Cold";
        case 2: return L"Purple";
        case 3: return L"Green";
        default: return L"Warm";
        }
    }

private:
    double _phase = 0.0;
    double _timer = 0.0;
    int _stepIdx = 0;
    uint32_t _rng = 0x12345678u;
    double _flashBri = 0.0;
    int _flickersLeft = 0;
    bool _inFlash = false;
    double _nextGap = 0.8;
    double _flashLen = 0.05;
    double _peakBri = 191.0;
    double _fadeRate = 0.05;
    BacklightState _cur{ 255, 0, 0, 191 };
    BacklightState _next{ 0, 255, 0, 191 };

    uint32_t NextRand();
    static BacklightState HsvToRgb(double hDeg, double s, double v, uint8_t bri);
};
