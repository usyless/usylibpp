#pragma once

#include <windows.h>
#include <windowsx.h>
#include <directmanipulation.h>
#include <wil/com.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <new>
#include <utility>

#ifndef DM_POINTERHITTEST
#define DM_POINTERHITTEST 0x0250
#endif

namespace usylibpp::ui {

/// Converts a WM_MOUSEWHEEL / WM_MOUSEHWHEEL lParam (screen coordinates) to client coordinates.
[[nodiscard]] inline bool wheel_client_point(HWND hwnd, LPARAM lp, POINT& out) noexcept {
    out.x = GET_X_LPARAM(lp);
    out.y = GET_Y_LPARAM(lp);
    return ScreenToClient(hwnd, &out) != FALSE;
}

/// Accumulates high-resolution WM_MOUSEWHEEL deltas (sub-120) into discrete WHEEL_DELTA (120) steps.
struct WheelStepAccumulator {
    int accum = 0;

    [[nodiscard]] int push(int raw_delta) noexcept {
        if ((raw_delta > 0 && accum < 0) || (raw_delta < 0 && accum > 0)) {
            accum = 0;
        }
        accum += raw_delta;
        const int steps = accum / WHEEL_DELTA;
        accum -= steps * WHEEL_DELTA;
        return steps;
    }

    void reset() noexcept {
        accum = 0;
    }
};

struct DirectManipulationOptions {
    bool pan_x = false;
    bool pan_y = true;
    bool inertia = true;
};

struct DirectManipulationDelta {
    float dx = 0.0f; ///< Positive = scroll right (physical pixels).
    float dy = 0.0f; ///< Positive = scroll down (physical pixels).
};

/// Bridges Windows Direct Manipulation (Precision Touchpad two-finger scroll & touch panning)
/// to custom-rendered Win32/Direct2D scroll views using a virtual centered viewport.
class DirectManipulationScroller {
public:
    DirectManipulationScroller() = default;
    ~DirectManipulationScroller() {
        shutdown();
    }

    DirectManipulationScroller(const DirectManipulationScroller&) = delete;
    DirectManipulationScroller& operator=(const DirectManipulationScroller&) = delete;
    DirectManipulationScroller(DirectManipulationScroller&&) = delete;
    DirectManipulationScroller& operator=(DirectManipulationScroller&&) = delete;

    void set_on_activity(std::function<void()> cb) {
        on_activity_ = std::move(cb);
    }

    bool init(HWND hwnd, DirectManipulationOptions opts = {}) {
        shutdown();
        if (!hwnd) return false;
        hwnd_ = hwnd;

        if (FAILED(CoCreateInstance(CLSID_DirectManipulationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager_)))) {
            shutdown();
            return false;
        }
        if (FAILED(manager_->GetUpdateManager(IID_PPV_ARGS(&update_manager_)))) {
            shutdown();
            return false;
        }
        if (FAILED(manager_->CreateViewport(nullptr, hwnd_, IID_PPV_ARGS(&viewport_)))) {
            shutdown();
            return false;
        }

        DIRECTMANIPULATION_CONFIGURATION config = DIRECTMANIPULATION_CONFIGURATION_INTERACTION;
        if (opts.pan_x) config |= DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_X;
        if (opts.pan_y) config |= DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_Y;
        if (opts.inertia) config |= DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_INERTIA;

        if (FAILED(viewport_->ActivateConfiguration(config))) {
            shutdown();
            return false;
        }
        if (FAILED(viewport_->SetViewportOptions(DIRECTMANIPULATION_VIEWPORT_OPTIONS_MANUALUPDATE))) {
            shutdown();
            return false;
        }

        handler_.attach(new (std::nothrow) EventHandler(this));
        if (!handler_) {
            shutdown();
            return false;
        }
        if (FAILED(viewport_->AddEventHandler(hwnd_, handler_.get(), &event_cookie_))) {
            shutdown();
            return false;
        }

        RECT cr{};
        if (GetClientRect(hwnd_, &cr) && (cr.right - cr.left) > 0 && (cr.bottom - cr.top) > 0) {
            vp_w_ = std::max(1L, cr.right - cr.left);
            vp_h_ = std::max(1L, cr.bottom - cr.top);
        } else {
            vp_w_ = 1000;
            vp_h_ = 1000;
        }

        const RECT vp_rect{.left = 0, .top = 0, .right = vp_w_, .bottom = vp_h_};
        if (FAILED(viewport_->SetViewportRect(&vp_rect))) {
            shutdown();
            return false;
        }
        if (FAILED(viewport_->GetPrimaryContent(IID_PPV_ARGS(&content_)))) {
            shutdown();
            return false;
        }

