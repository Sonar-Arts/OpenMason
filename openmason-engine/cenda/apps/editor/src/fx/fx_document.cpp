#include "fx/fx_document.hpp"

#include "fx/presets.hpp"
#include "fx/sprite_files.hpp"
#include "omformat/omfx_wire.hpp"

#include "mason/particles.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace mason::editor::fx {

namespace {

constexpr std::size_t kMostSteps = 200;

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

omfx::Bytes bytes_of(std::string_view text) {
    const auto* from = reinterpret_cast<const std::byte*>(text.data());
    return {from, from + text.size()};
}
std::string text_of(std::span<const std::byte> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

// To the last bit, unlike ==: 0 and -0 are written differently.
bool same(const omfx::Document& a, const omfx::Document& b) { return a == b && omfx::encode(a) == omfx::encode(b); }

Value parsed(std::string_view json) {
    std::string error;
    auto v = parse_json(json, &error);
    if (!v) throw std::runtime_error(error);
    return std::move(*v);
}

// --- The system's JSON: lists of things with names ---

Array& list(Value& view, std::string_view section) {
    Value* const v = view.find(section);
    if (!v || !v->array()) refuse("no " + std::string(section));
    return *v->array();
}

int index_of(const Array& all, std::string_view name) {
    const auto it = std::ranges::find_if(all, [&](const Value& v) { return v["name"].as_string() == name; });
    return it == all.end() ? -1 : static_cast<int>(it - all.begin());
}

Value& require(Array& all, const char* what, const std::string& name) {
    const int i = index_of(all, name);
    if (i < 0) refuse(std::string("no ") + what + " '" + name + "'");
    return all[static_cast<std::size_t>(i)];
}

std::string free_name(const Array& all, const std::string& base) {
    return unique_name(base, [&](const std::string& n) { return index_of(all, n) >= 0; });
}

Value& at(Array& all, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= all.size()) refuse("no entry " + std::to_string(index));
    return all[static_cast<std::size_t>(index)];
}

void replace_text(Value& v, std::string_view key, const std::string& from, const std::string& to) {
    if (Value* const t = v.find(key); t && t->string() && *t->string() == from) *t = to;
}

bool names(const Value& v, std::string_view key, const std::string& name) { return v[key].string() && *v[key].string() == name; }
bool is_custom(const Value& event) { return lower(event["trigger"].as_string()) == "custom"; }

void rename_effect(Value& view, const std::string& from, const std::string& to) {
    for (Value& e : list(view, "emitters")) replace_text(e, "effect", from, to);
    for (Value& e : list(view, "effects")) {
        if (Value* const subs = e.find("subEmitters"); subs && subs->array()) {
            for (Value& s : *subs->array()) replace_text(s, "effect", from, to);
        }
    }
}

void rename_emitter_in(Value& view, const std::string& from, const std::string& to) {
    for (Value& b : list(view, "bindings")) replace_text(b, "emitter", from, to);
    for (Value& h : list(view, "events")) {
        if (!is_custom(h)) replace_text(h, "source", from, to);
        replace_text(h, "spawnInto", from, to);
    }
    for (Value& c : list(view, "cues")) replace_text(c, "emitter", from, to);
}

// Bindings of it alone, events from or into it, and cues for its start.
int drop_emitter(Value& view, const std::string& name) {
    std::size_t gone = std::erase_if(list(view, "bindings"), [&](const Value& b) { return names(b, "emitter", name); });
    gone += std::erase_if(list(view, "events"), [&](const Value& h) { return (!is_custom(h) && names(h, "source", name)) || names(h, "spawnInto", name); });
    gone += std::erase_if(list(view, "cues"), [&](const Value& c) { return names(c, "emitter", name); });
    return static_cast<int>(gone);
}

// Effects that no emitter plays and no other effect spawns.
void drop_unused_effects(Value& view) {
    std::set<std::string> used;
    for (const Value& e : list(view, "emitters")) used.insert(e["effect"].as_string());
    Array& effects = list(view, "effects");
    for (bool grew = true; grew;) {
        grew = false;
        for (const Value& e : effects) {
            const Array* const subs = used.contains(e["name"].as_string()) ? e["subEmitters"].array() : nullptr;
            if (!subs) continue;
            for (const Value& s : *subs) grew |= used.insert(s["effect"].as_string()).second;
        }
    }
    std::erase_if(effects, [&](const Value& e) { return !used.contains(e["name"].as_string()); });
}

// The JSON of one emitter or parameter: as a system with only that has it.
Value entry_of(const char* section, omfx::System s, const std::vector<omfx::Effect>& effects) {
    s.name = "x";
    omfx::Document d;
    d.system = std::move(s);
    d.effects = effects;
    omfx::validate(d);
    return parsed(omfx::system_json(d))[section].array()->front();
}

// --- Where nodes lie ---

std::string layout_key(const ModuleRef& at, const std::string& module) {
    return at.effect + "|" + name_of(at.stage) + "|" + std::to_string(at.index) + "|" + module;
}

Value read_layout(const omfx::Document& d) {
    if (const auto it = d.extra.find(FxDocument::kLayoutFile); it != d.extra.end()) {
        if (auto v = parse_json(text_of(it->second)); v && v->object()) return std::move(*v);  // a broken one only costs the places
    }
    return Object{{"version", 1}, {"modules", Object{}}};
}

std::int64_t rounded(float v) { return static_cast<std::int64_t>(std::floor(v + 0.5f)); }

omfx::Document with_layout(omfx::Document d, const ModuleRef& at, const GraphDraft& draft) {
    Value layout = read_layout(d);
    if (!layout["modules"].object()) layout.set("modules", Object{});
    Object places;
    for (const DraftNode& n : draft.nodes) places.emplace_back(n.id, Array{rounded(n.x), rounded(n.y)});
    layout.find("modules")->set(layout_key(at, draft.name), std::move(places));
    d.extra[FxDocument::kLayoutFile] = bytes_of(write_json(layout));
    return d;
}

// "effect: .. node 'module.node': why", put on that node of the draft.
Problems compile_problems(const std::string& module, const std::string& message) {
    constexpr std::string_view begin = "node '", middle = "': ";
    // The first "node '" that has a name and a reason, as a search from the left finds it.
    for (std::size_t from = message.find(begin); from != std::string::npos; from = message.find(begin, from + 1)) {
        const std::size_t name = from + begin.size(), end = message.find('\'', name);
        if (end == std::string::npos) break;
        if (end == name || message.compare(end, middle.size(), middle) != 0) continue;
        const std::string full = message.substr(name, end - name), prefix = module + ".";
        const std::string node = full.starts_with(prefix) ? full.substr(prefix.size()) : "";
        return {{node, node.empty() ? message : message.substr(end + middle.size())}};
    }
    return {{"", message}};
}

omfx::Graph graph_of(const omfx::Effect& e) { return e.graph.value_or(omfx::Graph{}); }

// Another stack for a stage; what is the engine's own is left out.
omfx::Graph with_stack(omfx::Graph g, omfx::Stage stage, std::vector<omfx::Module> modules, bool even_if_default) {
    std::erase_if(g.stages, [&](const omfx::StageStack& s) { return s.stage == stage; });
    if (even_if_default || modules != omfx::default_stack(stage)) g.stages.push_back({stage, std::move(modules)});
    std::ranges::stable_sort(g.stages, {}, &omfx::StageStack::stage);
    g.version = omfx::kGraphVersion;
    return g;
}

omfx::Document edited(const omfx::Document& d, const Value& view) {
    try {
        return omfx::with_system_json(d, write_json(view), check_effect);
    } catch (const std::exception& e) {
        refuse(e.what());
    }
}

}  // namespace

