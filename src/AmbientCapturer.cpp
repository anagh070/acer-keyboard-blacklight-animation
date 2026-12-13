#include "AmbientCapturer.h"
#include <algorithm>
#include <cmath>

AmbientCapturer::~AmbientCapturer()
{
    Shutdown();
}

bool AmbientCapturer::Initialize()
{
    Shutdown();

    _screenW = GetSystemMetrics(SM_CXSCREEN);
    _screenH = GetSystemMetrics(SM_CYSCREEN);
    if (_screenW <= 0 || _screenH <= 0) return false;

    _screenDc = GetDC(nullptr);
    if (!_screenDc) return false;

    _memDc = CreateCompatibleDC(_screenDc);
    if (!_memDc) { Shutdown(); return false; }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = SampleWidth;
    bmi.bmiHeader.biHeight = -SampleHeight; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    _dib = CreateDIBSection(_memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!_dib || !bits) { Shutdown(); return false; }

    _pixels = static_cast<uint32_t*>(bits);
    _oldBmp = SelectObject(_memDc, _dib);
    SetStretchBltMode(_memDc, COLORONCOLOR);
    _hasSample = false;
    return true;
}

void AmbientCapturer::Shutdown()
{
    if (_memDc && _oldBmp)
    {
        SelectObject(_memDc, _oldBmp);
        _oldBmp = nullptr;
    }
    if (_dib) { DeleteObject(_dib); _dib = nullptr; }
    if (_memDc) { DeleteDC(_memDc); _memDc = nullptr; }
    if (_screenDc) { ReleaseDC(nullptr, _screenDc); _screenDc = nullptr; }
    _pixels = nullptr;
    _hasSample = false;
}

bool AmbientCapturer::CaptureAverageColor(uint8_t brightness, double satBoost, BacklightState& outState)
{
    if (!_screenDc || !_memDc || !_pixels) return false;

    if (!StretchBlt(_memDc, 0, 0, SampleWidth, SampleHeight,
        _screenDc, 0, 0, _screenW, _screenH, SRCCOPY))
    {
        return false;
    }

    constexpr int kBins = 36; // 10 degrees per hue bin
    double binWeight[kBins]{};
    double binSatSum[kBins]{};
    double totalWeight = 0.0;

    constexpr int count = SampleWidth * SampleHeight;
    for (int i = 0; i < count; ++i)
    {
        uint32_t px = _pixels[i];
        double r = ((px >> 16) & 0xFFu) / 255.0;
        double g = ((px >> 8) & 0xFFu) / 255.0;
        double b = (px & 0xFFu) / 255.0;

        double mx = std::max({ r, g, b });
        double mn = std::min({ r, g, b });
        double d = mx - mn;

        // Ignore near-black, grey, and near-white pixels
        if (mx < 0.11 || d < 0.08) continue;
        double sat = d / mx;
        if (sat < 0.18) continue;

        double hue = 0.0;
        if (mx == r) hue = 60.0 * std::fmod((g - b) / d + 6.0, 6.0);
        else if (mx == g) hue = 60.0 * ((b - r) / d + 2.0);
        else hue = 60.0 * ((r - g) / d + 4.0);

        int bin = std::clamp(static_cast<int>(hue / 10.0), 0, kBins - 1);
        double w = sat * sat * mx;
        binWeight[bin] += w;
        binSatSum[bin] += sat * w;
        totalWeight += w;
    }

    // Hold last color if screen has no real color
    if (totalWeight < 0.5)
    {
        if (!_hasSample)
        {
            outState = { 63, 127, 127, brightness };
            return true;
        }
        outState = {
            static_cast<uint8_t>(std::clamp(std::lround(_smoothR), 0L, 255L)),
            static_cast<uint8_t>(std::clamp(std::lround(_smoothG), 0L, 255L)),
            static_cast<uint8_t>(std::clamp(std::lround(_smoothB), 0L, 255L)),
            brightness
        };
        return true;
    }

    int bestBin = 0;
    for (int b = 1; b < kBins; ++b)
    {
        if (binWeight[b] > binWeight[bestBin]) bestBin = b;
    }

    double domHue = bestBin * 10.0 + 5.0;
    double avgSat = binSatSum[bestBin] / binWeight[bestBin];
    double boostedSat = std::clamp(avgSat * satBoost, 0.0, 1.0);

    // HSV(domHue, boostedSat, 1.0) -> RGB
    double c = boostedSat;
    double x = c * (1.0 - std::abs(std::fmod(domHue / 60.0, 2.0) - 1.0));
    double m = 1.0 - c;
    double r1 = 0, g1 = 0, b1 = 0;
    if (domHue < 60.0) { r1 = c; g1 = x; }
    else if (domHue < 120.0) { r1 = x; g1 = c; }
    else if (domHue < 180.0) { g1 = c; b1 = x; }
    else if (domHue < 240.0) { g1 = x; b1 = c; }
    else if (domHue < 300.0) { r1 = x; b1 = c; }
    else { r1 = c; b1 = x; }

    double targetR = (r1 + m) * 255.0;
    double targetG = (g1 + m) * 255.0;
    double targetB = (b1 + m) * 255.0;

    if (!_hasSample)
    {
        _smoothR = targetR;
        _smoothG = targetG;
        _smoothB = targetB;
        _hasSample = true;
    }
    else
    {
        constexpr double alpha = 0.30;
        _smoothR += (targetR - _smoothR) * alpha;
        _smoothG += (targetG - _smoothG) * alpha;
        _smoothB += (targetB - _smoothB) * alpha;
    }

    outState = {
        static_cast<uint8_t>(std::clamp(std::lround(_smoothR), 0L, 255L)),
        static_cast<uint8_t>(std::clamp(std::lround(_smoothG), 0L, 255L)),
        static_cast<uint8_t>(std::clamp(std::lround(_smoothB), 0L, 255L)),
        brightness
    };
    return true;
}
