#include "DchuClient.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    constexpr uint8_t kPresetBrightnessLevels[5] = { 0, 47, 95, 143, 191 };

    std::wstring ReadSystemModel()
    {
        wchar_t buf[256]{};
        DWORD sz = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS",
            L"SystemProductName", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS)
        {
            return buf;
        }
        return L"Unknown";
    }

    bool IsDchuServiceRunning()
    {
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!scm) return false;
        SC_HANDLE svc = OpenServiceW(scm, L"CCDCHUService", SERVICE_QUERY_STATUS);
        bool running = false;
        if (svc)
        {
            SERVICE_STATUS ss{};
            if (QueryServiceStatus(svc, &ss))
            {
                running = (ss.dwCurrentState == SERVICE_RUNNING);
            }
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
        return running;
    }

    HMODULE FindAndLoadInsydeDchu()
    {
        HMODULE h = LoadLibraryW(L"InsydeDCHU.dll");
        if (h) return h;

        const wchar_t* staticPaths[] = {
            L"C:\\Program Files\\OEM\\Control Center\\InsydeDCHU.dll",
            L"C:\\Program Files (x86)\\ControlCenter\\InsydeDCHU.dll"
        };
        for (const wchar_t* p : staticPaths)
        {
            h = LoadLibraryW(p);
            if (h) return h;
        }

        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(L"C:\\Program Files\\WindowsApps\\CLEVOCO.LedKeyboardSetting*", &fd);
        if (hFind != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    std::wstring candidate = std::wstring(L"C:\\Program Files\\WindowsApps\\") + fd.cFileName + L"\\CC\\InsydeDCHU.dll";
                    h = LoadLibraryW(candidate.c_str());
                    if (h) break;
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
        return h;
    }
}

DchuClient::~DchuClient()
{
    Shutdown();
}

void DchuClient::Shutdown()
{
    std::lock_guard<std::mutex> lock(_ioMutex);
    if (_dll)
    {
        FreeLibrary(_dll);
        _dll = nullptr;
    }
    _getInt = nullptr;
    _setData = nullptr;
    _getBuf = nullptr;
    _readApp = nullptr;
}

bool DchuClient::Initialize(BacklightState& outSnapshot, std::wstring& outStatus)
{
    std::lock_guard<std::mutex> lock(_ioMutex);

    std::wstring model = ReadSystemModel();
    bool testedModel = (model.find(L"AL15G-52") != std::wstring::npos);

    if (!IsDchuServiceRunning())
    {
        outStatus = L"CCDCHUService is not running. Install Control Center / ACPI Bridge.";
        return false;
    }

    _dll = FindAndLoadInsydeDchu();
    if (!_dll)
    {
        outStatus = L"InsydeDCHU.dll not found in system or Control Center.";
        return false;
    }

    _getInt = reinterpret_cast<FnGetInt>(GetProcAddress(_dll, "GetDCHU_Data_Integer"));
    _setData = reinterpret_cast<FnSetData>(GetProcAddress(_dll, "SetDCHU_Data"));
    _getBuf = reinterpret_cast<FnGetBuf>(GetProcAddress(_dll, "GetDCHU_Data_Buffer"));
    _readApp = reinterpret_cast<FnReadApp>(GetProcAddress(_dll, "ReadAppSettings"));

    if (!_getInt || !_setData || !_getBuf || !_readApp)
    {
        outStatus = L"InsydeDCHU.dll missing required exports";
        return false;
    }

    uint8_t wmi13[256]{};
    int trigger = 90;
    int rc70 = _getInt(70, &trigger);
    int rc13 = _getBuf(13, wmi13);

    if (rc13 > 0)
    {
        uint8_t rawType = wmi13[15];
        _kbType = (rawType == 3 || rawType == 19 || rawType == 35 || rawType == 51 || rawType == 243) ? 3 : rawType;
        outStatus = (testedModel ? L"Connected (" : L"Untested model: ") + model + L", KBType=" + std::to_wstring(_kbType) + (testedModel ? L")" : L"");
    }
    else
    {
        _kbType = 6;
        outStatus = L"WMI13 rc=" + std::to_wstring(rc13) + L"; defaulting KBType=6";
    }

    uint8_t briIdx = 4;
    uint8_t status = 1;
    uint8_t rgb[3] = { 63, 127, 127 };

    int rcBri = _readApp(2, 35, 1, &briIdx);
    int rcSt = _readApp(2, 80, 1, &status);
    int rcRgb = _readApp(2, 81, 3, rgb);

    outSnapshot.brightness = 191;
    if (rcBri > 0)
    {
        if (rcSt > 0 && status == 0)
        {
            outSnapshot.brightness = 0;
        }
        else
        {
            int idx = std::clamp<int>(briIdx, 0, 4);
            outSnapshot.brightness = kPresetBrightnessLevels[idx];
        }
    }

    if (rcRgb > 0)
    {
        outSnapshot.r = rgb[0];
        outSnapshot.g = rgb[1];
        outSnapshot.b = rgb[2];
    }
    else
    {
        outSnapshot.r = 63;
        outSnapshot.g = 127;
        outSnapshot.b = 127;
    }

    return true;
}