void follow_rename(Value& view, std::string_view section, const std::string& from, const std::string& to) {
    if (section == "effects") return rename_effect(view, from, to);
    if (section == "emitters") return rename_emitter_in(view, from, to);
    for (Value& b : list(view, "bindings")) replace_text(b, "parameter", from, to);
}

const omfx::Effect* find_effect(const omfx::Document& d, std::string_view name) {
    const auto it = std::ranges::find(d.effects, name, &omfx::Effect::name);
    return it == d.effects.end() ? nullptr : &*it;
}
const omfx::Emitter* find_emitter(const omfx::System& s, std::string_view name) {
    const auto it = std::ranges::find(s.emitters, name, &omfx::Emitter::name);
    return it == s.emitters.end() ? nullptr : &*it;
}

std::vector<omfx::Module> stack_of(const omfx::Effect& e, omfx::Stage stage) {
    if (e.graph) {
        const auto it = std::ranges::find(e.graph->stages, stage, &omfx::StageStack::stage);
        if (it != e.graph->stages.end()) return it->modules;
    }
    return omfx::default_stack(stage);
}

std::vector<std::string> external_textures(const omfx::Document& d) {
    std::vector<std::string> out;
    for (const omfx::Effect& e : d.effects) {
        for (const std::string& t : e.textures) {
            if (std::ranges::find(d.sprites, t, &omfx::EmbeddedSprite::name) == d.sprites.end() && std::ranges::find(out, t) == out.end()) out.push_back(t);
        }
    }
    return out;
}

