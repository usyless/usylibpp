#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wtsapi32.h>
#include <cwchar>
#endif

namespace usylibpp::ui {

/// Converts a display refresh rate in Hz into a `SetTimer` period in milliseconds.
/// Clamps to `[min_ms, max_ms]` and caps effective polling rate at `max_hz`.
[[nodiscard]] constexpr uint32_t refresh_interval_ms_from_hz(uint32_t hz, uint32_t max_hz = 240u,
                                                             uint32_t min_ms = 4u, uint32_t max_ms = 33u) noexcept {
    const uint32_t clamped_hz = std::clamp(hz == 0u ? 60u : hz, 30u, std::max(30u, max_hz));
    const uint32_t period_ms = (1000u + (clamped_hz / 2u)) / clamped_hz;
    return std::clamp(period_ms, min_ms, max_ms);
}

#if defined(_WIN32)

/// `GUID_CONSOLE_DISPLAY_STATE` (`{6FE69556-704A-47A0-8F24-C28D936FDA47}`) defined inline so callers do not
/// need `initguid.h`. Reports 0 = display off, 1 = display on, 2 = display dimmed.
inline constexpr GUID kGuidConsoleDisplayState = {
    .Data1 = 0x6fe69556u,
    .Data2 = 0x704au,
    .Data3 = 0x47a0u,
    .Data4 = {0x8fu, 0x24u, 0xc2u, 0x8du, 0x93u, 0x6fu, 0xdau, 0x47u},
};

/// Queries the current refresh rate (Hz) of `hmon` via `EnumDisplaySettingsW`, defaulting to 60 Hz on failure.
[[nodiscard]] inline uint32_t monitor_refresh_hz(HMONITOR hmon) noexcept {
    if (!hmon) return 60u;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi)) return 60u;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1u) {
        return std::clamp<uint32_t>(dm.dmDisplayFrequency, 30u, 1000u);
    }
    return 60u;
}

/// Queries the refresh rate (Hz) of the monitor currently containing `hwnd` (or primary monitor if `hwnd` is null).
[[nodiscard]] inline uint32_t window_refresh_hz(HWND hwnd) noexcept {
    HMONITOR mon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (!mon) mon = MonitorFromPoint(POINT{.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY);
    return monitor_refresh_hz(mon);
}

/// Returns a refresh-rate-adapted `SetTimer` period (in ms) for `hwnd`.
[[nodiscard]] inline UINT refresh_timer_interval_ms(HWND hwnd, uint32_t max_hz = 240u,
                                                    uint32_t min_ms = 4u, uint32_t max_ms = 33u) noexcept {
    return static_cast<UINT>(refresh_interval_ms_from_hz(window_refresh_hz(hwnd), max_hz, min_ms, max_ms));
}

/// True when Windows "Animation effects" (`SPI_GETCLIENTAREAANIMATION`) are enabled.
[[nodiscard]] inline bool system_animations_enabled() noexcept {
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        return enabled != FALSE;
    }
    return true;
}

/// True when Windows High Contrast mode (`SPI_GETHIGHCONTRAST`) is active.
[[nodiscard]] inline bool system_high_contrast() noexcept {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0u;
    }
    return false;
}

/// Reads the Windows Accessibility "Text size" multiplier (`HKCU\Software\Microsoft\Accessibility\TextScaleFactor`),
/// normalized to `[1.0f, 2.25f]` (defaults to `1.0f` when unset).
[[nodiscard]] inline float system_text_scale() noexcept {
    DWORD pct = 100u;
    DWORD cb = sizeof(pct);
    const LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Accessibility",
        L"TextScaleFactor",
        RRF_RT_REG_DWORD,
        nullptr,
        &pct,
        &cb);
    if (st != ERROR_SUCCESS || pct < 100u) return 1.0f;
    return std::clamp(static_cast<float>(pct) / 100.0f, 1.0f, 2.25f);
}

/// Snapshot of runtime Windows accessibility / UI preferences.
struct SystemUiPrefs {
    bool animations_enabled = true;
    bool high_contrast = false;
    float text_scale = 1.0f;

    [[nodiscard]] bool operator==(const SystemUiPrefs&) const noexcept = default;

    [[nodiscard]] static SystemUiPrefs query() noexcept {
        return {
            .animations_enabled = system_animations_enabled(),
            .high_contrast = system_high_contrast(),
            .text_scale = system_text_scale(),
        };
    }
};

// `WM_SETTINGCHANGE` classifiers ------------------------------------------------------------------------

[[nodiscard]] inline bool is_workarea_change(WPARAM wp) noexcept {
    return wp == SPI_SETWORKAREA;
}

[[nodiscard]] inline bool is_animation_setting_change(WPARAM wp) noexcept {
    return wp == 0u || wp == SPI_SETCLIENTAREAANIMATION;
}

