// The Particles workspace: the system with its timeline, the parameters with all that hangs on them, and the pictures.
#include "app/fx_workspace.hpp"

#include "app/fx_widgets.hpp"
#include "fx/fresh_entries.hpp"
#include "fx/presets.hpp"
#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace mason::editor {

using namespace fx_ui;
namespace omfx = fx::omfx;

namespace {

ImU32 packed(float r, float g, float b, float a) { return ImGui::GetColorU32(ImVec4{r, g, b, a}); }

const Array& list_of(const Value& v) {
    static const Array none;
    return v.array() ? *v.array() : none;
}

std::string joined(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : ", ") + s;
    return out;
}

// On one line: [[0.0,1.0],[1.0,0.5]].
std::string compact(const Value& v) {
    std::string s = write_json(v);
    std::erase_if(s, [](char c) { return c == ' ' || c == '\n'; });
    return s;
}

// How many seconds the tracks show: all of what ends, and some of what does not.
double horizon_of(const omfx::System& s, double length) {
    double horizon = std::isinf(length) ? 0 : length;
    for (const omfx::Emitter& e : s.emitters) horizon = std::max(horizon, static_cast<double>(e.delay + (std::isinf(e.duration) ? 3.f : e.duration)));
    return std::clamp(std::ceil(horizon * 1.15), 2.0, 60.0);
}

void draw_ruler(double horizon, float& left, float& right) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(3);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = std::max(points(40), ImGui::GetContentRegionAvail().x);
    left = at.x;
    right = at.x + width;
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImU32 color = packed(0.6f, 0.6f, 0.65f, 0.8f);
    const double step = horizon <= 4 ? 0.5 : horizon <= 12 ? 1 : horizon <= 30 ? 5 : 10;
    for (double t = 0; t <= horizon + 1e-6; t += step) {
        const auto x = static_cast<float>(static_cast<double>(at.x) + static_cast<double>(width) * t / horizon);
        draw->AddLine({x, at.y + points(10)}, {x, at.y + points(16)}, color);
        draw->AddText({x + points(2), at.y}, color, (t == std::rint(t) ? std::format("{:.0f}s", t) : std::format("{:.1f}s", t)).c_str());
    }
    ImGui::Dummy({width, points(16)});
}

void draw_track(const omfx::Emitter& e, bool silent, double horizon, double now, float left, float right) {
    const float width = right - left, y = ImGui::GetCursorScreenPos().y + points(2), height = ImGui::GetTextLineHeight();
    const auto at = [&](double t) { return static_cast<float>(static_cast<double>(left) + static_cast<double>(width) * t / horizon); };
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImU32 bar = silent ? packed(0.4f, 0.4f, 0.45f, 0.6f) : packed(0.32f, 0.6f, 0.95f, 0.85f);
    draw->AddRectFilled({left, y}, {right, y + height}, packed(0.15f, 0.16f, 0.2f, 0.6f));
    for (const fx::Cycle& c : fx::cycles_of(e, horizon)) {
        const float a = at(c.start), b = at(c.end);
        if (b - a >= 1) draw->AddRectFilled({a, y + points(2)}, {b, y + height - points(2)}, bar, points(3));
        if (c.burst) draw->AddRectFilled({a - points(1.5f), y}, {a + points(1.5f), y + height}, packed(1, 0.75f, 0.3f, silent ? 0.4f : 1));
    }
    if (e.burst == 0 && e.rate_scale == 0) draw->AddText({left + points(4), y}, packed(0.7f, 0.7f, 0.75f, 0.9f), "event-only");
    const float x = at(std::min(now, horizon));
    draw->AddLine({x, y - points(2)}, {x, y + height + points(2)}, packed(1, 0.35f, 0.35f, 1), points(2));
    ImGui::Dummy({std::max(1.f, ImGui::GetContentRegionAvail().x), height + points(4)});
}

template <typename E>
std::vector<std::string> all_names() {
    const auto names = fx::names_of<E>();
    return {names.begin(), names.end()};
}

constexpr const char* kNone = "(none)";