void check_effect(const omfx::Effect& e) {
    const omfx::Bytes wire = omfx::encode(e);
    if (mfx_check(MFX_VALUE_EFFECT, reinterpret_cast<const std::uint8_t*>(wire.data()), static_cast<std::int64_t>(wire.size())) != MFX_OK) refuse(mfx_last_error());
}

std::vector<const omfx::Effect*> changed_effects(const omfx::Document& before, const omfx::Document& now) {
    std::vector<const omfx::Effect*> out;
    std::set<std::string> visited;
    const std::function<void(const std::string&)> visit = [&](const std::string& name) {
        const omfx::Effect* const e = find_effect(now, name);
        if (!e || !visited.insert(name).second) return;
        for (const omfx::SubEmitter& s : e->sub_emitters) visit(s.effect);
        const omfx::Effect* const old = find_effect(before, name);
        if (old && *old != *e) out.push_back(e);
    };
    for (const omfx::Emitter& e : now.system.emitters) visit(e.effect);
    return out;
}

// --- Its history ---

class FxDocument::Steps final : public History {
public:
    explicit Steps(FxDocument& doc) : doc_(doc), saved_(doc.now_.content) {}

    bool can_undo() const override { return !undo_.empty(); }
    bool can_redo() const override { return !redo_.empty(); }
    bool undo() override { return step(undo_, redo_); }
    bool redo() override { return step(redo_, undo_); }
    std::string undo_label() const override { return {}; }
    std::string redo_label() const override { return {}; }
    // A draft that is not finished is no change: the document is as it was.
    bool dirty() const override { return doc_.now_.content != saved_; }
    void mark_saved() override {
        saved_ = doc_.now_.content;
        seal();
    }

    void seal() { key_.clear(); }
    void push(const std::string& key, Moment before) {
        if (key.empty() || key != key_ || undo_.empty()) {
            undo_.push_back(std::move(before));
            if (undo_.size() > kMostSteps) undo_.erase(undo_.begin());
        }
        redo_.clear();
        key_ = key;
    }

private:
    bool step(std::vector<Moment>& from, std::vector<Moment>& to) {
        if (from.empty()) return false;
        to.push_back(std::exchange(doc_.now_, std::move(from.back())));
        from.pop_back();
        seal();
        doc_.follow_document();
        return true;
    }

    FxDocument& doc_;
    std::vector<Moment> undo_, redo_;
    std::string key_;
    std::shared_ptr<const omfx::Document> saved_;
};

// --- Files ---

FxDocument::FxDocument(omfx::Document content) : Document(content.system.name) {
    now_.content = std::make_shared<const omfx::Document>(std::move(content));
    history_ = std::make_unique<Steps>(*this);
}

