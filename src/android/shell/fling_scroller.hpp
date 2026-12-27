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
    }

    [[nodiscard]] bool is_animating() const noexcept {
        return velocity_px_ != 0.0f && fling_target_ != nullptr;
    }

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
                const float dy = pos.y.value - touch_last_.y.value;
                active_scroll.scroll_by(Point<Pixels>{px(0.0f), px(dy)});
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
                if (std::abs(velocity) > kFlingThresholdPxPerSec && surface_ready) {
                    fling_target_ = &active_scroll;
                    last_tick_ = Clock::now();
                    velocity_px_ = velocity;
                    if (request_frame) request_frame();
                }
            } else if (!was_scrolling) {
                TouchEvent ev{pointer_id, act, pos, {}};
                win.platform_window().dispatch_touch(ev);
            }
        }
    }

    // Returns true if the scroll offset actually moved (caller should refresh window).
    bool tick_vsync(cgui::ScrollHandle& active_scroll, float dpr) noexcept {
        if (!is_animating()) return false;
        if (fling_target_ != &active_scroll) {
            cancel();
            return false;
        }
        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - last_tick_).count();
        last_tick_ = now;

        const float decay = std::exp(-kFriction * dt);
        const float safe_dpr = std::max(0.75f, dpr);
        const float dy_dp = velocity_px_ * (1.0f - decay) / (kFriction * safe_dpr);

        const float before = active_scroll.offset().y.value;
        active_scroll.scroll_by({cgui::px(0.0f), cgui::px(dy_dp)});
        const float moved = active_scroll.offset().y.value - before;
        velocity_px_ *= decay;

        const bool hit_edge = (dt > 0.0f) && (moved == 0.0f || std::abs(moved) + 0.01f < std::abs(dy_dp));
        if (std::abs(velocity_px_) < kStopThresholdPxPerSec || hit_edge) {
            cancel();
        }
        return moved != 0.0f;
    }

private:
    VelocityTracker tracker_;
    Clock::time_point last_tick_{};
    cgui::ScrollHandle* fling_target_ = nullptr;
    float velocity_px_ = 0.0f;
    std::int32_t active_pointer_ = -1;
    bool touch_down_ = false;
    bool dragging_scroll_ = false;
    cgui::Point<cgui::Pixels> touch_start_{};
    cgui::Point<cgui::Pixels> touch_last_{};
};

} // namespace cclash::android
