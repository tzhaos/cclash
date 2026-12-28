#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>

// Note: included after `import cgui;`.

namespace cclash::android {

class VelocityTracker {
public:
    static constexpr std::size_t kCapacity = 6;

    void reset() noexcept { count_ = 0; }

    void record(float y_px, std::int64_t event_ms) noexcept {
        if (count_ > 0) {
            const Sample& last = samples_[(count_ - 1) % kCapacity];
            if (event_ms - last.ms > 80 || event_ms < last.ms) {
                count_ = 0;
            } else if (event_ms == last.ms) {
                --count_;
            }
        }
        samples_[count_++ % kCapacity] = Sample{y_px, event_ms};
    }

    [[nodiscard]] float release_velocity_px_per_sec() const noexcept {
        if (count_ < 2) return 0.0f;
        const Sample& last = samples_[(count_ - 1) % kCapacity];
        Sample first = last;
        const std::size_t n = std::min(count_, kCapacity);
        for (std::size_t i = 1; i < n; ++i) {
            const Sample& prev = samples_[(count_ - 1 - i) % kCapacity];
            if (last.ms - prev.ms > 100) break;
            first = prev;
        }
        const std::int64_t elapsed_ms = last.ms - first.ms;
        return elapsed_ms > 0
                   ? 1000.0f * (last.y - first.y) / static_cast<float>(elapsed_ms)
                   : 0.0f;
    }

private:
    struct Sample {
        float y = 0.0f;
        std::int64_t ms = 0;
    };

    std::array<Sample, kCapacity> samples_{};
    std::size_t count_ = 0;
};

class FlingScroller {
public:
    static constexpr float kDragSlopDp = 8.0f;
    static constexpr float kFlingThresholdPxPerSec = 120.0f;
    static constexpr float kStopThresholdPxPerSec = 25.0f;
    static constexpr float kFriction = 4.5f;
    static constexpr float kOverscrollDamping = 0.35f;
    static constexpr float kOverscrollMaxDp = 42.0f;
    static constexpr float kOverscrollSpringDurSec = 0.22f;

    using Clock = std::chrono::steady_clock;

    void cancel() noexcept {
        velocity_px_ = 0.0f;
        fling_target_ = nullptr;
    }

    void reset_all() noexcept {
        cancel();
        tracker_.reset();
        touch_down_ = false;
        dragging_scroll_ = false;
        active_pointer_ = -1;
        overscroll_y_dp_ = 0.0f;
        overscroll_vel_ = 0.0f;
    }

    [[nodiscard]] bool is_animating() const noexcept {
        const bool flinging = (velocity_px_ != 0.0f && fling_target_ != nullptr);
        const bool springing = !touch_down_ &&
                               (std::abs(overscroll_y_dp_) > 0.25f || std::abs(overscroll_vel_) > 1.0f);
        return flinging || springing;
    }

    [[nodiscard]] float overscroll_y_dp() const noexcept { return overscroll_y_dp_; }
    [[nodiscard]] bool is_touch_active() const noexcept { return touch_down_; }
    [[nodiscard]] bool is_dragging() const noexcept { return dragging_scroll_; }
    [[nodiscard]] std::int32_t active_pointer() const noexcept { return active_pointer_; }