FxDocument::FxDocument(const fs::path& file) : Document(to_utf8(file.stem())) {
    read_ = read(file);
    const std::span bytes = std::as_bytes(std::span(read_));
    if (!omfx::is_archive(bytes)) throw IsLibrary(to_utf8(file.filename()) + " is a v1 particle library, not an FX document");
    now_.content = read_as_ = std::make_shared<const omfx::Document>(omfx::read(bytes, check_effect));
    history_ = std::make_unique<Steps>(*this);
}

FxDocument::~FxDocument() = default;

omfx::Migration FxDocument::migrate(const fs::path& library) {
    const auto text = read_file(library);
    if (!text) throw std::runtime_error("cannot be read");
    omfx::MigrationOptions options;
    options.sprites = [folder = normalized(library).parent_path()](const std::string& texture) {
        using State = omfx::Image::State;
        const fs::path file = sprite_file(texture, folder);
        std::error_code ec;
        if (file.empty() || !fs::is_regular_file(file, ec)) return omfx::Image{State::missing, {}, {}};
        const auto bytes = read_file(file);
        return bytes ? omfx::Image{State::found, bytes_of(*bytes), {}} : omfx::Image{State::failed, {}, to_utf8(file)};
    };
    return omfx::migrate(*text, options, check_effect);
}

std::string FxDocument::bytes() const { return read_as_ && now_.content == read_as_ ? read_ : text_of(omfx::write(*now_.content)); }

// --- What is in it ---

std::shared_ptr<const omfx::Document> FxDocument::content() const { return now_.content; }

const Value& FxDocument::view() const {
    if (view_of_ != now_.content) {
        view_ = parsed(omfx::system_json(*now_.content));
        view_of_ = now_.content;
    }
    return view_;
}

std::vector<std::string> FxDocument::emitters_playing(std::string_view effect) const {
    std::vector<std::string> out;
    for (const omfx::Emitter& e : system().emitters) {
        if (e.effect == effect) out.push_back(e.name);
    }
    return out;
}

const omfx::Effect& FxDocument::require_effect(const std::string& name) const {
    const omfx::Effect* const e = effect(name);
    if (!e) refuse("no effect '" + name + "'");
    return *e;
}

// --- Edits ---

void FxDocument::seal() { static_cast<Steps&>(*history_).seal(); }

void FxDocument::commit(const std::string& key, omfx::Document next, std::shared_ptr<const GraphDraft> draft) {
    const bool changed = !same(next, *now_.content);
    const bool redrawn = (draft == nullptr) != (now_.draft == nullptr) || (draft && *draft != *now_.draft);
    if (!changed && !redrawn) return;
    static_cast<Steps&>(*history_).push(key, now_);
    if (changed) now_.content = std::make_shared<const omfx::Document>(std::move(next));
    now_.draft = std::move(draft);
    follow_document();
}

void FxDocument::edit(const std::string& key, const std::function<void(Value&)>& change) {
    Value next = view();
    change(next);
    commit(key, edited(*now_.content, next), now_.draft);
}

void FxDocument::replace(const std::string& key, omfx::Document next) { commit(key, std::move(next), now_.draft); }

// --- Emitters ---

std::string FxDocument::add_emitter(const std::string& preset) {
    const Presets& presets = Presets::get();
    const omfx::Effect& original = presets.require_effect(preset);
    std::string made;
    edit({}, [&](Value& v) {
        Array& effects = list(v, "effects");
        omfx::Effect copy = original;
        copy.name = free_name(effects, original.name);
        effects.push_back(parsed(omfx::write_effect(copy)));
        // What it spawns comes along under its own name, or is what is already there under that.
        for (const omfx::SubEmitter& s : copy.sub_emitters) {
            if (index_of(effects, s.effect) < 0) effects.push_back(parsed(omfx::write_effect(presets.require_effect(s.effect))));
        }
        Array& emitters = list(v, "emitters");
        made = free_name(emitters, copy.name);
        omfx::System one = omfx::single(original, omfx::default_burst(original));
        one.emitters[0].name = made;
        Value emitter = entry_of("emitters", std::move(one), presets.playing(original).effects);
        emitter.set("effect", copy.name);
        emitters.push_back(std::move(emitter));
    });
    return made;
}

