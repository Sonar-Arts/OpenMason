#include "uidoc/timeline_view.hpp"

#include "core/value.hpp"
#include "geometry.hpp"
#include "uidoc/clip_edits.hpp"
#include "uidoc/timeline_layout.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

double thousandths(float v) { return static_cast<double>(mason::ui::round_half_up(v * 1000)) / 1000.0; }

}  // namespace

void TimelineView::prune(const author::Archive& a) {
    std::erase_if(clips, [&](const auto& c) { return !a.animations.contains(c.first); });
    if (!a.animations.contains(active_clip)) active_clip.clear();
}

TimelineView TimelineView::restore(const author::Archive& a) {
    TimelineView v;
    const auto entry = a.editor.find(kEntry);
    const std::optional<Value> json = entry == a.editor.end() ? std::nullopt : parse_json(entry->second.text());
    if (!json) return v;
    v.active_clip = (*json)["activeClip"].as_string();
    v.snap_fps = static_cast<float>(std::clamp((*json)["snapFps"].as_number(60), 0.0, 1000.0));
    if (const Object* all = (*json)["clips"].object()) {
        for (const auto& [id, c] : *all) {
            v.clips[id] = {TimelineLayout::clamp_zoom(static_cast<float>(c["zoom"].as_number(1))), static_cast<float>(std::max(0.0, c["scroll"].as_number(0)))};
        }
    }
    v.prune(a);
    return v;
}

std::optional<author::Bytes> TimelineView::stamp(const author::Archive& a) {
    prune(a);
    if (a.animations.empty()) return std::nullopt;
    Value out{Object{}}, all{Object{}};
    for (const auto& [id, c] : clips) all.set(id, Object{{"scroll", thousandths(c.scroll)}, {"zoom", thousandths(c.zoom)}});
    if (!active_clip.empty()) out.set("activeClip", active_clip);
    out.set("clips", std::move(all));
    out.set("snapFps", snap_fps);
    return author::Bytes(write_json(out));
}

}  // namespace mason::editor::uidoc
