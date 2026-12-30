#include "agent/json_text.hpp"
#include "agent/ui_access.hpp"
#include "agent/ui_picture.hpp"
#include "style.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/op_catalog.hpp"
#include "uidoc/picture.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace mason::editor::agent {

using uidoc::Element;
using uidoc::Screen;
using uidoc::Stage;
using uidoc::UiDocument;

namespace {

constexpr int kLeastFrame = 16, kMostFrame = 7680;
constexpr double kStep = 1.0 / 60;
constexpr int kMostSteps = 600;

// --- Arguments ---

std::optional<int> size_of(const Value& args, std::string_view key) { return args[key].is_null() ? std::nullopt : std::optional(need_int(args, key)); }
std::optional<float> scale_of(const Value& args, std::string_view key) {
    const auto n = number_of(args, key);
    return n ? std::optional(static_cast<float>(*n)) : std::nullopt;
}

struct FrameWish {
    explicit FrameWish(const Value& args) : width(size_of(args, "width")), height(size_of(args, "height")), ui_scale(scale_of(args, "ui_scale")), pixel_ratio(scale_of(args, "pixel_ratio")) {}
    std::optional<int> width, height;
    std::optional<float> ui_scale, pixel_ratio;

    bool any() const { return width || height || ui_scale || pixel_ratio; }
    // What is not said is as the designer has it.
    mason::ui::Metrics over(const uidoc::DocumentView& v) const {
        const int w = width.value_or(v.frame_width), h = height.value_or(v.frame_height);
        const float s = ui_scale.value_or(v.ui_scale), r = pixel_ratio.value_or(v.pixel_ratio);
        if (w < kLeastFrame || h < kLeastFrame || w > kMostFrame || h > kMostFrame) {
            throw Refusal("frame " + std::to_string(w) + "x" + std::to_string(h) + " is out of range (16.." + std::to_string(kMostFrame) + ")");
        }
        if (!(s >= 0.25f && s <= 8) || !(r >= 0.5f && r <= 4)) throw Refusal("ui_scale must be 0.25-8 and pixel_ratio 0.5-4");
        return {static_cast<float>(w), static_cast<float>(h), s, r};
    }
};

using Forced = std::vector<std::pair<std::string, std::vector<std::string>>>;
Forced forced_of(const Value& args) {
    const Value& f = args["force"];
    if (f.is_null()) return {};
    if (!f.object()) throw Refusal("force is an object {elementKey: [\"hover\", ...]}");
    Forced out;
    for (const auto& [key, states] : *f.object()) {
        if (!states.string() && !states.array()) throw Refusal("force." + key + " is a list of pseudo-states");
        out.emplace_back(key, states.string() ? std::vector{*states.string()} : uidoc::texts(f, key));
    }
    return out;
}

// --- Keys, as GLFW numbers them ---

constexpr std::pair<std::string_view, int> kKeys[] = {{"space", 32}, {"escape", 256}, {"enter", 257}, {"tab", 258}, {"backspace", 259}, {"insert", 260}, {"delete", 261}, {"right", 262},
                                                      {"left", 263}, {"down", 264}, {"up", 265}, {"pageup", 266}, {"pagedown", 267}, {"home", 268}, {"end", 269}};
constexpr int kF1 = 290;

int key_named(const std::string& given) {
    std::string n = lower(given);
    std::erase_if(n, [](char c) { return c == '_' || static_cast<unsigned char>(c) <= ' '; });
    if (n == "esc") n = "escape";
    if (n == "return") n = "enter";
    if (const auto it = std::ranges::find(kKeys, n, &std::pair<std::string_view, int>::first); it != std::end(kKeys)) return it->second;
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') return n[0] - 'a' + 'A';
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return n[0];
    for (int i = 1; i <= 12; ++i) {
        if (n == "f" + std::to_string(i)) return kF1 + i - 1;
    }
    std::vector<std::string> known;
    for (const auto& [name, code] : kKeys) known.emplace_back(name);
    throw Refusal("unknown key '" + given + "'; keys: " + mason::ui::bracketed(known) + ", a-z, 0-9, f1-f12");
}

int mods_of(const Value& event) {
    int out = 0;
    const Array* const all = event["mods"].array();
    if (!all) return 0;
    for (const Value& v : *all) {
        const std::string m = lower(uidoc::text_of(v));
        if (m == "shift") out |= 1;
        else if (m == "ctrl" || m == "control") out |= 2;
        else if (m == "alt") out |= 4;
        else if (m == "super" || m == "meta") out |= 8;
        else throw Refusal("mods are shift, ctrl, alt, super");
    }
    return out;
}

// --- Events ---

struct Point {
    float x, y;
};

// The middle of an element, or the pixel of the frame it says.
Point point_of(Screen& screen, const Value& event, const mason::ui::Node& root) {
    if (!event["key"].is_null()) {
        const std::string key = uidoc::resolve_key(root, uidoc::text(event, "key"));
        const Element e = screen.find(key);
        if (!e) throw Refusal("no element '" + key + "' in the preview");
        const mason::ui::Rect r = e.rect();
        if (r.empty()) throw Refusal("'" + key + "' has no area (hidden or collapsed)");
        return {r.x + r.width / 2, r.y + r.height / 2};
    }
    if (!event.find("x") || !event.find("y")) throw Refusal("give key (an element) or x and y (frame pixels)");
    return {static_cast<float>(event["x"].as_number(0)), static_cast<float>(event["y"].as_number(0))};
}

bool dispatch(Screen& screen, const Value& event, const mason::ui::Node& root) {
    const std::string type = uidoc::text_or_none(event, "type");
    const int mods = mods_of(event), button = int_or(event, "button", 0);
    if (type == "click" || type == "down") {
        const Point p = point_of(screen, event, root);
        screen.pointer_move(p.x, p.y);
        const bool down = screen.pointer_down(p.x, p.y, button, mods);
        return type == "down" ? down : screen.pointer_up(p.x, p.y, button, mods) || down;
    }
    if (type == "move" || type == "up") {
        const Point p = point_of(screen, event, root);
        return type == "move" ? screen.pointer_move(p.x, p.y) : screen.pointer_up(p.x, p.y, button, mods);
    }
    if (type == "leave") {
        screen.pointer_leave();
        return false;
    }
    if (type == "wheel") {
        const Point p = point_of(screen, event, root);
        return screen.wheel(p.x, p.y, static_cast<float>(event["dx"].as_number(0)), static_cast<float>(event["dy"].as_number(0)), mods);
    }
    if (type == "key") {
        const int code = key_named(uidoc::text_or_none(event, "name"));
        const bool down = screen.key_down(code, mods);
        return screen.key_up(code, mods) || down;
    }
    if (type == "text") return screen.type(uidoc::text_or_none(event, "text"));
    throw Refusal("type is click, move, down, up, leave, wheel, key or text");
}

// --- What is said ---

std::string_view name_of(Stage::Mode m) { return m == Stage::Mode::preview ? "preview" : "design"; }

Fields state_of(const UiAccess& ui, UiDocument& d) {
    Stage& stage = ui.desk().stage(d);
    stage.sync();
    const uidoc::DocumentView& v = ui.desk().view(d);
    Fields out;
    out.add("doc", d.id()).add("mode", name_of(stage.mode()));
    out.add("frame", Object{{"width", v.frame_width}, {"height", v.frame_height}, {"uiScale", exact(v.ui_scale)}, {"pixelRatio", exact(v.pixel_ratio)}});
    if (!stage.all_forced_states().empty()) {
        Object forced;
        for (const auto& [key, states] : stage.all_forced_states()) forced.emplace_back(key, texts_value(states));
        out.add("forced", std::move(forced));
    }
    out.unless_empty("error", stage.error());
    if (!stage.activation().empty()) {
        Array lines;
        for (const mason::ui::Finding& f : stage.activation()) lines.push_back(f.message);
        out.add("activation", std::move(lines));
    }
    if (!stage.requests().empty()) out.add("requests", texts_value(stage.requests()));
    return out.add("dirty", ui.desk().unsaved(d));
}

std::string line_of(const mason::ui::ConsoleEntry& e) {
    using Severity = mason::ui::Diagnostic::Severity;
    const char* const level = e.level == Severity::kError ? "ERROR" : e.level == Severity::kWarning ? "WARN" : "INFO";
    return std::format("{:8.3f} {:<5} {}: {}", e.time, level, e.source, e.message);
}

std::string line_of(const uidoc::Fixtures::Call& c) {
    const mason::ui::Object* const args = c.args.object();
    if (!args || args->empty()) return c.action;
    std::string all = mason::ui::java_text(c.args);  // "Obj[fields={..}]"
    constexpr std::size_t kLead = std::string_view("Obj[fields=").size();
    return c.action + " " + all.substr(kLead, all.size() - kLead - 1);
}

template <typename T>
Array last_lines(const std::vector<T>& all, int limit) {
    Array out;
    for (std::size_t i = all.size() - std::min(all.size(), static_cast<std::size_t>(limit)); i < all.size(); ++i) out.push_back(line_of(all[i]));
    return out;
}

}  // namespace

