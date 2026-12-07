#pragma once

#ifdef USYLIBPP_ENABLE_WINDOWS

#include "../aliases.hpp" // IWYU pragma: export

#include <windows.h>

#include <string>
#include <string_view>

namespace usylibpp::windows::cli {

namespace detail {

inline std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                            out.data(), needed, nullptr, nullptr);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

inline bool write_utf8_handle(HANDLE h, std::wstring_view text) noexcept {
    if (text.empty()) return true;
    try {
        const std::string utf8 = wide_to_utf8(text);
        const char* ptr = utf8.data();
        size_t remaining = utf8.size();
        while (remaining > 0) {
            const DWORD chunk = remaining > 65536u ? 65536u : static_cast<DWORD>(remaining);
            DWORD written = 0;
            if (!WriteFile(h, ptr, chunk, &written, nullptr) || written == 0) {
                return false;
            }
            ptr += written;
            remaining -= written;
        }
        return true;
    } catch (...) {
        return false;
    }
}

inline bool write_console_handle(HANDLE h, std::wstring_view text, bool ensure_fresh_line) noexcept {
    if (text.empty()) return true;
    if (ensure_fresh_line) {
        CONSOLE_SCREEN_BUFFER_INFO csbi{};
        if (GetConsoleScreenBufferInfo(h, &csbi) && csbi.dwCursorPosition.X > 0) {
            DWORD nl_written = 0;
            (void)WriteConsoleW(h, L"\r\n", 2, &nl_written, nullptr);
        }
    }
    const wchar_t* ptr = text.data();
    size_t remaining = text.size();
    while (remaining > 0) {
        const DWORD chunk = remaining > 32768u ? 32768u : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteConsoleW(h, ptr, chunk, &written, nullptr)) {
            return write_utf8_handle(h, std::wstring_view{ptr, remaining});
        }
        if (written == 0) return false;
        ptr += written;
        remaining -= written;
    }
    return true;
}

inline bool write_to_std_handle(HANDLE h, std::wstring_view text, bool attached_parent) noexcept {
    if (h == nullptr || h == INVALID_HANDLE_VALUE) return false;
    const DWORD ft = GetFileType(h);
    if (ft == FILE_TYPE_CHAR) {
        return write_console_handle(h, text, attached_parent);
    }
    if (ft == FILE_TYPE_PIPE || ft == FILE_TYPE_DISK) {
        return write_utf8_handle(h, text);
    }
    return false;
}

} // namespace detail

/// Writes CLI text (e.g. `--help`, `--version`, or argument errors) from either a console
/// or GUI (`/SUBSYSTEM:WINDOWS`) executable.
///
/// 1. Uses an already-connected stdout/stderr handle (console, pipe, or file redirection).
/// 2. Otherwise attaches to the parent process's console (`AttachConsole(ATTACH_PARENT_PROCESS)`).
/// 3. If no console is available and `fallback_title` is non-empty, displays a `MessageBoxW`.
///
/// Returns true if written to a console/pipe/file, false if no console was available.
inline bool write_output(std::wstring_view text, bool is_error = false, const wchar_t* fallback_title = nullptr) noexcept {
    const DWORD std_id = is_error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    if (detail::write_to_std_handle(GetStdHandle(std_id), text, false)) {
        return true;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        const bool ok = detail::write_to_std_handle(GetStdHandle(std_id), text, true);
        FreeConsole();
        if (ok) return true;
    }
    if (fallback_title != nullptr && fallback_title[0] != L'\0') {
        try {
            const std::wstring owned{text};
            MessageBoxW(nullptr, owned.c_str(), fallback_title,
                        MB_OK | (is_error ? MB_ICONERROR : MB_ICONINFORMATION));
        } catch (...) {
        }
    }
    return false;
}

} // namespace usylibpp::windows::cli

#endif
