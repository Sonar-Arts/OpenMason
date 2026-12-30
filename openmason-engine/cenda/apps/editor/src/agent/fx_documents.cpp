#include "agent/fx_documents.hpp"

#include "agent/json_text.hpp"
#include "fx/fx_document.hpp"
#include "fx/presets.hpp"
#include "fx/timeline.hpp"
#include "omformat/omfx_wire.hpp"
#include "uidoc/op_catalog.hpp"
#include "value.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::agent {

namespace omfx = fx::omfx;
using uidoc::text_of;  // what any value is as a text

namespace {

// Entries of the first are put in by name, the others are replaced whole.
constexpr std::string_view kNamed[] = {"effects", "emitters", "parameters"}, kWhole[] = {"bindings", "events", "cues", "sounds"};

omfx::Bytes bytes_of(std::string_view text) {
    const auto* const from = reinterpret_cast<const std::byte*>(text.data());
    return {from, from + text.size()};
}
std::string text_of_bytes(const omfx::Bytes& b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

std::string contents(const fs::path& file) {
    auto out = read_file(file);
    if (!out) throw Refusal(to_utf8(file) + " cannot be read");
    return *std::move(out);
}

template <typename List>
std::vector<std::string> names_of(const List& all) {
    std::vector<std::string> out;
    for (const auto& e : all) out.push_back(e.name);
    return out;
}
Array texts(const std::vector<std::string>& all) { return {all.begin(), all.end()}; }

// Effects in the order the emitters play them, what one spawns before itself, each once.
omfx::Document in_order(omfx::Document d) {
    std::vector<omfx::Effect> out;
    const auto add = [&](const auto& self, const std::string& name) -> void {
        const omfx::Effect* const e = fx::find_effect(d, name);
        if (!e || std::ranges::contains(out, name, &omfx::Effect::name)) return;
        for (const omfx::SubEmitter& s : e->sub_emitters) {
            if (s.effect != name) self(self, s.effect);
        }
        out.push_back(*e);
    };
    for (const omfx::Emitter& e : d.system.emitters) add(add, e.effect);
    d.effects = std::move(out);
    return d;
}

FxDocuments::DocumentPtr made(omfx::Document d) { return std::make_shared<const omfx::Document>(in_order(std::move(d))); }

Value view_of(const omfx::Document& d) {
    std::string error;
    auto v = parse_json(omfx::system_json(d), &error);
    if (!v) throw std::runtime_error(error);
    return *std::move(v);
}

// --- Lists of things with names ---

const Array& entries(const Value& view, std::string_view section) {
    static const Array none;
    const Array* const a = view[section].array();
    return a ? *a : none;
}
std::vector<std::string> names_in(const Array& all) {
    std::vector<std::string> out;
    for (const Value& e : all) out.push_back(e["name"].as_string());
    return out;
}
Array::iterator named(Array& all, const std::string& name) {
    return std::ranges::find_if(all, [&](const Value& e) { return e["name"].as_string() == name; });
}

void upsert(Value& view, const std::string& section, const Value& patches) {
    if (!patches.array()) throw Refusal("'" + section + "' must be an array of objects with a 'name'");
    for (const Value& patch : *patches.array()) {
        const std::string* const name = patch["name"].string();
        if (!name || uidoc::blank(*name)) throw Refusal("every '" + section + "' entry needs a 'name'");
        Array& all = *view.find(section)->array();
        auto at = named(all, *name);
        if (at == all.end()) at = all.insert(at, Value(Object{}));
        for (const auto& [field, value] : *patch.object()) {
            if (field != "rename") at->set(field, value);
        }
        if (patch["rename"].is_null()) continue;
        const std::string to = text_of(patch["rename"]);
        if (uidoc::blank(to)) throw Refusal("'rename' must be a non-blank name");
        if (named(all, to) != all.end()) throw Refusal(section + ": '" + to + "' already exists");
        at->set("name", to);
        fx::follow_rename(view, section, *name, to);
    }
}

void remove_named(Value& view, const std::string& section, const Value& names) {
    if (!names.array()) throw Refusal("remove." + section + " must be an array of names");
    Array& all = *view.find(section)->array();
    for (const Value& n : *names.array()) {
        const std::string name = text_of(n);
        const auto at = named(all, name);
        if (at == all.end()) throw unknown_entity(section.substr(0, section.size() - 1), name, names_in(all), "fx_get");
        all.erase(at);
    }
}

bool is_extension_key(std::string_view key) {
    const std::size_t colon = key.find(':');
    const auto fits = [](std::string_view s, bool slashes) {
        return !s.empty() && std::ranges::all_of(s, [&](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || (slashes && c == '/'); });
    };
    return colon != std::string_view::npos && fits(key.substr(0, colon), false) && fits(key.substr(colon + 1), true);
}

// What a game keeps in it: another value for a key, or with null none.
void put_extensions(omfx::Document& d, const Object& given) {
    for (const auto& [key, value] : given) {
        const auto at = std::ranges::find(d.extensions, key, &std::pair<std::string, std::string>::first);
        const bool there = at != d.extensions.end();
        if (value.is_null()) {
            if (there) d.extensions.erase(at);
            continue;
        }
        if (!is_extension_key(key)) throw Refusal("extension key must be <namespace>:<name> in lower case, got " + key);
        if (!there) d.extensions.emplace_back(key, compact_json(value));
        else if (parse_json(at->second) != value) at->second = compact_json(value);  // what stays the same keeps its text
    }
}

// --- What is said ---

std::string size_text(const omfx::EmbeddedSprite& s) {
    try {
        const auto image = omfx::decode_sprite(s);
        return std::to_string(image.width) + "x" + std::to_string(image.height);
    } catch (const std::exception&) {
        return "?";
    }
}

Array sprites_of(const omfx::Document& d) {
    Array out;
    for (const omfx::EmbeddedSprite& s : d.sprites) out.push_back(Object{{"name", s.name}, {"kind", omfx::is_png(s.bytes) ? "png" : "omt"}, {"size", size_text(s)}});
    return out;
}

void put_external(Fields& out, const omfx::Document& d) {
    if (const auto names = fx::external_textures(d); !names.empty()) out.add("externalTextures", texts(names));
}

// A file name of an id.
std::string file_name(const std::string& id) {
    std::string stem;
    for (const char c : id) {
        const auto u = static_cast<unsigned char>(c);
        if ((u & 0xC0U) == 0x80U) continue;  // one '_' for a character, not for each of its bytes
        stem += std::isalnum(u) != 0 || c == '.' || c == '_' || c == '-' ? c : '_';
    }
    stem.erase(0, std::min(stem.find_first_not_of('.'), stem.size()));
    return (stem.empty() ? "fx" : stem) + std::string(fx::FxDocument::kExtension);
}

fx::ExportFormat format_named(const std::vector<fx::ExportFormat>& all, const std::optional<std::string>& id) {
    std::vector<std::string> ids;
    for (const fx::ExportFormat& f : all) ids.push_back(f.id);
    if (id) {
        const auto at = std::ranges::find(all, *id, &fx::ExportFormat::id);
        if (at == all.end()) throw unknown_entity("exporter", *id, ids, "fx_presets");
        return *at;
    }
    if (std::ranges::count_if(all, &fx::ExportFormat::deploys) == 1) return *std::ranges::find_if(all, &fx::ExportFormat::deploys);
    std::string list;
    for (const std::string& i : ids) list += (list.empty() ? "" : ", ") + i;
    throw Refusal("Pass exporter (one of " + list + "; see fx_presets)");
}

WriteKind kind_of(const fx::ExportFormat& f) {
    if (!f.container) return core_write_kind("omfx");
    return {f.extension.substr(1), f.extension, f.deploys() ? WriteRoot::target : WriteRoot::project, f.container->folder, "fx"};
}

}  // namespace

// --- Which one is meant ---

std::vector<FxDocuments::Session>::const_iterator FxDocuments::find(const std::string& id) const { return std::ranges::find(open_, id, &Session::id); }

const FxDocuments::Session& FxDocuments::session(const Value& args) const {
    std::vector<std::string> ids;
    for (const Session& s : open_) ids.push_back(s.id);
    if (const auto id = agent::text_of(args, "id")) {
        const auto at = find(*id);
        if (at == open_.end()) throw unknown_entity("FX document", *id, ids, "fx_documents");
        return *at;
    }
    if (open_.size() == 1) return open_.front();
    if (open_.empty()) throw Refusal("No FX document is open: fx_new or fx_open one first");
    std::string list;
    for (const std::string& i : ids) list += (list.empty() ? "" : ", ") + i;
    throw Refusal("Several FX documents are open; pass id (one of " + list + ")");
}

FxDocuments::DocumentPtr FxDocuments::document(const Value& args) const {
    const std::lock_guard lock(mutex_);
    return session(args).now;
}

Fields FxDocuments::about(const Session& s) {
    Fields out;
    out.add("id", s.id).unless_empty("file", to_utf8(s.file)).add("dirty", s.unsaved).add("origin", s.origin);
    return out.add("emitters", texts(names_of(s.now->system.emitters))).add("endless", std::isinf(fx::length_of(s.now->system)));
}

void FxDocuments::commit(Session& s, omfx::Document next) {
    DocumentPtr now = made(std::move(next));
    if (omfx::encode(*now) == omfx::encode(*s.now)) return;
    s.undo.push_back(std::exchange(s.now, std::move(now)));
    if (s.undo.size() > kMostSteps) s.undo.erase(s.undo.begin());
    s.redo.clear();
    s.unsaved = true;
}

// --- Making and opening ---

Reply FxDocuments::presets() const {
    const fx::Presets& known = fx::Presets::get();
    Array systems, effects, formats;
    for (const omfx::Document& d : known.systems) {
        std::vector<std::string> parameters;
        for (const omfx::Parameter& p : d.system.parameters) parameters.push_back(p.name + ":" + fx::name_of(p.type));
        systems.push_back(Object{{"name", d.system.name}, {"emitters", texts(names_of(d.system.emitters))}, {"parameters", texts(parameters)}, {"light", d.system.light.has_value()}});
    }
    for (const omfx::Effect& e : known.effects) {
        Fields row;
        row.add("name", e.name);
        if (e.rate > 0) row.add("rate", exact(e.rate));
        else row.add("burst", omfx::default_burst(e));
        row.add("life", mason::ui::java_text(e.lifetime.min) + ".." + mason::ui::java_text(e.lifetime.max));
        std::vector<std::string> spawns;
        for (const omfx::SubEmitter& s : e.sub_emitters) spawns.push_back(s.effect);
        if (!spawns.empty()) row.add("spawns", texts(spawns));
        effects.push_back(row);
    }
    if (desk_) {
        for (const fx::ExportFormat& f : main_.run([&] { return desk_->exporter().formats(); })) {
            formats.push_back(Fields().add("id", f.id).add("name", f.title).add("extension", f.extension).add("deploys", f.deploys()).unless_empty("gameTarget", f.container ? f.container->target : ""));
        }
    }
    return Object{{"systems", std::move(systems)}, {"effects", std::move(effects)}, {"exporters", std::move(formats)}};
}

Reply FxDocuments::create(const Value& args) {
    const std::string id = need_text(args, "id");
    const auto preset = agent::text_of(args, "preset");
    const std::lock_guard lock(mutex_);
    if (find(id) != open_.end()) throw Refusal("An FX document '" + id + "' is already open (fx_close it, or pick another id)");
    const fx::Presets& known = fx::Presets::get();
    omfx::Document d;
    if (!preset) {
        omfx::Effect e;
        e.name = id;
        d.system = omfx::single(e, omfx::default_burst(e));
        d.effects = {std::move(e)};
    } else {
        const std::vector<std::string> names = known.names();
        if (!std::ranges::contains(names, *preset)) throw unknown_entity("preset", *preset, names, "fx_presets");
        d = known.document(*preset);
        d.system.name = id;
    }
    omfx::validate(d);
    return about(open_.emplace_back(Session{id, made(std::move(d)), {}, true, preset ? "preset:" + *preset : "new", {}, {}}));
}

Reply FxDocuments::open(const Value& args) {
    const fs::path file = files_.sandbox().existing(need_text(args, "path"));
    const omfx::Bytes bytes = bytes_of(contents(file));
    const bool archive = omfx::is_archive(bytes);
    omfx::Migration read = archive ? omfx::Migration{{omfx::read(bytes, fx::check_effect)}, {}} : fx::FxDocument::migrate(file);
    const std::lock_guard lock(mutex_);
    for (const omfx::Document& d : read.documents) {
        if (const auto old = find(d.system.name); old != open_.end() && old->unsaved) {
            throw Refusal("FX document '" + d.system.name + "' is open with unsaved changes: fx_save or fx_close {discard:true} it first");
        }
    }
    Array opened;
    for (omfx::Document& d : read.documents) {
        const std::string id = d.system.name;
        Session s{id, made(std::move(d)), archive ? file : fs::path(), !archive, archive ? "file" : "migrated-v1:" + to_utf8(file.filename()), {}, {}};
        opened.push_back(about(s));
        if (const auto old = find(id); old != open_.end()) open_[static_cast<std::size_t>(old - open_.begin())] = std::move(s);
        else open_.push_back(std::move(s));
    }
    Fields out;
    out.add("version", archive ? 2 : 1).add("documents", std::move(opened));
    if (!read.warnings.empty()) out.add("warnings", texts(read.warnings));
    if (!archive) out.add("note", "v1 library migrated; fx_save writes each system as a new v2 file");
    return out;
}

Reply FxDocuments::documents() const {
    const std::lock_guard lock(mutex_);
    Array all;
    for (const Session& s : open_) all.push_back(about(s));
    return Object{{"documents", std::move(all)}};
}

Reply FxDocuments::get(const Value& args) const {
    const std::string section = agent::text_of(args, "section").value_or("");
    const std::lock_guard lock(mutex_);
    const Session& s = session(args);
    Value view = view_of(*s.now), out = about(s);
    if (section.empty()) {
        out.set("system", std::move(view));
    } else if (section.starts_with("effect:")) {
        const std::string name = section.substr(section.find(':') + 1);
        const Array& effects = entries(view, "effects");
        const auto at = std::ranges::find_if(effects, [&](const Value& e) { return e["name"].as_string() == name; });
        if (at == effects.end()) throw unknown_entity("effect", name, names_in(effects), "fx_get");
        out.set("effect", *at);
    } else if (const Value* const part = view.find(section)) {
        out.set(section, *part);  // "emitters" instead of their names
    } else {
        std::vector<std::string> known;
        for (const auto& [name, unused] : *view.object()) known.push_back(name);
        known.emplace_back("effect:<name>");
        throw invalid_choice("section", section, known);
    }
    out.set("sprites", sprites_of(*s.now));
    if (const auto names = fx::external_textures(*s.now); !names.empty()) out.set("externalTextures", texts(names));
    if (!s.now->extensions.empty()) {
        Object all;
        for (const auto& [key, json] : s.now->extensions) all.emplace_back(key, parse_json(json).value_or(Value()));
        out.set("extensions", std::move(all));
    }
    return out;
}

// --- Editing ---

Reply FxDocuments::set(const Value& args) {
    const std::lock_guard lock(mutex_);
    Session& s = session(args);
    Value view = view_of(*s.now);
    std::vector<std::string> changed;
    for (const std::string_view section : kNamed) {
        if (!args.find(section)) continue;
        upsert(view, std::string(section), args[section]);
        changed.emplace_back(section);
    }
    if (const Value& remove = args["remove"]; !remove.is_null()) {
        if (!remove.object()) throw Refusal("'remove' must be an object like {\"effects\": [\"name\"]}");
        for (const auto& [section, names] : *remove.object()) {
            if (!std::ranges::contains(kNamed, section)) throw invalid_choice("remove section", section, std::vector<std::string>(std::begin(kNamed), std::end(kNamed)));
            remove_named(view, section, names);
            changed.push_back("-" + section);
        }
    }
    for (const std::string_view section : kWhole) {
        if (!args.find(section)) continue;
        if (!args[section].array()) throw Refusal("'" + std::string(section) + "' replaces the whole section: pass an array");
        view.set(section, args[section]);
        changed.emplace_back(section);
    }
    if (args.find("light")) {
        view.set("light", args["light"]);
        changed.emplace_back("light");
    }
    omfx::Document next = omfx::with_system_json(*s.now, write_json(view), fx::check_effect);
    if (!args["author"].is_null()) {
        next.author = text_of(args["author"]);
        changed.emplace_back("author");
    }
    if (const Value& all = args["extensions"]; !all.is_null()) {
        if (!all.object()) throw Refusal("'extensions' must be {\"<namespace>:<name>\": value | null}");
        put_extensions(next, *all.object());
        changed.emplace_back("extensions");
    }
    if (changed.empty()) throw Refusal("Nothing to change: pass effects, emitters, parameters, remove, bindings, events, cues, sounds, light or author");
    commit(s, std::move(next));
    Fields out;
    out.add("ok", true).add("id", s.id).add("changed", texts(changed));
    out.add("emitters", static_cast<std::int64_t>(s.now->system.emitters.size())).add("effects", static_cast<std::int64_t>(s.now->effects.size()));
    put_external(out, *s.now);
    return out;
}

Reply FxDocuments::sprite(const Value& args) {
    const std::string name = need_text(args, "name");
    const auto path = agent::text_of(args, "path");
    const bool remove = flag_or(args, "remove", false);
    omfx::EmbeddedSprite sprite{name, {}};
    if (!remove) {
        if (!path) throw Refusal("pass 'path' (a .png or .omt) to embed, or remove:true");
        sprite.bytes = bytes_of(contents(files_.sandbox().existing(*path)));
        omfx::validate(sprite);
        omfx::decode_sprite(sprite);  // says why when it is none
    }
    const std::lock_guard lock(mutex_);
    Session& s = session(args);
    omfx::Document next = *s.now;
    const auto at = std::ranges::find(next.sprites, name, &omfx::EmbeddedSprite::name);
    if (remove) {
        if (at == next.sprites.end()) throw unknown_entity("sprite", name, names_of(next.sprites), "fx_get");
        next.sprites.erase(at);
    } else if (at != next.sprites.end()) {
        *at = sprite;
    } else {
        next.sprites.push_back(sprite);
    }
    commit(s, std::move(next));
    Array users;
    for (const omfx::Effect& e : s.now->effects) {
        if (std::ranges::contains(e.textures, name)) users.push_back(e.name);
    }
    Fields out;
    out.add("ok", true).add("id", s.id).add("sprite", name);
    if (remove) return out.add("removed", true).add("usedBy", std::move(users));
    return out.add("usedBy", std::move(users)).add("size", size_text(sprite));
}

Reply FxDocuments::undo(const Value& args) {
    const bool redo = flag_or(args, "redo", false);
    const std::lock_guard lock(mutex_);
    Session& s = session(args);
    auto& from = redo ? s.redo : s.undo;
    auto& to = redo ? s.undo : s.redo;
    if (from.empty()) throw Refusal(std::string("Nothing to ") + (redo ? "redo" : "undo") + " in '" + s.id + "'");
    to.push_back(std::exchange(s.now, std::move(from.back())));
    from.pop_back();
    s.unsaved = true;
    return Fields().add("ok", true).add("id", s.id).add(redo ? "redone" : "undone", true).add("undo", static_cast<std::int64_t>(s.undo.size())).add("redo", static_cast<std::int64_t>(s.redo.size()));
}

// --- Files ---

Reply FxDocuments::save(const Value& args) {
    const auto path = agent::text_of(args, "path");
    const bool prompt = flag_or(args, "prompt", false);
    const Session from = [&] {
        const std::lock_guard lock(mutex_);
        return session(args);
    }();
    const auto write = [&](const fs::path& target) {
        std::string error;
        if (!write_file(target, text_of_bytes(omfx::write(*from.now)), &error)) throw std::runtime_error(error);
        return true;
    };
    WriteOutcome outcome;
    if (!path && !prompt && !from.file.empty()) {
        outcome = files_.save_in_place(from.file, write);
    } else {
        const std::string name = file_name(from.id);
        outcome = files_.save({.kind = core_write_kind("omfx"), .path = path || prompt ? path : std::optional(name), .prompt = prompt, .overwrite = flag_or(args, "overwrite", false),
                               .name = name, .details = {"FX system " + from.id + " (.omfx v2)"}}, write);
    }
    if (!outcome.ok) return outcome.value();
    const std::lock_guard lock(mutex_);
    if (const auto at = find(from.id); at != open_.end()) {
        Session& s = open_[static_cast<std::size_t>(at - open_.begin())];
        s.file = from_utf8(outcome.path);
        s.unsaved = s.now != from.now;  // edited while the write waited
        s.origin = "file";
    }
    return Fields().add("ok", true).add("id", from.id).add("saved", outcome.path).add("promptedUser", outcome.prompted.value_or(false));
}

Reply FxDocuments::export_document(const Value& args) const {
    if (!desk_) throw Refusal("No FX export target is registered; fx_save writes .omfx");
    const auto path = agent::text_of(args, "path");
    const bool prompt = flag_or(args, "prompt", false);
    const auto format = format_named(main_.run([&] { return desk_->exporter().formats(); }), agent::text_of(args, "exporter"));
    const DocumentPtr d = document(args);
    const std::string id = d->system.name;
    // What it finds of the game belongs to the editor's thread.
    const fx::FxExporter::Plan plan = main_.run([&] {
        const fx::FxExporter& exporter = desk_->exporter();
        if (!path && !prompt && format.deploys()) {
            if (const auto to = exporter.deployment(format); !to.possible) {
                throw Refusal("Cannot deploy: " + to.reason + ". Pass path (e.g. exports:" + fx::export_file_name(format, id) + ") to export elsewhere.");
            }
        }
        return exporter.plan(format, *d);
    });
    if (!plan.ok()) {
        std::string why;
        for (const std::string& p : plan.problems) why += (why.empty() ? "" : "; ") + p;
        throw Refusal(format.title + " cannot carry '" + id + "': " + why);
    }
    const WriteOutcome outcome = files_.save({.kind = kind_of(format), .path = path || prompt ? path : std::optional(plan.file_name), .prompt = prompt, .overwrite = flag_or(args, "overwrite", false),
                                              .name = plan.file_name, .details = {"FX system " + id + " as " + format.title}},
                                             [&](const fs::path& target) {
                                                 fx::FxExporter::write(plan, target);
                                                 return true;
                                             });
    if (!outcome.ok) return outcome.value();
    Fields out;
    out.add("ok", true).add("id", id).add("exporter", format.id).add("saved", outcome.path).add("bytes", static_cast<std::int64_t>(plan.bytes.size()));
    put_external(out, *d);
    return out.add("promptedUser", outcome.prompted.value_or(false));
}

Reply FxDocuments::close(const Value& args) {
    const std::lock_guard lock(mutex_);
    const Session& s = session(args);
    const std::string id = s.id;
    if (s.unsaved && !flag_or(args, "discard", false)) throw Refusal("'" + id + "' has unsaved changes: fx_save it, or fx_close {discard:true}");
    open_.erase(find(id));
    return Fields().add("ok", true).add("closed", id).add("open", static_cast<std::int64_t>(open_.size()));
}

}  // namespace mason::editor::agent
