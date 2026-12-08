#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace usylibpp::ui {

/// True if an EXIF orientation tag (1..8) swaps image width and height (90/270-degree rotation).
[[nodiscard]] constexpr bool exif_orientation_swaps_dims(uint16_t orientation) noexcept {
    return orientation >= 5u && orientation <= 8u;
}

/// Applies an EXIF orientation (2 = FlipH, 3 = Rot180, 4 = FlipV) in-place on a tightly packed
/// `w * h` pixel buffer of `Bpp` bytes per pixel (zero extra allocation). No-op for orientation 1 or unknown.
template <size_t Bpp>
inline void apply_exif_orientation_inplace(uint8_t* pixels, uint32_t w, uint32_t h, uint16_t orientation) noexcept {
    if (!pixels || w == 0u || h == 0u) return;
    const size_t row_bytes = static_cast<size_t>(w) * Bpp;
    auto swap_px = [](uint8_t* a, uint8_t* b) noexcept {
        std::array<uint8_t, Bpp> tmp; // NOLINT(cppcoreguidelines-pro-type-member-init)
        std::memcpy(tmp.data(), a, Bpp);
        std::memcpy(a, b, Bpp);
        std::memcpy(b, tmp.data(), Bpp);
    };
    switch (orientation) {
        case 2u: { // Flip horizontal
            for (uint32_t y = 0; y < h; ++y) {
                uint8_t* const row = pixels + (static_cast<size_t>(y) * row_bytes);
                for (uint32_t x = 0; x < w / 2u; ++x) {
                    swap_px(row + (static_cast<size_t>(x) * Bpp), row + (static_cast<size_t>(w - 1u - x) * Bpp));
                }
            }
            break;
        }
        case 3u: { // Rotate 180
            const size_t total = static_cast<size_t>(w) * h;
            for (size_t i = 0; i < total / 2u; ++i) {
                swap_px(pixels + (i * Bpp), pixels + ((total - 1u - i) * Bpp));
            }
            break;
        }
        case 4u: { // Flip vertical
            for (uint32_t y = 0; y < h / 2u; ++y) {
                uint8_t* const top = pixels + (static_cast<size_t>(y) * row_bytes);
                uint8_t* const bot = pixels + (static_cast<size_t>(h - 1u - y) * row_bytes);
                std::swap_ranges(top, top + row_bytes, bot);
            }
            break;
        }
        default:
            break;
    }
}

/// Applies a dimension-swapping EXIF orientation (5 = Transpose, 6 = Rot90CW, 7 = Transverse, 8 = Rot270CW)
/// from tightly packed `src` (`src_w x src_h`) into `dst` (output dimensions `src_h x src_w`) with row stride `dst_stride`.
/// Uses 32x32 cache-blocked tiling so large images stay in L1 cache.
template <size_t Bpp>
inline void apply_exif_orientation_transpose(const uint8_t* src, uint32_t src_w, uint32_t src_h,
                                             uint8_t* dst, size_t dst_stride, uint16_t orientation) noexcept {
    if (!src || !dst || src_w == 0u || src_h == 0u) return;
    const size_t src_stride = static_cast<size_t>(src_w) * Bpp;
    constexpr uint32_t TILE = 32u;
    const auto run = [&]<typename CoordFn>(CoordFn&& coord) noexcept {
        for (uint32_t by = 0; by < src_h; by += TILE) {
            const uint32_t y_end = std::min(by + TILE, src_h);
            for (uint32_t bx = 0; bx < src_w; bx += TILE) {
                const uint32_t x_end = std::min(bx + TILE, src_w);
                for (uint32_t y = by; y < y_end; ++y) {
                    const uint8_t* const srow = src + (static_cast<size_t>(y) * src_stride);
                    for (uint32_t x = bx; x < x_end; ++x) {
                        const auto [dx, dy] = coord(x, y);
                        std::memcpy(dst + (static_cast<size_t>(dy) * dst_stride) + (static_cast<size_t>(dx) * Bpp),
                                    srow + (static_cast<size_t>(x) * Bpp), Bpp);
                    }
                }
            }
        }
    };
    switch (orientation) {
        case 5u: run([](uint32_t x, uint32_t y) noexcept { return std::pair{y, x}; }); break;                                   // Transpose (Rot90 + FlipH)
        case 6u: run([src_h](uint32_t x, uint32_t y) noexcept { return std::pair{src_h - 1u - y, x}; }); break;                 // Rotate 90 CW
        case 7u: run([src_w, src_h](uint32_t x, uint32_t y) noexcept { return std::pair{src_h - 1u - y, src_w - 1u - x}; }); break; // Transverse (Rot270 + FlipH)
        case 8u: run([src_w](uint32_t x, uint32_t y) noexcept { return std::pair{y, src_w - 1u - x}; }); break;                 // Rotate 270 CW
        default: break;
    }
}

/// Maps an oriented crop rectangle `[ox, ox + cw) x [oy, oy + ch)` within oriented dimensions `ow x oh`
/// back to the corresponding rectangle `[x, x + w) x [y, y + h)` in the unoriented source image.
struct SourceCropRect {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t w = 0;
    uint32_t h = 0;
};

[[nodiscard]] constexpr SourceCropRect exif_oriented_crop_to_source(uint32_t ow, uint32_t oh,
                                                                    uint32_t ox, uint32_t oy,
                                                                    uint32_t cw, uint32_t ch,
                                                                    uint16_t orientation) noexcept {
    switch (orientation) {
        case 2u: return {.x = ow - ox - cw, .y = oy, .w = cw, .h = ch};
        case 3u: return {.x = ow - ox - cw, .y = oh - oy - ch, .w = cw, .h = ch};
        case 4u: return {.x = ox, .y = oh - oy - ch, .w = cw, .h = ch};
        case 5u: return {.x = oy, .y = ox, .w = ch, .h = cw};
        case 6u: return {.x = oy, .y = ow - ox - cw, .w = ch, .h = cw};
        case 7u: return {.x = oh - oy - ch, .y = ow - ox - cw, .w = ch, .h = cw};
        case 8u: return {.x = oh - oy - ch, .y = ox, .w = ch, .h = cw};
        default: return {.x = ox, .y = oy, .w = cw, .h = ch};
    }
}

} // namespace usylibpp::ui
