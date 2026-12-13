#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
#include "DchuClient.h"
#include "Effects.h"
#include "AmbientCapturer.h"
#include "AudioCapturer.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace
{
    constexpr UINT WM_APP_PREVIEW = WM_APP + 1;
    constexpr int kCardCols = 5;
    constexpr int kNumEffects = 14;

    struct PresetColor { const wchar_t* name; uint8_t r, g, b; };
    constexpr PresetColor kPresets[] = {
        { L"Red", 255, 0, 0 },
        { L"Orange", 255, 128, 0 },
        { L"Yellow", 255, 255, 0 },
        { L"Green", 0, 255, 0 },
        { L"Cyan", 0, 255, 255 },
        { L"Blue", 0, 0, 255 },
        { L"Magenta", 255, 0, 255 },
        { L"White", 255, 255, 255 },
    };

    enum class CtrlKind { Card, Swatch, PickColor, LightningStyle, SliderSpeed, SliderBri, SliderMinBri, SliderSat, SliderSens, SliderRelease, BtnToggle, BtnRestore, BtnResetDefault };
    struct UiItem
    {
        CtrlKind kind;
        int index = 0;
        D2D1_RECT_F rc{};
        std::wstring label;
    };

    DchuClient g_dchu;
    BacklightState g_snapshot;
    BacklightState g_manual;
    BacklightState g_livePreview;
    COLORREF g_customColors[16]{};

    std::atomic<bool> g_running{ false };
    std::atomic<int> g_effectIdx{ 0 };
    std::atomic<int> g_speedPct{ 100 };     // 10..300
    std::atomic<int> g_minBri{ 4 };         // 0..191
    std::atomic<int> g_satBoostPct{ 160 };  // 100..250
    std::atomic<int> g_beatSensPct{ 120 };  // 50..250
    std::atomic<int> g_beatRelPct{ 25 };    // 5..60 -> 0.05..0.60
    std::atomic<int> g_lightningStyle{ 0 }; // 0=Warm, 1=Cold, 2=Purple, 3=Green
    std::thread g_worker;

    bool g_hardwareReady = false;
    HWND g_hwnd = nullptr;
    float g_dpiScale = 1.0f;
    bool g_micaEnabled = false;
    std::wstring g_statusLine = L"Initializing...";

    void ResetSelectedEffectDefaults()
    {
        EffectType sel = static_cast<EffectType>(g_effectIdx.load());
        if (sel == EffectType::AmbientAudio)
        {
            g_satBoostPct.store(100);
            g_beatSensPct.store(189);
            g_beatRelPct.store(22);
            g_minBri.store(45);
            g_manual.brightness = 173;
        }
        else if (sel == EffectType::AudioReactive)
        {
            g_speedPct.store(100);
            g_beatSensPct.store(120);
            g_beatRelPct.store(25);
            g_minBri.store(4);
            g_manual.brightness = 191;
        }
        else if (sel == EffectType::Ambient)
        {
            g_satBoostPct.store(160);
            g_manual.brightness = 191;
        }
        else if (sel == EffectType::Lightning)
        {
            g_lightningStyle.store(0);
            g_speedPct.store(100);
            g_manual.brightness = 191;
        }
        else if (sel == EffectType::Static || sel == EffectType::SmoothBlink || sel == EffectType::CustomBlink)
        {
            g_speedPct.store(100);
            g_manual = g_snapshot;
        }
        else
        {
            g_speedPct.store(100);
            g_manual.brightness = 191;
        }
    }

    ID2D1Factory* g_d2dFactory = nullptr;
    ID2D1HwndRenderTarget* g_rt = nullptr;
    IDWriteFactory* g_dwFactory = nullptr;
    IDWriteTextFormat* g_fmtTitle = nullptr;
    IDWriteTextFormat* g_fmtBody = nullptr;
    IDWriteTextFormat* g_fmtSmall = nullptr;

    std::vector<UiItem> g_items;
    int g_hoverIdx = -1;
    int g_focusIdx = 0;
    int g_dragSliderIdx = -1;

    bool UsesUserColor(EffectType t)
    {
        return t == EffectType::Static || t == EffectType::SmoothBlink || t == EffectType::CustomBlink;
    }
    bool UsesSpeed(EffectType t)
    {
        return t != EffectType::Static && t != EffectType::Ambient && t != EffectType::AmbientAudio;
    }
    bool UsesSatBoost(EffectType t)
    {
        return t == EffectType::Ambient || t == EffectType::AmbientAudio;
    }
    bool UsesAudio(EffectType t)
    {
        return t == EffectType::AudioReactive || t == EffectType::AmbientAudio;
    }

    void PostPreviewUpdate(const BacklightState& st)
    {
        if (!g_hwnd) return;
        LPARAM lp = (static_cast<LPARAM>(st.r) << 24) | (static_cast<LPARAM>(st.g) << 16)
                  | (static_cast<LPARAM>(st.b) << 8) | static_cast<LPARAM>(st.brightness);
        PostMessageW(g_hwnd, WM_APP_PREVIEW, 0, lp);
    }

    void StopWorkerAndRestore()
    {
        g_running.store(false);
        if (g_worker.joinable()) g_worker.join();
        if (g_hardwareReady) g_dchu.ApplyState(g_manual);
        g_livePreview = g_manual;
        wchar_t msg[128]{};
        swprintf_s(msg, L"Stopped • Restored RGB(%u, %u, %u) @ %u", g_manual.r, g_manual.g, g_manual.b, g_manual.brightness);
        g_statusLine = msg;
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }

    void WorkerLoop()
    {
        TimedEffectEngine engine;
        AmbientCapturer ambient;
        AudioCapturer audio;
        EffectType curType = static_cast<EffectType>(g_effectIdx.load());
        engine.Reset(curType, g_manual);
        if (curType == EffectType::Ambient || curType == EffectType::AmbientAudio) ambient.Initialize();
        if (curType == EffectType::AudioReactive || curType == EffectType::AmbientAudio) audio.Initialize();

        BacklightState lastSent{ 0, 0, 0, 255 };
        BacklightState cachedAmbient{ g_manual.r, g_manual.g, g_manual.b, g_manual.brightness };
        bool first = true;
        auto lastTime = std::chrono::steady_clock::now();
        auto lastAmbientTime = lastTime - std::chrono::milliseconds(200);
        auto lastPreviewTime = lastTime - std::chrono::milliseconds(200);

        while (g_running.load())
        {
            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - lastTime).count();
            lastTime = now;

            EffectType t = static_cast<EffectType>(g_effectIdx.load());
            if (t != curType)
            {
                if (curType == EffectType::Ambient || curType == EffectType::AmbientAudio) ambient.Shutdown();
                if (curType == EffectType::AudioReactive || curType == EffectType::AmbientAudio) audio.Shutdown();
                curType = t;
                engine.Reset(curType, g_manual);
                if (curType == EffectType::Ambient || curType == EffectType::AmbientAudio)
                {
                    ambient.Initialize();
                    lastAmbientTime = now - std::chrono::milliseconds(200);
                }
                if (curType == EffectType::AudioReactive || curType == EffectType::AmbientAudio) audio.Initialize();
            }

            if (curType == EffectType::Static)
            {
                Sleep(50);
                continue;
            }

            double speedNorm = g_speedPct.load() / 100.0;
            double satBoost = g_satBoostPct.load() / 100.0;
            double beatSens = g_beatSensPct.load() / 100.0;
            double beatRel = g_beatRelPct.load() / 100.0;
            BacklightState target = g_manual;

            if (curType == EffectType::Ambient)
            {
                ambient.CaptureAverageColor(g_manual.brightness, satBoost, target);
            }
            else if (curType == EffectType::AudioReactive)
            {
                audio.SampleReactiveColor(dt, speedNorm, beatSens, static_cast<uint8_t>(g_minBri.load()), g_manual.brightness, target);
            }
            else if (curType == EffectType::AmbientAudio)
            {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastAmbientTime).count() >= 120)
                {
                    ambient.CaptureAverageColor(g_manual.brightness, satBoost, cachedAmbient);
                    lastAmbientTime = now;
                }
                double env = audio.SampleEnvelope(beatSens, beatRel);
                int minB = std::min(g_minBri.load(), static_cast<int>(g_manual.brightness));
                int maxB = static_cast<int>(g_manual.brightness);
                int rawB = static_cast<int>(std::lround(minB + (maxB - minB) * env));
                int qB = std::clamp(minB + ((rawB - minB + 4) / 8) * 8, minB, maxB);
                target = { cachedAmbient.r, cachedAmbient.g, cachedAmbient.b, static_cast<uint8_t>(qB) };
            }
            else
            {
                target = engine.Step(curType, dt, speedNorm, g_manual, g_lightningStyle.load());
            }

            bool colorChanged = first
                || std::abs(static_cast<int>(target.r) - lastSent.r) >= TimedEffectEngine::ColorThreshold
                || std::abs(static_cast<int>(target.g) - lastSent.g) >= TimedEffectEngine::ColorThreshold
                || std::abs(static_cast<int>(target.b) - lastSent.b) >= TimedEffectEngine::ColorThreshold;

            if (colorChanged)
            {
                g_dchu.ApplyZoneColor(target.r, target.g, target.b);
                lastSent.r = target.r; lastSent.g = target.g; lastSent.b = target.b;
            }
            if (first || target.brightness != lastSent.brightness)
            {
                g_dchu.ApplyBrightness(target.brightness);
                lastSent.brightness = target.brightness;
            }
            first = false;

            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPreviewTime).count() >= 150)
            {
                lastPreviewTime = now;
                PostPreviewUpdate(target);
            }

            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - now).count();
            int sleepMs = static_cast<int>(TimedEffectEngine::FrameDelayMs - elapsedMs);
            if (sleepMs < TimedEffectEngine::MinSleepMs) sleepMs = TimedEffectEngine::MinSleepMs;
            Sleep(static_cast<DWORD>(sleepMs));
        }
    }

    void StartWorker()
    {
        if (!g_hardwareReady || g_running.load()) return;
        g_running.store(true);
        g_worker = std::thread(WorkerLoop);
        g_statusLine = std::wstring(L"Running: ") + EffectName(static_cast<EffectType>(g_effectIdx.load()));
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }

    void ApplyManualState(const BacklightState& st)
    {
        g_manual = st;
        if (g_hardwareReady && !g_running.load())
        {
            g_livePreview = st;
            std::wstring err;
            if (!g_dchu.ApplyState(st, &err)) g_statusLine = L"Error: " + err;
            else
            {
                wchar_t msg[128]{};
                swprintf_s(msg, L"Static: RGB(%u, %u, %u) @ Brightness %u", st.r, st.g, st.b, st.brightness);
                g_statusLine = msg;
            }
        }
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }

    void RebuildLayout()
    {
        g_items.clear();
        const float pad = 16.0f;
        const float winW = 620.0f;
        const float cardW = (winW - pad * 2 - 8.0f * (kCardCols - 1)) / kCardCols;
        const float cardH = 34.0f;
        float y = 74.0f;

        for (int i = 0; i < kNumEffects; ++i)
        {
            int r = i / kCardCols;
            int c = i % kCardCols;
            float x = pad + c * (cardW + 8.0f);
            float cy = y + r * (cardH + 8.0f);
            g_items.push_back({ CtrlKind::Card, i, D2D1::RectF(x, cy, x + cardW, cy + cardH), EffectName(static_cast<EffectType>(i)) });
        }

        y += 3 * (cardH + 8.0f) + 18.0f;
        EffectType sel = static_cast<EffectType>(g_effectIdx.load());

        if (UsesUserColor(sel))
        {
            for (int i = 0; i < 8; ++i)
            {
                float sx = pad + 12.0f + i * 32.0f;
                g_items.push_back({ CtrlKind::Swatch, i, D2D1::RectF(sx, y + 12.0f, sx + 24.0f, y + 36.0f), kPresets[i].name });
            }
            g_items.push_back({ CtrlKind::PickColor, 0, D2D1::RectF(winW - pad - 122.0f, y + 10.0f, winW - pad - 12.0f, y + 38.0f), L"Pick Color..." });
            y += 46.0f;
        }
        else if (sel == EffectType::Lightning)
        {
            for (int i = 0; i < 4; ++i)
            {
                float sx = pad + 12.0f + i * 82.0f;
                g_items.push_back({ CtrlKind::LightningStyle, i, D2D1::RectF(sx, y + 10.0f, sx + 74.0f, y + 36.0f), TimedEffectEngine::LightningStyleName(i) });
            }
            y += 44.0f;
        }

        auto addSlider = [&](CtrlKind k, const wchar_t* lbl) {
            g_items.push_back({ k, 0, D2D1::RectF(pad + 140.0f, y + 8.0f, winW - pad - 62.0f, y + 30.0f), lbl });
            y += 32.0f;
        };

        if (UsesSpeed(sel)) addSlider(CtrlKind::SliderSpeed, L"Speed");
        if (UsesSatBoost(sel)) addSlider(CtrlKind::SliderSat, L"Sat Boost");
        if (UsesAudio(sel))
        {
            addSlider(CtrlKind::SliderSens, L"Beat Sens");
            addSlider(CtrlKind::SliderRelease, L"Beat Release");
            addSlider(CtrlKind::SliderMinBri, L"Min Bri");
        }
        addSlider(CtrlKind::SliderBri, UsesAudio(sel) ? L"Max Bri" : L"Brightness");

        float btnY = y + 20.0f;
        g_items.push_back({ CtrlKind::BtnToggle, 0, D2D1::RectF(pad, btnY, pad + 140.0f, btnY + 34.0f), g_running.load() ? L"Stop Effect" : L"Start Effect" });
        g_items.push_back({ CtrlKind::BtnResetDefault, 0, D2D1::RectF(pad + 150.0f, btnY, pad + 295.0f, btnY + 34.0f), L"Reset to Default" });
        g_items.push_back({ CtrlKind::BtnRestore, 0, D2D1::RectF(winW - pad - 130.0f, btnY, winW - pad, btnY + 34.0f), L"Restore Saved" });
    }

    void EnsureResources()
    {
        if (!g_rt && g_hwnd)
        {
            RECT rc{};
            GetClientRect(g_hwnd, &rc);
            D2D1_SIZE_U sz = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, g_micaEnabled ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE));
            HRESULT hr = g_d2dFactory->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(g_hwnd, sz), &g_rt);
            if (FAILED(hr) && g_micaEnabled)
            {
                g_micaEnabled = false;
                props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
                g_d2dFactory->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(g_hwnd, sz), &g_rt);
            }
            if (g_rt) g_rt->SetDpi(96.0f * g_dpiScale, 96.0f * g_dpiScale);
        }
    }

    void Render()
    {
        EnsureResources();
        if (!g_rt) return;

        g_rt->BeginDraw();
        if (g_micaEnabled) g_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
        else g_rt->Clear(D2D1::ColorF(0x12151C));

        ID2D1SolidColorBrush* br = nullptr;
        auto setCol = [&](UINT32 hex, float a = 1.0f) {
            if (!br) g_rt->CreateSolidColorBrush(D2D1::ColorF(hex, a), &br);
            else br->SetColor(D2D1::ColorF(hex, a));
        };

        // Header
        setCol(0xF1F5F9);
        g_rt->DrawTextW(L"Keyboard Backlight", 18, g_fmtTitle, D2D1::RectF(16, 12, 380, 40), br);
        setCol(0x94A3B8);
        g_rt->DrawTextW(g_statusLine.c_str(), static_cast<UINT32>(g_statusLine.size()), g_fmtSmall, D2D1::RectF(16, 38, 450, 56), br);

        // Live color preview pill
        D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(476, 14, 604, 52), 8, 8);
        setCol(0x1B202B); g_rt->FillRoundedRectangle(pill, br);
        setCol(0x2B3345); g_rt->DrawRoundedRectangle(pill, br, 1.0f);
        D2D1_ROUNDED_RECT dot = D2D1::RoundedRect(D2D1::RectF(484, 21, 508, 45), 5, 5);
        br->SetColor(D2D1::ColorF(g_livePreview.r / 255.0f, g_livePreview.g / 255.0f, g_livePreview.b / 255.0f));
        g_rt->FillRoundedRectangle(dot, br);
        wchar_t prevTxt[32]{};
        swprintf_s(prevTxt, L"#%02X%02X%02X  %u", g_livePreview.r, g_livePreview.g, g_livePreview.b, g_livePreview.brightness);
        setCol(0xF1F5F9);
        g_rt->DrawTextW(prevTxt, static_cast<UINT32>(wcslen(prevTxt)), g_fmtSmall, D2D1::RectF(515, 24, 600, 44), br);

        int selEffect = g_effectIdx.load();
        for (int i = 0; i < static_cast<int>(g_items.size()); ++i)
        {
            const auto& it = g_items[i];
            bool hov = (i == g_hoverIdx);
            bool foc = (i == g_focusIdx);

            if (it.kind == CtrlKind::Card)
            {
                bool active = (it.index == selEffect);
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(it.rc, 7, 7);
                setCol(active ? 0x1E293B : (hov ? 0x222938 : 0x1B202B));
                g_rt->FillRoundedRectangle(rr, br);
                setCol(active || foc ? 0x38BDF8 : 0x2B3345);
                g_rt->DrawRoundedRectangle(rr, br, active ? 1.6f : 1.0f);
                setCol(active ? 0xF8FAFC : 0xCBD5E1);
                g_rt->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), g_fmtSmall,
                    D2D1::RectF(it.rc.left + 8, it.rc.top + 8, it.rc.right - 6, it.rc.bottom - 4), br);
            }
            else if (it.kind == CtrlKind::Swatch)
            {
                const auto& p = kPresets[it.index];
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(it.rc, 5, 5);
                br->SetColor(D2D1::ColorF(p.r / 255.0f, p.g / 255.0f, p.b / 255.0f));
                g_rt->FillRoundedRectangle(rr, br);
                setCol(foc || hov ? 0x38BDF8 : 0x475569);
                g_rt->DrawRoundedRectangle(rr, br, foc ? 2.0f : 1.0f);
            }
            else if (it.kind == CtrlKind::PickColor || it.kind == CtrlKind::BtnToggle || it.kind == CtrlKind::BtnRestore || it.kind == CtrlKind::BtnResetDefault || it.kind == CtrlKind::LightningStyle)
            {
                bool primary = (it.kind == CtrlKind::BtnToggle && g_running.load()) || (it.kind == CtrlKind::LightningStyle && it.index == g_lightningStyle.load());
                D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(it.rc, 7, 7);
                setCol(primary ? 0x0284C7 : (hov ? 0x293346 : 0x1F2735));
                g_rt->FillRoundedRectangle(rr, br);
                setCol(foc ? 0x38BDF8 : 0x36445E);
                g_rt->DrawRoundedRectangle(rr, br, foc ? 1.8f : 1.0f);
                setCol(0xF1F5F9);
                g_rt->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), g_fmtBody,
                    D2D1::RectF(it.rc.left + 10, it.rc.top + 7, it.rc.right - 6, it.rc.bottom - 4), br);
            }
            else
            {
                // Slider
                float norm = 0.0f;
                wchar_t valStr[24]{};
                if (it.kind == CtrlKind::SliderSpeed) { norm = (g_speedPct.load() - 10) / 290.0f; swprintf_s(valStr, L"%d%%", g_speedPct.load()); }
                else if (it.kind == CtrlKind::SliderBri) { norm = g_manual.brightness / 191.0f; swprintf_s(valStr, L"%u", g_manual.brightness); }
                else if (it.kind == CtrlKind::SliderMinBri) { norm = g_minBri.load() / 191.0f; swprintf_s(valStr, L"%d", g_minBri.load()); }
                else if (it.kind == CtrlKind::SliderSat) { norm = (g_satBoostPct.load() - 100) / 150.0f; swprintf_s(valStr, L"%d%%", g_satBoostPct.load()); }
                else if (it.kind == CtrlKind::SliderSens) { norm = (g_beatSensPct.load() - 50) / 200.0f; swprintf_s(valStr, L"%d%%", g_beatSensPct.load()); }
                else if (it.kind == CtrlKind::SliderRelease) { norm = (g_beatRelPct.load() - 5) / 55.0f; swprintf_s(valStr, L"0.%02d", g_beatRelPct.load()); }
                norm = std::clamp(norm, 0.0f, 1.0f);

                setCol(0x94A3B8);
                g_rt->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), g_fmtSmall,
                    D2D1::RectF(16.0f, it.rc.top + 2, it.rc.left - 8, it.rc.bottom), br);
                setCol(0xE2E8F0);
                g_rt->DrawTextW(valStr, static_cast<UINT32>(wcslen(valStr)), g_fmtSmall,
                    D2D1::RectF(it.rc.right + 10, it.rc.top + 2, 604.0f, it.rc.bottom), br);

                float midY = (it.rc.top + it.rc.bottom) * 0.5f;
                float fillX = it.rc.left + (it.rc.right - it.rc.left) * norm;
                setCol(0x2B3345);
                g_rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(it.rc.left, midY - 2.5f, it.rc.right, midY + 2.5f), 2.5f, 2.5f), br);
                setCol(0x38BDF8);
                g_rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(it.rc.left, midY - 2.5f, fillX, midY + 2.5f), 2.5f, 2.5f), br);
                D2D1_ELLIPSE thumb = D2D1::Ellipse(D2D1::Point2F(fillX, midY), foc || hov ? 7.0f : 5.5f, foc || hov ? 7.0f : 5.5f);
                setCol(0xF8FAFC);
                g_rt->FillEllipse(thumb, br);
            }
        }

        if (br) br->Release();
        if (g_rt->EndDraw() == D2DERR_RECREATE_TARGET)
        {
            g_rt->Release();
            g_rt = nullptr;
        }
    }

    void UpdateSliderFromX(const UiItem& it, float dipX)
    {
        float t = std::clamp((dipX - it.rc.left) / (it.rc.right - it.rc.left), 0.0f, 1.0f);
        if (it.kind == CtrlKind::SliderSpeed) g_speedPct.store(10 + static_cast<int>(std::lround(t * 290.0f)));
        else if (it.kind == CtrlKind::SliderSat) g_satBoostPct.store(100 + static_cast<int>(std::lround(t * 150.0f)));
        else if (it.kind == CtrlKind::SliderSens) g_beatSensPct.store(50 + static_cast<int>(std::lround(t * 200.0f)));
        else if (it.kind == CtrlKind::SliderRelease) g_beatRelPct.store(5 + static_cast<int>(std::lround(t * 55.0f)));
        else if (it.kind == CtrlKind::SliderMinBri) g_minBri.store(static_cast<int>(std::lround(t * 191.0f)));
        else if (it.kind == CtrlKind::SliderBri)
        {
            BacklightState next = g_manual;
            next.brightness = static_cast<uint8_t>(std::lround(t * 191.0f));
            ApplyManualState(next);
            return;
        }
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }

    void ActivateItem(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(g_items.size())) return;
        const auto& it = g_items[idx];
        if (it.kind == CtrlKind::Card)
        {
            g_effectIdx.store(it.index);
            if (it.index == 0 && g_running.load()) StopWorkerAndRestore();
            else if (g_running.load()) g_statusLine = std::wstring(L"Running: ") + EffectName(static_cast<EffectType>(it.index));
            RebuildLayout();
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        else if (it.kind == CtrlKind::Swatch)
        {
            const auto& p = kPresets[it.index];
            ApplyManualState({ p.r, p.g, p.b, g_manual.brightness });
        }
        else if (it.kind == CtrlKind::PickColor)
        {
            CHOOSECOLORW cc{};
            cc.lStructSize = sizeof(cc); cc.hwndOwner = g_hwnd;
            cc.rgbResult = RGB(g_manual.r, g_manual.g, g_manual.b);
            cc.lpCustColors = g_customColors; cc.Flags = CC_FULLOPEN | CC_RGBINIT;
            if (ChooseColorW(&cc))
            {
                ApplyManualState({ GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult), g_manual.brightness });
            }
        }
        else if (it.kind == CtrlKind::BtnToggle)
        {
            if (g_running.load()) StopWorkerAndRestore();
            else StartWorker();
            RebuildLayout();
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        else if (it.kind == CtrlKind::LightningStyle)
        {
            g_lightningStyle.store(it.index);
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        else if (it.kind == CtrlKind::BtnResetDefault)
        {
            ResetSelectedEffectDefaults();
            ApplyManualState(g_manual);
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        else if (it.kind == CtrlKind::BtnRestore)
        {
            if (g_running.load()) StopWorkerAndRestore();
            ApplyManualState(g_snapshot);
            RebuildLayout();
        }
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_CREATE:
        {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            int backdrop = 2; // DWMSBT_MAINWINDOW (Mica on Win11 22H2+)
            if (SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop))))
            {
                MARGINS m = { -1, -1, -1, -1 };
                DwmExtendFrameIntoClientArea(hwnd, &m);
                g_micaEnabled = true;
            }

            std::wstring status;
            if (g_dchu.Initialize(g_snapshot, status))
            {
                g_hardwareReady = true;
                g_manual = g_snapshot;
                g_livePreview = g_snapshot;
                g_dchu.ApplyState(g_manual);
                g_statusLine = status;
                if (g_effectIdx.load() > 0) StartWorker();
            }
            else
            {
                g_hardwareReady = false;
                g_statusLine = status;
            }
            RebuildLayout();
            return 0;
        }
        case WM_SIZE:
            if (g_rt) g_rt->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            return 0;
        case WM_DPICHANGED:
        {
            g_dpiScale = HIWORD(wParam) / 96.0f;
            if (g_rt) g_rt->SetDpi(96.0f * g_dpiScale, 96.0f * g_dpiScale);
            RECT* prc = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, prc->left, prc->top, prc->right - prc->left, prc->bottom - prc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Render();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_APP_PREVIEW:
        {
            g_livePreview = {
                static_cast<uint8_t>((lParam >> 24) & 0xFF),
                static_cast<uint8_t>((lParam >> 16) & 0xFF),
                static_cast<uint8_t>((lParam >> 8) & 0xFF),
                static_cast<uint8_t>(lParam & 0xFF)
            };
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE:
        {
            float x = GET_X_LPARAM(lParam) / g_dpiScale;
            float y = GET_Y_LPARAM(lParam) / g_dpiScale;
            if (g_dragSliderIdx >= 0 && g_dragSliderIdx < static_cast<int>(g_items.size()))
            {
                UpdateSliderFromX(g_items[g_dragSliderIdx], x);
                return 0;
            }
            int hit = -1;
            for (int i = 0; i < static_cast<int>(g_items.size()); ++i)
            {
                const auto& r = g_items[i].rc;
                if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) { hit = i; break; }
            }
            if (hit != g_hoverIdx) { g_hoverIdx = hit; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        }
        case WM_LBUTTONDOWN:
        {
            float x = GET_X_LPARAM(lParam) / g_dpiScale;
            float y = GET_Y_LPARAM(lParam) / g_dpiScale;
            for (int i = 0; i < static_cast<int>(g_items.size()); ++i)
            {
                const auto& it = g_items[i];
                if (x >= it.rc.left && x <= it.rc.right && y >= it.rc.top && y <= it.rc.bottom)
                {
                    g_focusIdx = i;
                    if (it.kind >= CtrlKind::SliderSpeed && it.kind <= CtrlKind::SliderRelease)
                    {
                        g_dragSliderIdx = i;
                        SetCapture(hwnd);
                        UpdateSliderFromX(it, x);
                    }
                    else
                    {
                        ActivateItem(i);
                    }
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_dragSliderIdx >= 0) { g_dragSliderIdx = -1; ReleaseCapture(); }
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_TAB && !g_items.empty())
            {
                int dir = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
                g_focusIdx = (g_focusIdx + dir + static_cast<int>(g_items.size())) % static_cast<int>(g_items.size());
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            else if ((wParam == VK_RETURN || wParam == VK_SPACE) && g_focusIdx >= 0)
            {
                ActivateItem(g_focusIdx);
            }
            else if ((wParam == VK_LEFT || wParam == VK_RIGHT) && g_focusIdx >= 0 && g_focusIdx < static_cast<int>(g_items.size()))
            {
                const auto& it = g_items[g_focusIdx];
                int step = (wParam == VK_RIGHT) ? 1 : -1;
                if (it.kind == CtrlKind::SliderBri) ApplyManualState({ g_manual.r, g_manual.g, g_manual.b, static_cast<uint8_t>(std::clamp(g_manual.brightness + step * 8, 0, 191)) });
                else if (it.kind == CtrlKind::SliderSpeed) { g_speedPct.store(std::clamp(g_speedPct.load() + step * 10, 10, 300)); InvalidateRect(hwnd, nullptr, FALSE); }
                else if (it.kind == CtrlKind::SliderMinBri) { g_minBri.store(std::clamp(g_minBri.load() + step * 8, 0, 191)); InvalidateRect(hwnd, nullptr, FALSE); }
                else if (it.kind == CtrlKind::SliderSat) { g_satBoostPct.store(std::clamp(g_satBoostPct.load() + step * 10, 100, 250)); InvalidateRect(hwnd, nullptr, FALSE); }
                else if (it.kind == CtrlKind::SliderSens) { g_beatSensPct.store(std::clamp(g_beatSensPct.load() + step * 10, 50, 250)); InvalidateRect(hwnd, nullptr, FALSE); }
                else if (it.kind == CtrlKind::SliderRelease) { g_beatRelPct.store(std::clamp(g_beatRelPct.load() + step * 5, 5, 60)); InvalidateRect(hwnd, nullptr, FALSE); }
            }
            return 0;
        case WM_CLOSE:
            StopWorkerAndRestore();
            if (g_hardwareReady) g_dchu.ApplyState(g_snapshot);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_dchu.Shutdown();
            if (g_rt) { g_rt->Release(); g_rt = nullptr; }
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    LRESULT CALLBACK BasicWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        static HWND bCombo = nullptr, bStyle = nullptr, bToggle = nullptr, bSwitch = nullptr;
        static HWND bBri = nullptr, bSpeed = nullptr, bMinBri = nullptr, bSat = nullptr, bSens = nullptr, bRel = nullptr, bStatus = nullptr;
        static HFONT bFont = nullptr;

        switch (msg)
        {
        case WM_CREATE:
        {
            bFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(bFont), TRUE);
                return c;
            };
            mk(L"STATIC", L"Acer AL15G-52 Backlight (Basic Win32 UI)", 0, 14, 10, 360, 20, 0);
            bCombo = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 14, 36, 180, 220, 1001);
            for (int i = 0; i < kNumEffects; ++i) SendMessageW(bCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(EffectName(static_cast<EffectType>(i))));
            SendMessageW(bCombo, CB_SETCURSEL, g_effectIdx.load(), 0);

            bStyle = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, 200, 36, 90, 120, 1002);
            for (int i = 0; i < 4; ++i) SendMessageW(bStyle, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(TimedEffectEngine::LightningStyleName(i)));
            SendMessageW(bStyle, CB_SETCURSEL, g_lightningStyle.load(), 0);

            bToggle = mk(L"BUTTON", L"Start Effect", BS_PUSHBUTTON, 14, 70, 96, 26, 1003);
            mk(L"BUTTON", L"Pick Color", BS_PUSHBUTTON, 114, 70, 80, 26, 1004);
            mk(L"BUTTON", L"Reset Default", BS_PUSHBUTTON, 198, 70, 96, 26, 1006);
            mk(L"BUTTON", L"Restore", BS_PUSHBUTTON, 298, 70, 78, 26, 1005);

            auto mkSl = [&](const wchar_t* lbl, int y, int minV, int maxV, int curV, int id) {
                mk(L"STATIC", lbl, 0, 14, y + 4, 96, 18, 0);
                HWND s = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS, 114, y, 262, 24, id);
                SendMessageW(s, TBM_SETRANGE, TRUE, MAKELPARAM(minV, maxV));
                SendMessageW(s, TBM_SETPOS, TRUE, curV);
                return s;
            };
            bBri = mkSl(L"Brightness", 106, 0, 191, g_manual.brightness, 1010);
            bSpeed = mkSl(L"Speed %", 134, 10, 300, g_speedPct.load(), 1011);
            bMinBri = mkSl(L"Min Bri", 162, 0, 191, g_minBri.load(), 1012);
            bSat = mkSl(L"Sat Boost %", 190, 100, 250, g_satBoostPct.load(), 1013);
            bSens = mkSl(L"Beat Sens %", 218, 50, 250, g_beatSensPct.load(), 1014);
            bRel = mkSl(L"Beat Rel %", 246, 5, 60, g_beatRelPct.load(), 1015);
            bStatus = mk(L"STATIC", L"Initializing...", 0, 14, 282, 362, 20, 0);

            std::wstring status;
            if (g_dchu.Initialize(g_snapshot, status))
            {
                g_hardwareReady = true;
                g_manual = g_snapshot;
                g_livePreview = g_snapshot;
                g_dchu.ApplyState(g_manual);
                SendMessageW(bBri, TBM_SETPOS, TRUE, g_manual.brightness);
                SetWindowTextW(bStatus, status.c_str());
                if (g_effectIdx.load() > 0) { StartWorker(); SetWindowTextW(bToggle, L"Stop Effect"); }
            }
            else
            {
                g_hardwareReady = false;
                SetWindowTextW(bStatus, status.c_str());
            }
            return 0;
        }
        case WM_COMMAND:
        {
            int id = LOWORD(wParam);
            if (id == 1001 && HIWORD(wParam) == CBN_SELCHANGE)
            {
                int sel = static_cast<int>(SendMessageW(bCombo, CB_GETCURSEL, 0, 0));
                g_effectIdx.store(sel);
                if (sel == 0 && g_running.load()) { StopWorkerAndRestore(); SetWindowTextW(bToggle, L"Start Effect"); }
            }
            else if (id == 1002 && HIWORD(wParam) == CBN_SELCHANGE)
            {
                g_lightningStyle.store(static_cast<int>(SendMessageW(bStyle, CB_GETCURSEL, 0, 0)));
            }
            else if (id == 1003)
            {
                if (g_running.load()) { StopWorkerAndRestore(); SetWindowTextW(bToggle, L"Start Effect"); }
                else { StartWorker(); if (g_running.load()) SetWindowTextW(bToggle, L"Stop Effect"); }
            }
            else if (id == 1004)
            {
                CHOOSECOLORW cc{}; cc.lStructSize = sizeof(cc); cc.hwndOwner = hwnd;
                cc.rgbResult = RGB(g_manual.r, g_manual.g, g_manual.b); cc.lpCustColors = g_customColors; cc.Flags = CC_FULLOPEN | CC_RGBINIT;
                if (ChooseColorW(&cc)) ApplyManualState({ GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult), g_manual.brightness });
            }
            else if (id == 1005)
            {
                if (g_running.load()) { StopWorkerAndRestore(); SetWindowTextW(bToggle, L"Start Effect"); }
                ApplyManualState(g_snapshot);
                SendMessageW(bBri, TBM_SETPOS, TRUE, g_manual.brightness);
            }
            else if (id == 1006)
            {
                ResetSelectedEffectDefaults();
                ApplyManualState(g_manual);
                SendMessageW(bStyle, CB_SETCURSEL, g_lightningStyle.load(), 0);
                SendMessageW(bBri, TBM_SETPOS, TRUE, g_manual.brightness);
                SendMessageW(bSpeed, TBM_SETPOS, TRUE, g_speedPct.load());
                SendMessageW(bMinBri, TBM_SETPOS, TRUE, g_minBri.load());
                SendMessageW(bSat, TBM_SETPOS, TRUE, g_satBoostPct.load());
                SendMessageW(bSens, TBM_SETPOS, TRUE, g_beatSensPct.load());
                SendMessageW(bRel, TBM_SETPOS, TRUE, g_beatRelPct.load());
            }
            return 0;
        }
        case WM_HSCROLL:
        {
            HWND s = reinterpret_cast<HWND>(lParam);
            int pos = static_cast<int>(SendMessageW(s, TBM_GETPOS, 0, 0));
            if (s == bBri) ApplyManualState({ g_manual.r, g_manual.g, g_manual.b, static_cast<uint8_t>(pos) });
            else if (s == bSpeed) g_speedPct.store(pos);
            else if (s == bMinBri) g_minBri.store(pos);
            else if (s == bSat) g_satBoostPct.store(pos);
            else if (s == bSens) g_beatSensPct.store(pos);
            else if (s == bRel) g_beatRelPct.store(pos);
            return 0;
        }
        case WM_CLOSE:
            StopWorkerAndRestore();
            if (g_hardwareReady) g_dchu.ApplyState(g_snapshot);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_dchu.Shutdown();
            if (bFont) DeleteObject(bFont);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int nShow)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (cmdLine && wcsstr(cmdLine, L"--effect ") != nullptr)
    {
        int idx = _wtoi(wcsstr(cmdLine, L"--effect ") + 9);
        if (idx >= 0 && idx < kNumEffects) g_effectIdx.store(idx);
    }

