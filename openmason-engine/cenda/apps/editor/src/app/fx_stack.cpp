// The Particles workspace: the emitter that is chosen, and the stacks of modules its particles go through. A built-in module is made
// from fields of the effect: they stand below it.
#include "app/fx_workspace.hpp"

#include "app/fx_widgets.hpp"
#include "fx/fresh_entries.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace mason::editor {

using namespace fx_ui;
namespace omfx = fx::omfx;
using omfx::Stage;

namespace {

const char* label_of(Stage stage) {
    switch (stage) {
        case Stage::emitter_update: return "Emitter Update";
        case Stage::particle_spawn: return "Particle Spawn (initialize)";
        default: return "Particle Update";
    }
}

std::vector<omfx::Module> ready_made(Stage stage) {
    if (stage == Stage::particle_update) return {fx::curl_noise_velocity(2, 0.5f, 0.5f), fx::attractor(0, 1, 0, 4)};
    if (stage == Stage::emitter_update) return {fx::pulsing_rate(1)};
    return {};
}

bool is_builtin(const omfx::Module& m, std::string_view name) { return m.builtin && *m.builtin == name; }

// Of a stack: before what moves the particles.
int before_move(const std::vector<omfx::Module>& stack) {
    const auto it = std::ranges::find_if(stack, [](const omfx::Module& m) { return is_builtin(m, "forces") || is_builtin(m, "move"); });
    return static_cast<int>(it - stack.begin());
}

bool drag3(const char* label, std::array<float, 3>& v, float speed, float low, float high) { return ImGui::DragFloat3(label, v.data(), speed, low, high); }


}  // namespace

omfx::Effect& FxWorkspace::change() {
    if (!changed_) changed_ = effect_;
    return *changed_;
}

void FxWorkspace::browse(OpenFx& d) {
    // The picture is the next one of the effect.
    pick_picture(d, [name = effect_.name](OpenFx& o, const fs::path& file) {
        std::string sprite;
        if (!embed(o, file, &sprite)) return;
        const omfx::Effect* const now = o.effect(name);
        if (!now) return;
        omfx::Effect next = *now;
        if (next.sprite != omfx::Sprite::texture) next.textures.clear();
        if (next.textures.size() >= omfx::kMaxTextures || std::ranges::find(next.textures, sprite) != next.textures.end()) return;
        next.sprite = omfx::Sprite::texture;
        next.textures.push_back(sprite);
        o.attempt([&] { o.put_effect({}, name, next); });
    });
}

void FxWorkspace::draw_stack(OpenFx& d) {
    const auto content = d.content();
    const omfx::Emitter* const e = fx::find_emitter(content->system, d.chosen);
    if (!e) return ImGui::TextDisabled("No emitter selected.");
    effect_ = *fx::find_effect(*content, e->effect);
    changed_.reset();
    after_.clear();
    ImGui::Text("Emitter '%s' plays '%s'", e->name.c_str(), effect_.name.c_str());
    if (const std::size_t playing = d.emitters_playing(effect_.name).size(); playing > 1) {
        ImGui::TextColored(kShared, "Shared with %d other emitter(s): edits apply to all. Duplicate the emitter to edit a copy.", static_cast<int>(playing) - 1);
    }
    if (header("Emitter (timeline and placement)", true)) draw_emitter(d, *e);

    if (effect_name_of_ != effect_.name) effect_name_ = effect_name_of_ = effect_.name;
    ImGui::SetNextItemWidth(points(200));
    ImGui::InputText("effect name", &effect_name_);
    if (const std::string name = fx::trimmed(effect_name_); ImGui::IsItemDeactivatedAfterEdit() && !name.empty() && name != effect_.name) change().name = name;

    for (const Stage stage : {Stage::emitter_update, Stage::particle_spawn, Stage::particle_update}) draw_stage(d, stage);
    if (header("Events", false)) {
        ImGui::TextDisabled("Particle sub-emitters (each particle spawns these):");
        draw_sub_emitters(d);
        ImGui::Separator();
        ImGui::TextDisabled("FX events from this emitter (see FX Parameters > Events for all):");
        draw_events_of(d, e->name);
    }
    if (header("Render", false)) draw_render(d);
    if (header("Custom attributes", false)) draw_attributes(d);

    if (changed_) d.attempt([&] { d.put_effect("effect:" + effect_.name, effect_.name, *changed_); });
    changed_.reset();
    for (const auto& what : std::exchange(after_, {})) what();
}

