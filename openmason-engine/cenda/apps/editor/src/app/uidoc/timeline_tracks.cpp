// The tracks of the Timeline with their ruler, what the mouse does on them, and their menus.
#include "app/uidoc/timeline_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/timeline_keys.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mason::editor::uiwork {

namespace {

float names_width() { return points(220); }
float row_height() { return points(22); }
float ruler_height() { return points(20); }
float diamond() { return points(5.5f); }

float row_y(float top, int row) { return top + ruler_height() + static_cast<float>(row) * row_height(); }

int row_at(float top, float y) { return y < top + ruler_height() ? -1 : static_cast<int>((y - top - ruler_height()) / row_height()); }

ImU32 of(ImGuiCol color, float alpha = 1) { return ImGui::GetColorU32(color, alpha); }

void draw_text(ImDrawList* dl, ImVec2 at, ImU32 color, const std::string& text) { dl->AddText(at, color, text.data(), text.data() + text.size()); }

float x_of(const TimelineLayout& layout, double time) { return layout.x_of(static_cast<float>(time)); }

const ui::AnimKey* key_near(const ui::AnimTrack& t, const TimelineLayout& layout, float x) {
    const ui::AnimKey* best = nullptr;
    float distance = diamond() + points(2);
    for (const ui::AnimKey& k : t.keys) {
        const float d = std::abs(x_of(layout, k.time) - x);
        if (d > distance) continue;
        best = &k;
        distance = d;
    }
    return best;
}

int event_near(const ui::Clip& clip, const TimelineLayout& layout, float x) {
    for (std::size_t i = 0; i < clip.events.size(); i++) {
        if (std::abs(x_of(layout, clip.events[i].time) - x) <= points(6)) return static_cast<int>(i);
    }
    return -1;
}

void draw_ruler(ImDrawList* dl, const TimelineLayout& layout, double duration, float top, float left, float right) {
    const float bottom = top + ruler_height(), per_second = (right - left) / std::max(1e-4f, layout.visible_length());
    dl->AddRectFilled({left, top}, {right, bottom}, of(ImGuiCol_MenuBarBg));
    float step = 10;
    for (const float s : {0.01f, 0.05f, 0.1f, 0.25f, 0.5f, 1.f, 2.f, 5.f, 10.f}) {
        if (s * per_second < points(60)) continue;
        step = s;
        break;
    }
    const ImU32 tick = of(ImGuiCol_Border);
    for (float t = std::floor(layout.visible_start() / step) * step; t <= layout.visible_end() + 1e-5f; t += step) {
        if (t < -1e-5f || static_cast<double>(t) > duration + 1e-5) continue;
        const float x = layout.x_of(t);
        dl->AddLine({x, top + ruler_height() * 0.45f}, {x, bottom}, tick, 1);
        char label[32];
        std::snprintf(label, sizeof label, step < 1 ? "%.2fs" : "%.0fs", static_cast<double>(t));
        dl->AddText({x + points(3), top + points(2)}, of(ImGuiCol_TextDisabled), label);
    }
    dl->AddLine({left, bottom}, {right, bottom}, tick, 1);
}

void draw_lane(ImDrawList* dl, float left, float right, float y) {
    dl->AddRectFilled({left, y + points(2)}, {right, y + row_height() - points(2)}, of(ImGuiCol_FrameBg), points(3));
}

void draw_events(ImDrawList* dl, const TimelineLayout& layout, const ui::Clip& clip, float x0, float y, float left, float right) {
    draw_text(dl, {x0 + points(4), y + row_height() * 0.5f - ImGui::GetTextLineHeight() * 0.5f}, of(ImGuiCol_TextDisabled), "Events");
    draw_lane(dl, left, right, y);
    for (const ui::AnimEvent& e : clip.events) {
        if (!layout.visible(static_cast<float>(e.time))) continue;
        const float x = x_of(layout, e.time), half = points(5), beside = points(6);
        dl->AddTriangleFilled({x - half, y + points(3)}, {x + half, y + points(3)}, {x, y + points(11)}, of(ImGuiCol_PlotLines));
        const float w = ImGui::CalcTextSize(e.name.c_str()).x;
        draw_text(dl, {x + beside + w > right ? x - beside - w : x + beside, y + points(4)}, of(ImGuiCol_Text), e.name);  // near the end, left of its mark
    }
}

}  // namespace