#ifdef UI_BASIC
    {
        INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES };
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.lpfnWndProc = BasicWndProc; wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = L"AcerBacklightBasicWnd";
        RegisterClassExW(&wc);
        g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Acer AL15G-52 Backlight (Basic)",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            CW_USEDEFAULT, CW_USEDEFAULT, 404, 348, nullptr, nullptr, hInst, nullptr);
        ShowWindow(g_hwnd, nShow);
        UpdateWindow(g_hwnd);
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        return static_cast<int>(msg.wParam);
    }
#else

    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2dFactory);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_dwFactory));
    g_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 18.0f, L"en-us", &g_fmtTitle);
    g_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &g_fmtBody);
    g_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-us", &g_fmtSmall);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"AcerBacklightD2DWnd";
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    g_dpiScale = dpi / 96.0f;
    int w = static_cast<int>(std::lround(636 * g_dpiScale));
    int h = static_cast<int>(std::lround(470 * g_dpiScale));

    g_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Acer AL15G-52 Backlight",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, w, h,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(g_hwnd, nShow);
    UpdateWindow(g_hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_fmtTitle) g_fmtTitle->Release();
    if (g_fmtBody) g_fmtBody->Release();
    if (g_fmtSmall) g_fmtSmall->Release();
    if (g_dwFactory) g_dwFactory->Release();
    if (g_d2dFactory) g_d2dFactory->Release();
    return static_cast<int>(msg.wParam);
#endif
}
