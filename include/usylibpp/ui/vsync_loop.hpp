#pragma once

#include <windows.h>
#include <dwmapi.h>

#include <array>
#include <cstddef>
#include <memory>
#include <type_traits>

namespace usylibpp::ui {

namespace detail {

template <typename T>
[[nodiscard]] constexpr auto* unwrap_vsync_window(T& w) noexcept {
    if constexpr (std::is_pointer_v<std::remove_cvref_t<T>>) {
        return w;
    } else if constexpr (requires { w.get(); }) {
        return w.get();
    } else {
        return std::addressof(w);
    }
}

} // namespace detail

/// Wakes a `run_vsync_message_loop` blocked in `GetMessageW` without invalidating the window.
inline void wake_vsync_loop(HWND hwnd) noexcept {
    if (hwnd) (void)PostMessageW(hwnd, WM_NULL, 0, 0);
}

/// Presents one VSync-loop frame for a window and validates its update region.
/// `render_fn(bool use_vsync)` should return true when a swapchain Present occurred.
/// When `use_vsync` is true and no Present occurred (e.g. dirty-rect skip), calls `DwmFlush()`
/// while `wants_fn()` remains true so the loop still paces cleanly to display VSync.
template <typename WantsFn, typename RenderFn>
void present_vsync_window(HWND hwnd, bool use_vsync, WantsFn&& wants_fn, RenderFn&& render_fn) {
    if (!wants_fn()) return;
    const bool presented = render_fn(use_vsync);
    if (hwnd) ValidateRect(hwnd, nullptr);
    if (use_vsync && !presented && wants_fn()) {
        (void)DwmFlush();
    }
}

/// Steps all active VSync-animated windows for one display refresh.
/// Each window (passed by reference, raw pointer, or smart pointer) must provide:
///   - `bool wants_vsync_frame() const noexcept`
///   - `void present_vsync_frame(bool use_vsync)`
/// When multiple windows are active simultaneously, earlier windows present immediately
/// (flip-model, tear-free) and the last active window paces the entire group on a single VSync.
template <typename... Windows>
void step_vsync_windows(Windows&... windows) {
    constexpr size_t N = sizeof...(Windows);
    if constexpr (N == 0) {
        return;
    } else {
        std::array<bool, N> active{};
        size_t idx = 0;
        size_t last_active = N;
        (([&] {
            auto* const ptr = detail::unwrap_vsync_window(windows);
            const bool want = (ptr != nullptr) && ptr->wants_vsync_frame();
            active[idx] = want;
            if (want) last_active = idx;
            ++idx;
        }()), ...);
        if (last_active == N) return;
        idx = 0;
        (([&] {
            if (active[idx]) {
                auto* const ptr = detail::unwrap_vsync_window(windows);
                if (ptr != nullptr) ptr->present_vsync_frame(idx == last_active);
            }
            ++idx;
        }()), ...);
    }
}

/// Runs the Win32 main message loop with multi-window VSync animation pacing.
/// When no window wants a VSync frame, blocks in `GetMessageW` (zero CPU).
/// When one or more windows want a VSync frame, drains all queued input/timer messages via
/// `PeekMessageW` first (preventing contention between video/animations and scrolling in other
/// windows) and then steps all active windows on a single VSync via `step_vsync_windows`.
template <typename... Windows>
int run_vsync_message_loop(Windows&... windows) {
    const auto any_wants = [&]() noexcept -> bool {
        return (([&]() noexcept {
            auto* const ptr = detail::unwrap_vsync_window(windows);
            return (ptr != nullptr) && ptr->wants_vsync_frame();
        }()) || ...);
    };

    MSG msg{};
    for (;;) {
        if (any_wants()) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            step_vsync_windows(windows...);
        } else {
            const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) return (r == 0) ? static_cast<int>(msg.wParam) : 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

} // namespace usylibpp::ui
