#include "app/uidoc/timeline_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/curve_field.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/timeline_keys.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor::uiwork {

namespace {

constexpr float kSnaps[] = {0, 24, 30, 60};
constexpr const char* kEasingHint = "Easing shapes the segment to the next key.";

std::string rate(float fps) { return fps <= 0 ? "off" : std::to_string(static_cast<int>(fps)) + " fps"; }

std::string free_id(const author::Parts<ui::Clip>& taken, const std::string& base) {
    std::string id = base;
    for (int i = 2; taken.contains(id); i++) id = base + "_" + std::to_string(i);
    return id;
}

void status(const UiDocument& d) {
    if (fields::trimmed(d.message).empty()) return;
    ImGui::SameLine();
    widgets::dim_text("  " + d.message);
}

}  // namespace

std::optional<TrackElement> track_element(Screen* screen, std::string_view key) {
    const Element el = screen != nullptr ? screen->find(key) : Element();
    if (!el) return std::nullopt;
    return TrackElement{screen->widget(el), [el](const std::string& target) -> std::optional<ui::Value> {
                            const std::string name = target.substr(target.find(':') + 1);
                            if (!target.starts_with("style:")) return el.prop(name);
                            const ui::ComputedStyle style = el.base_style();
                            const ui::Value* const v = style.get(name);
                            return v == nullptr ? std::nullopt : std::optional(*v);
                        }};
}

bool run(UiDocument& d, const std::optional<Command>& command) { return command && d.execute(*command); }

const TimelineSession* TimelinePanel::session(const UiDocument& d) const {
    const auto at = open_.find(&d);
    return at == open_.end() ? nullptr : &at->second.session;
}

void TimelinePanel::release_all() {
    for (auto& [key, o] : open_) {
        const std::shared_ptr<UiDocument> d = o.document.lock();
        if (!d) continue;
        Stage& stage = s_.stage(*d);
        o.scrubber.attach(stage.mode() == Stage::Mode::design ? stage.screen() : nullptr);
        o.scrubber.release();
    }
}

const ui::Clip* TimelinePanel::active_clip(const author::Archive& a, TimelineView& view) const {
    if (!a.animations.contains(view.active_clip)) view.active_clip = a.animations.empty() ? "" : a.animations.begin()->first;
    return view.active_clip.empty() ? nullptr : &a.animations.find(view.active_clip)->second;
}

void TimelinePanel::draw() {
    std::erase_if(open_, [](const auto& o) { return o.second.document.expired(); });
    if (!s_.timeline.empty()) to_front_ = 3;  // a tab behind another is only drawn once it is in front
    if (to_front_ > 0) {
        to_front_--;
        ImGui::SetNextWindowFocus();
    }
    if (!ImGui::Begin(kTitle)) {
        hold_.drop();
        ImGui::End();
        return release_all();  // out of sight, the designer shows the document as it is
    }
    const bool fresh = hold_.begin(s_);
    if (const UiDocumentPtr d = s_.documents.active()) draw_content(d, fresh);
    else widgets::empty_state("No document", "Open or create a UI document to animate it.");
    hold_.end(s_);
    ImGui::End();
}

void TimelinePanel::draw_content(const UiDocumentPtr& d, bool fresh) {
    Open& o = open_[d.get()];
    o.document = d;
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    s_.note_focus();
    Stage& stage = s_.stage(*d);
    Screen* const screen = stage.screen();
    const bool design = stage.mode() == Stage::Mode::design;
    TimelineView& view = s_.view(*d).timeline;
    if (fresh && !s_.timeline.empty()) {
        const std::string wanted = std::exchange(s_.timeline, {});
        const std::size_t at = wanted.find('@');
        view.active_clip = wanted.substr(0, at);
        o.session.set_playhead(at == std::string::npos ? 0 : fields::parse_number(wanted.substr(at + 1)).value_or(0));
    }
    const ArchivePtr now = d->shared_archive();
    const ui::Clip* const clip = active_clip(*now, view);
    o.session.retain(clip);
    o.scrubber.attach(design ? screen : nullptr);

    clip_bar(*d, o, view, clip);
    if (clip == nullptr) {
        o.scrubber.release();
        ImGui::Spacing();
        return machines_.draw(*d, screen, design);
    }
    Frame f{*d, o, view, screen, *clip};
    transport(f, design);
    ImGui::Separator();
    // The side first: a click on another key ends the field that is typed into, which has to count for its own key before that one is chosen.
    const ImVec2 at = ImGui::GetCursorPos();
    const float width = std::max(points(200), ImGui::GetContentRegionAvail().x - points(300) - points(8));
    ImGui::SetCursorPos({at.x + width + ImGui::GetStyle().ItemSpacing.x, at.y});
    if (ImGui::BeginChild("##tlSide", {}, ImGuiChildFlags_Borders)) {
        key_inspector(f);
        ImGui::Spacing();
        machines_.draw(*d, screen, design);
    }
    ImGui::EndChild();
    ImGui::SetCursorPos(at);
    // With what the fields have just changed. A clip that was deleted now is still drawn once.
    const ArchivePtr after = d->shared_archive();
    const auto changed = after->animations.find(clip->id);
    Frame g{*d, o, view, screen, changed != after->animations.end() ? changed->second : *clip};
    if (ImGui::BeginChild("##tlBody", {width, 0})) body(g);
    ImGui::EndChild();
    if (!design) o.scrubber.release();
    else if (o.scrubber.playing()) o.session.set_playhead(o.scrubber.time());
    else o.scrubber.show(g.clip, o.session.playhead());
    if (focused) keys(g);
}

