// The sounds of an asset: Java's SoundsEditor.
#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"
#include "asset/container.hpp"

#include <algorithm>

namespace mason::editor::assetui {

namespace {

struct Usual {
    const char *event, *kind, *tip;
};
constexpr Usual kUsual[] = {
    {"step", "BLOCK", "Played while walking on this block"},
    {"break", "BLOCK", "Played when the block finishes breaking"},
    {"place", "BLOCK", "Played when the block is placed"},
    {"hit", "BLOCK", "Played periodically while demolishing"},
    {"hurt", "ENTITY", "Played when the entity takes damage"},
    {"death", "ENTITY", "Played when the entity dies"},
    {"ambient", "ENTITY", "Ambient entity voice"},
};
std::string kind_of(std::string_view event) {
    const auto it = std::ranges::find(kUsual, event, [](const Usual& u) { return std::string_view(u.event); });
    return it != std::end(kUsual) ? it->kind : "CUSTOM";
}

constexpr float kChip = 24, kGap = 6, kSegment = 74, kPlay = 54;

void paint_chip(Painter& g, float x, float y, float w, float h, const Strip::Ease& s, const std::string& text, int count) {
    const StripTheme& t = g.theme;
    g.round(x, y, w, h, h / 2, shade(mix(alpha(t.surface, 0.6f), t.hover, s.hover), -0.05f * s.press));
    g.outline(x, y, w, h, h / 2, 1, mix(t.border, t.strong, s.hover * 0.7f));
    g.text(text, x + 11, y + h / 2, Align::left, Weight::medium, kLabel, mix(t.dim, t.text, s.hover));
    if (count > 0) g.badge(x + 11 + g.measure(text, Weight::medium, kLabel) + 5, y + h / 2, std::to_string(count));
}

// Half of a pill: round at its outer end.
void paint_segment(Painter& g, float x, float y, float w, float h, const Strip::Ease& s, const char* text, bool left) {
    const StripTheme& t = g.theme;
    const float radius = h / 2;
    const Argb fill = mix(mix(alpha(t.surface, 0.8f), t.hover, s.hover * 0.6f), alpha(t.accent, 0.85f), s.selected);
    g.round(x, y, w, h, radius, fill);
    g.fill(left ? x + w - radius : x, y, radius, h, fill);
    g.text(text, x + w / 2, y + h / 2, Align::center, Weight::medium, kLabel, mix(mix(t.dim, t.on_accent, s.selected), t.text, std::max(0.f, s.hover - s.selected)));
}

void paint_play(Painter& g, float x, float y, float w, float h, const Strip::Ease& s, bool enabled) {
    const StripTheme& t = g.theme;
    const float hover = enabled ? s.hover : 0, press = enabled ? s.press : 0;
    g.round(x, y, w, h, h / 2, shade(enabled ? mix(t.surface, alpha(t.accent, 0.55f), hover) : alpha(t.surface, 0.45f), -0.06f * press));
    g.outline(x, y, w, h, h / 2, 1, enabled ? mix(t.border, t.strong, hover) : alpha(t.border, 0.5f));
    g.text("Play", x + w / 2, y + h / 2, Align::center, Weight::medium, kLabel, enabled ? mix(t.dim, t.text, std::max(hover, press)) : t.faint);
}

}  // namespace

void EditorWindow::draw_sounds() {
    const auto sounds = state().sounds;
    if (sounds.empty()) dim("No sounds declared - the object is silent. Add an event below to give it a voice.");
    else line("Declared sounds (" + std::to_string(sounds.size()) + ")");
    dim("Several entries on one event = random pick per trigger. Custom event names are allowed.");
    gap(4);
    draw_new_sounds();
    gap(6);
    ImGui::Separator();
    gap(4);

    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < sounds.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (draw_sound_head(i, sounds[i])) gone = i;
        draw_sound(i, sounds[i]);
        if (const std::string problem = asset::sound_problem(state(), i); !problem.empty()) error_line(problem);
        else if (const auto note = sound_notes_.find(i); note != sound_notes_.end()) dim("  " + note->second);
        gap(8);
        ImGui::PopID();
    }
    if (!gone) return;
    sound_notes_.clear();
    edit("Remove Sound", "", [&](asset::AssetState& s) { s.sounds.erase(s.sounds.begin() + static_cast<std::ptrdiff_t>(*gone)); });
}

