// Time and pixels of the timeline. At zoom 1 the clip fits the bar; else a window of duration / zoom seconds shows, which stays inside
// the clip.
#pragma once

namespace mason::editor::uidoc {

class TimelineLayout {
public:
    static constexpr float kMinZoom = 1.0f, kMaxZoom = 100.0f;

    TimelineLayout(float x0, float width, float duration, float zoom, float scroll);  // scroll in seconds

    float visible_start() const { return start_; }
    float visible_end() const { return start_ + length_; }
    float visible_length() const { return length_; }
    bool visible(float t) const { return t >= start_ - 1e-5f && t <= start_ + length_ + 1e-5f; }

    float x_of(float t) const { return x0_ + (t - start_) / length_ * width_; }  // outside the bar when it is not visible
    float time_at(float x) const;                                                // inside the clip
    float seconds_of(float dx) const { return dx / width_ * length_; }

    static float snapped(float t, float fps);  // to a frame; fps 0: not at all
    static float clamp_zoom(float zoom);
    static float clamp_scroll(float scroll, float zoom, float duration);
    // The scroll that keeps the time `anchor` at `anchor_x` while the zoom changes.
    static float scroll_for_zoom(float anchor, float anchor_x, float x0, float width, float zoom, float duration);

private:
    float x0_, width_, duration_, start_ = 0, length_ = 0;
};

}  // namespace mason::editor::uidoc
