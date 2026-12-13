#include "Effects.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    uint8_t QuantizeBri(double raw, uint8_t minB, uint8_t maxB, int step)
    {
        int offset = static_cast<int>(std::lround((raw - minB) / step)) * step;
        int q = std::clamp(static_cast<int>(minB) + offset, static_cast<int>(minB), static_cast<int>(maxB));
        return static_cast<uint8_t>(q);
    }
}

uint32_t TimedEffectEngine::NextRand()
{
    _rng = _rng * 1664525u + 1013904223u;
    return _rng;
}

BacklightState TimedEffectEngine::HsvToRgb(double hDeg, double s, double v, uint8_t bri)
{
    double h = std::fmod(hDeg, 360.0);
    if (h < 0) h += 360.0;
    double c = v * s;
    double x = c * (1.0 - std::abs(std::fmod(h / 60.0, 2.0) - 1.0));
    double m = v - c;
    double r1 = 0, g1 = 0, b1 = 0;
    if (h < 60.0) { r1 = c; g1 = x; }
    else if (h < 120.0) { r1 = x; g1 = c; }
    else if (h < 180.0) { g1 = c; b1 = x; }
    else if (h < 240.0) { g1 = x; b1 = c; }
    else if (h < 300.0) { r1 = x; b1 = c; }
    else { r1 = c; b1 = x; }
    return {
        static_cast<uint8_t>(std::lround((r1 + m) * 255.0)),
        static_cast<uint8_t>(std::lround((g1 + m) * 255.0)),
        static_cast<uint8_t>(std::lround((b1 + m) * 255.0)),
        bri
    };
}

void TimedEffectEngine::Reset(EffectType, const BacklightState& baseColor)
{
    std::random_device rd;
    auto ticks = static_cast<uint32_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    _rng = rd() ^ ticks ^ 0x9E3779B9u;
    if (_rng == 0) _rng = 0x12345678u;

    _phase = 0.0;
    _timer = 0.0;
    _stepIdx = 0;
    _flashBri = 0.0;
    _flickersLeft = 0;
    _inFlash = false;
    _nextGap = 0.35 + (NextRand() % 245) / 100.0;
    _cur = baseColor;
    _next = HsvToRgb(static_cast<double>(NextRand() % 360), 1.0, 1.0, baseColor.brightness);
}