std::string FxDocument::duplicate_emitter(const std::string& name) {
    std::string made;
    edit({}, [&](Value& v) {
        Array &emitters = list(v, "emitters"), &effects = list(v, "effects");
        Value copy = require(emitters, "emitter", name);
        const std::string of = copy["effect"].as_string();
        Value effect = require(effects, "effect", of);
        const std::string own = free_name(effects, of);
        effect.set("name", own);
        effects.push_back(std::move(effect));
        made = free_name(emitters, name);
        copy.set("name", made);
        copy.set("effect", own);
        emitters.insert(emitters.begin() + index_of(emitters, name) + 1, std::move(copy));
    });
    return made;
}

int FxDocument::remove_emitter(const std::string& name) {
    int dropped = 0;
    edit({}, [&](Value& v) {
        Array& emitters = list(v, "emitters");
        require(emitters, "emitter", name);
        if (emitters.size() == 1) refuse("a system needs at least one emitter");
        emitters.erase(emitters.begin() + index_of(emitters, name));
        dropped = drop_emitter(v, name);
        drop_unused_effects(v);
    });
    return dropped;
}

void FxDocument::rename_emitter(const std::string& from, const std::string& to) {
    const std::string name = trimmed(to);
    edit({}, [&](Value& v) {
        if (name.empty()) refuse("an emitter name cannot be empty");
        if (name == from) return;
        Array& emitters = list(v, "emitters");
        if (index_of(emitters, name) >= 0) refuse("an emitter '" + name + "' already exists");
        require(emitters, "emitter", from).set("name", name);
        rename_emitter_in(v, from, name);
    });
}

void FxDocument::move_emitter(const std::string& name, int by) {
    edit({}, [&](Value& v) {
        Array& emitters = list(v, "emitters");
        const int i = index_of(emitters, name), j = std::clamp(i + by, 0, static_cast<int>(emitters.size()) - 1);
        if (i < 0 || i == j) return;
        Value moved = std::move(emitters[static_cast<std::size_t>(i)]);
        emitters.erase(emitters.begin() + i);
        emitters.insert(emitters.begin() + j, std::move(moved));
    });
}

void FxDocument::set_emitter_field(const std::string& name, const std::string& field, Value value) {
    edit("emitter:" + name + ":" + field, [&](Value& v) { require(list(v, "emitters"), "emitter", name).set(field, std::move(value)); });
}

// --- Effects ---

void FxDocument::put_effect(const std::string& key, const std::string& name, const omfx::Effect& next) {
    check_effect(next);
    edit(key, [&](Value& v) {
        Array& effects = list(v, "effects");
        Value& old = require(effects, "effect", name);
        if (next.name != name && index_of(effects, next.name) >= 0) refuse("an effect '" + next.name + "' already exists");
        old = parsed(omfx::write_effect(next));
        if (next.name != name) rename_effect(v, name, next.name);
    });
}

std::vector<omfx::Module> FxDocument::stack(const std::string& effect, omfx::Stage stage) const { return stack_of(require_effect(effect), stage); }

void FxDocument::set_stack(const std::string& effect, omfx::Stage stage, std::vector<omfx::Module> modules) {
    set_graph(effect, with_stack(graph_of(require_effect(effect)), stage, std::move(modules), false));
}

std::vector<omfx::Attribute> FxDocument::attributes(const std::string& effect) const { return graph_of(require_effect(effect)).attributes; }

void FxDocument::set_attributes(const std::string& effect, std::vector<omfx::Attribute> attributes) {
    omfx::Graph g = graph_of(require_effect(effect));
    g.attributes = std::move(attributes);
    set_graph(effect, g);
}

void FxDocument::set_graph(const std::string& effect, const omfx::Graph& graph) {
    omfx::validate(graph);
    edit({}, [&](Value& v) {
        Value& e = require(list(v, "effects"), "effect", effect);
        if (graph.stages.empty() && graph.attributes.empty()) e.erase("graph");
        else e.set("graph", parsed(omfx::write_graph(graph)));
    });
}