Reply UiPreview::set(const Value& args) const {
    const std::string doc = text_of(args, "doc").value_or(""), wanted = lower(text_of(args, "mode").value_or(""));
    const Forced force = forced_of(args);
    const FrameWish frame(args);
    return ui_.main.run([&]() -> Reply {
        const uidoc::UiDocumentPtr d = ui_.document(doc);
        Stage& stage = ui_.desk().stage(*d);
        uidoc::DocumentView& v = ui_.desk().view(*d);
        // All of it is looked at first: a call that is refused changes nothing.
        if (!wanted.empty() && wanted != "design" && wanted != "preview") throw Refusal("mode is \"design\" or \"preview\"");
        const auto metrics = frame.any() ? std::optional(frame.over(v)) : std::nullopt;
        Forced checked;
        if (!args["force"].is_null()) {
            Screen& screen = *ui_.laid_out(*d, true);
            for (const auto& [name, given] : force) {
                const std::string key = uidoc::resolve_key(d->root(), name);
                if (!screen.find(key)) throw Refusal("force: no element '" + name + "' (ui_tree lists keys)");
                std::vector<std::string> states;
                for (const std::string& s : given) {
                    states.push_back(s.starts_with(':') ? s.substr(1) : s);
                    if (!mason::ui::is_identifier(states.back())) {
                        throw Refusal("force: '" + states.back() + "' is not a pseudo-state name (hover, active, focus, disabled, checked or a custom state)");
                    }
                }
                checked.emplace_back(key, std::move(states));
            }
        }
        if (!wanted.empty()) stage.set_mode(wanted == "preview" ? Stage::Mode::preview : Stage::Mode::design);
        if (wanted == "preview") stage.hold(true);  // only asking about one leaves it to whoever runs it
        if (flag_or(args, "clear_forced", false)) stage.clear_forced_states();
        for (const auto& [key, states] : checked) {
            for (const std::string& s : stage.forced_states(key)) {
                if (!std::ranges::contains(states, s)) stage.force_state(key, s, false);
            }
            for (const std::string& s : states) stage.force_state(key, s, true);
        }
        if (metrics) {
            v.frame_width = static_cast<int>(metrics->width), v.frame_height = static_cast<int>(metrics->height);
            v.ui_scale = metrics->ui_scale, v.pixel_ratio = metrics->pixel_ratio;
            v.fit_pending = true;
        }
        return state_of(ui_, *d);
    });
}

