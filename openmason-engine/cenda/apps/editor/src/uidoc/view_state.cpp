#include "uidoc/view_state.hpp"

#include "core/value.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mason::editor::uidoc {

namespace {

Array texts(const auto& all) {
    Array out;
    for (const std::string& s : all) out.emplace_back(s);
    return out;
}

Keys texts_of(const Value& v) {
    Keys out;
    if (v.array()) {
        for (const Value& item : *v.array()) {
            if (item.string()) out.push_back(*item.string());
        }
    }
    return out;
}

// The shortest decimal of the float, which is what the Java editor writes.
double decimal(float f) {
    char buf[32];
    const auto end = std::to_chars(buf, buf + sizeof buf, f).ptr;
    double d = 0;
    std::from_chars(buf, end, d);
    return d;
}

double rounded(double v) { return std::floor(v + 0.5); }

int frame_size(const Value& v, int fallback) { return static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(v.as_number(fallback)), 16, 16384)); }

}  // namespace

const ResolutionPreset& resolution_of(int width, int height) {
    const auto it = std::ranges::find_if(kResolutions, [&](const ResolutionPreset& p) { return p.width == width && p.height == height; });
    return it == std::end(kResolutions) ? kResolutions[std::size(kResolutions) - 1] : *it;
}

DocumentView restore_view(UiDocument& d) {
    DocumentView v;
    v.timeline = TimelineView::restore(d.archive());
    const auto entry = d.archive().editor.find(kWorkspaceEntry);
    if (entry == d.archive().editor.end()) return v;
    const auto json = parse_json(entry->second.text());
    if (!json || !json->object()) return v;  // only the view is lost
    const Value& n = *json;
    if (n.find("frame")) {
        v.frame_width = frame_size(n["frame"]["width"], v.frame_width);
        v.frame_height = frame_size(n["frame"]["height"], v.frame_height);
    }
    v.ui_scale = static_cast<float>(std::clamp(n["uiScale"].as_number(1), 0.25, 4.0));
    v.pixel_ratio = static_cast<float>(std::clamp(n["pixelRatio"].as_number(1), 0.5, 4.0));
    if (n.find("pan") && n.find("zoom")) {
        v.transform.set(static_cast<float>(n["zoom"].as_number(1)), static_cast<float>(n.at_pointer("/pan/0").as_number(0)), static_cast<float>(n.at_pointer("/pan/1").as_number(0)));
        v.fit_pending = v.auto_fit = false;
    }
    for (std::string& s : texts_of(n["hidden"])) v.hidden.insert(std::move(s));
    for (std::string& s : texts_of(n["locked"])) v.locked.insert(std::move(s));
    if (Keys chosen = texts_of(n["selection"]); !chosen.empty() && d.selection().empty()) d.select(std::move(chosen));
    return v;
}

author::Bytes workspace_stamp(const UiDocument& d, const DocumentView& v) {
    const auto pan = [](float p) { return rounded(static_cast<double>(p)); };
    return author::Bytes(write_json(Object{
        {"frame", Object{{"width", v.frame_width}, {"height", v.frame_height}}},
        {"hidden", texts(v.hidden)},
        {"locked", texts(v.locked)},
        {"pan", Array{pan(v.transform.pan_x()), pan(v.transform.pan_y())}},
        {"pixelRatio", decimal(v.pixel_ratio)},
        {"selection", texts(d.selection())},
        {"uiScale", decimal(v.ui_scale)},
        {"zoom", rounded(static_cast<double>(v.transform.zoom() * 1000)) / 1000},
    }));
}

UiDocument::Stamps view_stamps(const UiDocument& d, DocumentView& v) {
    UiDocument::Stamps out{{std::string(kWorkspaceEntry), workspace_stamp(d, v)}};
    // Without clips what the file has of the timeline stays.
    if (auto timeline = v.timeline.stamp(d.archive())) out.emplace(TimelineView::kEntry, std::move(*timeline));
    return out;
}

}  // namespace mason::editor::uidoc