    void on_touch(
        cgui::Window& win,
        cgui::ScrollHandle& active_scroll,
        std::int32_t pointer_id,
        std::int32_t action_int,
        float x_px,
        float y_px,
        std::int64_t event_ms,
        bool surface_ready,
        const std::function<void()>& request_frame) {
        using namespace cgui;
        const float dpr = std::max(0.75f, win.scale_factor());
        const Point<Pixels> pos{px(x_px / dpr), px(y_px / dpr)};

        TouchAction act = TouchAction::Down;
        switch (action_int) {
            case 0: act = TouchAction::Down; break;
            case 1: act = TouchAction::Up; break;
            case 2: act = TouchAction::Move; break;
            default: act = TouchAction::Cancel; break;
        }

        if (act != TouchAction::Down && (!touch_down_ || pointer_id != active_pointer_)) {
            return;
        }

        if (act == TouchAction::Down) {
            cancel();
            overscroll_vel_ = 0.0f;
            active_pointer_ = pointer_id;
            tracker_.reset();
            tracker_.record(y_px, event_ms);
            touch_down_ = true;
            dragging_scroll_ = false;
            touch_start_ = pos;
            touch_last_ = pos;
            TouchEvent ev{pointer_id, TouchAction::Down, pos, {}};
            win.platform_window().dispatch_touch(ev);
        } else if (act == TouchAction::Move) {
            tracker_.record(y_px, event_ms);
            const float dy_total = pos.y.value - touch_start_.y.value;
            const float dx_total = pos.x.value - touch_start_.x.value;
            if (!dragging_scroll_ &&
                std::abs(dy_total) > kDragSlopDp &&
                std::abs(dy_total) > std::abs(dx_total)) {
                dragging_scroll_ = true;
                TouchEvent cancel_ev{
                    pointer_id, TouchAction::Cancel, Point<Pixels>{px(-1000.0f), px(-1000.0f)}, {}};
                win.platform_window().dispatch_touch(cancel_ev);
            }
            if (dragging_scroll_) {
                float dy = pos.y.value - touch_last_.y.value;
                // First unwind any existing overscroll if dragging back toward rest
                if (overscroll_y_dp_ > 0.0f && dy < 0.0f) {
                    const float unwind = std::min(overscroll_y_dp_, -dy * kOverscrollDamping);
                    overscroll_y_dp_ -= unwind;
                    dy += unwind / kOverscrollDamping;
                } else if (overscroll_y_dp_ < 0.0f && dy > 0.0f) {
                    const float unwind = std::min(-overscroll_y_dp_, dy * kOverscrollDamping);
                    overscroll_y_dp_ += unwind;
                    dy -= unwind / kOverscrollDamping;
                }

                if (std::abs(dy) > 1e-4f) {
                    const float before = active_scroll.offset().y.value;
                    active_scroll.scroll_by(Point<Pixels>{px(0.0f), px(dy)});
                    const float after = active_scroll.offset().y.value;
                    // scroll_by(dy) sets offset = before - dy, so consumed finger delta = before - after
                    const float consumed_dy = before - after;
                    const float unconsumed_dy = dy - consumed_dy;
                    if (std::abs(unconsumed_dy) > 0.01f) {
                        const float resist = 1.0f - std::min(0.65f, std::abs(overscroll_y_dp_) / kOverscrollMaxDp) * 0.5f;
                        overscroll_y_dp_ = std::clamp(
                            overscroll_y_dp_ + unconsumed_dy * kOverscrollDamping * resist,
                            -kOverscrollMaxDp,
                            kOverscrollMaxDp);
                    }
                }
                win.refresh();
            } else {
                TouchEvent ev{pointer_id, TouchAction::Move, pos, {}};
                win.platform_window().dispatch_touch(ev);
            }
            touch_last_ = pos;
        } else {
            const bool was_scrolling = dragging_scroll_;
            touch_down_ = false;
            dragging_scroll_ = false;
            if (was_scrolling && act == TouchAction::Up) {
                tracker_.record(y_px, event_ms);
                const float velocity = tracker_.release_velocity_px_per_sec();
                if (std::abs(overscroll_y_dp_) > 0.25f && surface_ready) {
                    last_tick_ = Clock::now();
                    overscroll_vel_ = 0.0f;
                    if (request_frame) request_frame();
                } else if (std::abs(velocity) > kFlingThresholdPxPerSec && surface_ready) {
                    fling_target_ = &active_scroll;
                    last_tick_ = Clock::now();
                    velocity_px_ = velocity;
                    if (request_frame) request_frame();
                }
            } else if (!was_scrolling) {
                TouchEvent ev{pointer_id, act, pos, {}};
                win.platform_window().dispatch_touch(ev);
                if (std::abs(overscroll_y_dp_) > 0.25f && surface_ready) {
                    last_tick_ = Clock::now();
                    if (request_frame) request_frame();
                }
            } else if (std::abs(overscroll_y_dp_) > 0.25f && surface_ready) {
                last_tick_ = Clock::now();
                if (request_frame) request_frame();
            }
        }
    }

    // Returns true if scroll offset or overscroll spring moved (caller should refresh window).
    bool tick_vsync(cgui::ScrollHandle& active_scroll, float dpr) noexcept {
        if (!is_animating()) return false;
        const auto now = Clock::now();
        const float dt = std::clamp(
            std::chrono::duration<float>(now - last_tick_).count(), 0.001f, 0.050f);
        last_tick_ = now;

        bool changed = false;

        if (velocity_px_ != 0.0f && fling_target_ != nullptr) {
            if (fling_target_ != &active_scroll) {
                cancel();
            } else {
                const float decay = std::exp(-kFriction * dt);
                const float safe_dpr = std::max(0.75f, dpr);
                const float dy_dp = velocity_px_ * (1.0f - decay) / (kFriction * safe_dpr);

                const float before = active_scroll.offset().y.value;
                active_scroll.scroll_by({cgui::px(0.0f), cgui::px(dy_dp)});
                const float moved = active_scroll.offset().y.value - before;
                velocity_px_ *= decay;

                const bool hit_edge = (dt > 0.0f) && (moved == 0.0f || std::abs(moved) + 0.01f < std::abs(dy_dp));
                if (hit_edge && std::abs(velocity_px_) > 300.0f) {
                    // Subtle rubber-band bounce impulse on edge hit
                    const float impulse = std::clamp(velocity_px_ / safe_dpr * 0.06f, -180.0f, 180.0f);
                    overscroll_vel_ += impulse;
                    changed = true;
                }
                if (std::abs(velocity_px_) < kStopThresholdPxPerSec || hit_edge) {
                    cancel();
                }
                if (moved != 0.0f) changed = true;
            }
        }

        if (!touch_down_ && (std::abs(overscroll_y_dp_) > 0.25f || std::abs(overscroll_vel_) > 1.0f)) {
            const float omega = 4.6f / kOverscrollSpringDurSec;
            const float x0 = overscroll_y_dp_;
            const float v0 = overscroll_vel_;
            const float exp_term = std::exp(-omega * dt);
            const float c = v0 + omega * x0;
            overscroll_y_dp_ = std::clamp(exp_term * (x0 + c * dt), -kOverscrollMaxDp, kOverscrollMaxDp);
            overscroll_vel_ = exp_term * (v0 - c * omega * dt);
            if (std::abs(overscroll_y_dp_) <= 0.25f && std::abs(overscroll_vel_) <= 1.0f) {
                overscroll_y_dp_ = 0.0f;
                overscroll_vel_ = 0.0f;
            }
            changed = true;
        }

        return changed;
    }

private:
    VelocityTracker tracker_;
    Clock::time_point last_tick_{};
    cgui::ScrollHandle* fling_target_ = nullptr;
    float velocity_px_ = 0.0f;
    float overscroll_y_dp_ = 0.0f;
    float overscroll_vel_ = 0.0f;
    std::int32_t active_pointer_ = -1;
    bool touch_down_ = false;
    bool dragging_scroll_ = false;
    cgui::Point<cgui::Pixels> touch_start_{};
    cgui::Point<cgui::Pixels> touch_last_{};
};

} // namespace cclash::android
