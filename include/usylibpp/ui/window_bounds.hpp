#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

#if defined(_WIN32) && defined(USYLIBPP_ENABLE_UI)
#include <windows.h>
#endif

namespace usylibpp::ui {

/// Axis-aligned integer rectangle in virtual-screen physical pixels.
struct WindowRect {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;

    [[nodiscard]] constexpr int32_t width() const noexcept { return right - left; }
    [[nodiscard]] constexpr int32_t height() const noexcept { return bottom - top; }
    [[nodiscard]] constexpr bool empty() const noexcept { return right <= left || bottom <= top; }
    [[nodiscard]] constexpr bool operator==(const WindowRect&) const noexcept = default;
};

/// Parameters defining the draggable/grabbable strip at the top of a window (in physical pixels).
struct GrabbableSpec {
    /// Height of the top grabbable strip (e.g. title bar or draggable header) in pixels.
    int32_t grab_height = 40;
    /// Minimum horizontal overlap of the grab strip with a monitor's work area (pixels).
    int32_t min_grab_width = 160;
    /// Minimum vertical overlap of the grab strip with a monitor's work area (pixels).
    int32_t min_grab_height = 24;
    /// When true, require the entire window to fit within a monitor's work area.
    bool require_full_fit = false;
};

/// Scales DIP-based grabbable metrics into physical pixels for a given DPI (defaults to 96).
[[nodiscard]] inline GrabbableSpec scaled_grabbable_spec(
    uint32_t dpi,
    float grab_height_dip = 40.0f,
    float min_grab_width_dip = 160.0f,
    float min_grab_height_dip = 24.0f,
    bool require_full_fit = false) noexcept {
    const float s = static_cast<float>(dpi > 0u ? dpi : 96u) / 96.0f;
    return {
        .grab_height = std::max<int32_t>(1, static_cast<int32_t>(std::lround(grab_height_dip * s))),
        .min_grab_width = std::max<int32_t>(1, static_cast<int32_t>(std::lround(min_grab_width_dip * s))),
        .min_grab_height = std::max<int32_t>(1, static_cast<int32_t>(std::lround(min_grab_height_dip * s))),
        .require_full_fit = require_full_fit,
    };
}

/// Clamps `rc` so that its width/height do not exceed `work` and it lies completely inside `work`.
[[nodiscard]] constexpr WindowRect clamp_rect_to_work_area(WindowRect rc, WindowRect work) noexcept {
    if (work.empty()) return rc;
    const int32_t work_w = work.width();
    const int32_t work_h = work.height();
    const int32_t w = std::clamp<int32_t>(rc.width(), 1, work_w);
    const int32_t h = std::clamp<int32_t>(rc.height(), 1, work_h);
    const int32_t x = std::clamp<int32_t>(rc.left, work.left, work.right - w);
    const int32_t y = std::clamp<int32_t>(rc.top, work.top, work.bottom - h);
    return {.left = x, .top = y, .right = x + w, .bottom = y + h};
}

/// True when `rc`'s top grab strip has at least `min_grab_width x min_grab_height` visible
/// inside `work` (capped to the window's own dimensions and grab strip height), or when
/// `require_full_fit` is true and `rc` lies completely inside `work`.
[[nodiscard]] constexpr bool rect_is_grabbable_in(WindowRect rc, WindowRect work, GrabbableSpec spec = {}) noexcept {
    if (rc.empty() || work.empty()) return false;
    if (spec.require_full_fit) {
        return rc.left >= work.left && rc.top >= work.top && rc.right <= work.right && rc.bottom <= work.bottom;
    }
    const int32_t grab_h = std::clamp<int32_t>(spec.grab_height, 1, rc.height());
    const int32_t grab_bottom = rc.top + grab_h;
    const int32_t req_w = std::clamp<int32_t>(spec.min_grab_width, 1, std::min<int32_t>(rc.width(), work.width()));
    const int32_t req_h = std::clamp<int32_t>(spec.min_grab_height, 1, std::min<int32_t>(grab_h, work.height()));

    const int32_t ov_l = std::max<int32_t>(rc.left, work.left);
    const int32_t ov_r = std::min<int32_t>(rc.right, work.right);
    const int32_t ov_t = std::max<int32_t>(rc.top, work.top);
    const int32_t ov_b = std::min<int32_t>(grab_bottom, work.bottom);
    return (ov_r - ov_l) >= req_w && (ov_b - ov_t) >= req_h;
}

/// Returns `rc` unchanged if it is already grabbable (or fits, when `require_full_fit`) on any
/// monitor in `monitors_work`. Otherwise clamps `rc` cleanly into `fallback_work`.
[[nodiscard]] constexpr WindowRect ensure_rect_on_screen(
    WindowRect rc,
    std::span<const WindowRect> monitors_work,
    WindowRect fallback_work,
    GrabbableSpec spec = {}) noexcept {
    if (rc.empty()) return rc;
    for (const WindowRect& work : monitors_work) {
        if (rect_is_grabbable_in(rc, work, spec)) return rc;
    }
    if (!fallback_work.empty() && rect_is_grabbable_in(rc, fallback_work, spec)) {
        return rc;
    }
    return clamp_rect_to_work_area(rc, fallback_work);
}

#if defined(_WIN32) && defined(USYLIBPP_ENABLE_UI)
/// Moves and/or shrinks `hwnd` into the nearest monitor's work area if its top grab strip is
/// no longer grabbable on any active monitor (or if `require_full_fit` is true and it extends
/// outside the nearest monitor's work area). Skips minimized or maximized windows.
/// Returns true if the window's position or size was adjusted.
inline bool ensure_window_on_screen(
    HWND hwnd,
    float grab_height_dip = 40.0f,
    float min_grab_width_dip = 160.0f,
    float min_grab_height_dip = 24.0f,
    bool require_full_fit = false) noexcept {
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd) || IsZoomed(hwnd)) return false;

    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    const WindowRect cur{.left = wr.left, .top = wr.top, .right = wr.right, .bottom = wr.bottom};
    if (cur.empty()) return false;

    struct MonitorList {
        std::array<WindowRect, 16> rects{};
        size_t count = 0;
    } mons{};

    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hmon, HDC, LPRECT, LPARAM lp) noexcept -> BOOL {
            auto* list = reinterpret_cast<MonitorList*>(lp);
            if (list->count >= list->rects.size()) return FALSE;
            MONITORINFO mi{.cbSize = sizeof(mi)};
            if (GetMonitorInfoW(hmon, &mi)) {
                list->rects[list->count++] = {
                    .left = mi.rcWork.left,
                    .top = mi.rcWork.top,
                    .right = mi.rcWork.right,
                    .bottom = mi.rcWork.bottom,
                };
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&mons));

    HMONITOR nearest = MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST);
    if (!nearest) nearest = MonitorFromPoint(POINT{.x = 0, .y = 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO nearest_mi{.cbSize = sizeof(nearest_mi)};
    if (!nearest || !GetMonitorInfoW(nearest, &nearest_mi)) return false;

    const WindowRect fallback{
        .left = nearest_mi.rcWork.left,
        .top = nearest_mi.rcWork.top,
        .right = nearest_mi.rcWork.right,
        .bottom = nearest_mi.rcWork.bottom,
    };

    const UINT dpi = GetDpiForWindow(hwnd);
    const GrabbableSpec spec =
        scaled_grabbable_spec(dpi, grab_height_dip, min_grab_width_dip, min_grab_height_dip, require_full_fit);
    const WindowRect next =
        ensure_rect_on_screen(cur, std::span<const WindowRect>{mons.rects.data(), mons.count}, fallback, spec);
    if (next == cur) return false;

    SetWindowPos(hwnd, nullptr, next.left, next.top, next.width(), next.height(), SWP_NOZORDER | SWP_NOACTIVATE);
    return true;
}
#endif

} // namespace usylibpp::ui