// A chip for each usual event, with how many there are, and one for any other.
void EditorWindow::draw_new_sounds() {
    const float width = std::max(1.f, Strip::available());
    Strip strip;
    float x = 0, y = 0;
    const auto add = [&](const std::string& id, const std::string& text, int count) {
        const float w = static_cast<float>(text.size()) * kLetter + 22 + (count > 0 ? 28.f : 0.f);
        if (x + w > width && x > 0) x = 0, y += kChip + kGap;
        strip.add(id, x, y, w, kChip, [text, count](Painter& g, float px, float py, float pw, float h, const Strip::Ease& s) { paint_chip(g, px, py, pw, h, s, text, count); });
        x += w + kGap;
    };
    for (const Usual& u : kUsual) {
        add(u.event, u.event, static_cast<int>(std::ranges::count(state().sounds, std::string(u.event), [](const asset::Sound& s) { return asset::trimmed(s.event); })));
    }
    const std::string custom = "custom";
    add(custom, "+ custom", 0);
    const auto use = strip.draw("##chips", width, y + kChip + 2);
    for (const Usual& u : kUsual) {
        if (use.hovered == u.event) ImGui::SetTooltip("%s", u.tip);
    }
    if (use.hovered == custom) ImGui::SetTooltip("Add a sound with a custom event name");
    if (!use.clicked.empty()) {
        edit("Add Sound", "", [&](asset::AssetState& s) { s.sounds.emplace_back().event = use.clicked == custom ? "" : use.clicked; });
    }
}

bool EditorWindow::draw_sound_head(std::size_t row, const asset::Sound& s) {
    const std::string event = asset::trimmed(s.event), resource = asset::trimmed(s.resource), kind = kind_of(event);
    const std::string detail = !s.embedded ? (resource.empty() ? "no resource" : resource)
                                           : (s.sample.label.empty() ? "no audio" : s.sample.label) + (s.sample ? "  " + asset::human_bytes(s.sample.bytes->size()) : "");
    const bool playable = s.embedded ? s.sample && !s.sample.bytes->empty() : resource.starts_with('/');
    const float width = std::max(1.f, Strip::available()), top = (kHeadHeight - kPillHeight) / 2;
    const float remove = width - kRemoveWidth - 4, play = remove - 8 - kPlay, embedded = play - 10 - kSegment, reference = embedded - kSegment;

    Strip strip;
    strip.add("bg", 0, 0, width, kHeadHeight, paint_card);
    strip.add("deco.title", 10, 0, std::max(20.f, width - (kSegment * 2 + kPlay + kRemoveWidth + 34) - 12), kHeadHeight,
              [&](Painter& g, float x, float y, float w, float h, const Strip::Ease&) { paint_title(g, x, y, w, h, g.badge(x, y + h / 2, kind), event, detail); });
    strip.add("resource", reference, top, kSegment, kPillHeight,
              [](Painter& g, float x, float y, float w, float h, const Strip::Ease& e) { paint_segment(g, x, y, w, h, e, "Resource", true); }, !s.embedded);
    strip.add("embedded", embedded, top, kSegment, kPillHeight,
              [](Painter& g, float x, float y, float w, float h, const Strip::Ease& e) { paint_segment(g, x, y, w, h, e, "Embedded", false); }, s.embedded);
    strip.add("play", play, top, kPlay, kPillHeight, [playable](Painter& g, float x, float y, float w, float h, const Strip::Ease& e) { paint_play(g, x, y, w, h, e, playable); });
    strip.add("remove", remove, top, kRemoveWidth, kPillHeight, paint_remove);
    const auto use = strip.draw(head_id(row).c_str(), width, kHeadHeight);

    if (use.hovered == "resource") {
        ImGui::SetTooltip("Reference a .wav shipped in the game's /sounds/ resources. Many objects can share one sample without duplicating audio.");
    }
    if (use.hovered == "embedded") ImGui::SetTooltip("Bundle the audio bytes inside this file - the asset stays self-contained.");
    if (use.hovered == "play") {
        ImGui::SetTooltip("%s", !playable     ? "Pick a sample or set a /resource path first"
                                : s.variation ? "Preview at the row's volume with a random pitch from the range (as in-game)"
                                              : "Preview at the row's volume");
    }
    if (use.hovered == "remove") ImGui::SetTooltip("Remove this sound");
    if (use.clicked == "resource" && s.embedded) edit("Use Sound Resource", "", [&](asset::AssetState& a) { a.sounds[row].embedded = false; });
    if (use.clicked == "embedded" && !s.embedded) {
        edit("Embed Sound", "", [&](asset::AssetState& a) { a.sounds[row].embedded = true; });
        if (!s.sample) pick_sample(row);
    }
    if (use.clicked == "play" && playable) {
        asset::Sound played = s;
        played.resource = resource;
        if (std::string why = services_.sounds.play(played); why.empty()) sound_notes_.erase(row);
        else sound_notes_[row] = std::move(why);
    }
    return use.clicked == "remove";
}