        const RECT content_rect{.left = 0, .top = 0, .right = CONTENT_SIZE, .bottom = CONTENT_SIZE};
        if (FAILED(content_->SetContentRect(&content_rect))) {
            shutdown();
            return false;
        }
        if (FAILED(manager_->Activate(hwnd_))) {
            shutdown();
            return false;
        }
        activated_ = true;

        if (FAILED(viewport_->Enable())) {
            shutdown();
            return false;
        }

        status_ = DIRECTMANIPULATION_READY;
        reset_to_center();
        return true;
    }

    void shutdown() noexcept {
        if (handler_) {
            handler_->detach();
        }
        if (viewport_) {
            if (event_cookie_ != 0) {
                (void)viewport_->RemoveEventHandler(event_cookie_);
                event_cookie_ = 0;
            }
            (void)viewport_->Abandon();
        }
        if (manager_ && activated_ && hwnd_) {
            (void)manager_->Deactivate(hwnd_);
        }
        activated_ = false;
        content_.reset();
        viewport_.reset();
        update_manager_.reset();
        manager_.reset();
        handler_.reset();
        hwnd_ = nullptr;
        status_ = DIRECTMANIPULATION_BUILDING;
        pending_dx_ = 0.0f;
        pending_dy_ = 0.0f;
        has_last_ = false;
        contact_pending_ = false;
        needs_reset_ = false;
        resetting_ = false;
    }

    void resize(int width_px, int height_px) noexcept {
        if (!viewport_ || width_px <= 0 || height_px <= 0) return;
        vp_w_ = std::max(1L, static_cast<LONG>(width_px));
        vp_h_ = std::max(1L, static_cast<LONG>(height_px));
        const RECT vp_rect{.left = 0, .top = 0, .right = vp_w_, .bottom = vp_h_};
        (void)viewport_->SetViewportRect(&vp_rect);
        if (status_ == DIRECTMANIPULATION_READY) {
            reset_to_center();
        }
    }

    /// Handles DM_POINTERHITTEST. Calls `can_scroll_at_client_px(POINT)` with the pointer's
    /// client-pixel location; only claims the contact if it returns true.
    template <typename Pred>
    bool on_pointer_hit_test(WPARAM wp, Pred&& can_scroll_at_client_px) {
        if (!viewport_ || !hwnd_) return false;
        const UINT32 pointer_id = GET_POINTERID_WPARAM(wp);
        POINTER_INFO pi{};
        if (!GetPointerInfo(pointer_id, &pi)) return false;
        if (pi.pointerType != PT_TOUCHPAD && pi.pointerType != PT_TOUCH) return false;

        POINT pt = pi.ptPixelLocation;
        if (!ScreenToClient(hwnd_, &pt)) return false;
        if (!can_scroll_at_client_px(pt)) return false;

        if (needs_reset_ && status_ == DIRECTMANIPULATION_READY) {
            reset_to_center();
        }
        if (FAILED(viewport_->SetContact(pointer_id))) return false;
        contact_pending_ = true;
        if (on_activity_) on_activity_();
        return true;
    }

    /// Advances Direct Manipulation and returns accumulated pixel scroll deltas since the previous call.
    [[nodiscard]] DirectManipulationDelta update() noexcept {
        DirectManipulationDelta out{};
        if (!update_manager_) return out;

        if (status_ == DIRECTMANIPULATION_RUNNING || status_ == DIRECTMANIPULATION_INERTIA || contact_pending_) {
            (void)update_manager_->Update(nullptr);
            out.dx = std::exchange(pending_dx_, 0.0f);
            out.dy = std::exchange(pending_dy_, 0.0f);
            if (status_ == DIRECTMANIPULATION_READY) {
                contact_pending_ = false;
            }
        }
        if (needs_reset_ && status_ == DIRECTMANIPULATION_READY) {
            reset_to_center();
        }
        return out;
    }

    void stop() noexcept {
        if (viewport_ && (status_ == DIRECTMANIPULATION_RUNNING || status_ == DIRECTMANIPULATION_INERTIA)) {
            (void)viewport_->Stop();
        }
        contact_pending_ = false;
    }

    [[nodiscard]] bool ready() const noexcept {
        return viewport_ != nullptr;
    }

    [[nodiscard]] bool active() const noexcept {
        return status_ == DIRECTMANIPULATION_RUNNING || status_ == DIRECTMANIPULATION_INERTIA || contact_pending_;
    }

