#pragma once
#include <windows.h>
#include <cstdint>
#include "DchuClient.h"

class AmbientCapturer
{
public:
    static constexpr int SampleWidth = 32;
    static constexpr int SampleHeight = 18;

    AmbientCapturer() = default;
    ~AmbientCapturer();

    AmbientCapturer(const AmbientCapturer&) = delete;
    AmbientCapturer& operator=(const AmbientCapturer&) = delete;

    bool Initialize();
    void Shutdown();
    bool CaptureAverageColor(uint8_t brightness, double satBoost, BacklightState& outState);

private:
    HDC _screenDc = nullptr;
    HDC _memDc = nullptr;
    HBITMAP _dib = nullptr;
    HGDIOBJ _oldBmp = nullptr;
    uint32_t* _pixels = nullptr;
    int _screenW = 0;
    int _screenH = 0;
    double _smoothR = 0.0;
    double _smoothG = 0.0;
    double _smoothB = 0.0;
    bool _hasSample = false;
};