BacklightState TimedEffectEngine::Step(EffectType type, double dtSec, double speedNorm, const BacklightState& baseColor, int lightningStyle)
{
    // speedNorm in [0.1 .. 3.0], default 1.0
    double spd = std::clamp(speedNorm, 0.1, 3.0);

    switch (type)
    {
    case EffectType::Breathing:
    {
        // OpenRGB Breathing.cpp: Progress += Speed / FPS, value = pow(sin(Progress), 3)
        _phase += dtSec * spd * 1.1;
        if (_phase >= kPi)
        {
            _phase -= kPi;
            _stepIdx = (_stepIdx + 1) % 6;
            _cur = HsvToRgb(_stepIdx * 60.0, 1.0, 1.0, baseColor.brightness);
        }
        double s = std::sin(_phase);
        double wave = s * s * s;
        uint8_t bri = QuantizeBri(20.0 + (191.0 - 20.0) * wave, 20, 191, BrightnessStep);
        return { _cur.r, _cur.g, _cur.b, bri };
    }
    case EffectType::SpectrumCycling:
    {
        // OpenRGB SpectrumCycling.cpp: HSV(hue = progress % 360, S=1, V=1)
        _phase = std::fmod(_phase + dtSec * spd * 36.0, 360.0);
        return HsvToRgb(_phase, 1.0, 1.0, baseColor.brightness);
    }
    case EffectType::SmoothBlink:
    {
        _phase += dtSec * spd * 1.5;
        double wave = 0.5 * (1.0 - std::cos(_phase * 2.0 * kPi));
        uint8_t bri = QuantizeBri(16.0 + (baseColor.brightness - 16.0) * wave, 16, baseColor.brightness, BrightnessStep);
        return { baseColor.r, baseColor.g, baseColor.b, bri };
    }
    case EffectType::CustomBlink:
    {
        _timer += dtSec * spd;
        if (_timer >= 0.45)
        {
            _timer = 0.0;
            _stepIdx = 1 - _stepIdx;
        }
        return _stepIdx ? baseColor : BacklightState{ baseColor.r, baseColor.g, baseColor.b, 0 };
    }
    case EffectType::Sequence:
    {
        static constexpr uint8_t seq[6][3] = {
            {255,0,0}, {255,255,0}, {0,255,0}, {0,255,255}, {0,0,255}, {255,0,255}
        };
        _phase += dtSec * spd * 0.6;
        if (_phase >= 1.0)
        {
            _phase -= 1.0;
            _stepIdx = (_stepIdx + 1) % 6;
        }
        int nxt = (_stepIdx + 1) % 6;
        auto lerp = [&](int c) -> uint8_t {
            return static_cast<uint8_t>(std::lround(seq[_stepIdx][c] + (seq[nxt][c] - seq[_stepIdx][c]) * _phase));
        };
        return { lerp(0), lerp(1), lerp(2), baseColor.brightness };
    }
    case EffectType::Sunrise:
    {
        // Dark red -> orange -> yellow -> warm white
        _phase = std::fmod(_phase + dtSec * spd * 0.08, 1.0);
        double t = _phase;
        uint8_t r = 255;
        uint8_t g = static_cast<uint8_t>(std::lround(std::clamp(t * 255.0, 0.0, 255.0)));
        uint8_t b = static_cast<uint8_t>(std::lround(std::clamp((t - 0.5) * 2.0 * 210.0, 0.0, 210.0)));
        uint8_t bri = QuantizeBri(24.0 + (191.0 - 24.0) * t, 24, 191, BrightnessStep);
        return { r, g, b, bri };
    }
    case EffectType::Lightning:
    {
        static constexpr uint8_t kStyles[4][3] = {
            { 255, 195, 90 },  // Warm
            { 130, 200, 255 }, // Cold
            { 185, 65, 255 },  // Purple
            { 55, 255, 95 }    // Green
        };
        int st = std::clamp(lightningStyle, 0, 3);
        _timer += dtSec * spd;

        if (_flickersLeft > 0)
        {
            if (_inFlash)
            {
                if (_timer >= _flashLen)
                {
                    _timer = 0.0;
                    _inFlash = false;
                    --_flickersLeft;
                    if (_flickersLeft == 0)
                    {
                        _nextGap = 0.35 + (NextRand() % 245) / 100.0;
                    }
                    else
                    {
                        _flashLen = 0.03 + (NextRand() % 40) / 1000.0;
                    }
                }
            }
            else
            {
                if (_timer >= _flashLen)
                {
                    _timer = 0.0;
                    _inFlash = true;
                    _flashLen = 0.025 + (NextRand() % 50) / 1000.0;
                    _peakBri = 110.0 + (NextRand() % 82);
                    _flashBri = _peakBri;
                }
            }
        }
        else if (_timer >= _nextGap)
        {
            _timer = 0.0;
            _flickersLeft = 1 + static_cast<int>(NextRand() % 4); // 1-4 flickers
            _inFlash = true;
            _flashLen = 0.025 + (NextRand() % 50) / 1000.0;
            _peakBri = 110.0 + (NextRand() % 82);
            _fadeRate = 0.02 + (NextRand() % 100) / 1000.0;
            _flashBri = _peakBri;
        }
        else
        {
            _flashBri *= std::pow(_fadeRate, dtSec * spd);
        }

        double rawBri = _inFlash ? _peakBri : std::max(0.0, _flashBri);
        uint8_t bri = QuantizeBri(rawBri, 0, 191, BrightnessStep);
        return { kStyles[st][0], kStyles[st][1], kStyles[st][2], bri };
    }
    case EffectType::SparkleFade:
    {
        _timer += dtSec * spd;
        if (_flashBri <= 15.0 && _timer > 0.25)
        {
            _timer = 0.0;
            _cur = HsvToRgb(static_cast<double>(NextRand() % 360), 1.0, 1.0, 191);
            _flashBri = 191.0;
        }
        _flashBri *= std::pow(0.15, dtSec * spd);
        uint8_t bri = QuantizeBri(std::max(10.0, _flashBri), 10, 191, BrightnessStep);
        return { _cur.r, _cur.g, _cur.b, bri };
    }
    case EffectType::Police:
    {
        _timer += dtSec * spd;
        if (_timer >= 0.14)
        {
            _timer = 0.0;
            _stepIdx = (_stepIdx + 1) % 6;
        }
        // Double-flash Red, pause, double-flash Blue, pause
        if (_stepIdx == 0 || _stepIdx == 2) return { 255, 0, 0, baseColor.brightness };
        if (_stepIdx == 3 || _stepIdx == 5) return { 0, 0, 255, baseColor.brightness };
        return { 0, 0, 0, 0 };
    }
    case EffectType::RandomColor:
    {
        _phase += dtSec * spd * 0.5;
        if (_phase >= 1.0)
        {
            _phase -= 1.0;
            _cur = _next;
            _next = HsvToRgb(static_cast<double>(NextRand() % 360), 1.0, 1.0, baseColor.brightness);
        }
        auto lerp = [&](uint8_t a, uint8_t b) -> uint8_t {
            return static_cast<uint8_t>(std::lround(a + (b - a) * _phase));
        };
        return { lerp(_cur.r, _next.r), lerp(_cur.g, _next.g), lerp(_cur.b, _next.b), baseColor.brightness };
    }
    default:
        return baseColor;
    }
}