// --- The emitter ---

void FxWorkspace::draw_emitter(OpenFx& d, const omfx::Emitter& e) {
    const auto set = [&](const char* field, Value v) { d.attempt([&] { d.set_emitter_field(e.name, field, std::move(v)); }); };
    const auto number = [&](const char* field, const char* label, float now, float high) {
        ImGui::SetNextItemWidth(points(160));
        if (const auto v = drag(label, now, 0.01f, 0, high)) set(field, *v);
    };
    const auto whole = [&](const char* field, const char* label, int now, float speed, int high) {
        ImGui::SetNextItemWidth(points(160));
        if (ImGui::DragInt(label, &now, speed, 0, high)) set(field, std::max(0, now));
    };
    number("delay", "delay (s)", e.delay, 3600);
    bool forever = std::isinf(e.duration);
    if (ImGui::Checkbox("runs until stopped", &forever)) set("duration", forever ? Value("forever") : Value(1.0));
    if (!std::isinf(e.duration)) {
        number("duration", "duration (s)", e.duration, 3600);
        whole("loops", "loops (0 = forever)", e.loops, 0.1f, 100'000);
        number("interval", "interval (s)", e.interval, 3600);
    }
    whole("burst", "burst per cycle", e.burst, 0.5f, 1'000'000);
    number("rateScale", "rate scale", e.rate_scale, 1000);
    number("sizeScale", "size scale", e.size_scale, 1000);
    number("speedScale", "speed scale", e.speed_scale, 1000);
    if (auto v = e.offset; drag3("offset", v, 0.01f, -1000, 1000)) set("offset", Array{v[0], v[1], v[2]});
    if (const auto v = color("tint", e.tint)) set("tint", omfx::format_color(*v));
    bool directed = e.direction.has_value();
    if (ImGui::Checkbox("override launch direction", &directed)) set("direction", directed ? Value(Array{0, 1, 0}) : Value());
    if (!e.direction) return;
    if (auto v = *e.direction; drag3("direction", v, 0.01f, -1, 1)) set("direction", Array{v[0], v[1], v[2]});
}

// --- The stacks ---

void FxWorkspace::draw_stage(OpenFx& d, Stage stage) {
    if (!header(label_of(stage), true)) return;
    const std::string effect = effect_.name;
    const std::vector<omfx::Module> stack = fx::stack_of(effect_, stage);
    ImGui::PushID(fx::name_of(stage));
    for (int i = 0; i < static_cast<int>(stack.size()); ++i) {
        const omfx::Module& m = stack[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        const bool open = ImGui::TreeNodeEx("##mod", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap, "%s%s", m.name.c_str(),
                                            m.builtin ? "" : ("   [graph: " + std::to_string(m.nodes.size()) + " nodes]").c_str());
        ImGui::SameLine(std::max(points(160), ImGui::GetContentRegionAvail().x - points(70) + ImGui::GetCursorPosX()));
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) later([=, &d] { d.attempt([&] { d.move_module(effect, stage, i, -1); }); });
        ImGui::SameLine();
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) later([=, &d] { d.attempt([&] { d.move_module(effect, stage, i, 1); }); });
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) later([=, &d] { d.attempt([&] { d.remove_module(effect, stage, i); }); });
        tip("Remove the module (built-ins can come back through + Add module)");
        if (open) {
            if (!m.builtin) {
                if (ImGui::Button("Edit graph")) later([=, &d] { open_graph(d, fx::ModuleRef{effect, stage, i}); });
                ImGui::SameLine();
                ImGui::TextDisabled("custom module - open it in FX Graph");
            } else if (!draw_builtin(*m.builtin)) {
                ImGui::TextDisabled("No settings.");
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    draw_add_module(d, stage, stack);
    ImGui::PopID();
}

void FxWorkspace::draw_add_module(OpenFx& d, Stage stage, const std::vector<omfx::Module>& stack) {
    ImGui::SetNextItemWidth(points(170));
    if (!ImGui::BeginCombo("##add", "+ Add module")) return;
    const std::string effect = effect_.name;
    const int end = static_cast<int>(stack.size());
    const auto add = [&](const omfx::Module& m, int at, bool edit) {
        later([=, &d] {
            if (d.attempt([&] { d.add_module(effect, stage, m, at); }) && edit) open_graph(d, fx::ModuleRef{effect, stage, at});
        });
    };
    // Those of the engine that are missing.
    for (const omfx::Module& m : omfx::default_stack(stage)) {
        const bool there = std::ranges::any_of(stack, [&](const omfx::Module& s) { return is_builtin(s, m.name); });
        if (!there && ImGui::Selectable(("built-in: " + m.name).c_str())) add(m, m.name == "lifetime" || m.name == "initialize" ? 0 : end, false);
    }
    for (const omfx::Module& m : ready_made(stage)) {
        if (ImGui::Selectable(m.name.c_str())) add(m, before_move(stack), false);
    }
    if (ImGui::Selectable("empty custom module")) {
        const std::string name = fx::unique_name("custom", [&](const std::string& n) { return std::ranges::find(stack, n, &omfx::Module::name) != stack.end(); });
        add(*fx::GraphDraft::empty(name).lower().module, end, true);
    }
    ImGui::EndCombo();
}

// --- What built-in modules are made from ---

bool FxWorkspace::draw_builtin(const std::string& module) {
    const omfx::Effect& e = effect_;
    if (module == "rate") {
        if (const auto v = drag("rate (/s)", e.rate, 0.5f, 0, 100'000)) change().rate = *v;
    } else if (module == "initialize") {
        draw_initialize();
    } else if (module == "lifetime") {
        draw_lifetime();
    } else if (module == "forces") {
        if (auto v = e.gravity; drag3("gravity", v, 0.05f, -200, 200)) change().gravity = v;
        if (const auto v = drag("drag", e.drag, 0.01f, 0, 50)) change().drag = *v;
        if (const auto v = drag("wind influence", e.wind, 0.01f, -10, 10)) change().wind = *v;
    } else if (module == "move") {
        if (bool on = e.collides; ImGui::Checkbox("collides with the world", &on)) change().collides = on;
        if (e.collides) {
            if (const auto v = slider("bounce", e.bounce, 0, 1)) change().bounce = *v;
            if (const auto v = slider("friction (kept)", e.friction, 0, 1)) change().friction = *v;
        }
    } else if (module == "spin") {
        if (const auto v = range("spin (deg/s)", e.spin, 1, -7200, 7200)) change().spin = *v;
    } else if (module == "trail") {
        ImGui::TextDisabled("Trail sub-emitters are listed under Events.");
    } else {
        return false;
    }
    return true;
}

void FxWorkspace::draw_initialize() {
    using omfx::Shape;
    const omfx::Effect& e = effect_;
    if (const auto v = range("lifetime (s)", e.lifetime, 0.01f, 0.01f, 600)) change().lifetime = *v;
    if (const auto v = choice("shape", e.shape); v && *v != e.shape) {
        omfx::Effect& next = change();
        next.shape = *v;
        next.radius = std::max(e.radius, 0.5f);
        for (std::size_t c = 0; c < 3; ++c) next.half[c] = std::max(e.half[c], 0.5f);
    }
    if (e.shape == Shape::sphere || e.shape == Shape::disc) {
        if (const auto v = drag("radius", e.radius, 0.01f, 0, 100)) change().radius = *v;
    } else if (e.shape == Shape::box) {
        if (auto v = e.half; drag3("half extents", v, 0.01f, 0, 100)) change().half = {std::max(0.f, v[0]), std::max(0.f, v[1]), std::max(0.f, v[2])};
    }
    if (const auto v = range("speed", e.speed, 0.02f, 0, 500)) change().speed = *v;
    if (auto v = e.direction; drag3("direction", v, 0.01f, -1, 1)) change().direction = v;
    if (const auto v = slider("spread (deg)", e.spread, 0, 180)) change().spread = *v;
    if (const auto v = range("start size", e.start_size, 0.005f, 0, 100)) change().start_size = *v;
    if (const auto v = range("end size", e.end_size, 0.005f, 0, 100)) change().end_size = *v;
    if (const auto v = range("rotation (deg)", e.rotation, 1, -3600, 3600)) change().rotation = *v;
    if (const auto v = slider("brightness jitter", e.color_jitter, 0, 1)) change().color_jitter = *v;
}

void FxWorkspace::draw_lifetime() {
    const omfx::Effect& e = effect_;
    if (e.color_keys.empty()) {
        if (const auto v = color("start colour", e.color_start)) change().color_start = *v;
        if (const auto v = color("end colour", e.color_end)) change().color_end = *v;
    }
    ImGui::TextDisabled(e.color_keys.empty() ? "Gradient: start -> end. Add keys for more stops." : "Gradient keys (t, colour)");
    std::vector<omfx::ColorKey> colors = e.color_keys;
    bool changed = false;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        ImGui::PushID(("ck" + std::to_string(i)).c_str());
        ImGui::SetNextItemWidth(points(70));
        if (float t = colors[i].t; ImGui::DragFloat("##t", &t, 0.005f, 0, 1, "%.3f")) colors[i].t = std::clamp(t, 0.f, 1.f), changed = true;
        ImGui::SameLine();
        if (const auto v = color("##c", colors[i].rgba)) colors[i].rgba = *v, changed = true;
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (!gone) continue;
        colors.erase(colors.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
        break;
    }
    if (colors.size() < omfx::kMaxKeys && ImGui::SmallButton("+ colour key")) {
        if (colors.empty()) colors = {{0, e.color_start}, {1, e.color_end}};
        else colors.push_back({1, colors.back().rgba});
        changed = true;
    }
    if (changed) {
        std::ranges::stable_sort(colors, {}, &omfx::ColorKey::t);
        change().color_keys = colors;
    }

    if (const auto v = slider("fade in", e.fade_in, 0, 1)) change().fade_in = *v;
    if (const auto v = slider("fade out", e.fade_out, 0, 1)) change().fade_out = *v;

    ImGui::TextDisabled(e.size_keys.empty() ? "Size curve: none (x1). Add keys to shape it." : "Size curve keys (t, x)");
    std::vector<omfx::SizeKey> sizes = e.size_keys;
    changed = false;
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        ImGui::PushID(("sk" + std::to_string(i)).c_str());
        ImGui::SetNextItemWidth(points(200));
        if (float v[]{sizes[i].t, sizes[i].scale}; ImGui::DragFloat2("##k", v, 0.005f, 0, 20, "%.3f")) sizes[i] = {std::clamp(v[0], 0.f, 1.f), std::max(0.f, v[1])}, changed = true;
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (!gone) continue;
        sizes.erase(sizes.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
        break;
    }
    if (sizes.size() < omfx::kMaxKeys && ImGui::SmallButton("+ size key")) {
        sizes.push_back({sizes.empty() ? 0.f : 1.f, 1});
        changed = true;
    }
    if (changed) {
        std::ranges::stable_sort(sizes, {}, &omfx::SizeKey::t);
        change().size_keys = sizes;
    }
}

// --- How they look ---

void FxWorkspace::draw_render(OpenFx& d) {
    using omfx::Orientation, omfx::Sprite;
    const omfx::Effect& e = effect_;
    if (const auto v = slider("additive", e.additive, 0, 1)) change().additive = *v;
    if (bool on = e.emissive; ImGui::Checkbox("emissive (ignores scene light)", &on)) change().emissive = on;
    if (const auto v = drag("softness (blocks)", e.softness, 0.01f, 0, 20)) change().softness = *v;
    if (const auto v = choice("orientation", e.orientation); v && *v != e.orientation) {
        change().orientation = *v;
        if (*v == Orientation::velocity && e.stretch == 0) change().stretch = 0.03f;
    }
    if (e.orientation == Orientation::velocity) {
        if (const auto v = drag("stretch (s)", e.stretch, 0.001f, 0, 2)) change().stretch = *v;
    }
    if (const auto v = choice("sprite", e.sprite); v && *v != e.sprite) {
        const auto& embedded = d.content()->sprites;
        if (*v != Sprite::texture || !e.textures.empty()) {
            change().sprite = *v;
        } else if (!embedded.empty()) {
            omfx::Effect& next = change();
            next.sprite = *v;
            next.textures = {embedded.front().name};
            next.animate = false;
        } else {
            d.note = "A texture sprite needs an image: embed one in FX Sprites, or Browse... below.";
            browse(d);
        }
    }
    if (e.sprite == Sprite::texture) draw_textures(d);
    ImGui::Separator();
    if (int v = e.max_live; ImGui::DragInt("max live (0 = none)", &v, 1, 0, 1'000'000)) change().max_live = std::max(0, v);
    if (const auto v = choice("priority", e.priority); v && *v != e.priority) change().priority = *v;
    if (const auto v = drag("LOD distance (0 = off)", e.lod_distance, 0.5f, 0, 2000)) change().lod_distance = *v;
    if (const auto v = choice("simulation", e.simulation); v && *v != e.simulation) change().simulation = *v;
    if (e.simulation == omfx::Simulation::gpu) {
        ImGui::TextDisabled("GPU: compute shaders (OM #100) for dense effects; sub-emitter targets run there too.");
        ImGui::TextDisabled("Events arrive a few frames late; runs on the CPU where GL 4.3 is missing.");
    }
}

// The pictures it shows, one after another when there are several: embedded ones, or files beside the document.
void FxWorkspace::draw_textures(OpenFx& d) {
    const auto content = d.content();
    const auto embedded = [&](const std::string& name) { return std::ranges::find(content->sprites, name, &omfx::EmbeddedSprite::name) != content->sprites.end(); };
    const auto missing = [&](const std::string& name) { return d.picture && std::ranges::find(d.picture->missing(), name) != d.picture->missing().end(); };
    std::vector<std::string> names = effect_.textures;
    ImGui::TextDisabled(names.size() > 1 ? "Textures (flipbook frames, in order)" : "Texture");
    bool changed = false;
    for (std::size_t i = 0; i < names.size(); ++i) {
        ImGui::PushID(("tex" + std::to_string(i)).c_str());
        if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0) std::swap(names[i], names[i - 1]), changed = true;
        ImGui::SameLine();
        if (ImGui::ArrowButton("##down", ImGuiDir_Down) && i + 1 < names.size()) std::swap(names[i], names[i + 1]), changed = true;
        ImGui::SameLine();
        ImGui::BeginDisabled(names.size() == 1);
        const bool gone = ImGui::SmallButton("x");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const std::string& name = names[i];
        if (!embedded(name) && missing(name)) ImGui::TextColored(kRefused, "%s  (not found)", name.c_str());
        else ImGui::Text("%s%s", name.c_str(), embedded(name) ? "" : "  (file)");
        ImGui::PopID();
        if (!gone) continue;
        names.erase(names.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
        break;
    }
    if (names.size() < omfx::kMaxTextures) {
        std::vector<std::string> others;
        for (const omfx::EmbeddedSprite& s : content->sprites) {
            if (std::ranges::find(names, s.name) == names.end()) others.push_back(s.name);
        }
        if (!others.empty()) {
            ImGui::SetNextItemWidth(points(160));
            if (ImGui::BeginCombo("##addsprite", "")) {
                for (const std::string& s : others) {
                    if (ImGui::Selectable(s.c_str())) names.push_back(s), changed = true;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("add embedded");
        }
        ImGui::SetNextItemWidth(std::max(points(80), ImGui::GetContentRegionAvail().x - points(140)));
        ImGui::InputTextWithHint("##texname", "file name next to the document", &new_texture_);
        ImGui::SameLine();
        if (const std::string typed = fx::trimmed(new_texture_); ImGui::Button("Add") && !typed.empty()) {
            names.push_back(typed);
            new_texture_.clear();
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) browse(d);
        tip("Embeds a PNG or .omt in the document and adds it as a frame");
    }
    if (changed && !names.empty()) change().textures = names;
    if (bool on = effect_.animate; names.size() > 1 && ImGui::Checkbox("flipbook over life (off: one frame per particle)", &on)) change().animate = on;
}

// --- What it sets off ---

void FxWorkspace::draw_sub_emitters(const OpenFx& d) {
    using omfx::Trigger;
    std::vector<std::string> others;
    for (const omfx::Effect& e : d.content()->effects) {
        if (e.name != effect_.name) others.push_back(e.name);
    }
    std::vector<omfx::SubEmitter> subs = effect_.sub_emitters;
    bool changed = false;
    if (subs.empty()) ImGui::TextDisabled("No particle sub-emitters.");
    for (std::size_t i = 0; i < subs.size(); ++i) {
        omfx::SubEmitter& s = subs[i];
        ImGui::PushID(("se" + std::to_string(i)).c_str());
        std::vector<std::string> options = others;
        if (std::ranges::find(options, s.effect) == options.end()) options.insert(options.begin(), s.effect);
        ImGui::SetNextItemWidth(points(140));
        if (ImGui::BeginCombo("##effect", s.effect.c_str())) {
            for (const std::string& o : options) {
                if (ImGui::Selectable(o.c_str(), o == s.effect)) s.effect = o, changed = true;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(95));
        if (const auto v = choice("##trigger", s.trigger)) {
            s.trigger = *v;
            s.count = std::max(1, s.count);
            if (*v == Trigger::trail && s.rate <= 0) s.rate = 10;
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            subs.erase(subs.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            ImGui::PopID();
            break;
        }
        ImGui::SetNextItemWidth(points(120));
        if (s.trigger == Trigger::trail) {
            if (float v = s.rate; ImGui::DragFloat("per second", &v, 0.5f, 0.1f, 10'000)) s.rate = std::max(0.1f, v), changed = true;
        } else if (int v = s.count; ImGui::DragInt("count", &v, 0.2f, 1, 10'000)) {
            s.count = std::max(1, v);
            changed = true;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(80));
        if (ImGui::DragFloat("inherit", &s.inherit, 0.01f, -2, 2)) changed = true;
        ImGui::PopID();
    }
    if (subs.size() < omfx::kMaxSubEmitters && !others.empty() && ImGui::SmallButton("+ sub-emitter")) {
        subs.push_back({others.front(), Trigger::death, 1, 0, 0});
        changed = true;
    }
    if (changed) change().sub_emitters = subs;
}

void FxWorkspace::draw_events_of(OpenFx& d, const std::string& emitter) {
    const Value view = d.view();
    const Array& events = *view["events"].array();
    bool any = false;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (events[i]["source"].as_string() != emitter || lower(events[i]["trigger"].as_string()) == "custom") continue;
        any = true;
        ImGui::PushID(("ev" + std::to_string(i)).c_str());
        const bool removed = draw_entry(d, "events", static_cast<int>(i), events[i]);
        ImGui::PopID();
        ImGui::Separator();
        if (removed) break;  // the others have other places now
    }
    if (!any) ImGui::TextDisabled("None.");
    if (ImGui::SmallButton("+ event from this emitter")) later([=, &d] { d.attempt([&] { d.add_entry("events", fx::fresh_event(emitter)); }); });
}

void FxWorkspace::draw_attributes(OpenFx& d) {
    const std::string effect = effect_.name;
    std::vector<omfx::Attribute> all = effect_.graph ? effect_.graph->attributes : std::vector<omfx::Attribute>{};
    const auto keep = [&](const std::vector<omfx::Attribute>& next) { later([=, &d] { d.attempt([&] { d.set_attributes(effect, next); }); }); };
    ImGui::TextDisabled("Per-particle values your graphs read and write (besides position, velocity, age...).");
    for (std::size_t i = 0; i < all.size(); ++i) {
        omfx::Attribute& a = all[i];
        ImGui::PushID(("attr" + std::to_string(i)).c_str());
        ImGui::Text("%s (%s)", a.name.c_str(), fx::pretty_name(a.type).c_str());
        ImGui::SameLine();
        a.initial.resize(static_cast<std::size_t>(omfx::width(a.type)));
        ImGui::SetNextItemWidth(points(180));
        const bool changed = ImGui::DragScalarN("##def", ImGuiDataType_Float, a.initial.data(), static_cast<int>(a.initial.size()), 0.01f, nullptr, nullptr, "%.3f");
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (gone) all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
        if (changed || gone) keep(all);
        if (gone) break;
    }
    ImGui::SetNextItemWidth(points(120));
    ImGui::InputTextWithHint("##attrName", "name", &new_attribute_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(80));
    ImGui::Combo("##attrType", &new_attribute_type_, "float\0vec3\0");
    ImGui::SameLine();
    if (const std::string name = fx::trimmed(new_attribute_); ImGui::Button("Add attribute") && !name.empty()) {
        const auto type = static_cast<omfx::ValueType>(new_attribute_type_);
        all.push_back({name, type, std::vector<float>(static_cast<std::size_t>(omfx::width(type)))});
        later([this, &d, effect, all] {
            if (d.attempt([&] { d.set_attributes(effect, all); })) new_attribute_.clear();
        });
    }
}

}  // namespace mason::editor