void FxDocument::add_module(const std::string& effect, omfx::Stage stage, omfx::Module module, int index) {
    auto s = stack(effect, stage);
    s.insert(s.begin() + std::clamp(index, 0, static_cast<int>(s.size())), std::move(module));
    set_stack(effect, stage, std::move(s));
}

void FxDocument::remove_module(const std::string& effect, omfx::Stage stage, int index) {
    auto s = stack(effect, stage);
    if (index < 0 || static_cast<std::size_t>(index) >= s.size()) refuse("no module " + std::to_string(index));
    s.erase(s.begin() + index);
    set_stack(effect, stage, std::move(s));
}

void FxDocument::move_module(const std::string& effect, omfx::Stage stage, int index, int by) {
    auto s = stack(effect, stage);
    if (index < 0 || static_cast<std::size_t>(index) >= s.size()) refuse("no module " + std::to_string(index));
    const int to = std::clamp(index + by, 0, static_cast<int>(s.size()) - 1);
    if (to == index) return;
    omfx::Module moved = std::move(s[static_cast<std::size_t>(index)]);
    s.erase(s.begin() + index);
    s.insert(s.begin() + to, std::move(moved));
    set_stack(effect, stage, std::move(s));
}

std::optional<omfx::Module> FxDocument::module(const ModuleRef& at) const {
    const omfx::Effect* const e = effect(at.effect);
    if (!e) return std::nullopt;
    auto s = stack_of(*e, at.stage);
    if (at.index < 0 || static_cast<std::size_t>(at.index) >= s.size()) return std::nullopt;
    return std::move(s[static_cast<std::size_t>(at.index)]);
}

// --- Parameters, bindings, events, cues, light ---

void FxDocument::put_parameter(const std::string& key, const std::string& previous, const omfx::Parameter& p) {
    omfx::validate(p);
    omfx::System one;
    one.emitters = {system().emitters.front()};
    one.parameters = {p};
    Value entry = entry_of("parameters", std::move(one), now_.content->effects);
    edit(key, [&](Value& v) {
        Array& all = list(v, "parameters");
        if (p.name != previous && index_of(all, p.name) >= 0) refuse("a parameter '" + p.name + "' already exists");
        const int i = previous.empty() ? -1 : index_of(all, previous);
        if (i < 0) {
            all.push_back(std::move(entry));
            return;
        }
        all[static_cast<std::size_t>(i)] = std::move(entry);
        if (p.name == previous) return;
        follow_rename(v, "parameters", previous, p.name);
    });
}

int FxDocument::remove_parameter(const std::string& name) {
    int dropped = 0;
    edit({}, [&](Value& v) {
        Array& all = list(v, "parameters");
        require(all, "parameter", name);
        all.erase(all.begin() + index_of(all, name));
        dropped = static_cast<int>(std::erase_if(list(v, "bindings"), [&](const Value& b) { return names(b, "parameter", name); }));
    });
    return dropped;
}

void FxDocument::add_entry(const std::string& section, Value entry) {
    edit({}, [&](Value& v) { list(v, section).push_back(std::move(entry)); });
}

void FxDocument::remove_entry(const std::string& section, int index) {
    edit({}, [&](Value& v) {
        Array& all = list(v, section);
        at(all, index);
        all.erase(all.begin() + index);
    });
}

void FxDocument::set_entry_field(const std::string& section, int index, const std::string& field, Value value) {
    edit(section + ":" + std::to_string(index) + ":" + field, [&](Value& v) { at(list(v, section), index).set(field, std::move(value)); });
}

void FxDocument::set_light(const std::string& key, Value light) {
    edit(key, [&](Value& v) { v.set("light", std::move(light)); });
}

// --- Sprites ---

void FxDocument::embed_sprite(const std::string& name, omfx::Bytes bytes) {
    const std::string called = trimmed(name);
    if (called.empty()) refuse("a sprite needs a name");
    omfx::EmbeddedSprite sprite{called, std::move(bytes)};
    omfx::validate(sprite);
    omfx::decode_sprite(sprite);
    omfx::Document next = *now_.content;
    const auto it = std::ranges::find(next.sprites, called, &omfx::EmbeddedSprite::name);
    if (it != next.sprites.end()) *it = std::move(sprite);
    else next.sprites.push_back(std::move(sprite));
    replace({}, std::move(next));
}