[[nodiscard]] inline bool is_caret_blink_change(WPARAM wp, LPARAM lp = 0) noexcept {
    if (wp == SPI_SETCARETWIDTH) return true;
    if (wp != 0u) return false;
    if (lp == 0) return true;
    const auto* name = reinterpret_cast<const wchar_t*>(lp);
    return _wcsicmp(name, L"Control Panel\\Desktop") == 0 || _wcsicmp(name, L"Windows") == 0;
}

[[nodiscard]] inline bool is_high_contrast_change(WPARAM wp) noexcept {
    return wp == 0u || wp == SPI_SETHIGHCONTRAST;
}

[[nodiscard]] inline bool is_immersive_color_change(LPARAM lp) noexcept {
    return lp == 0 || _wcsicmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0;
}

[[nodiscard]] inline bool is_text_scale_change(WPARAM wp, LPARAM lp) noexcept {
    if (wp == 0u && lp == 0) return true;
    if (lp != 0) {
        const auto* name = reinterpret_cast<const wchar_t*>(lp);
        if (_wcsicmp(name, L"ImmersiveColorSet") == 0 ||
            _wcsicmp(name, L"Software\\Microsoft\\Accessibility") == 0 ||
            _wcsicmp(name, L"Policy") == 0) {
            return true;
        }
    }
    return false;
}

// `WM_POWERBROADCAST` & `WM_WTSSESSION_CHANGE` helpers --------------------------------------------------

/// Parses `WM_POWERBROADCAST` for `GUID_CONSOLE_DISPLAY_STATE`.
/// Returns `false` when the console display turns off, `true` when on/dimmed, or `std::nullopt` for other events.
[[nodiscard]] inline std::optional<bool> parse_display_state_powerbroadcast(WPARAM wp, LPARAM lp) noexcept {
    if (wp != PBT_POWERSETTINGCHANGE || lp == 0) return std::nullopt;
    const auto* pbs = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
    if (!IsEqualGUID(pbs->PowerSetting, kGuidConsoleDisplayState)) return std::nullopt;
    if (pbs->DataLength < sizeof(DWORD)) return std::nullopt;
    const DWORD state = *reinterpret_cast<const DWORD*>(pbs->Data);
    return state != 0u; // 0 = off, 1 = on, 2 = dimmed
}

[[nodiscard]] constexpr bool is_session_lock_or_disconnect(WPARAM wp) noexcept {
    return wp == WTS_SESSION_LOCK || wp == WTS_CONSOLE_DISCONNECT || wp == WTS_REMOTE_DISCONNECT;
}

[[nodiscard]] constexpr bool is_session_unlock_or_connect(WPARAM wp) noexcept {
    return wp == WTS_SESSION_UNLOCK || wp == WTS_CONSOLE_CONNECT || wp == WTS_REMOTE_CONNECT;
}

/// RAII registration for `WM_WTSSESSION_CHANGE` (session lock/unlock/RDP) and `GUID_CONSOLE_DISPLAY_STATE`
/// (`WM_POWERBROADCAST` display on/off) on a target `HWND`.
class SessionPowerGuard {
public:
    SessionPowerGuard() = default;
    SessionPowerGuard(const SessionPowerGuard&) = delete;
    SessionPowerGuard& operator=(const SessionPowerGuard&) = delete;
    SessionPowerGuard(SessionPowerGuard&& other) noexcept
        : hwnd_{other.hwnd_}, wts_registered_{other.wts_registered_}, display_notify_{other.display_notify_} {
        other.hwnd_ = nullptr;
        other.wts_registered_ = false;
        other.display_notify_ = nullptr;
    }
    SessionPowerGuard& operator=(SessionPowerGuard&& other) noexcept {
        if (this != &other) {
            detach();
            hwnd_ = other.hwnd_;
            wts_registered_ = other.wts_registered_;
            display_notify_ = other.display_notify_;
            other.hwnd_ = nullptr;
            other.wts_registered_ = false;
            other.display_notify_ = nullptr;
        }
        return *this;
    }
    ~SessionPowerGuard() { detach(); }

    void attach(HWND hwnd) noexcept {
        detach();
        if (!hwnd) return;
        hwnd_ = hwnd;
        wts_registered_ = WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION) != FALSE;
        display_notify_ = RegisterPowerSettingNotification(hwnd_, &kGuidConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
    }

    void detach() noexcept {
        if (display_notify_) {
            (void)UnregisterPowerSettingNotification(display_notify_);
            display_notify_ = nullptr;
        }
        if (wts_registered_ && hwnd_) {
            (void)WTSUnRegisterSessionNotification(hwnd_);
            wts_registered_ = false;
        }
        hwnd_ = nullptr;
    }

    [[nodiscard]] bool attached() const noexcept { return hwnd_ != nullptr; }

private:
    HWND hwnd_ = nullptr;
    bool wts_registered_ = false;
    HPOWERNOTIFY display_notify_ = nullptr;
};

#endif // _WIN32

} // namespace usylibpp::ui
