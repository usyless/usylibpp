#pragma once

#ifdef USYLIBPP_ENABLE_WINDOWS

#include "../aliases.hpp" // IWYU pragma: export
#include "../strings.hpp"

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace usylibpp::windows::input {

[[nodiscard]] inline bool is_extended_vk(uint32_t vk) noexcept {
    switch (vk) {
        case VK_RMENU:
        case VK_RCONTROL:
        case VK_INSERT:
        case VK_DELETE:
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_UP:
        case VK_DOWN:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_NUMLOCK:
        case VK_CANCEL:
        case VK_SNAPSHOT:
        case VK_DIVIDE:
        case VK_LWIN:
        case VK_RWIN:
        case VK_APPS:
        case VK_MEDIA_NEXT_TRACK:
        case VK_MEDIA_PREV_TRACK:
        case VK_MEDIA_STOP:
        case VK_MEDIA_PLAY_PAUSE:
        case VK_VOLUME_MUTE:
        case VK_VOLUME_DOWN:
        case VK_VOLUME_UP:
        case VK_BROWSER_BACK:
        case VK_BROWSER_FORWARD:
            return true;
        default:
            return false;
    }
}

inline void append_key_input(std::span<INPUT> inputs, size_t& count, uint16_t vk, bool down) noexcept {
    if (count >= inputs.size()) return;
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    DWORD flags = down ? 0 : KEYEVENTF_KEYUP;
    if (is_extended_vk(vk)) flags |= KEYEVENTF_EXTENDEDKEY;
    in.ki.dwFlags = flags;
    inputs[count++] = in;
}

inline void append_mouse_input(std::span<INPUT> inputs, size_t& count,
                               DWORD flags, DWORD mouse_data = 0) noexcept {
    if (count >= inputs.size()) return;
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flags;
    in.mi.mouseData = mouse_data;
    inputs[count++] = in;
}

[[nodiscard]] inline strings::FixedWString<96> format_vk_label(uint32_t mods, uint32_t vk) noexcept {
    if (vk == 0) return strings::FixedWString<96>{L"(None)"};
    strings::FixedWString<96> t;
    if ((mods & MOD_CONTROL) != 0) t.append(L"Ctrl+");
    if ((mods & MOD_ALT) != 0) t.append(L"Alt+");
    if ((mods & MOD_SHIFT) != 0) t.append(L"Shift+");
    if ((mods & MOD_WIN) != 0) t.append(L"Win+");

    const auto named_key = [](uint32_t code) noexcept -> std::wstring_view {
        switch (code) {
            case VK_SPACE: return L"Space";
            case VK_RETURN: return L"Enter";
            case VK_TAB: return L"Tab";
            case VK_BACK: return L"Backspace";
            case VK_ESCAPE: return L"Esc";
            case VK_DELETE: return L"Delete";
            case VK_INSERT: return L"Insert";
            case VK_HOME: return L"Home";
            case VK_END: return L"End";
            case VK_PRIOR: return L"Page Up";
            case VK_NEXT: return L"Page Down";
            case VK_UP: return L"Up";
            case VK_DOWN: return L"Down";
            case VK_LEFT: return L"Left";
            case VK_RIGHT: return L"Right";
            case VK_MEDIA_PLAY_PAUSE: return L"Play/Pause";
            case VK_MEDIA_NEXT_TRACK: return L"Next Track";
            case VK_MEDIA_PREV_TRACK: return L"Prev Track";
            case VK_MEDIA_STOP: return L"Stop Media";
            case VK_VOLUME_UP: return L"Volume Up";
            case VK_VOLUME_DOWN: return L"Volume Down";
            case VK_VOLUME_MUTE: return L"Mute";
            case VK_BROWSER_BACK: return L"Browser Back";
            case VK_BROWSER_FORWARD: return L"Browser Forward";
            default: return {};
        }
    };
    if (const std::wstring_view name = named_key(vk); !name.empty()) {
        t.append(name);
        return t;
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        t.append(L'F', strings::to_fixed_wstr(vk - VK_F1 + 1));
        return t;
    }

    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (vk == VK_DIVIDE || vk == VK_RCONTROL || vk == VK_RMENU || vk == VK_NUMLOCK ||
        vk == VK_APPS || vk == VK_SNAPSHOT) {
        scan |= KF_EXTENDED;
    }
    std::array<wchar_t, 64> buf{};
    const uint32_t lparam_bits = static_cast<uint32_t>(scan) << 16u;
    const int n = GetKeyNameTextW(static_cast<LONG>(lparam_bits), buf.data(), static_cast<int>(buf.size()));
    if (n > 0) {
        t.append(std::wstring_view{buf.data(), static_cast<size_t>(n)});
        return t;
    }
    t.append(L"VK_", strings::to_fixed_wstr(vk));
    return t;
}

} // namespace usylibpp::windows::input

#endif