void FxDocument::remove_sprite(const std::string& name) {
    omfx::Document next = *now_.content;
    std::erase_if(next.sprites, [&](const omfx::EmbeddedSprite& s) { return s.name == name; });
    replace({}, std::move(next));
}

std::vector<std::string> FxDocument::sprite_users(const std::string& sprite) const {
    std::vector<std::string> out;
    for (const omfx::Effect& e : now_.content->effects) {
        if (std::ranges::find(e.textures, sprite) != e.textures.end()) out.push_back(e.name);
    }
    return out;
}

// --- The graph that is open ---

NodePlaces FxDocument::places_of(const ModuleRef& at, const std::string& module) const {
    NodePlaces out;
    const Value layout = read_layout(*now_.content);
    if (const Object* const nodes = layout["modules"][layout_key(at, module)].object()) {
        for (const auto& [id, place] : *nodes) {
            const Array* const p = place.array();
            if (p && p->size() == 2) out[id] = {static_cast<float>((*p)[0].as_number(0)), static_cast<float>((*p)[1].as_number(0))};
        }
    }
    return out;
}

void FxDocument::open_graph(const std::optional<ModuleRef>& where) {
    if (!where) {
        now_.at.reset();
        now_.draft.reset();
        problems_.clear();
        return;
    }
    const auto m = module(*where);
    if (!m) refuse("no module at " + where->effect + " / " + name_of(where->stage) + " / " + std::to_string(where->index));
    if (m->builtin) refuse("'" + m->name + "' is built in: its settings are fields, not a graph");
    now_.at = where;
    now_.draft = std::make_shared<const GraphDraft>(GraphDraft::of(*m, places_of(*where, m->name)));
    problems_.clear();
}

void FxDocument::edit_graph(const std::string& key, const std::function<void(GraphDraft&)>& change) {
    if (!now_.draft || !now_.at) throw std::logic_error("no graph is open");
    auto next = std::make_shared<GraphDraft>(*now_.draft);
    change(*next);
    GraphDraft::Lowered lowered = next->lower();
    if (!lowered.module) {
        commit(key, *now_.content, next);
        problems_ = std::move(lowered.problems);
        return;
    }
    const std::string name = next->name;
    try {
        const ModuleRef at = *now_.at;
        const omfx::Effect& e = require_effect(at.effect);
        auto stack = stack_of(e, at.stage);
        stack.at(static_cast<std::size_t>(at.index)) = std::move(*lowered.module);
        const omfx::Graph graph = with_stack(graph_of(e), at.stage, std::move(stack), true);
        omfx::validate(graph);
        const omfx::Document base = with_layout(*now_.content, at, *next);
        Value view = parsed(omfx::system_json(base));
        require(list(view, "effects"), "effect", at.effect).set("graph", parsed(omfx::write_graph(graph)));
        commit(key, edited(base, view), next);
        problems_.clear();
    } catch (const std::invalid_argument& e) {
        commit(key, *now_.content, next);
        problems_ = compile_problems(name, e.what());
    }
}

void FxDocument::follow_document() {
    if (!now_.at) return;
    const auto m = module(*now_.at);
    if (!m || m->builtin) return open_graph(std::nullopt);
    if (!now_.draft || now_.draft->name != m->name) {
        now_.draft = std::make_shared<const GraphDraft>(GraphDraft::of(*m, places_of(*now_.at, m->name)));
        problems_.clear();
        return;
    }
    GraphDraft::Lowered lowered = now_.draft->lower();
    if (lowered.module && *lowered.module != *m) {
        // The document changed under a finished draft: the draft follows it.
        const GraphDraft fresh = GraphDraft::of(*m, now_.draft->places());
        const auto again = fresh.lower().module;
        if (!again || *again != *lowered.module) now_.draft = std::make_shared<const GraphDraft>(fresh);
    }
    problems_ = std::move(lowered.problems);  // none for a finished one
}

}  // namespace mason::editor::fx