void TimelinePanel::body(Frame& f) {
    TimelineView::Clip& shown = f.view.clip(f.clip.id);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = std::max(names_width() + points(80), ImGui::GetContentRegionAvail().x), left = at.x + names_width(), right = at.x + width - points(10);
    const int tracks = static_cast<int>(f.clip.tracks.size());
    const float height = ruler_height() + static_cast<float>(tracks + 1) * row_height();  // the last one: events
    const Bars b{at, left, right, TimelineLayout(left, right - left, static_cast<float>(f.clip.duration), shown.zoom, shown.scroll)};
    shown.scroll = b.layout.visible_start();

    ImDrawList* const dl = ImGui::GetWindowDrawList();
    draw_ruler(dl, b.layout, f.clip.duration, at.y, left, right);
    for (int i = 0; i < tracks; i++) draw_track(f, b, f.clip.tracks[static_cast<std::size_t>(i)], row_y(at.y, i));
    draw_events(dl, b.layout, f.clip, at.x, row_y(at.y, tracks), left, right);
    if (const float x = x_of(b.layout, f.open.session.playhead()); x >= left - 1 && x <= right + 1) dl->AddLine({x, at.y}, {x, at.y + height}, of(ImGuiCol_PlotLinesHovered), 2);
    ImGui::InvisibleButton("##tlSurface", {width, std::max(1.f, height)});
    input(f, b);
    context_menu(f);
    tooltip(f, b);
    add_track_row(f);
}

void TimelinePanel::draw_track(const Frame& f, const Bars& b, const ui::AnimTrack& t, float y) const {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const TimelineSession& session = f.open.session;
    const TrackId id = id_of(t);
    const float mid = y + row_height() * 0.5f, half = diamond();
    const Element el = f.screen != nullptr ? f.screen->find(t.target) : Element();
    const bool missing = f.screen != nullptr && !el;
    if (id == session.selected_track) dl->AddRectFilled({b.at.x, y}, {b.right, y + row_height()}, of(ImGuiCol_Header));
    const std::string who = el && !el.name().empty() ? el.name() : t.target;
    draw_text(dl, {b.at.x + points(4), mid - ImGui::GetTextLineHeight() * 0.5f}, of(missing ? ImGuiCol_TextDisabled : ImGuiCol_Text),
              (missing ? "? " : "") + who + "  " + t.property.substr(t.property.find(':') + 1));
    draw_lane(dl, b.left, b.right, y);
    for (std::size_t i = 0; i < t.keys.size(); i++) {
        const double time = t.keys[i].time;
        const float x = x_of(b.layout, time);
        if (i + 1 < t.keys.size()) dl->AddLine({x, mid}, {x_of(b.layout, t.keys[i + 1].time), mid}, of(ImGuiCol_Separator), 2);
        if (!b.layout.visible(static_cast<float>(time))) continue;
        const ImU32 color = of(session.selected({id, time}) ? ImGuiCol_PlotHistogram : ImGuiCol_CheckMark);
        dl->AddQuadFilled({x, mid - half}, {x + half, mid}, {x, mid + half}, {x - half, mid}, color);
    }
}

// --- The mouse. The last item is the whole surface ----------------------------------------------------------

void TimelinePanel::input(Frame& f, const Bars& b) {
    UiDocument& d = f.doc;
    TimelineSession& session = f.open.session;
    const ui::Clip& clip = f.clip;
    TimelineView::Clip& shown = f.view.clip(clip.id);
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && io.MouseWheel != 0) {
        const float duration = static_cast<float>(clip.duration);
        if (io.KeyCtrl) {
            const float anchor = b.layout.time_at(mouse.x);
            shown.zoom = TimelineLayout::clamp_zoom(shown.zoom * std::pow(1.2f, io.MouseWheel));
            shown.scroll = TimelineLayout::scroll_for_zoom(anchor, mouse.x, b.left, b.right - b.left, shown.zoom, duration);
        } else if (io.KeyShift) {
            shown.scroll = TimelineLayout::clamp_scroll(shown.scroll - io.MouseWheel * b.layout.visible_length() * 0.15f, shown.zoom, duration);
        }
    }
    const int tracks = static_cast<int>(clip.tracks.size()), row = row_at(b.at.y, mouse.y);
    const double snap = io.KeyAlt ? 0 : static_cast<double>(f.view.snap_fps);
    const auto time_at = [&](float x) { return snap_time(static_cast<double>(b.layout.time_at(x)), snap); };
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        context_time_ = time_at(mouse.x);
        context_track_ = row >= 0 && row < tracks ? std::optional(id_of(clip.tracks[static_cast<std::size_t>(row)])) : std::nullopt;
        ImGui::OpenPopup("##tlContext");
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && mouse.x >= b.left && row >= 0) {
        const double t = time_at(mouse.x);
        session.set_playhead(t);
        if (row < tracks) {
            const TrackId id = id_of(clip.tracks[static_cast<std::size_t>(row)]);
            run(d, session.key_at_playhead(clip, id, pointer(track_element(f.screen, id.target))));
        } else {
            context_time_ = t;
            event_name_.clear();
            ImGui::OpenPopup("##addEvent");
        }
        drag_ = Drag::none;
    } else if (ImGui::IsItemActivated()) {
        press(f, b, mouse, row, snap);
    } else if (ImGui::IsItemActive()) {
        dragging(f, b, mouse.x, snap);
    }
    if (ImGui::IsItemDeactivated()) {
        if (drag_ == Drag::keys || drag_ == Drag::event) d.end_interaction();
        if (drag_ == Drag::box && !box_moved_) {  // a click on an empty lane
            f.open.scrubber.pause();
            session.set_playhead(time_at(pressed_at_.x));
        }
        drag_ = Drag::none;
    }
    add_event_popup(f);
}

