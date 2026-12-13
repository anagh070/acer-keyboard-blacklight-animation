#pragma once
#include <windows.h>
#include <cstdint>
#include <mutex>
#include <string>

struct BacklightState
{
    uint8_t r = 63;
    uint8_t g = 127;
    uint8_t b = 127;
    uint8_t brightness = 191;

    bool operator==(const BacklightState& o) const
    {
        return r == o.r && g == o.g && b == o.b && brightness == o.brightness;
    }
    bool operator!=(const BacklightState& o) const { return !(*this == o); }
};

class DchuClient
{
public:
    static constexpr uint8_t MaxBrightness = 191;

    DchuClient() = default;
    ~DchuClient();

    DchuClient(const DchuClient&) = delete;
    DchuClient& operator=(const DchuClient&) = delete;

    bool Initialize(BacklightState& outSnapshot, std::wstring& outStatus);
    void Shutdown();

    bool ApplyZoneColor(uint8_t r, uint8_t g, uint8_t b, std::wstring* outError = nullptr);
    bool ApplyBrightness(uint8_t level, std::wstring* outError = nullptr);
    bool ApplyState(const BacklightState& state, std::wstring* outError = nullptr);

    int KbType() const { return _kbType; }
    bool IsLoaded() const { return _dll != nullptr; }

private:
    using FnGetInt = int(__stdcall*)(int command, int* data);
    using FnSetData = int(__stdcall*)(int command, const uint8_t* buffer, int length);
    using FnGetBuf = int(__stdcall*)(int command, uint8_t* buffer);
    using FnReadApp = int(__stdcall*)(int page, int offset, int length, uint8_t* buffer);

    bool SendCommand103Locked(uint32_t value, std::wstring* outError);

    HMODULE _dll = nullptr;
    FnGetInt _getInt = nullptr;
    FnSetData _setData = nullptr;
    FnGetBuf _getBuf = nullptr;
    FnReadApp _readApp = nullptr;

    std::mutex _ioMutex;
    int _kbType = 6;
};
