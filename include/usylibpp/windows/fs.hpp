#pragma once

#ifdef USYLIBPP_ENABLE_WIL
#include "../aliases.hpp" // IWYU pragma: export

#include "../windows.hpp"
#include "../strings.hpp"
#include "../types.hpp"
#include <windows.h>
#include <wil/resource.h>
#include <string>
#include <functional>

namespace usylibpp::windows::fs {
struct FindDataWrapper {
    WIN32_FIND_DATAW data{};
    bool cancelled{false};

    [[nodiscard]] auto date_modified() const noexcept {
        return wil::filetime::to_int64(data.ftLastWriteTime);
    }

    [[nodiscard]] auto creation_time() const noexcept {
        return wil::filetime::to_int64(data.ftCreationTime);
    }

    [[nodiscard]] auto access_time() const noexcept {
        return wil::filetime::to_int64(data.ftLastAccessTime);
    }

    [[nodiscard]] uint64_t file_size() const noexcept {
        return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    }

    [[nodiscard]] const wchar_t* filename() const noexcept {
        return data.cFileName;
    }

    [[nodiscard]] std::optional<std::string> filename_utf8() const {
        return to_utf8(filename());
    }

    [[nodiscard]] std::string filename_utf8_or_default() const {
        return to_utf8_or_default(filename());
    }

    [[nodiscard]] std::wstring_view filename_view() const noexcept {
        return data.cFileName;
    }

    void cancel_walk_directory() noexcept {
        cancelled = true;
    }
};

using wstring_arg = const std::wstring&;
using data_arg = FindDataWrapper&;

template <
    typename F1 = types::noop_t,
    typename F2 = types::noop_t,
    typename F3 = types::noop_t
>
requires (std::invocable<F1&, wstring_arg, data_arg> && 
          std::invocable<F2&, wstring_arg, data_arg> && 
          std::invocable<F3&, wstring_arg, data_arg>)
struct Callbacks {
    F1 on_file{};
    F2 on_directory{};
    F3 on_other{};
};

template <typename>
struct is_callbacks : std::false_type {};

template <typename F1, typename F2, typename F3>
struct is_callbacks<Callbacks<F1, F2, F3>> : std::true_type {};

template <typename T>
concept CallbacksType = is_callbacks<std::remove_cvref_t<T>>::value;

struct WalkOpts {
    bool recursive = false;
    bool trailing_slash_on_parent = false;
};

/**
 * Return false from on_directory to not recurse into it if using recursive
 * Otherwise returning false from any method stops iterating
 * Call cancel_walk_directory on the data to completely cancel the walk even if recursed
 */
template <WalkOpts opts = {}, CallbacksType CB>
inline void _walk_directory(std::wstring&& root, CB&& cb, FindDataWrapper& wrapper) {
    if (!root.ends_with(L'\\')) root.push_back(L'\\');

    root.push_back(L'*');

    auto& data = wrapper.data;
    const wil::unique_hfind hFind{
        FindFirstFileExW(
            root.c_str(), // check if this needs to be preserved or copied
            FindExInfoBasic,
            &data,
            FindExSearchNameMatch,
            nullptr,
            FIND_FIRST_EX_LARGE_FETCH
        )
    };

    if (!hFind) return;

    root.pop_back();
    if constexpr (!opts.trailing_slash_on_parent) {
        root.pop_back();
    }
    const HANDLE hFind_ptr = static_cast<HANDLE>(hFind.get());

    do {
        // Skip "." and ".."
        const auto* filename = data.cFileName;
        if (filename[0] == L'.' &&
            (filename[1] == L'\0' ||
             (filename[1] == L'.' && filename[2] == L'\0')))
            continue;

        const DWORD attr = data.dwFileAttributes;
        
        #pragma push_macro("USYLIBPP_FS_DISPATCH")
        #undef USYLIBPP_FS_DISPATCH
        #define USYLIBPP_FS_DISPATCH(func) \
        if constexpr (!std::is_same_v<decltype(std::declval<CB>().func), types::noop_t>) { \
            if constexpr (std::is_convertible_v<std::invoke_result_t<decltype((std::declval<CB>().func)), wstring_arg, data_arg>, bool>) { \
                if (!std::invoke(cb.func, root, wrapper)) break; \
            } else { \
                std::invoke(cb.func, root, wrapper); \
            } \
        }

        if (attr & FILE_ATTRIBUTE_DEVICE || attr & FILE_ATTRIBUTE_OFFLINE || attr & FILE_ATTRIBUTE_VIRTUAL) continue;
        else if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
            USYLIBPP_FS_DISPATCH(on_other)
        } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            if constexpr (opts.recursive) {
                bool descend = true;

                if constexpr (!std::is_same_v<decltype(std::declval<CB>().on_directory), types::noop_t>) {
                    if constexpr (std::is_convertible_v<std::invoke_result_t<decltype((std::declval<CB>().on_directory)), wstring_arg, data_arg>, bool>) {
                        descend = std::invoke(cb.on_directory, root, wrapper);
                    } else {
                        std::invoke(cb.on_directory, root, wrapper);
                    }
                }

                if (descend && !wrapper.cancelled) {
                    std::wstring child = opts.trailing_slash_on_parent
                        ? strings::concat_strings(root, filename)
                        : strings::concat_strings(root, L"\\", filename);

                    _walk_directory<opts>(std::move(child), cb, wrapper);
                }
            } else {
                USYLIBPP_FS_DISPATCH(on_directory)
            }
        } else {
            USYLIBPP_FS_DISPATCH(on_file)
        }

