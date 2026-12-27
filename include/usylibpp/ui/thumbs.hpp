#pragma once

#include "gfx.hpp"
#include "image_orientation.hpp"

#include <usylibpp/util/byte_buffer.hpp>
#include <usylibpp/windows.hpp>

#include <shobjidl.h>
#include <wil/resource.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <functional>
#include <limits>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace usylibpp::ui {

/// A decoded 32bpp BGRA raster.
struct Raster {
    UINT w = 0;
    UINT h = 0;
    ByteBuffer pixels;
};

/// Decodes the first frame of an image with WIC, upright (EXIF orientation applied) and scaled down to fit
/// `max_px` on its longer side (0 = native size). `max_pixels` caps total output pixels (0 = 512M / 2 GiB).
/// Any thread with COM initialised.
inline std::optional<Raster> decode_image(const std::wstring& path, UINT max_px, bool premultiplied,
                                          IWICImagingFactory* shared_wic = nullptr, uint64_t max_pixels = 0,
                                          ByteBuffer* scratch = nullptr,
                                          ByteBufferPool* buffer_pool = nullptr) {
    constexpr uint64_t MAX_DECODE_PIXELS = 1ull << 29u; // 2 GiB at 4 bytes/pixel
    const uint64_t pixel_limit = (max_pixels > 0 && max_pixels < MAX_DECODE_PIXELS) ? max_pixels : MAX_DECODE_PIXELS;
    wil::com_ptr<IWICImagingFactory> owned_wic;
    IWICImagingFactory* wic = shared_wic;
    if (!wic) {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&owned_wic)))) return std::nullopt;
        wic = owned_wic.get();
    }
    wil::com_ptr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return std::nullopt;
    wil::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return std::nullopt;
    UINT w = 0;
    UINT h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h) return std::nullopt;
    if (max_px == 0 && static_cast<uint64_t>(w) * h > pixel_limit) return std::nullopt;

    USHORT orientation = 1;
    wil::com_ptr<IWICMetadataQueryReader> meta;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&meta))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(meta->GetMetadataByName(L"System.Photo.Orientation", &v)) && v.vt == VT_UI2) orientation = v.uiVal;
        PropVariantClear(&v);
    }
    wil::com_ptr<IWICBitmapSource> src = frame;
    const UINT longest = std::max(w, h);
    if (max_px && longest > max_px) {
        const double s = static_cast<double>(max_px) / longest;
        const UINT sw = std::max(1u, static_cast<UINT>(std::lround(w * s)));
        const UINT shh = std::max(1u, static_cast<UINT>(std::lround(h * s)));
        wil::com_ptr<IWICBitmapScaler> scaler;
        if (FAILED(wic->CreateBitmapScaler(&scaler))) return std::nullopt;
        if (FAILED(scaler->Initialize(src.get(), sw, shh, WICBitmapInterpolationModeHighQualityCubic))) {
            // Some pixel formats (CMYK, indexed, HDR, etc.) cannot be scaled directly without converting first.
            wil::com_ptr<IWICFormatConverter> pre;
            if (FAILED(wic->CreateFormatConverter(&pre)) ||
                FAILED(pre->Initialize(src.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
                FAILED(scaler->Initialize(pre.get(), sw, shh, WICBitmapInterpolationModeHighQualityCubic))) {
                return std::nullopt;
            }
        }
        src = scaler;
    }
    // Convert and materialize pixels BEFORE applying EXIF orientation: chaining IWICBitmapFlipRotator
    // directly onto an uncached decoder/scaler causes WIC to re-decode the source per column strip on 90/270 rotations.
    wil::com_ptr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return std::nullopt;
    const WICPixelFormatGUID fmt = premultiplied ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat32bppBGRA;
    if (FAILED(conv->Initialize(src.get(), fmt, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return std::nullopt;
    UINT raw_w = 0;
    UINT raw_h = 0;
    if (FAILED(conv->GetSize(&raw_w, &raw_h)) || !raw_w || !raw_h) return std::nullopt;
    const uint64_t total_pixels = static_cast<uint64_t>(raw_w) * raw_h;
    if (total_pixels > pixel_limit || raw_w > (std::numeric_limits<UINT>::max() / 4u) ||
        total_pixels > (std::numeric_limits<UINT>::max() / 4u)) {
        return std::nullopt;
    }
    const size_t stride = static_cast<size_t>(raw_w) * 4u;
    const size_t byte_size = static_cast<size_t>(total_pixels) * 4u;
    Raster r;
    if (exif_orientation_swaps_dims(orientation)) {
        ByteBuffer local_scratch;
        if (!scratch && buffer_pool) {
            local_scratch = buffer_pool->acquire(byte_size);
        }
        ByteBuffer& decode_buf = scratch ? *scratch : local_scratch;
        if (decode_buf.size() != byte_size) {
            decode_buf.resize_for_overwrite(byte_size);
        }
        if (FAILED(conv->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(byte_size), decode_buf.data()))) return std::nullopt;
        r.w = raw_h;
        r.h = raw_w;
        r.pixels = buffer_pool ? buffer_pool->acquire(byte_size) : ByteBuffer(byte_size);
        apply_exif_orientation_transpose<4>(decode_buf.data(), raw_w, raw_h, r.pixels.data(), static_cast<size_t>(r.w) * 4u, orientation);
    } else {
        r.w = raw_w;
        r.h = raw_h;
        r.pixels = buffer_pool ? buffer_pool->acquire(byte_size) : ByteBuffer(byte_size);
        if (FAILED(conv->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(byte_size), r.pixels.data()))) return std::nullopt;
        if (orientation >= 2u && orientation <= 4u) {
            apply_exif_orientation_inplace<4>(r.pixels.data(), r.w, r.h, orientation);
        }
    }
    return r;
}

/// Shell thumbnails (Windows thumbnail cache / extractors) decoded on worker threads.
/// Device bitmaps are created on the UI thread and dropped when the graphics device changes.
class Thumbs {
public:
    /// Optional custom decoder hook (e.g. for SVG rasterization).
    /// Return true if this decoder claims `path` (even if decoding failed); populate `out` with premultiplied 32bpp BGRA on success.
    /// Return false to fall through to the default WIC / Shell decoder.
    using CustomDecoder = std::function<bool(const std::wstring& path, UINT px, Raster& out)>;

    /// `full` decodes the image itself (WIC) at up to `px` before falling back to the shell thumbnail: used for previews.
    explicit Thumbs(size_t max_bitmaps = 240, bool full = false, size_t max_failed = 0)
        : max_bitmaps_{max_bitmaps},
          max_failed_{max_failed > 0 ? max_failed : std::max<size_t>(max_bitmaps * 4u, 512u)},
          full_{full} {}
    Thumbs(const Thumbs&) = delete;
    Thumbs& operator=(const Thumbs&) = delete;
    Thumbs(Thumbs&&) = delete;
    Thumbs& operator=(Thumbs&&) = delete;
    ~Thumbs() { stop(); }

    /// Sets an optional custom decoder callback. Must be called before `start()`.
    void set_custom_decoder(CustomDecoder decoder) {
        custom_decoder_ = std::move(decoder);
    }

    /// Sets an optional shared `ByteBufferPool` used for large preview decode allocations.
    void set_buffer_pool(const std::shared_ptr<ByteBufferPool>& pool) {
        const std::scoped_lock lk{m_};
        buffer_pool_ = pool;
    }

    void start(HWND notify, UINT msg, unsigned threads = 3) {
        {
            const std::scoped_lock lk{m_};
            if (!stopping_ && !workers_.empty() && notify_ == notify && msg_ == msg && workers_.size() == threads) {
                return;
            }
        }
        if (!workers_.empty()) stop();
        {
            const std::scoped_lock lk{m_};
            notify_ = notify;
            msg_ = msg;
            stopping_ = false;
        }
        for (unsigned i = 0; i < threads; ++i) workers_.emplace_back([this](const std::stop_token& st) { worker(st); });
    }

    void stop() noexcept {
        {
            const std::scoped_lock lk{m_};
            stopping_ = true;
            notify_ = nullptr;
        }
        cv_.notify_all();
        workers_.clear();
    }

    /// Newest requests are served first; the queue is bounded so scrolled-past cards are dropped.
    void request(uint64_t id, const std::wstring& path, UINT px) {
        if (px == 0) return;
        if (failed_.contains(id)) return;
        if (const auto it = bitmaps_.find(id); it != bitmaps_.end() && it->second.px >= px) return;
        {
            const std::scoped_lock lk{m_};
            if (stopping_) return;
            if (!pending_.insert(id).second) {
                // If already queued (e.g. from an earlier neighbour prefetch), promote it to the front
                // so it is decoded immediately and cannot be evicted from the back of the queue.
                if (const auto qit = std::ranges::find(queue_, id, &Req::id); qit != queue_.end()) {
                    Req existing = std::move(*qit);
                    queue_.erase(qit);
                    if (px > existing.px) existing.px = px;
                    existing.path = path;
                    queue_.push_front(std::move(existing));
                }
                return;
            }
            queue_.push_front({.id = id, .path = path, .px = px, .gen = clear_gen_});
            while (queue_.size() > (full_ ? 6u : 64u)) {
                pending_.erase(queue_.back().id);
                queue_.pop_back();
            }
        }
        cv_.notify_one();
    }

    [[nodiscard]] bool is_pending(uint64_t id) const {
        const std::scoped_lock lk{m_};
        return pending_.contains(id);
    }

    [[nodiscard]] bool has_done() const noexcept {
        return has_done_.load(std::memory_order_acquire);
    }

    ID2D1Bitmap1* get(uint64_t id, UINT* out_px = nullptr) {
        const auto it = bitmaps_.find(id);
        if (it == bitmaps_.end()) return nullptr;
        lru_.splice(lru_.begin(), lru_, it->second.lru);
        if (out_px) *out_px = it->second.px;
        return it->second.bmp.get();
    }

    [[nodiscard]] bool failed(uint64_t id) const { return failed_.contains(id); }
    [[nodiscard]] size_t failed_count() const noexcept { return failed_.size(); }

    /// UI thread: seeds the GPU bitmap cache directly with an already-uploaded bitmap (e.g. promoted
    /// from an in-memory live capture), avoiding redundant disk read + decode + upload.
    void seed(uint64_t id, wil::com_ptr<ID2D1Bitmap1> bmp, UINT px) {
        if (!bmp || px == 0u) return;
        erase_failed(id);
        if (const auto existing = bitmaps_.find(id); existing != bitmaps_.end()) {
            if (px >= existing->second.px) {
                existing->second.bmp = std::move(bmp);
                existing->second.px = px;
            }
            lru_.splice(lru_.begin(), lru_, existing->second.lru);
        } else {
            lru_.push_front(id);
            bitmaps_[id] = {.bmp = std::move(bmp), .lru = lru_.begin(), .px = px};
            while (bitmaps_.size() > max_bitmaps_) {
                bitmaps_.erase(lru_.back());
                lru_.pop_back();
            }
        }
    }

    /// UI thread: turn finished decodes into device bitmaps.
    bool process(ID2D1DeviceContext* dc) {
        if (!dc) return false;
        done_scratch_.clear();
        {
            const std::scoped_lock lk{m_};
            done_scratch_.swap(done_);
            has_done_.store(false, std::memory_order_release);
        }
        for (auto& d : done_scratch_) {
            if (d.pixels.empty() || d.w == 0 || d.h == 0 || d.w > 16384u || d.h > 16384u ||
                d.pixels.size() < static_cast<size_t>(d.w) * d.h * 4u) {
                record_failed(d.id);
                continue;
            }
            wil::com_ptr<ID2D1Bitmap1> bmp;
            const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            const HRESULT hr = dc->CreateBitmap(D2D1::SizeU(d.w, d.h), d.pixels.data(), d.w * 4u, &props, &bmp);
            if (FAILED(hr)) {
                if (hr != D2DERR_RECREATE_TARGET && hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET) {
                    record_failed(d.id);
                }
                continue;
            }
            if (const auto existing = bitmaps_.find(d.id); existing != bitmaps_.end()) {
                if (d.px >= existing->second.px) {
                    existing->second.bmp = std::move(bmp);
                    existing->second.px = d.px;
                }
                lru_.splice(lru_.begin(), lru_, existing->second.lru);
            } else {
                lru_.push_front(d.id);
                bitmaps_[d.id] = {.bmp = std::move(bmp), .lru = lru_.begin(), .px = d.px};
                while (bitmaps_.size() > max_bitmaps_) {
                    bitmaps_.erase(lru_.back());
                    lru_.pop_back();
                }
            }
        }
        const bool any = !done_scratch_.empty();
        done_scratch_.clear();
        return any;
    }

    /// Device lost / recreated: every bitmap belongs to the old device.
    void reset_gpu() noexcept {
        bitmaps_.clear();
        lru_.clear();
    }

    void evict(uint64_t id) {
        erase_failed(id);
        if (const auto it = bitmaps_.find(id); it != bitmaps_.end()) {
            lru_.erase(it->second.lru);
            bitmaps_.erase(it);
        }
    }

    /// Drops every bitmap, queued request and failure, releasing container bucket arrays and deque blocks.
    void clear() {
        std::unordered_set<uint64_t> drop_pending;
        std::deque<Req> drop_queue;
        std::vector<Done> drop_done;
        {
            const std::scoped_lock lk{m_};
            ++clear_gen_;
            drop_pending.swap(pending_);
            drop_queue.swap(queue_);
            drop_done.swap(done_);
            has_done_.store(false, std::memory_order_release);
        }
        decltype(done_scratch_){}.swap(done_scratch_);
        decltype(bitmaps_){}.swap(bitmaps_);
        lru_.clear();
        clear_failed();
    }

    void clear_failed() {
        decltype(failed_){}.swap(failed_);
        failed_lru_.clear();
    }

private:
    size_t max_bitmaps_;
    size_t max_failed_;
    bool full_;
    CustomDecoder custom_decoder_;

    void record_failed(uint64_t id) {
        if (max_failed_ == 0u) return;
        if (const auto it = failed_.find(id); it != failed_.end()) {
            failed_lru_.splice(failed_lru_.begin(), failed_lru_, it->second);
            return;
        }
        failed_lru_.push_front(id);
        failed_[id] = failed_lru_.begin();
        while (failed_.size() > max_failed_) {
            failed_.erase(failed_lru_.back());
            failed_lru_.pop_back();
        }
    }

    void erase_failed(uint64_t id) noexcept {
        if (const auto it = failed_.find(id); it != failed_.end()) {
            failed_lru_.erase(it->second);
            failed_.erase(it);
        }
    }

    struct Req {
        uint64_t id = 0;
        std::wstring path;
        UINT px = 0;
        uint64_t gen = 0;
    };
    struct Done {
        uint64_t id = 0;
        UINT w = 0;
        UINT h = 0;
        UINT px = 0;
        ByteBuffer pixels;
    };
    struct Entry {
        wil::com_ptr<ID2D1Bitmap1> bmp;
        std::list<uint64_t>::iterator lru;
        UINT px = 0;
    };

    void worker(const std::stop_token& st) {
        // IShellItemImageFactory thumbnail providers expect an STA apartment; WIC full decode works in MTA.
        const DWORD com_flags = (full_ ? static_cast<DWORD>(COINIT_MULTITHREADED) : static_cast<DWORD>(COINIT_APARTMENTTHREADED)) |
                                static_cast<DWORD>(COINIT_DISABLE_OLE1DDE);
        const usylibpp::windows::COMWrapper<false> com{com_flags};
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        wil::com_ptr<IWICImagingFactory> wic;
        ByteBuffer decode_scratch;
        if (full_) {
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
                wic.reset();
            }
        }
        while (!st.stop_requested()) {
            Req r;
            std::shared_ptr<ByteBufferPool> pool;
            {
                std::unique_lock lk{m_};
                while (!stopping_ && !st.stop_requested() && queue_.empty()) {
                    if (decode_scratch.capacity() > 0u) {
                        if (!cv_.wait_for(lk, std::chrono::seconds{15}, [&] { return stopping_ || st.stop_requested() || !queue_.empty(); })) {
                            lk.unlock();
                            decode_scratch.reset();
                            lk.lock();
                        }
                    } else {
                        cv_.wait(lk, [&] { return stopping_ || st.stop_requested() || !queue_.empty(); });
                    }
                }
                if (stopping_ || st.stop_requested()) return;
                r = std::move(queue_.front());
                queue_.pop_front();
                pool = buffer_pool_.lock();
            }
            Done d{.id = r.id};
            d.px = r.px;
            bool handled = false;
            if (custom_decoder_) {
                Raster custom;
                if (custom_decoder_(r.path, r.px, custom)) {
                    d.w = custom.w;
                    d.h = custom.h;
                    d.pixels = std::move(custom.pixels);
                    handled = true;
                }
            }
            if (!handled) {
                if (full_) {
                    (void)load_full(r, d, wic.get(), pool ? nullptr : &decode_scratch, pool.get());
                    if (decode_scratch.capacity() > (32u << 20u)) {
                        decode_scratch.reset();
                    }
                } else {
                    load(r, d);
                }
            }
            HWND notify_hwnd = nullptr;
            UINT notify_msg = 0;
            {
                const std::scoped_lock lk{m_};
                if (!stopping_ && r.gen == clear_gen_) {
                    pending_.erase(r.id);
                    done_.push_back(std::move(d));
                    has_done_.store(true, std::memory_order_release);
                    notify_hwnd = notify_;
                    notify_msg = msg_;
                }
            }
            if (notify_hwnd && notify_msg) PostMessageW(notify_hwnd, notify_msg, 0, 0);
        }
    }

    static bool load_full(const Req& r, Done& d, IWICImagingFactory* wic, ByteBuffer* scratch = nullptr,
                          ByteBufferPool* pool = nullptr) {
        auto img = decode_image(r.path, r.px, true, wic, 0, scratch, pool);
        if (!img) return false;
        d.w = img->w;
        d.h = img->h;
        d.pixels = std::move(img->pixels);
        return true;
    }

    static void load(const Req& r, Done& d) {
        wil::com_ptr<IShellItemImageFactory> factory;
        if (FAILED(SHCreateItemFromParsingName(r.path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return;
        HBITMAP raw = nullptr;
        if (FAILED(factory->GetImage(SIZE{static_cast<LONG>(r.px), static_cast<LONG>(r.px)},
                                     SIIGBF_RESIZETOFIT, &raw)) || !raw) return;
        const wil::unique_hbitmap bmp{raw};

        BITMAP info{};
        if (!GetObjectW(bmp.get(), sizeof(info), &info) ||
            info.bmWidth <= 0 || info.bmHeight == 0 || info.bmHeight == std::numeric_limits<LONG>::min()) {
            return;
        }
        const UINT w = static_cast<UINT>(info.bmWidth);
        const UINT h = info.bmHeight < 0 ? static_cast<UINT>(-info.bmHeight) : static_cast<UINT>(info.bmHeight);
        if (w > 16384u || h > 16384u || static_cast<uint64_t>(w) * h > (64ull << 20u)) return;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = static_cast<LONG>(w);
        bi.bmiHeader.biHeight = -static_cast<LONG>(h);
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        const wil::unique_hdc_window screen{GetDC(nullptr)};
        if (!screen) return;
        d.pixels.resize_for_overwrite(static_cast<size_t>(w) * h * 4);
        if (GetDIBits(screen.get(), bmp.get(), 0, h, d.pixels.data(), &bi, DIB_RGB_COLORS) != static_cast<int>(h)) {
            d.pixels.clear();
            return;
        }
        // Thumbnails of opaque formats come back with alpha = 0; extractor output with alpha is premultiplied
        bool any_alpha = false;
        for (size_t i = 3; i < d.pixels.size(); i += 4) {
            if (d.pixels[i]) {
                any_alpha = true;
                break;
            }
        }
        if (!any_alpha) {
            for (size_t i = 3; i < d.pixels.size(); i += 4) d.pixels[i] = 255;
        }
        // Defense-in-depth: if a shell thumbnail extractor ignored SIIGBF_RESIZETOFIT and returned an
        // oversized bitmap, downsample on the worker thread so the GPU thumbnail cache never bloats.
        const UINT longest = std::max(w, h);
        if (longest > r.px * 2u) {
            const double scale = static_cast<double>(r.px) / static_cast<double>(longest);
            const UINT dw = std::max<UINT>(1u, static_cast<UINT>(std::lround(static_cast<double>(w) * scale)));
            const UINT dh = std::max<UINT>(1u, static_cast<UINT>(std::lround(static_cast<double>(h) * scale)));
            ByteBuffer scaled(static_cast<size_t>(dw) * dh * 4u);
            const float sx_ratio = static_cast<float>(w) / static_cast<float>(dw);
            const float sy_ratio = static_cast<float>(h) / static_cast<float>(dh);
            const UINT max_x = w - 1u;
            const UINT max_y = h - 1u;
            const uint8_t* src_base = d.pixels.data();
            const size_t src_pitch = static_cast<size_t>(w) * 4u;
            const size_t dst_pitch = static_cast<size_t>(dw) * 4u;
            for (UINT y = 0; y < dh; ++y) {
                const float fy = std::max(0.0f, ((static_cast<float>(y) + 0.5f) * sy_ratio) - 0.5f);
                const UINT y0 = std::min(static_cast<UINT>(fy), max_y);
                const UINT y1 = std::min(y0 + 1u, max_y);
                const float wy = fy - static_cast<float>(y0);
                const float wy0 = 1.0f - wy;
                const uint8_t* row0 = src_base + (static_cast<size_t>(y0) * src_pitch);
                const uint8_t* row1 = src_base + (static_cast<size_t>(y1) * src_pitch);
                uint8_t* out_row = scaled.data() + (static_cast<size_t>(y) * dst_pitch);
                for (UINT x = 0; x < dw; ++x) {
                    const float fx = std::max(0.0f, ((static_cast<float>(x) + 0.5f) * sx_ratio) - 0.5f);
                    const UINT x0 = std::min(static_cast<UINT>(fx), max_x);
                    const UINT x1 = std::min(x0 + 1u, max_x);
                    const float wx = fx - static_cast<float>(x0);
                    const float wx0 = 1.0f - wx;
                    const uint8_t* p00 = row0 + (static_cast<size_t>(x0) * 4u);
                    const uint8_t* p10 = row0 + (static_cast<size_t>(x1) * 4u);
                    const uint8_t* p01 = row1 + (static_cast<size_t>(x0) * 4u);
                    const uint8_t* p11 = row1 + (static_cast<size_t>(x1) * 4u);
                    uint8_t* o = out_row + (static_cast<size_t>(x) * 4u);
                    for (int c = 0; c < 4; ++c) {
                        const float top = (static_cast<float>(p00[c]) * wx0) + (static_cast<float>(p10[c]) * wx);
                        const float bot = (static_cast<float>(p01[c]) * wx0) + (static_cast<float>(p11[c]) * wx);
                        const int val = static_cast<int>(std::lround((top * wy0) + (bot * wy)));
                        o[c] = static_cast<uint8_t>(std::clamp(val, 0, 255));
                    }
                }
            }
            d.pixels = std::move(scaled);
            d.w = dw;
            d.h = dh;
        } else {
            d.w = w;
            d.h = h;
        }
    }

    HWND notify_ = nullptr;
    UINT msg_ = 0;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Req> queue_;
    std::unordered_set<uint64_t> pending_;
    std::vector<Done> done_;
    std::vector<Done> done_scratch_;
    std::atomic<bool> has_done_{false};
    uint64_t clear_gen_ = 0;
    bool stopping_ = false;
    std::weak_ptr<ByteBufferPool> buffer_pool_;
    std::vector<std::jthread> workers_;

    std::unordered_map<uint64_t, Entry> bitmaps_;
    std::list<uint64_t> lru_;
    std::unordered_map<uint64_t, std::list<uint64_t>::iterator> failed_;
    std::list<uint64_t> failed_lru_;
};

} // namespace usylibpp::ui