Reply UiPreview::capture(const Value& args) const {
    const std::string doc = text_of(args, "doc").value_or(""), source = lower(text_of(args, "source").value_or("auto"));
    const FrameWish frame(args);
    const int longest = int_or(args, "max_size", 1024);
    const cenda::omformat::RgbaImage image = ui_.main.run([&] {
        const uidoc::UiDocumentPtr d = ui_.document(doc);
        UiDesk& desk = ui_.desk();
        Stage& stage = desk.stage(*d);
        const mason::ui::Metrics metrics = frame.over(desk.view(*d));
        if (source != "auto" && source != "preview" && source != "design") throw Refusal("source is \"auto\", \"design\" or \"preview\"");
        const bool previewing = stage.mode() == Stage::Mode::preview;
        if (source == "preview" || (source == "auto" && previewing)) {
            if (!previewing) throw Refusal("The document is not in preview; ui_preview mode:\"preview\" first, or capture source:\"design\"");
            stage.sync();
            if (!stage.screen()) throw Refusal("The preview cannot run: " + stage.error());
            return desk.picture(*d, metrics);
        }
        // Made afresh: nothing of what the designer hides or a clip poses is in it.
        uidoc::ProjectContext& project = desk.documents().project();
        Screen screen(d->shared_archive(), {.sources = project.sources(), .textures = project.game().textures, .look = desk.look()});
        screen.set_metrics(metrics);
        screen.update();
        for (const auto& [key, states] : stage.all_forced_states()) {
            const Element e = screen.find(key);
            if (e) for (const std::string& s : states) e.set_state(s, true);
        }
        return uidoc::picture_of(screen, metrics);
    });
    return longest > 0 ? picture_of(shrunk(image, std::clamp(longest, 64, 4096))) : picture_of(image);
}

