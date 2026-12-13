#include "AudioCapturer.h"
#include <algorithm>
#include <cmath>

AudioCapturer::~AudioCapturer()
{
    Shutdown();
}

bool AudioCapturer::Initialize()
{
    Shutdown();

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr) || hr == S_FALSE)
    {
        _comInit = true;
    }

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&_enumerator));
    if (FAILED(hr) || !_enumerator) { Shutdown(); return false; }

    hr = _enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &_device);
    if (FAILED(hr) || !_device) { Shutdown(); return false; }

    hr = _device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&_audioClient));
    if (FAILED(hr) || !_audioClient) { Shutdown(); return false; }

    hr = _audioClient->GetMixFormat(&_mixFormat);
    if (FAILED(hr) || !_mixFormat) { Shutdown(); return false; }

    // 50 ms shared-mode loopback buffer
    hr = _audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
        500000, 0, _mixFormat, nullptr);
    if (FAILED(hr)) { Shutdown(); return false; }

    hr = _audioClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&_captureClient));
    if (FAILED(hr) || !_captureClient) { Shutdown(); return false; }

    hr = _audioClient->Start();
    if (FAILED(hr)) { Shutdown(); return false; }

    _env = 0.0;
    _hue = 0.0;
    _autoGainPeak = 0.02;
    _hpPrevX = 0.0;
    _hpPrevY = 0.0;
    _lpPrevY = 0.0;
    return true;
}

void AudioCapturer::Shutdown()
{
    if (_audioClient) { _audioClient->Stop(); }
    if (_captureClient) { _captureClient->Release(); _captureClient = nullptr; }
    if (_mixFormat) { CoTaskMemFree(_mixFormat); _mixFormat = nullptr; }
    if (_audioClient) { _audioClient->Release(); _audioClient = nullptr; }
    if (_device) { _device->Release(); _device = nullptr; }
    if (_enumerator) { _enumerator->Release(); _enumerator = nullptr; }
    if (_comInit) { CoUninitialize(); _comInit = false; }
}

double AudioCapturer::SampleEnvelope(double sensitivity, double releasePerFrame)
{
    if (!_captureClient || !_mixFormat) return 0.0;

    double sr = (_mixFormat->nSamplesPerSec > 0) ? static_cast<double>(_mixFormat->nSamplesPerSec) : 48000.0;
    constexpr double kPi = 3.14159265358979323846;
    // Light 1-pole HPF (~40 Hz) + 1-pole LPF (~150 Hz) for bass isolation
    double rcHp = 1.0 / (2.0 * kPi * 40.0);
    double dt = 1.0 / sr;
    double aHp = rcHp / (rcHp + dt);
    double rcLp = 1.0 / (2.0 * kPi * 150.0);
    double aLp = dt / (rcLp + dt);

    double sumSq = 0.0;
    uint64_t frameCount = 0;

    UINT32 packetLen = 0;
    while (SUCCEEDED(_captureClient->GetNextPacketSize(&packetLen)) && packetLen > 0)
    {
        BYTE* data = nullptr;
        UINT32 numFrames = 0;
        DWORD flags = 0;
        if (FAILED(_captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr)))
        {
            break;
        }

        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data && numFrames > 0)
        {
            int channels = _mixFormat->nChannels;
            bool isFloat = (_mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                (_mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE && _mixFormat->wBitsPerSample == 32));
            const float* f = isFloat ? reinterpret_cast<const float*>(data) : nullptr;
            const int16_t* s16 = (!isFloat && _mixFormat->wBitsPerSample == 16) ? reinterpret_cast<const int16_t*>(data) : nullptr;

            if (f || s16)
            {
                for (UINT32 i = 0; i < numFrames; ++i)
                {
                    double mono = 0.0;
                    for (int ch = 0; ch < channels; ++ch)
                    {
                        mono += f ? f[i * channels + ch] : (s16[i * channels + ch] / 32768.0);
                    }
                    mono /= channels;

                    // 40-150 Hz band-pass
                    double hp = aHp * (_hpPrevY + mono - _hpPrevX);
                    _hpPrevX = mono;
                    _hpPrevY = hp;
                    _lpPrevY += aLp * (hp - _lpPrevY);

                    sumSq += _lpPrevY * _lpPrevY;
                }
                frameCount += numFrames;
            }
        }

        _captureClient->ReleaseBuffer(numFrames);
    }

    double bassRms = (frameCount > 0) ? std::sqrt(sumSq / frameCount) : 0.0;

    // Auto-gain: fast rise, slow decay with noise floor
    if (bassRms > _autoGainPeak) _autoGainPeak = bassRms;
    else _autoGainPeak = std::max(0.008, _autoGainPeak * 0.992);

    double level = std::clamp((bassRms / _autoGainPeak) * sensitivity, 0.0, 1.0);
    // Apply level^2 contrast curve
    double curved = level * level;

    // Instant rise on beat, faster fall (default ~0.25 per 40ms)
    if (curved >= _env) _env = curved;
    else _env = std::max(0.0, _env * (1.0 - std::clamp(releasePerFrame, 0.05, 0.8)));

    return _env;
}

bool AudioCapturer::SampleReactiveColor(double dtSec, double speedNorm, double sensitivity, uint8_t minBri, uint8_t maxBri, BacklightState& outState)
{
    if (!_captureClient || !_mixFormat) return false;

    double env = SampleEnvelope(sensitivity, 0.25);
    _hue = std::fmod(_hue + dtSec * speedNorm * (18.0 + env * 140.0), 360.0);

    double c = 1.0;
    double x = c * (1.0 - std::abs(std::fmod(_hue / 60.0, 2.0) - 1.0));
    double r1 = 0, g1 = 0, b1 = 0;
    if (_hue < 60.0) { r1 = c; g1 = x; }
    else if (_hue < 120.0) { r1 = x; g1 = c; }
    else if (_hue < 180.0) { g1 = c; b1 = x; }
    else if (_hue < 240.0) { g1 = x; b1 = c; }
    else if (_hue < 300.0) { r1 = x; b1 = c; }
    else { r1 = c; b1 = x; }

    int lo = std::min(minBri, maxBri);
    int hi = static_cast<int>(maxBri);
    int rawBri = static_cast<int>(std::lround(lo + (hi - lo) * env));
    int qBri = std::clamp(lo + ((rawBri - lo + 4) / 8) * 8, lo, hi);

    outState = {
        static_cast<uint8_t>(std::lround(r1 * 255.0)),
        static_cast<uint8_t>(std::lround(g1 * 255.0)),
        static_cast<uint8_t>(std::lround(b1 * 255.0)),
        static_cast<uint8_t>(qBri)
    };
    return true;
}