    [[nodiscard]] bool in_inertia() const noexcept {
        return status_ == DIRECTMANIPULATION_INERTIA;
    }

private:
    static constexpr LONG CONTENT_SIZE = 2000000;
    static constexpr LONG CONTENT_CENTER = CONTENT_SIZE / 2;

    class EventHandler final : public IDirectManipulationViewportEventHandler {
    public:
        explicit EventHandler(DirectManipulationScroller* owner) noexcept : owner_(owner) {}

        void detach() noexcept {
            owner_ = nullptr;
        }

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
            if (!ppv) return E_POINTER;
            if (riid == IID_IUnknown || riid == __uuidof(IDirectManipulationViewportEventHandler)) {
                *ppv = static_cast<IDirectManipulationViewportEventHandler*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override {
            return refs_.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG r = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
            if (r == 0) delete this;
            return r;
        }

        HRESULT STDMETHODCALLTYPE OnViewportStatusChanged(
            IDirectManipulationViewport* /*viewport*/,
            DIRECTMANIPULATION_STATUS current,
            DIRECTMANIPULATION_STATUS previous) override {
            if (owner_) owner_->on_status_changed(current, previous);
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnViewportUpdated(IDirectManipulationViewport* /*viewport*/) override {
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnContentUpdated(
            IDirectManipulationViewport* /*viewport*/,
            IDirectManipulationContent* content) override {
            if (owner_) owner_->on_content_updated(content);
            return S_OK;
        }

    private:
        std::atomic<ULONG> refs_{1};
        DirectManipulationScroller* owner_ = nullptr;
    };

    void on_status_changed(DIRECTMANIPULATION_STATUS current, DIRECTMANIPULATION_STATUS previous) {
        status_ = current;
        if (current == DIRECTMANIPULATION_RUNNING || current == DIRECTMANIPULATION_INERTIA) {
            contact_pending_ = false;
            if (on_activity_) on_activity_();
        } else if (current == DIRECTMANIPULATION_READY &&
                   (previous == DIRECTMANIPULATION_RUNNING || previous == DIRECTMANIPULATION_INERTIA)) {
            contact_pending_ = false;
            needs_reset_ = true;
        }
    }

    void on_content_updated(IDirectManipulationContent* content) noexcept {
        if (resetting_ || !content) return;
        std::array<float, 6> xform{};
        if (FAILED(content->GetContentTransform(xform.data(), static_cast<DWORD>(xform.size())))) return;
        if (has_last_) {
            pending_dx_ += (last_x_ - xform[4]);
            pending_dy_ += (last_y_ - xform[5]);
        }
        last_x_ = xform[4];
        last_y_ = xform[5];
        has_last_ = true;
    }

    void reset_to_center() noexcept {
        if (!viewport_ || !content_) return;
        needs_reset_ = false;
        resetting_ = true;
        const auto cx = static_cast<float>(CONTENT_CENTER);
        const auto cy = static_cast<float>(CONTENT_CENTER);
        (void)viewport_->ZoomToRect(cx, cy, cx + static_cast<float>(vp_w_), cy + static_cast<float>(vp_h_), FALSE);
        if (update_manager_) {
            (void)update_manager_->Update(nullptr);
        }
        std::array<float, 6> xform{};
        if (SUCCEEDED(content_->GetContentTransform(xform.data(), static_cast<DWORD>(xform.size())))) {
            last_x_ = xform[4];
            last_y_ = xform[5];
            has_last_ = true;
        } else {
            has_last_ = false;
        }
        pending_dx_ = 0.0f;
        pending_dy_ = 0.0f;
        resetting_ = false;
    }

    HWND hwnd_ = nullptr;
    bool activated_ = false;
    DWORD event_cookie_ = 0;
    LONG vp_w_ = 1000;
    LONG vp_h_ = 1000;
    DIRECTMANIPULATION_STATUS status_ = DIRECTMANIPULATION_BUILDING;
    float last_x_ = 0.0f;
    float last_y_ = 0.0f;
    float pending_dx_ = 0.0f;
    float pending_dy_ = 0.0f;
    bool has_last_ = false;
    bool contact_pending_ = false;
    bool needs_reset_ = false;
    bool resetting_ = false;

    std::function<void()> on_activity_;
    wil::com_ptr<IDirectManipulationManager> manager_;
    wil::com_ptr<IDirectManipulationUpdateManager> update_manager_;
    wil::com_ptr<IDirectManipulationViewport> viewport_;
    wil::com_ptr<IDirectManipulationContent> content_;
    wil::com_ptr<EventHandler> handler_;
};

} // namespace usylibpp::ui
