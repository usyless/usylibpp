#pragma once

#if defined(USYLIBPP_ENABLE_WINDOWS_HID) && defined(USYLIBPP_ENABLE_WINDOWS) && defined(USYLIBPP_ENABLE_WIL)

#include "../aliases.hpp" // IWYU pragma: export
#include "../strings.hpp"

#include <windows.h>
#include <setupapi.h>
#include <wil/resource.h>

extern "C" {
#include <hidsdi.h>
}

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace usylibpp::windows::hid {

inline constexpr size_t MAX_HID_PATH_CHARS = 320;
inline constexpr size_t MAX_HID_COLLECTIONS = 16;

struct HidCollectionInfo {
    strings::FixedWString<MAX_HID_PATH_CHARS> path;
    int interface_num = -1;
    int collection_num = -1;
    uint16_t usage_page = 0;
    uint16_t usage = 0;
    uint16_t feature_len = 0;
    uint16_t input_len = 0;
    uint16_t output_len = 0;

    [[nodiscard]] const wchar_t* c_str() const noexcept { return path.c_str(); }
    [[nodiscard]] std::wstring_view path_view() const noexcept { return path.view(); }
};

struct HidCollectionList {
    std::array<HidCollectionInfo, MAX_HID_COLLECTIONS> items{};
    size_t count = 0;

    [[nodiscard]] std::span<const HidCollectionInfo> span() const noexcept { return {items.data(), count}; }
    [[nodiscard]] std::span<HidCollectionInfo> span() noexcept { return {items.data(), count}; }
    [[nodiscard]] bool empty() const noexcept { return count == 0; }
};

namespace detail {

[[nodiscard]] inline strings::FixedWString<16> format_hex_id_tag(std::wstring_view prefix, uint16_t id) noexcept {
    static constexpr wchar_t HEX[] = L"0123456789abcdef";
    strings::FixedWString<16> out;
    out.assign(prefix);
    out.push_back(HEX[(id >> 12u) & 0xFu]);
    out.push_back(HEX[(id >> 8u) & 0xFu]);
    out.push_back(HEX[(id >> 4u) & 0xFu]);
    out.push_back(HEX[id & 0xFu]);
    return out;
}

} // namespace detail

[[nodiscard]] inline int parse_hex_tag(std::wstring_view path, std::wstring_view tag) noexcept {
    const size_t pos = strings::find_ascii_icase(path, tag);
    if (pos == std::wstring_view::npos) return -1;
    const size_t start = pos + tag.size();
    if (start + 2 > path.size()) return -1;
    unsigned int value = 0;
    for (size_t i = 0; i < 2; ++i) {
        const wchar_t c = strings::fold_ascii_lower(path[start + i]);
        unsigned int digit = 0;
        if (c >= L'0' && c <= L'9') {
            digit = static_cast<unsigned int>(c - L'0');
        } else if (c >= L'a' && c <= L'f') {
            digit = 10u + static_cast<unsigned int>(c - L'a');
        } else {
            return -1;
        }
        value = (value << 4u) | digit;
    }
    return static_cast<int>(value);
}

[[nodiscard]] inline wil::unique_hfile open_hid_handle(const wchar_t* path, bool writable) noexcept {
    std::array<DWORD, 3> access_modes{};
    size_t count = 0;
    if (writable) {
        access_modes[count++] = GENERIC_READ | GENERIC_WRITE;
        access_modes[count++] = GENERIC_WRITE;
    }
    access_modes[count++] = 0; // FILE_ANY_ACCESS fallback for OS-claimed mouse/kbd collections

    for (size_t i = 0; i < count; ++i) {
        wil::unique_hfile h{CreateFileW(
            path, access_modes[i], FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, 0, nullptr)};
        if (h) return h;
    }
    return {};
}

[[nodiscard]] inline bool inspect_hid_path(
    const wchar_t* path,
    uint16_t vid,
    uint16_t pid,
    HidCollectionInfo& info
) noexcept {
    const std::wstring_view view{path};
    if (view.size() >= MAX_HID_PATH_CHARS) return false;

    const wil::unique_hfile h = open_hid_handle(path, false);
    if (!h) return false;

    HIDD_ATTRIBUTES attrs{};
    attrs.Size = sizeof(attrs);
    if (!HidD_GetAttributes(h.get(), &attrs)) return false;
    if (attrs.VendorID != vid || attrs.ProductID != pid) return false;

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(h.get(), &preparsed) || preparsed == nullptr) return false;
    const auto free_pp = wil::scope_exit([preparsed] { HidD_FreePreparsedData(preparsed); });

    HIDP_CAPS caps{};
    if (HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) return false;

    info.path.assign(view);
    info.interface_num = parse_hex_tag(view, L"&mi_");
    info.collection_num = parse_hex_tag(view, L"&col");
    info.usage_page = caps.UsagePage;
    info.usage = caps.Usage;
    info.feature_len = caps.FeatureReportByteLength;
    info.input_len = caps.InputReportByteLength;
    info.output_len = caps.OutputReportByteLength;
    return true;
}

inline void enumerate_collections(uint16_t vid, uint16_t pid, HidCollectionList& out) {
    out.count = 0;
    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    const HDEVINFO raw_set = SetupDiGetClassDevsW(
        &hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (raw_set == INVALID_HANDLE_VALUE) return;

    const auto cleanup = wil::scope_exit([raw_set] { SetupDiDestroyDeviceInfoList(raw_set); });

    const auto vid_tag = detail::format_hex_id_tag(L"vid_", vid);
    const auto pid_tag = detail::format_hex_id_tag(L"pid_", pid);

    SP_DEVICE_INTERFACE_DATA if_data{};
    if_data.cbSize = sizeof(if_data);

    alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W) std::array<uint8_t, 1024> stack_buf; // NOLINT(cppcoreguidelines-pro-type-member-init)
    std::vector<uint8_t> heap_buf;

    for (DWORD idx = 0;
         out.count < MAX_HID_COLLECTIONS && SetupDiEnumDeviceInterfaces(raw_set, nullptr, &hid_guid, idx, &if_data);
         ++idx) {
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(raw_set, &if_data, nullptr, 0, &required, nullptr);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) {
            continue;
        }

        uint8_t* raw_buf = stack_buf.data();
        if (required > stack_buf.size()) {
            heap_buf.resize(required);
            raw_buf = heap_buf.data();
        }
        auto* detail_data = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(raw_buf);
        detail_data->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(raw_set, &if_data, detail_data, required, nullptr, nullptr)) {
            continue;
        }

        const size_t max_chars =
            (required - offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_W, DevicePath)) / sizeof(wchar_t);
        size_t path_len = 0;
        while (path_len < max_chars && detail_data->DevicePath[path_len] != L'\0') {
            ++path_len;
        }
        if (path_len == max_chars) continue;

        const std::wstring_view path{detail_data->DevicePath, path_len};
        if (!strings::contains_ascii_icase(path, vid_tag.view()) ||
            !strings::contains_ascii_icase(path, pid_tag.view())) {
            continue;
        }
        if (inspect_hid_path(detail_data->DevicePath, vid, pid, out.items[out.count])) {
            ++out.count;
        }
    }
}

} // namespace usylibpp::windows::hid

#endif