// What a member may be, when that is a list; else nothing.
std::optional<std::vector<std::string>> choices(const omfx::System& s, std::string_view key, std::string_view section) {
    std::vector<std::string> out;
    if (key == "target") return all_names<omfx::Target>();
    if (key == "trigger") return section == "cues" ? all_names<omfx::CueTrigger>() : all_names<omfx::EventTrigger>();
    if (key == "parameter") {
        for (const omfx::Parameter& p : s.parameters) out.push_back(p.name);
        return out;
    }
    if (key == "emitter" || key == "spawnInto") {
        out.push_back(kNone);
        for (const omfx::Emitter& e : s.emitters) out.push_back(e.name);
        return out;
    }
    return std::nullopt;
}

}  // namespace

// --- The system ---

void FxWorkspace::draw_system(OpenFx& d) {
    ImGui::SetNextItemWidth(points(130));
    std::string preset;
    if (ImGui::BeginCombo("##addEmitter", "+ Emitter")) {
        for (const omfx::Effect& e : fx::Presets::get().effects) {
            if (ImGui::Selectable(e.name.c_str())) preset = e.name;
        }
        ImGui::EndCombo();
    }
    tip("Add an emitter playing a copy of a preset effect");
    std::string made;
    if (!preset.empty() && d.attempt([&] { made = d.add_emitter(preset); })) d.chosen = made;
    ImGui::SameLine();
    if (ImGui::Button("Duplicate") && d.attempt([&] { made = d.duplicate_emitter(d.chosen); })) d.chosen = made;
    ImGui::SameLine();
    if (ImGui::Button("Remove")) {
        const std::string gone = d.chosen;
        int dropped = 0;
        if (d.attempt([&] { dropped = d.remove_emitter(gone); }) && dropped > 0) d.note = std::format("Removed '{}' and {} binding/event/cue entries that named it.", gone, dropped);
    }
    ImGui::SameLine();
    if (ImGui::ArrowButton("##emUp", ImGuiDir_Up)) d.attempt([&] { d.move_emitter(d.chosen, -1); });
    ImGui::SameLine();
    if (ImGui::ArrowButton("##emDown", ImGuiDir_Down)) d.attempt([&] { d.move_emitter(d.chosen, 1); });

    const auto content = d.content();  // of this frame
    const omfx::System& system = content->system;
    const double length = fx::length_of(system), horizon = horizon_of(system, length), now = d.player.time();
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("##emitters", 4, flags)) {
        ImGui::TableSetupColumn("on");
        ImGui::TableSetupColumn("solo");
        ImGui::TableSetupColumn("emitter", ImGuiTableColumnFlags_WidthFixed, points(150));
        ImGui::TableSetupColumn("timeline", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        draw_ruler(horizon, track_left_, track_right_);
        for (const omfx::Emitter& e : system.emitters) {
            const auto box = [&](const char* id, std::set<std::string>& names, bool there_is_on) {
                bool on = names.contains(e.name) == there_is_on;
                if (ImGui::Checkbox(id, &on) && names.erase(e.name) == 0) names.insert(e.name);
            };
            ImGui::TableNextRow();
            ImGui::PushID(("em_" + e.name).c_str());
            ImGui::TableSetColumnIndex(0);
            box("##on", d.muted, false);
            tip("Enabled in the preview (not saved)");
            ImGui::TableSetColumnIndex(1);
            box("##solo", d.soloed, true);
            tip("Solo: the preview plays only soloed emitters (events still spawn into the others)");
            ImGui::TableSetColumnIndex(2);
            draw_emitter_name(d, e);
            ImGui::TableSetColumnIndex(3);
            draw_track(e, d.silent(e.name), horizon, now, track_left_, track_right_);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("t = %.2f s   length %s   %d emitter(s)", now, (std::isinf(length) ? "endless" : std::format("{:.2f} s", length)).c_str(), static_cast<int>(system.emitters.size()));
}

void FxWorkspace::draw_emitter_name(OpenFx& d, const omfx::Emitter& e) {
    if (e.name != renaming_) {
        const std::string label = e.effect == e.name ? e.name : e.name + "  (" + e.effect + ")";
        if (ImGui::Selectable(label.c_str(), e.name == d.chosen)) d.chosen = e.name;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) renaming_ = new_name_ = e.name;
        tip("Double-click to rename");
        return;
    }
    ImGui::SetNextItemWidth(-1);
    const bool entered = ImGui::InputText("##rename", &new_name_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (!entered && !ImGui::IsItemDeactivated()) {
        if (!ImGui::IsItemActive()) ImGui::SetKeyboardFocusHere(-1);
        return;
    }
    renaming_.clear();
    const std::string from = e.name, to = fx::trimmed(new_name_);
    const bool muted = d.muted.contains(from), soloed = d.soloed.contains(from), chosen = d.chosen == from;
    if (to.empty() || to == from || !d.attempt([&] { d.rename_emitter(from, to); })) return;
    if (muted) d.muted.insert(to);
    if (soloed) d.soloed.insert(to);
    if (chosen) d.chosen = to;
}

// --- Parameters, bindings, events, light, cues ---

void FxWorkspace::draw_parameters(OpenFx& d) {
    const auto content = d.content();
    const omfx::System& system = content->system;
    if (header("Exposed parameters", true)) {
        ImGui::TextDisabled("Inputs the game sets per instance. Sliders drive the preview only; defaults are saved.");
        for (const omfx::Parameter& p : system.parameters) {
            ImGui::PushID(("param_" + p.name).c_str());
            draw_parameter(d, p);
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(points(120));
        ImGui::InputTextWithHint("##pname", "name", &new_parameter_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(90));
        ImGui::Combo("##ptype", &new_parameter_type_, "float\0vector\0color\0");
        ImGui::SameLine();
        if (const std::string name = fx::trimmed(new_parameter_); ImGui::Button("Add parameter") && !name.empty()) {
            constexpr std::array<float, 4> first[]{{1, 0, 0, 0}, {0, 0, 0, 0}, {1, 1, 1, 1}};
            const omfx::Parameter p{name, static_cast<omfx::ParameterType>(new_parameter_type_), first[new_parameter_type_]};
            if (d.attempt([&] { d.put_parameter({}, {}, p); })) new_parameter_.clear();
        }
        if (d.picture && ImGui::SmallButton("Reset preview values")) d.player.reset_parameters();
    }
    if (header("Bindings (parameter -> value)", false)) {
        draw_section(d, "bindings", [&] { return fx::fresh_binding(system); }, system.parameters.empty() ? "Add a parameter first." : nullptr);
    }
    if (header("Events", false)) draw_events(d);
    if (header("Light", false)) draw_light(d);
    if (header("Sound cues", false)) {
        draw_section(d, "cues", fx::fresh_cue, nullptr);
        ImGui::TextDisabled("Sounds are names the game resolves (or the document's embedded sounds).");
    }
    if (!d.player.log().empty() && header("Preview log", false)) {
        for (const std::string& line : d.player.log()) ImGui::TextDisabled("%s", line.c_str());
    }
}

void FxWorkspace::draw_parameter(OpenFx& d, const omfx::Parameter& p) {
    using Type = omfx::ParameterType;
    ImGui::Text("%s  (%s)", p.name.c_str(), fx::pretty_name(p.type).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("x")) {
        int dropped = 0;
        if (d.attempt([&] { dropped = d.remove_parameter(p.name); }) && dropped > 0) d.note = std::format("Removed parameter '{}' and its {} binding(s).", p.name, dropped);
        return;
    }
    const auto numbers = [&](const char* label, std::array<float, 4>& v) {
        return p.type == Type::vector ? ImGui::DragFloat3(label, v.data(), 0.01f) : ImGui::ColorEdit4(label, v.data(), ImGuiColorEditFlags_AlphaBar);
    };
    omfx::Parameter next = p;
    ImGui::SetNextItemWidth(points(220));
    if (p.type == Type::scalar ? ImGui::DragFloat("default", next.value.data(), 0.01f) : numbers("default", next.value)) {
        d.attempt([&] { d.put_parameter("param:" + p.name, p.name, next); });
    }
    if (!d.picture) return;
    const std::array<float, 4>* const given = d.player.parameter(p.name);
    std::array<float, 4> now = given ? *given : p.value;
    ImGui::SetNextItemWidth(points(220));
    const float x = p.value[0];
    if (p.type == Type::scalar ? ImGui::SliderFloat("preview", now.data(), std::min(0.f, x), std::max(4.f, x * 4)) : numbers("preview", now)) d.player.set_parameter(p.name, now);
}

void FxWorkspace::draw_events(OpenFx& d) {
    ImGui::TextDisabled("Particle deaths/impacts of an emitter, or custom events the game raises, spawn into");
    ImGui::TextDisabled("emitters, reach the game by name ('forward') and play sounds.");
    draw_section(d, "events", [&] { return fx::fresh_event(d.system().emitters.front().name); }, nullptr);
    std::vector<std::string> custom;
    for (const omfx::EventHandler& h : d.system().handlers) {
        if (h.trigger == omfx::EventTrigger::custom && std::ranges::find(custom, h.source) == custom.end()) custom.push_back(h.source);
    }
    if (custom.empty() || !d.picture) return;
    ImGui::TextDisabled("Raise in the preview:");
    for (const std::string& name : custom) {
        ImGui::SameLine();
        if (ImGui::SmallButton(name.c_str())) d.player.raise(name);
    }
}

void FxWorkspace::draw_light(OpenFx& d) {
    bool has = d.system().light.has_value();
    if (ImGui::Checkbox("the system casts a light", &has)) {
        d.attempt([&] { d.set_light({}, has ? fx::fresh_light() : Value()); });
        return;
    }
    if (!has) return;
    const Value light = d.view()["light"];
    for (const auto& [key, value] : *light.object()) {
        ImGui::PushID(("light_" + key).c_str());
        const auto next = draw_value(d, key, value, "light");
        ImGui::PopID();
        if (!next) continue;
        Value changed = light;
        changed.set(key, *next);
        d.attempt([&] { d.set_light("light:" + key, std::move(changed)); });
        return;
    }
    ImGui::TextDisabled("keys: [seconds, intensity] pairs over the instance's life (empty = constant).");
}

void FxWorkspace::draw_section(OpenFx& d, const char* section, const std::function<Value()>& fresh, const char* cannot_add) {
    const Array entries = list_of(d.view()[section]);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        ImGui::PushID((section + std::to_string(i)).c_str());
        const bool removed = draw_entry(d, section, static_cast<int>(i), entries[i]);
        ImGui::PopID();
        ImGui::Separator();
        if (removed) break;
    }
    if (cannot_add) ImGui::TextDisabled("%s", cannot_add);
    else if (ImGui::SmallButton((std::string("+ add##") + section).c_str())) d.attempt([&] { d.add_entry(section, fresh()); });
}

bool FxWorkspace::draw_entry(OpenFx& d, const std::string& section, int index, const Value& entry) {
    if (ImGui::SmallButton("x")) {
        d.attempt([&] { d.remove_entry(section, index); });
        return true;
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    for (const auto& [key, value] : *entry.object()) {
        ImGui::PushID(key.c_str());
        const auto next = draw_value(d, key, value, section);
        ImGui::PopID();
        if (next) d.attempt([&] { d.set_entry_field(section, index, key, *next); });
    }
    ImGui::EndGroup();
    return false;
}

// One member, by what it is. The new value when it was edited.
std::optional<Value> FxWorkspace::draw_value(const OpenFx& d, const std::string& key, const Value& value, std::string_view section) {
    const char* const label = key.c_str();
    ImGui::SetNextItemWidth(points(200));
    if (const auto from = choices(d.system(), key, section)) {
        const std::string now = value.is_null() ? kNone : value.as_string();
        std::optional<Value> picked;
        if (!ImGui::BeginCombo(label, now.c_str())) return picked;
        for (const std::string& c : *from) {
            if (ImGui::Selectable(c.c_str(), c == now)) picked = c == kNone ? Value() : Value(c);
        }
        ImGui::EndCombo();
        return picked;
    }
    if (value.boolean()) {
        bool on = *value.boolean();
        return ImGui::Checkbox(label, &on) ? std::optional<Value>(on) : std::nullopt;
    }
    if (value.is_integer()) {
        int v = static_cast<int>(value.as_integer(0));
        return ImGui::DragInt(label, &v, 0.2f) ? std::optional<Value>(v) : std::nullopt;
    }
    if (value.is_number()) {
        auto v = static_cast<float>(value.as_number(0));
        return ImGui::DragFloat(label, &v, 0.01f) ? std::optional<Value>(v) : std::nullopt;
    }
    if (const Array* const a = value.array(); a && a->size() == 3 && a->front().is_number()) {
        float v[3];
        for (std::size_t i = 0; i < 3; ++i) v[i] = static_cast<float>((*a)[i].as_number(0));
        return ImGui::DragFloat3(label, v, 0.01f) ? std::optional<Value>(Array{v[0], v[1], v[2]}) : std::nullopt;
    }
    const std::string text = value.as_string();
    if (text.size() == 9 && text.front() == '#') {
        const auto next = color(label, omfx::parse_color(text));
        return next ? std::optional<Value>(omfx::format_color(*next)) : std::nullopt;
    }
    if (value.string() || value.is_null()) {
        // What is typed counts when the field is left.
        const std::string id = std::to_string(ImGui::GetID(label));
        std::string shown = text_for_ == id ? text_ : text;
        if (ImGui::InputTextWithHint(label, value.is_null() ? kNone : "", &shown)) text_for_ = id, text_ = shown;
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            text_for_.clear();
            const std::string typed = fx::trimmed(text_);
            return typed.empty() ? Value() : Value(typed);
        }
        if (text_for_ == id && !ImGui::IsItemActive()) text_for_.clear();
        return std::nullopt;
    }
    ImGui::TextDisabled("%s: %s", label, compact(value).c_str());
    return std::nullopt;
}

// --- Sprites ---

void FxWorkspace::draw_sprites(OpenFx& d) {
    if (ImGui::Button("Embed PNG / OMT...")) pick_picture(d, [](OpenFx& o, const fs::path& p) { embed(o, p); });
    ImGui::SameLine();
    ImGui::TextDisabled("or drop image files onto the window");
    const auto content = d.content();
    if (content->sprites.empty()) ImGui::TextDisabled("No embedded sprites. Effects with a texture sprite list them in their Render section.");
    for (const omfx::EmbeddedSprite& s : content->sprites) {
        ImGui::PushID(("sprite_" + s.name).c_str());
        draw_thumbnail(s);
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted(s.name.c_str());
        const std::vector<std::string> users = d.sprite_users(s.name);
        ImGui::TextDisabled("%s%s", size_text(static_cast<std::int64_t>(s.bytes.size())).c_str(), (users.empty() ? "   unused" : "   used by " + joined(users)).c_str());
        if (ImGui::SmallButton("Remove") && d.attempt([&] { d.remove_sprite(s.name); }) && !users.empty()) {
            d.note = std::format("'{}' is still named by {}: they now look for a file of that name.", s.name, joined(users));
        }
        ImGui::EndGroup();
        ImGui::PopID();
    }
    const std::vector<std::string> files = fx::external_textures(*content);
    if (files.empty()) return;
    ImGui::Separator();
    ImGui::TextDisabled("Texture files (not embedded, resolved next to the document):");
    for (const std::string& t : files) {
        const bool missing = d.picture && std::ranges::find(d.picture->missing(), t) != d.picture->missing().end();
        if (missing) ImGui::TextColored(kRefused, "%s  (not found)", t.c_str());
        else ImGui::TextUnformatted(t.c_str());
    }
}

// Made once, as long as the picture under that name is the same. Enlarged, its pixels stay sharp.
void FxWorkspace::draw_thumbnail(const omfx::EmbeddedSprite& s) {
    Thumbnail& t = thumbnails_[s.name];
    if (t.bytes.empty() || t.bytes != s.bytes) {
        if (t.texture) glDeleteTextures(1, &t.texture);
        t = {0, 0, s.bytes};
        try {
            const cenda::omformat::RgbaImage image = omfx::decode_sprite(s);
            t.texture = upload_picture(image);
            t.width = image.width;
        } catch (const std::exception&) {
            t.texture = 0;
        }
    }
    const ImVec2 size{points(48), points(48)};
    if (!t.texture) return ImGui::Dummy(size);
    const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    const bool sharp = static_cast<float>(t.width) < size.x && platform.DrawCallback_SetSamplerNearest;
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    if (sharp) draw->AddCallback(platform.DrawCallback_SetSamplerNearest, nullptr);
    ImGui::Image(static_cast<ImTextureID>(t.texture), size);
    if (sharp) draw->AddCallback(platform.DrawCallback_SetSamplerLinear, nullptr);
}

}  // namespace mason::editor
