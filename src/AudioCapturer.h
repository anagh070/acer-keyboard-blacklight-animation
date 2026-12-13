#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <cstdint>
#include "DchuClient.h"

class AudioCapturer
{
public:
    AudioCapturer() = default;
    ~AudioCapturer();

    AudioCapturer(const AudioCapturer&) = delete;
    AudioCapturer& operator=(const AudioCapturer&) = delete;

    bool Initialize();
    void Shutdown();
    double SampleEnvelope(double sensitivity = 1.2, double releasePerFrame = 0.25);
    bool SampleReactiveColor(double dtSec, double speedNorm, double sensitivity, uint8_t minBri, uint8_t maxBri, BacklightState& outState);

private:
    bool _comInit = false;
    IMMDeviceEnumerator* _enumerator = nullptr;
    IMMDevice* _device = nullptr;
    IAudioClient* _audioClient = nullptr;
    IAudioCaptureClient* _captureClient = nullptr;
    WAVEFORMATEX* _mixFormat = nullptr;

    double _env = 0.0;
    double _hue = 0.0;
    double _autoGainPeak = 0.02;
    double _hpPrevX = 0.0;
    double _hpPrevY = 0.0;
    double _lpPrevY = 0.0;
};