Reply UiPreview::input(const Value& args) const {
    const std::string doc = text_of(args, "doc").value_or("");
    const Array* const events = args["events"].array();
    if (!events || events->empty()) throw Refusal("events is a non-empty array, e.g. [{\"type\":\"click\",\"key\":\"quit\"}]");
    const double settle = std::floor(int_or(args, "advance_ms", 100) / (kStep * 1000) + 0.5);
    const int steps = static_cast<int>(std::clamp(settle, 0.0, static_cast<double>(kMostSteps)));
    return ui_.main.run([&]() -> Reply {
        const uidoc::UiDocumentPtr d = ui_.document(doc);
        Stage& stage = ui_.desk().stage(*d);
        if (stage.mode() != Stage::Mode::preview || !stage.screen()) {
            throw Refusal("Input goes to a running preview: ui_preview mode:\"preview\" first" + (stage.error().empty() ? "" : " (the preview cannot run: " + stage.error() + ")"));
        }
        stage.hold(true);
        Screen* screen = ui_.laid_out(*d, true);
        screen->sync_input();
        Array consumed;
        for (std::size_t i = 0; i < events->size(); ++i) {
            try {
                consumed.push_back(dispatch(*screen, (*events)[i], d->root()));
            } catch (const std::exception& e) {
                throw Refusal("events[" + std::to_string(i) + "]: " + e.what());
            }
            screen->update();
            screen->sync_input();
        }
        for (int i = 0; i < steps; ++i) {
            stage.step(kStep);
            screen = ui_.laid_out(*d, true);
            screen->sync_input();
        }
        Fields out;
        out.add("consumed", std::move(consumed));
        if (const Element e = screen->focused()) out.add("focused", e.key());
        if (const Element e = screen->last_click()) out.add("lastClick", e.key());
        if (!stage.requests().empty()) out.add("requests", texts_value(stage.requests()));
        return out.add("dirty", ui_.desk().unsaved(*d));
    });
}

Reply UiPreview::console(const Value& args) const {
    const std::string doc = text_of(args, "doc").value_or("");
    const int limit = std::clamp(int_or(args, "limit", 50), 1, 500);
    return ui_.main.run([&]() -> Reply {
        Stage& stage = ui_.desk().stage(*ui_.document(doc));
        stage.sync();
        Fields out;
        out.add("mode", name_of(stage.mode()));
        Screen* const screen = stage.screen();
        if (screen && screen->scripted()) {
            out.add("console", last_lines(screen->console(), limit)).add("modules", texts_value(screen->script_state().modules));
            Array problems;
            for (const uidoc::ScriptDiagnostic& p : screen->script_diagnostics()) problems.push_back(p.text());
            if (!problems.empty()) out.add("diagnostics", std::move(problems));
        } else {
            out.add("console", Array{});
            out.add("note", stage.mode() == Stage::Mode::preview ? "this document has no code-behind or graphs" : "scripts only run in preview");
        }
        out.add("requests", texts_value(stage.requests()));
        if (const uidoc::Fixtures* const f = stage.fixtures()) out.add("fixtureCalls", last_lines(f->calls(), limit));
        return out;
    });
}

}  // namespace mason::editor::agent