void TimelinePanel::press(Frame& f, const Bars& b, ImVec2 mouse, int row, double snap) {
    TimelineSession& session = f.open.session;
    const ui::Clip& clip = f.clip;
    pressed_at_ = mouse;
    drag_ = Drag::none;
    if (row < 0) {
        drag_ = Drag::scrub;
        f.open.scrubber.pause();
        session.set_playhead(snap_time(static_cast<double>(b.layout.time_at(mouse.x)), snap));
        return;
    }
    const int tracks = static_cast<int>(clip.tracks.size());
    if (row > tracks) return;
    if (row == tracks) {
        pressed_event_ = event_near(clip, b.layout, mouse.x);
        if (pressed_event_ < 0) return;
        pressed_clip_ = clip;
        drag_ = Drag::event;
        return;
    }
    const ui::AnimTrack& t = clip.tracks[static_cast<std::size_t>(row)];
    const TrackId id = id_of(t);
    session.selected_track = id;
    if (mouse.x < b.left) {  // on the name: to its element
        f.doc.select({t.target});
        s_.frame_selection = true;
        return;
    }
    const bool add = ImGui::GetIO().KeyCtrl;
    const ui::AnimKey* const hit = key_near(t, b.layout, mouse.x);
    if (hit == nullptr) {  // a box when it is dragged, else the playhead goes there
        if (!add) session.selection.clear();
        box_base_ = session.selection;
        box_top_ = b.at.y;
        box_moved_ = false;
        drag_ = Drag::box;
        return;
    }
    const KeyId k{id, hit->time};
    if (add) {
        if (session.selected(k)) session.deselect(k);
        else session.select(k);
        return;
    }
    if (!session.selected(k)) session.selection = {k};
    f.open.scrubber.pause();
    session.set_playhead(hit->time);
    pressed_clip_ = clip;
    pressed_keys_ = session.selection;
    drag_ = Drag::keys;
}

void TimelinePanel::dragging(Frame& f, const Bars& b, float x, double snap) {
    UiDocument& d = f.doc;
    TimelineSession& session = f.open.session;
    const ui::Clip& clip = f.clip;
    if (drag_ == Drag::scrub) return session.set_playhead(snap_time(static_cast<double>(b.layout.time_at(x)), snap));
    if (drag_ == Drag::none || !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) return;
    const double by = static_cast<double>(b.layout.seconds_of(x - pressed_at_.x));
    if (drag_ == Drag::keys) {
        const double from = pressed_keys_.front().time;
        try {
            const Moved moved = move_keys(*pressed_clip_, pressed_keys_, snap_time(from + by, snap) - from);
            if (d.execute(edit_clip("Move keys", clip.id, "move", [&](const ui::Clip&) { return moved.clip; }))) {
                session.selection = moved.keys;
                session.set_playhead(moved.keys.front().time);
            }
        } catch (const std::invalid_argument&) {
            // Onto another key: they stay where they could be last.
        }
    } else if (drag_ == Drag::event) {
        if (pressed_event_ >= static_cast<int>(pressed_clip_->events.size())) return;
        const double t = std::clamp(snap_time(pressed_clip_->events[static_cast<std::size_t>(pressed_event_)].time + by, snap), 0.0, pressed_clip_->duration);
        d.execute(edit_clip("Move event", clip.id, "event", [&](const ui::Clip&) { return move_event(*pressed_clip_, pressed_event_, t); }));
    } else {
        box_moved_ = true;
        const float y = ImGui::GetIO().MousePos.y;
        const ImVec2 min{std::min(pressed_at_.x, x), std::min(pressed_at_.y, y)}, max{std::max(pressed_at_.x, x), std::max(pressed_at_.y, y)};
        session.selection = box_base_;
        for (std::size_t row = 0; row < clip.tracks.size(); row++) {
            const float mid = row_y(box_top_, static_cast<int>(row)) + row_height() * 0.5f;
            if (mid < min.y || mid > max.y) continue;
            for (const ui::AnimKey& k : clip.tracks[row].keys) {
                if (const float at = x_of(b.layout, k.time); at >= min.x && at <= max.x) session.select({id_of(clip.tracks[row]), k.time});
            }
        }
        ImDrawList* const dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(min, max, of(ImGuiCol_CheckMark, 0.15f));
        dl->AddRect(min, max, of(ImGuiCol_CheckMark, 0.8f));
    }
}