// --- Clips --------------------------------------------------------------------------------------------------

void TimelinePanel::clip_bar(UiDocument& d, Open& o, TimelineView& view, const ui::Clip* clip) {
    const ArchivePtr now = d.shared_archive();
    ImGui::SetNextItemWidth(points(180));
    if (ImGui::BeginCombo("##clip", clip == nullptr ? "(no clips)" : clip->id.c_str())) {
        for (const auto& [id, c] : now->animations) {
            if (!ImGui::Selectable(id.c_str(), id == view.active_clip)) continue;
            view.active_clip = id;
            o.session.selection.clear();
            o.session.set_playhead(0);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New Clip")) {
        new_id_ = free_id(now->animations, "clip");
        ImGui::OpenPopup("##newClip");
    }
    if (ImGui::BeginPopup("##newClip")) {
        ImGui::TextUnformatted("Clip id");
        ImGui::SetNextItemWidth(points(200));
        ImGui::InputText("##newClipId", &new_id_);
        if (ImGui::Button("Create")) {
            const std::string id = fields::trimmed(new_id_);
            if (d.execute(add_clip(id, 1))) {
                view.active_clip = id;
                o.session.set_playhead(0);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (clip == nullptr) {
        ImGui::SameLine();
        ImGui::TextDisabled("Clips animate this document's elements; state machines play them.");
        return status(d);
    }
    ImGui::SameLine();
    if (ImGui::Button("Rename")) {
        new_id_ = clip->id;
        ImGui::OpenPopup("##renameClip");
    }
    if (ImGui::BeginPopup("##renameClip")) {
        ImGui::SetNextItemWidth(points(200));
        ImGui::InputText("##renameId", &new_id_);
        if (ImGui::Button("Rename")) {
            const std::string id = fields::trimmed(new_id_);
            if (id != clip->id && d.execute(rename_clip(clip->id, id))) view.active_clip = id;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("state machines and graph nodes follow; Lua is not rewritten");
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) d.execute(remove_clip(clip->id));
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    float duration = static_cast<float>(clip->duration);
    ImGui::SetNextItemWidth(points(80));
    if (ImGui::DragFloat("s##duration", &duration, 0.01f, 0.01f, 3600, "%.2f")) {
        d.execute(edit_clip("Set duration", clip->id, "duration", [duration](const ui::Clip& c) { return with_duration(c, static_cast<double>(duration)); }));
    }
    if (ImGui::IsItemDeactivated()) d.end_interaction();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(100));
    if (ImGui::BeginCombo("##loop", std::string(ui::word(clip->loop)).c_str())) {
        for (const std::string_view name : ui::Words<ui::Loop>::names) {
            const ui::Loop loop = *ui::from_word<ui::Loop>(name);
            if (ImGui::Selectable(std::string(name).c_str(), loop == clip->loop)) d.execute(edit_clip("Set loop mode", clip->id, "", [loop](const ui::Clip& c) { return with_loop(c, loop); }));
        }
        ImGui::EndCombo();
    }
    status(d);
}

void TimelinePanel::transport(Frame& f, bool design) {
    TimelineSession& session = f.open.session;
    Scrubber& scrubber = f.open.scrubber;
    if (!design) {
        ImGui::TextDisabled("Preview is running the screen: scrubbing works in Design mode (F5 returns).");
        return;
    }
    if (ImGui::Button("|<")) {
        scrubber.pause();
        session.set_playhead(0);
    }
    ImGui::SameLine();
    const bool playing = scrubber.playing();
    if (ImGui::Button(playing ? "Pause" : "Play")) toggle_play(f);
    ImGui::SameLine();
    if (ImGui::Checkbox("Loop preview", &loop_preview_) && playing) scrubber.play(f.clip, loop_preview_);
    ImGui::SameLine();
    ImGui::TextUnformatted((seconds_text(session.playhead()) + " / " + seconds_text(f.clip.duration) + " s").c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("|  Snap");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(90));
    if (ImGui::BeginCombo("##snap", rate(f.view.snap_fps).c_str())) {
        for (const float fps : kSnaps) {
            if (ImGui::Selectable(rate(fps).c_str(), fps == f.view.snap_fps)) f.view.snap_fps = fps;
        }
        ImGui::EndCombo();
    }
}

void TimelinePanel::toggle_play(Frame& f) {
    Scrubber& scrubber = f.open.scrubber;
    if (scrubber.playing()) {
        scrubber.pause();
        f.open.session.set_playhead(scrubber.time());
    } else {
        scrubber.play(f.clip, loop_preview_);
    }
}

// --- The chosen key -----------------------------------------------------------------------------------------

void TimelinePanel::key_inspector(Frame& f) {
    UiDocument& d = f.doc;
    TimelineSession& session = f.open.session;
    const ui::Clip& clip = f.clip;
    widgets::caption("Key");
    if (session.selection.empty()) {
        ImGui::TextDisabled("Click a key; double-click a track to add one.");
        return;
    }
    if (session.selection.size() > 1) {
        ImGui::TextUnformatted((std::to_string(session.selection.size()) + " keys").c_str());
        ImGui::SetNextItemWidth(points(140));
        if (ImGui::BeginCombo("easing##ke", "--")) {
            for (const std::string_view name : ui::Words<ui::Easing::Curve>::names) {
                if (ImGui::Selectable(std::string(name).c_str(), false)) run(d, session.set_easing(clip, *ui::from_word<ui::Easing::Curve>(name)));
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("%s", kEasingHint);
        return;
    }
    const KeyId k = session.selection.front();
    const ui::AnimTrack* const t = track(clip, k.track);
    if (t == nullptr) return;
    const auto key = std::ranges::find_if(t->keys, [&](const ui::AnimKey& x) { return std::abs(x.time - k.time) <= kSameTime; });
    if (key == t->keys.end()) return;
    ImGui::TextUnformatted(k.track.property.c_str());
    float time = static_cast<float>(key->time);
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::DragFloat("time (s)##kt", &time, 0.005f, 0, static_cast<float>(clip.duration), "%.3f")) {
        try {
            const Moved moved = move_keys(clip, {k}, static_cast<double>(time) - key->time);
            if (d.execute(edit_clip("Move key", clip.id, "keytime", [&](const ui::Clip&) { return moved.clip; }))) session.selection = moved.keys;
        } catch (const std::invalid_argument& e) {
            d.message = e.what();
        }
    }
    if (ImGui::IsItemDeactivated()) d.end_interaction();
    const Element el = f.screen != nullptr ? f.screen->find(k.track.target) : Element();
    const fields::Result r = key_field(s_, "tlkey", k.track.property, key->value, el ? f.screen->widget(el) : nullptr, d.archive(), points(160));
    if (r.changed && r.value) d.execute(edit_clip("Set key value", clip.id, "keyvalue", [&](const ui::Clip& c) { return set_value(c, k, *r.value); }));
    if (r.ended) d.end_interaction();
    const fields::CurveResult curve = fields::curve("tlkey", key->easing.curve, key->easing.bezier, points(200));
    if (curve.changed) {
        d.execute(edit_clip("Set easing", clip.id, "curve", [&](const ui::Clip& c) {
            ui::Clip out = set_easing(c, k, curve.easing.curve);
            return curve.easing.bezier ? set_curve(std::move(out), k, curve.easing.bezier) : out;
        }));
    }
    if (curve.ended) d.end_interaction();
    ImGui::TextDisabled("%s", kEasingHint);
}

// --- The keyboard -------------------------------------------------------------------------------------------

void TimelinePanel::keys(Frame& f) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    UiDocument& d = f.doc;
    TimelineSession& session = f.open.session;
    const auto pressed = [&](ImGuiKey key) {
        if (!ImGui::IsKeyPressed(key)) return false;
        s_.keys_claimed = true;
        return true;
    };
    if (pressed(ImGuiKey_Delete) || pressed(ImGuiKey_Backspace)) {
        run(d, session.delete_selected(f.clip));
    } else if (io.KeyCtrl && pressed(ImGuiKey_C)) {
        const int n = session.copy(f.clip);
        d.message = n == 0 ? "Nothing selected to copy" : "Copied " + std::to_string(n) + (n == 1 ? " key" : " keys");
    } else if (io.KeyCtrl && pressed(ImGuiKey_V)) {
        run(d, session.paste(f.clip));
    } else if (io.KeyCtrl && (pressed(ImGuiKey_X) || pressed(ImGuiKey_D))) {
        // Nothing: they must not cut or duplicate elements from here.
    } else if (!io.KeyCtrl && pressed(ImGuiKey_Space)) {
        toggle_play(f);
    } else if (!io.KeyCtrl && session.selected_track && pressed(ImGuiKey_K)) {
        const TrackId id = *session.selected_track;
        run(d, session.key_at_playhead(f.clip, id, pointer(track_element(f.screen, id.target))));
    }
}

}  // namespace mason::editor::uiwork
