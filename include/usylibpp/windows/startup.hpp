#pragma once

#if defined(USYLIBPP_ENABLE_WINDOWS) && defined(USYLIBPP_ENABLE_WIL)

#include "../aliases.hpp" // IWYU pragma: export
#include "../strings.hpp"
#include "../util/startup_logic.hpp"

#include <windows.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace usylibpp::windows::startup {

inline constexpr const wchar_t* RUN_SUBKEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr const wchar_t* APPROVED_SUBKEY =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

/// True when `HKCU\...\CurrentVersion\Run\<value_name>` exists, points to `expected_exe`
/// on disk, and is not disabled under `Explorer\StartupApproved\Run`.
[[nodiscard]] inline bool is_enabled(const wchar_t* value_name, const std::filesystem::path& expected_exe) noexcept {
    if (value_name == nullptr || value_name[0] == L'\0' || expected_exe.empty()) return false;
    try {
        wil::unique_hkey key;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_SUBKEY, 0, KEY_READ, key.put()) != ERROR_SUCCESS) {
            return false;
        }
        std::array<wchar_t, MAX_PATH * 2> stack_buf; // NOLINT(cppcoreguidelines-pro-type-member-init)
        auto sz = static_cast<DWORD>(stack_buf.size() * sizeof(wchar_t));
        DWORD type = 0;
        LSTATUS st = RegQueryValueExW(key.get(), value_name, nullptr, &type,
                                      reinterpret_cast<LPBYTE>(stack_buf.data()), &sz);
        std::wstring dyn_buf;
        std::wstring_view raw;
        if (st == ERROR_MORE_DATA && (type == REG_SZ || type == REG_EXPAND_SZ) && sz >= sizeof(wchar_t)) {
            dyn_buf.resize((sz + sizeof(wchar_t) - 1) / sizeof(wchar_t));
            st = RegQueryValueExW(key.get(), value_name, nullptr, &type,
                                  reinterpret_cast<LPBYTE>(dyn_buf.data()), &sz);
            if (st == ERROR_SUCCESS) raw = std::wstring_view{dyn_buf.data(), sz / sizeof(wchar_t)};
        } else if (st == ERROR_SUCCESS) {
            raw = std::wstring_view{stack_buf.data(), sz / sizeof(wchar_t)};
        }
        key.reset();
        if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || raw.empty()) return false;

        std::wstring expanded;
        std::wstring_view cmd = raw;
        if (type == REG_EXPAND_SZ) {
            std::wstring nul_terminated;
            if (const size_t nul = raw.find(L'\0'); nul != std::wstring_view::npos) {
                nul_terminated.assign(raw.substr(0, nul));
            } else {
                nul_terminated.assign(raw);
            }
            const DWORD need = ExpandEnvironmentStringsW(nul_terminated.c_str(), nullptr, 0);
            if (need == 0) return false;
            expanded.resize(need);
            const DWORD written = ExpandEnvironmentStringsW(nul_terminated.c_str(), expanded.data(), need);
            if (written == 0 || written > need) return false;
            cmd = std::wstring_view{expanded.data(), written};
        }

        const util::StartupCommandCandidates cands = util::extract_startup_command_exe(cmd);
        if (cands.primary.empty()) return false;

        const auto matches_expected = [&](std::wstring_view candidate) -> bool {
            if (candidate.empty()) return false;
            std::error_code ec;
            const std::filesystem::path p{candidate};
            if (!std::filesystem::is_regular_file(p, ec) || ec) return false;
            return std::filesystem::equivalent(p, expected_exe, ec) && !ec;
        };
        if (!matches_expected(cands.primary) && !matches_expected(cands.fallback)) return false;

        wil::unique_hkey approved;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_SUBKEY, 0, KEY_READ, approved.put()) == ERROR_SUCCESS) {
            std::array<uint8_t, 32> stack_bin; // NOLINT(cppcoreguidelines-pro-type-member-init)
            auto bsz = static_cast<DWORD>(stack_bin.size());
            DWORD btype = 0;
            LSTATUS bst = RegQueryValueExW(approved.get(), value_name, nullptr, &btype,
                                           stack_bin.data(), &bsz);
            std::vector<uint8_t> dyn_bin;
            std::span<const uint8_t> bin;
            if (bst == ERROR_MORE_DATA && btype == REG_BINARY && bsz > 0) {
                dyn_bin.resize(bsz);
                bst = RegQueryValueExW(approved.get(), value_name, nullptr, &btype,
                                       dyn_bin.data(), &bsz);
                if (bst == ERROR_SUCCESS) {
                    bin = std::span<const uint8_t>{dyn_bin.data(), std::min<size_t>(bsz, dyn_bin.size())};
                }
            } else if (bst == ERROR_SUCCESS && btype == REG_BINARY && bsz > 0) {
                bin = std::span<const uint8_t>{stack_bin.data(), std::min<size_t>(bsz, stack_bin.size())};
            }
            if (bst == ERROR_SUCCESS && btype == REG_BINARY && !util::is_startup_approved_bytes(bin)) return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

/// Enables or disables `HKCU\...\CurrentVersion\Run\<value_name>` pointing to `exe_path`
/// (with optional trailing `args`, e.g. `L"--tray"`), and clears any `StartupApproved` override.
inline bool set_enabled(const wchar_t* value_name, const std::filesystem::path& exe_path,
                        bool enable, std::wstring_view args = {}) {
    if (value_name == nullptr || value_name[0] == L'\0') {
        SetLastError(ERROR_INVALID_PARAMETER);
        return false;
    }
    wil::unique_hkey key;
    LSTATUS st = RegCreateKeyExW(HKEY_CURRENT_USER, RUN_SUBKEY,
                                 0, nullptr, 0, KEY_SET_VALUE, nullptr, key.put(), nullptr);
    if (st != ERROR_SUCCESS) {
        SetLastError(static_cast<DWORD>(st));
        return false;
    }
    if (enable) {
        const std::wstring cmd = args.empty()
                                     ? strings::concat_wide(L"\"", exe_path, L"\"")
                                     : strings::concat_wide(L"\"", exe_path, L"\" ", args);
        st = RegSetValueExW(key.get(), value_name, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(key.get(), value_name);
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    key.reset();
    if (st != ERROR_SUCCESS) {
        SetLastError(static_cast<DWORD>(st));
        return false;
    }

    // Clear any Windows Task Manager / Settings StartupApproved override so enabling genuinely activates
    // the Run entry and disabling leaves no stale registry state behind.
    wil::unique_hkey approved;
    const LSTATUS open_st = RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_SUBKEY, 0, KEY_SET_VALUE, approved.put());
    if (open_st == ERROR_SUCCESS) {
        LSTATUS del_st = RegDeleteValueW(approved.get(), value_name);
        if (del_st == ERROR_FILE_NOT_FOUND) del_st = ERROR_SUCCESS;
        if (del_st != ERROR_SUCCESS) {
            SetLastError(static_cast<DWORD>(del_st));
            return false;
        }
    } else if (open_st != ERROR_FILE_NOT_FOUND) {
        SetLastError(static_cast<DWORD>(open_st));
        return false;
    }
    return true;
}

} // namespace usylibpp::windows::startup

#endif