        #pragma pop_macro("USYLIBPP_FS_DISPATCH")

    } while (!wrapper.cancelled && FindNextFileW(hFind_ptr, &data));
}

/**
 * Return false from on_directory to not recurse into it if using recursive
 */
template <WalkOpts opts = {}, CallbacksType CB, types::wchar_t_compatible T>
inline void walk_directory(T&& _root, CB&& cb) {
    FindDataWrapper wrapper{};
    std::wstring root{wchar_t_from_compatible(std::forward<T>(_root))};
    if (!root.empty())
        _walk_directory<opts>(std::move(root), std::forward<CB>(cb), wrapper);
}

inline bool write_file_bytes(const wchar_t* path, std::string_view data) noexcept {
    if (path == nullptr) return false;
    const wil::unique_hfile h{CreateFileW(
        path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!h) return false;
    size_t written_total = 0;
    while (written_total < data.size()) {
        const size_t remaining = data.size() - written_total;
        const auto chunk = static_cast<DWORD>(remaining > 0x7FFF'FFFFu ? 0x7FFF'FFFFu : remaining);
        DWORD wrote = 0;
        if (!WriteFile(h.get(), data.data() + written_total, chunk, &wrote, nullptr) || wrote == 0) {
            return false;
        }
        written_total += wrote;
    }
    return true;
}

inline bool write_file_bytes_atomic(const std::filesystem::path& path, std::string_view data) {
    strings::FixedWString<512> tmp_stack;
    std::wstring tmp_heap;
    const auto pid = strings::to_fixed_wstr(GetCurrentProcessId());
    const auto tid = strings::to_fixed_wstr(GetCurrentThreadId());
    const std::wstring_view pview = path.native();
    const wchar_t* tmp_ptr = nullptr;
    if (pview.size() + 5 + pid.size() + 1 + tid.size() <= strings::FixedWString<512>::capacity()) {
        tmp_stack.assign(pview, L".tmp.", pid, L'.', tid);
        tmp_ptr = tmp_stack.c_str();
    } else {
        tmp_heap = strings::concat_wide(pview, L".tmp.", pid, L'.', tid);
        tmp_ptr = tmp_heap.c_str();
    }

    if (!write_file_bytes(tmp_ptr, data)) {
        const DWORD err = GetLastError();
        DeleteFileW(tmp_ptr);
        SetLastError(err);
        return false;
    }
    DWORD err = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (MoveFileExW(tmp_ptr, path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
            return true;
        }
        err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION && err != ERROR_ACCESS_DENIED) {
            break;
        }
        Sleep(15);
    }
    DeleteFileW(tmp_ptr);
    SetLastError(err);
    return false;
}
}
#endif