bool DchuClient::SendCommand103Locked(uint32_t value, std::wstring* outError)
{
    if (!_setData)
    {
        if (outError) *outError = L"InsydeDCHU.dll not loaded";
        return false;
    }

    uint8_t buf[4] = {
        static_cast<uint8_t>(value & 0xFF),
        static_cast<uint8_t>((value >> 8) & 0xFF),
        static_cast<uint8_t>((value >> 16) & 0xFF),
        static_cast<uint8_t>((value >> 24) & 0xFF)
    };

    int rc = _setData(103, buf, 4);
    if (rc <= 0)
    {
        if (outError)
        {
            wchar_t msg[128]{};
            swprintf_s(msg, L"SetDCHU_Data(103, 0x%08X) failed rc=%d err=%lu", value, rc, GetLastError());
            *outError = msg;
        }
        return false;
    }
    return true;
}

bool DchuClient::ApplyZoneColor(uint8_t r, uint8_t g, uint8_t b, std::wstring* outError)
{
    std::lock_guard<std::mutex> lock(_ioMutex);

    uint8_t hwB = b;
    if (_kbType == 6 || _kbType == 22)
    {
        if (r == 0 && g == 255 && b == 127) hwB = 0x46;
    }
    else
    {
        hwB = static_cast<uint8_t>(std::lround(0.784313725490196 * b));
    }

    uint32_t payload = (static_cast<uint32_t>(hwB) << 16) | (static_cast<uint32_t>(r) << 8) | g;
    return SendCommand103Locked((0xF0u << 24) | payload, outError)
        && SendCommand103Locked((0xF1u << 24) | payload, outError)
        && SendCommand103Locked((0xF2u << 24) | payload, outError);
}

bool DchuClient::ApplyBrightness(uint8_t level, std::wstring* outError)
{
    std::lock_guard<std::mutex> lock(_ioMutex);
    uint8_t clamped = std::min<uint8_t>(level, MaxBrightness);
    return SendCommand103Locked(0xF4000000u + clamped, outError);
}

bool DchuClient::ApplyState(const BacklightState& state, std::wstring* outError)
{
    std::lock_guard<std::mutex> lock(_ioMutex);

    uint8_t hwB = state.b;
    if (_kbType == 6 || _kbType == 22)
    {
        if (state.r == 0 && state.g == 255 && state.b == 127) hwB = 0x46;
    }
    else
    {
        hwB = static_cast<uint8_t>(std::lround(0.784313725490196 * state.b));
    }

    uint32_t payload = (static_cast<uint32_t>(hwB) << 16) | (static_cast<uint32_t>(state.r) << 8) | state.g;
    if (!SendCommand103Locked((0xF0u << 24) | payload, outError)) return false;
    if (!SendCommand103Locked((0xF1u << 24) | payload, outError)) return false;
    if (!SendCommand103Locked((0xF2u << 24) | payload, outError)) return false;

    uint8_t clamped = std::min<uint8_t>(state.brightness, MaxBrightness);
    return SendCommand103Locked(0xF4000000u + clamped, outError);
}