void EditorWindow::draw_sound(std::size_t row, const asset::Sound& s) {
    const std::string place = std::to_string(row);
    const auto change = [&](const char* label, const char* key, const std::function<void(asset::Sound&)>& what) {
        edit(label, std::string("sound.") + key + "." + place, [&](asset::AssetState& a) { what(a.sounds[row]); });
    };
    gap(2);
    dim("  ");
    ImGui::SameLine();
    if (const auto event = text_field("Event##name", "event name", s.event, kNameField)) change("Rename Sound Event", "event", [&](asset::Sound& a) { a.event = *event; });
    ImGui::SameLine();
    if (s.embedded) {
        dim((s.sample.label.empty() ? "(unset)" : s.sample.label) + " (" + (s.sample ? asset::human_bytes(s.sample.bytes->size()) : "no audio") + ")");
        ImGui::SameLine();
        if (ImGui::SmallButton(s.sample ? "Replace audio..." : "Pick audio...")) pick_sample(row);
    } else if (const auto path = text_field("##resource", "/sounds/Example.wav", s.resource, 300)) {
        change("Edit Sound Resource", "resource", [&](asset::Sound& a) { a.resource = *path; });
    }

    dim("  ");
    ImGui::SameLine();
    float volume = s.volume, low = s.pitch_min, high = s.pitch_max;
    bool variation = s.variation;
    ImGui::SetNextItemWidth(points(150));
    if (ImGui::SliderFloat("Volume", &volume, 0, 2, "%.2f")) change("Set Sound Volume", "volume", [&](asset::Sound& a) { a.volume = volume; });
    ImGui::SameLine();
    if (ImGui::Checkbox("Pitch variation", &variation)) change("Set Pitch Variation", "variation", [&](asset::Sound& a) { a.variation = variation; });
    tip("The walking-sound noise-alteration algorithm: each playback draws a random pitch from the min/max range so repeated triggers don't sound identical. Unchecked = natural pitch.");
    if (!s.variation) return;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(100));
    if (ImGui::SliderFloat("Min##pitch", &low, 0.5f, 2, "%.2f")) change("Set Lowest Pitch", "low", [&](asset::Sound& a) { a.pitch_min = low; });
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(100));
    if (ImGui::SliderFloat("Max##pitch", &high, 0.5f, 2, "%.2f")) change("Set Highest Pitch", "high", [&](asset::Sound& a) { a.pitch_max = high; });
}

void EditorWindow::pick_sample(std::size_t row) {
    services_.pick_sound([this, row, apply = later()](asset::Part file, const fs::path& path) {
        sound_notes_.erase(row);
        const std::string extension = to_utf8(path.extension());
        apply("Pick Audio", [&](asset::AssetState& s) {
            if (row >= s.sounds.size()) return;
            s.sounds[row].sample = std::move(file);
            s.sounds[row].extension = extension.size() > 1 ? extension.substr(1) : "wav";
        });
    });
}

}  // namespace mason::editor::assetui