// --- Menus --------------------------------------------------------------------------------------------------

void TimelinePanel::context_menu(Frame& f) {
    if (!ImGui::BeginPopup("##tlContext")) return;
    UiDocument& d = f.doc;
    TimelineSession& session = f.open.session;
    const ui::Clip& clip = f.clip;
    if (context_track_) {
        const TrackId id = *context_track_;
        if (ImGui::MenuItem("Key here")) {
            session.set_playhead(context_time_);
            run(d, session.key_at_playhead(clip, id, pointer(track_element(f.screen, id.target))));
        }
        if (ImGui::MenuItem("Select element")) {
            d.select({id.target});
            s_.frame_selection = true;
        }
        if (ImGui::MenuItem("Delete track")) d.execute(edit_clip("Delete track", clip.id, "", [&](const ui::Clip& c) { return remove_track(c, id); }));
        ImGui::Separator();
    }
    if (ImGui::MenuItem("Copy keys", "Ctrl+C", false, !session.selection.empty())) session.copy(clip);
    if (ImGui::MenuItem("Paste keys at playhead", "Ctrl+V", false, TimelineSession::can_paste())) run(d, session.paste(clip));
    if (ImGui::MenuItem("Delete keys", "Delete", false, !session.selection.empty())) run(d, session.delete_selected(clip));
    ImGui::Separator();
    if (ImGui::MenuItem("Add event here")) {
        event_name_.clear();
        ImGui::EndPopup();
        ImGui::OpenPopup("##addEvent");
        return;
    }
    for (std::size_t i = 0; i < clip.events.size(); i++) {
        const ui::AnimEvent& e = clip.events[i];
        if (std::abs(e.time - context_time_) < 0.05 && ImGui::MenuItem(("Delete event '" + e.name + "'").c_str())) {
            d.execute(edit_clip("Delete event", clip.id, "", [&](const ui::Clip& c) { return remove_event(c, static_cast<int>(i)); }));
        }
    }
    ImGui::EndPopup();
}

void TimelinePanel::add_event_popup(Frame& f) {
    if (!ImGui::BeginPopup("##addEvent")) return;
    ImGui::TextUnformatted(("Event at " + seconds_text(context_time_) + " s").c_str());
    ImGui::SetNextItemWidth(points(180));
    ImGui::InputText("##eventName", &event_name_);
    if (ImGui::Button("Add")) {
        f.doc.execute(edit_clip("Add event", f.clip.id, "", [&](const ui::Clip& c) { return add_event(c, context_time_, event_name_); }));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void TimelinePanel::tooltip(const Frame& f, const Bars& b) const {
    if (drag_ != Drag::none || !ImGui::IsItemHovered()) return;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const int row = row_at(b.at.y, mouse.y);
    if (mouse.x < b.left || row < 0 || row >= static_cast<int>(f.clip.tracks.size())) return;
    const ui::AnimKey* const k = key_near(f.clip.tracks[static_cast<std::size_t>(row)], b.layout, mouse.x);
    if (k == nullptr) return;
    ImGui::SetTooltip("%s s   %s   %s", seconds_text(k->time).c_str(), fields::display(k->value).c_str(), std::string(ui::word(k->easing.curve)).c_str());
}

void TimelinePanel::add_track_row(Frame& f) {
    const std::string primary = f.doc.primary();
    const Element el = primary.empty() || is_inner(primary) || f.screen == nullptr ? Element() : f.screen->find(primary);
    if (!el) {
        ImGui::TextDisabled("Select an element of this document to add a track.");
        return;
    }
    ImGui::TextDisabled("Add track for");
    ImGui::SameLine();
    ImGui::TextUnformatted((el.name().empty() ? el.key() : el.name()).c_str());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(220));
    if (!ImGui::BeginCombo("##addTrack", "property...")) return;
    for (const std::string& target : animatable(f.screen->widget(el))) {
        const TrackId id{el.key(), target};
        const bool used = track(f.clip, id) != nullptr;
        if (!ImGui::Selectable(target.c_str(), false, used ? ImGuiSelectableFlags_Disabled : 0)) continue;
        std::optional<Command> add = f.open.session.key_at_playhead(f.clip, id, pointer(track_element(f.screen, id.target)));
        if (!add) add = edit_clip("Add track", f.clip.id, "", [&](const ui::Clip& c) { return add_track(c, id.target, id.property); });
        run(f.doc, add);
    }
    ImGui::EndCombo();
}

}  // namespace mason::editor::uiwork
