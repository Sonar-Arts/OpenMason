#include "plugin/manifest.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <span>
#include <stdexcept>

namespace mason::editor {

namespace {

// One object of the manifest, read field by field; fields nobody asked for are refused, so a typing error shows.
class Fields {
public:
    Fields(const Value& json, std::string where) : json_(json), where_(std::move(where)) {
        if (!json.object()) throw std::invalid_argument(where_ + " must be an object");
    }

    std::string required(std::string_view key) {
        std::string s = text(key);
        if (s.empty()) throw std::invalid_argument(std::format("{} needs {}", where_, key));
        return s;
    }
    std::string text(std::string_view key, std::string_view fallback = {}) {
        const Value* v = field(key);
        if (v && !v->string()) bad(key, "a string");
        return v ? *v->string() : std::string(fallback);
    }
    bool flag(std::string_view key, bool fallback) {
        const Value* v = field(key);
        if (v && !v->boolean()) bad(key, "true or false");
        return v ? *v->boolean() : fallback;
    }
    int integer(std::string_view key, int fallback) {
        const Value* v = field(key);
        if (v && !v->is_integer()) bad(key, "a whole number");
        return v ? static_cast<int>(v->as_integer(0)) : fallback;
    }
    std::vector<std::string> texts(std::string_view key) {  // a string, or a list of them
        const Value* v = field(key);
        if (!v) return {};
        if (v->string()) return {*v->string()};
        if (!v->array()) bad(key, "a list of strings");
        std::vector<std::string> out;
        for (const Value& e : *v->array()) {
            if (!e.string()) bad(key, "a list of strings");
            out.push_back(*e.string());
        }
        return out;
    }
    std::vector<std::pair<std::string, std::string>> pairs(std::string_view key) {
        const Value* v = field(key);
        if (v && !v->object()) bad(key, "an object of strings");
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& [name, e] : v ? *v->object() : Object{}) {
            if (!e.string()) bad(key, "an object of strings");
            out.emplace_back(name, *e.string());
        }
        return out;
    }
    std::array<float, 3> numbers(std::string_view key, std::array<float, 3> usual) {  // three, or one for all of them
        const Value* v = field(key);
        if (!v) return usual;
        const Array all = v->array() ? *v->array() : Array{*v, *v, *v};
        if (all.size() != 3 || !std::ranges::all_of(all, &Value::is_number)) bad(key, "a number or three");
        for (std::size_t i = 0; i < 3; ++i) usual[i] = static_cast<float>(all[i].as_number(0));
        return usual;
    }
    const Value* field(std::string_view key) {
        known_.emplace_back(key);
        const Value* v = json_.find(key);
        return v && !v->is_null() ? v : nullptr;
    }
    std::string at(std::string_view key) const { return where_ + "/" + std::string(key); }

    void finish() const {
        for (const auto& [key, v] : *json_.object()) {
            if (std::ranges::find(known_, key) == known_.end()) throw std::invalid_argument(where_ + " has an unknown field " + key);
        }
    }

private:
    [[noreturn]] void bad(std::string_view key, std::string_view what) const {
        throw std::invalid_argument(std::format("{} must be {}", at(key), what));
    }
    const Value& json_;
    std::string where_;
    std::vector<std::string> known_;
};

// A schema in place, or the name of a file in the plugin.
Schema schema(Fields& f, const PluginSource& files) {
    const Value* v = f.field("schema");
    if (!v) throw std::invalid_argument(f.at("schema") + " is missing");
    if (!v->string()) return Schema::parse(*v, f.at("schema"));
    const auto text = files.read(*v->string());
    if (!text) throw std::invalid_argument("the plugin has no " + *v->string());
    std::string error;
    const auto json = parse_json(*text, &error);
    if (!json) throw std::invalid_argument(*v->string() + ": " + error);
    return Schema::parse(*json, *v->string());
}

ModelContainer::List container_list(Fields& f, std::string_view key) {
    const Value* v = f.field(key);
    if (!v) return {};
    Fields l(*v, f.at(key));
    ModelContainer::List out{l.required("list"), l.required("name"), l.texts("model"), l.texts("clip")};
    l.finish();
    return out;
}

ResourceRoot resources(Fields& f, const std::shared_ptr<const PluginSource>& whole) {
    ResourceRoot root;
    const Value* v = f.field("resources");
    if (!v) return root;
    Fields r(*v, f.at("resources"));
    root.environment = r.text("environment");
    root.search = r.texts("search");
    root.within = r.texts("within");
    root.marker = r.text("marker");
    if (r.flag("packaged", false)) root.packaged = whole;
    if (const Value* setting = r.field("setting")) {
        Fields s(*setting, r.at("setting"));
        root.settings_page = s.required("page");
        root.settings_key = s.required("key");
        s.finish();
    }
    r.finish();
    return root;
}

// The fields of a container's manifest, or of an element in a list of it.
AssetContainer::Fields container_fields(Fields& f, std::span<const std::string_view> words) {
    const Value* v = f.field("fields");
    if (!v || !v->object() || v->object()->empty()) throw std::invalid_argument(f.at("fields") + " must be an object with fields");
    for (const auto& [key, e] : *v->object()) {
        const std::string where = f.at("fields") + "/" + key;
        if (key == "extensions") throw std::invalid_argument(where + " stays as it is, at the end");
        if (e.object() && (e.object()->size() != 1 || !e.find("keep"))) throw std::invalid_argument(where + " may only be {\"keep\": ..}");
        std::string_view word = e.string() ? std::string_view(*e.string()) : "";
        if (!word.starts_with('$')) continue;
        if (word.ends_with('?')) word.remove_suffix(1);
        if (std::ranges::find(words, word) == words.end()) throw std::invalid_argument(where + ": nothing is called " + std::string(word));
    }
    return *v->object();
}

AssetContainer::Rows container_rows(Fields& f, std::string_view key) {
    const Value* v = f.field(key);
    if (!v) return {};
    Fields l(*v, f.at(key));
    AssetContainer::Rows out;
    out.folder = l.required("folder");
    if (!out.folder.ends_with('/')) throw std::invalid_argument(l.at("folder") + " must end with a slash");
    out.model = l.text("model");
    out.texture = l.text("texture");
    out.mesh = l.text("mesh");
    out.clip = l.text("clip");
    out.choose_loop = l.flag("chooseLoop", false);
    out.fields = container_fields(l, AssetContainer::kRowWords);
    l.finish();
    return out;
}

// {"export": 200, "editor": 300}: places, -1 for what is not named.
template <std::size_t N>
void places(Fields& f, std::string_view key, const std::array<std::pair<const char*, int*>, N>& into) {
    const Value* v = f.field(key);
    if (!v) return;
    Fields p(*v, f.at(key));
    for (const auto& [name, place] : into) *place = p.integer(name, -1);
    p.finish();
}

std::vector<std::string> pointers(Fields& f, std::string_view key) {
    std::vector<std::string> out = f.texts(key);
    if (out.empty()) throw std::invalid_argument(f.at(key) + " is missing");
    if (!std::ranges::all_of(out, [](const std::string& p) { return p.starts_with('/'); })) throw std::invalid_argument(f.at(key) + " must be a JSON pointer");
    return out;
}

// A plugin's files: beside its manifest, and all of them.
struct Files {
    std::shared_ptr<const PluginSource> own, whole;
};

FileType::Save save_rule(Fields& f) {
    const Value* v = f.field("save");
    if (!v) return {};
    Fields s(*v, f.at("save"));
    FileType::Save out{s.required("root"), s.text("folder"), s.required("name")};
    if (out.root != "project" && out.root != "target" && out.root != "exports") throw std::invalid_argument(s.at("root") + " must be project, target or exports");
    s.finish();
    return out;
}

Value json_file(const std::string& file, const PluginSource& files) {
    const auto text = files.read(file);
    if (!text) throw std::invalid_argument("the plugin has no " + file);
    std::string error;
    auto json = parse_json(*text, &error);
    if (!json) throw std::invalid_argument(file + ": " + error);
    return *std::move(json);
}

// What a tool does: "script", or {"asset": <operation>, "fileType": .., "type": ..}.
void tool_operation(Fields& f, AgentTool& t, const Contributions& known) {
    const Value* does = f.field("does");
    if (!does) throw std::invalid_argument(f.at("does") + " is missing");
    if (does->as_string() == "script") return;
    if (!does->object()) throw std::invalid_argument(f.at("does") + " must be \"script\" or an object");
    Fields d(*does, f.at("does"));
    t.operation = d.required("asset");
    t.file_types = d.texts("fileType");
    t.type = lower(d.text("type"));
    d.finish();
    const bool one = std::ranges::contains(AgentTool::kAboutOne, t.operation);
    if (!one && !std::ranges::contains(AgentTool::kAboutAll, t.operation)) throw std::invalid_argument(d.at("asset") + ": nothing is called " + t.operation);
    if (t.file_types.empty() || (one && t.file_types.size() != 1)) throw std::invalid_argument(d.at("fileType") + (one ? " must be one file type" : " is missing"));
    for (const std::string& type : t.file_types) {
        const AssetContainer* const c = known.asset_containers.find(type);
        if (!c) throw std::invalid_argument(d.at("fileType") + ": no asset container " + type);
        if (t.operation == "item_mesh" && c->mesh.empty()) throw std::invalid_argument(d.at("fileType") + ": a " + c->name + " has no mesh");
        if ((t.operation == "export" || t.operation == "draft_save") && known.file_types.find(type)->save.root.empty()) {
            throw std::invalid_argument(d.at("fileType") + ": the file type " + type + " does not say where to save (save)");
        }
    }
}

AgentTool agent_tool(const Value& json, const std::string& where, const Contributions& known) {
    Fields f(json, where);
    AgentTool t;
    t.name = f.required("name");
    t.description = f.required("description");
    const Value* schema = f.field("inputSchema");
    if (!schema || (*schema)["type"].as_string() != "object") throw std::invalid_argument(f.at("inputSchema") + " must describe an object");
    t.schema = *schema;
    tool_operation(f, t, known);
    f.finish();
    const auto named = [&](const AgentTool& other) { return other.name == t.name; };
    for (const AgentTools* g : known.agent_tools.all()) {
        if (std::ranges::any_of(g->tools, named)) throw std::invalid_argument(where + ": the tool " + t.name + " is already in " + g->id);
    }
    return t;
}

// Beside the manifest, or anywhere in the plugin: the Java editor may read the same file.
AgentPage agent_page(Fields& f, const Files& files) {
    AgentPage p{f.required("id"), {}};
    if (p.id != lower(p.id)) throw std::invalid_argument(f.at("id") + " must be lowercase");
    const std::string file = f.required("file");
    auto text = files.own->read(file);
    if (!text) text = files.whole->read(file);
    if (!text) throw std::invalid_argument("the plugin has no " + file);
    p.text = *std::move(text);
    return p;
}
using Handler = void (*)(Fields&, const std::string& owner, const Files&, Contributions&);

const std::pair<std::string_view, Handler> kKinds[] = {
    {"fileTypes",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         FileType t;
         t.id = f.required("id");
         t.name = f.required("name");
         t.extension = lower(f.required("extension"));
         if (!t.extension.starts_with('.')) throw std::invalid_argument(f.at("extension") + " must begin with a dot");
         t.save = save_rule(f);
         into.file_types.add(owner, std::move(t));
     }},
    {"modelContainers",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         ModelContainer c;
         c.id = f.required("fileType");
         c.manifest = f.text("manifest", c.manifest);
         c.object_id = f.text("objectId");
         c.title = f.text("title");
         c.model = f.texts("model");
         c.character = f.texts("character");
         c.variants = container_list(f, "variants");
         c.states = container_list(f, "states");
         if (!into.file_types.find(c.id)) throw std::invalid_argument("no file type " + c.id);
         into.containers.add(owner, std::move(c));
     }},
    {"gameTargets",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         GameTarget t;
         t.id = f.required("id");
         if (t.id != lower(t.id) || t.id.contains(':')) throw std::invalid_argument(f.at("id") + " must be lowercase, without ':'");
         t.name = f.text("name", t.id);
         t.name_space = f.text("namespace", t.id);
         t.file_prefix = f.text("filePrefix");
         for (auto& [key, folder] : f.pairs("folders")) t.folders[lower(key)] = folder;
         t.writable = f.flag("writable", true);
         t.confirm_writes = f.flag("confirmWrites", true);
         t.legacy_default = f.flag("legacyDefault", false);
         t.ui_content = f.text("uiContent");
         t.resources = resources(f, files.whole);
         into.targets.add(owner, std::move(t));
     }},
    {"projectTemplates",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         ProjectTemplate t;
         t.id = f.required("id");
         t.name = f.required("name");
         t.description = f.text("description");
         t.category = f.text("category", t.category);
         t.target = f.text("target");
         t.facts = f.pairs("facts");
         t.open = f.text("open");
         if (const Value* models = f.field("models")) {
             if (!models->array()) throw std::invalid_argument(f.at("models") + " must be a list");
             for (const Value& m : *models->array()) {
                 Fields g(m, f.at("models"));
                 TemplateModel model{g.required("name"), g.text("shape"), g.text("asset")};
                 g.finish();
                 if (model.shape.empty() == model.asset.empty()) {
                     throw std::invalid_argument(f.at("models") + ": " + model.name + " needs a shape or an asset");
                 }
                 if (!model.asset.empty() && t.target.empty()) {
                     throw std::invalid_argument(f.at("models") + ": an asset needs the template's target");
                 }
                 t.models.push_back(std::move(model));
             }
         }
         into.templates.add(owner, std::move(t));
     }},
    {"themes",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         const std::string file = f.required("file");
         const auto text = files.own->read(file);
         std::string error;
         const auto json = text ? parse_json(*text, &error) : std::nullopt;
         if (!json) throw std::invalid_argument(file + ": " + (text ? error : "not in the plugin"));
         into.themes.add(owner, Theme::from_json(*json));
     }},
    {"commands",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         Command c;
         c.id = f.required("id");
         c.title = f.required("title");
         c.category = f.text("category", owner);
         c.context = f.text("context", kGlobalContext);
         if (const std::string key = f.text("key"); !key.empty()) {
             const auto chord = KeyChord::parse(key);
             if (!chord || !chord->bindable()) throw std::invalid_argument(f.at("key") + ": no such key " + key);
             c.default_key = *chord;
         }
         into.commands.add(owner, std::move(c));
     }},
    {"menuEntries",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         MenuEntry e;
         e.command = f.required("command");
         e.id = f.text("id", e.command);
         e.menu = f.text("menu", "Tools");
         e.order = f.integer("order", 1000);
         e.separator = f.flag("separator", false);
         if (!into.commands.find(e.command)) throw std::invalid_argument("no command " + e.command);
         into.menu_entries.add(owner, std::move(e));
     }},
    {"textureActions",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         TextureAction a;
         a.command = f.required("command");
         a.id = f.text("id", a.command);
         a.order = f.integer("order", 1000);
         a.separator = f.flag("separator", false);
         a.needs_texture = f.flag("needsTexture", true);
         if (!into.commands.find(a.command)) throw std::invalid_argument("no command " + a.command);
         into.texture_actions.add(owner, std::move(a));
     }},
    {"preferencePages",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         PreferencePage p;
         p.id = f.required("id");
         p.title = f.required("title");
         p.order = f.integer("order", p.order);
         p.file = f.text("file", owner + ".properties");
         if (from_utf8(p.file).filename() != from_utf8(p.file)) throw std::invalid_argument(f.at("file") + " must be a file name");
         p.schema = schema(f, *files.own);
         if (p.schema.type != Schema::Type::object) throw std::invalid_argument(f.at("schema") + " must describe an object");
         into.preference_pages.add(owner, std::move(p));
     }},
    {"assetForms",  // before the sections that name one
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         AssetForms a;
         a.id = f.required("id");
         for (const std::string& file : f.texts("files")) {
             auto text = files.own->read(file);
             if (!text) throw std::invalid_argument("the plugin has no " + file);
             a.scripts.emplace_back(owner + "/" + file, std::move(*text));
         }
         if (a.scripts.empty()) throw std::invalid_argument(f.at("files") + " is missing");
         into.asset_forms.add(owner, std::move(a));
     }},
    {"assetSections",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         AssetSection s;
         s.id = f.required("id");
         s.title = f.required("title");
         s.file_type = f.required("fileType");
         s.order = f.integer("order", 0);
         s.pointers = f.texts("pointer");
         if (s.pointers.empty()) throw std::invalid_argument(f.at("pointer") + " is missing");
         s.schema = schema(f, *files.own);
         if (!into.file_types.find(s.file_type)) throw std::invalid_argument("no file type " + s.file_type);
         // What a game keeps in an .omfx is an extension of its own.
         constexpr std::string_view extensions = "/extensions/";
         if (s.file_type == "omfx" && !std::ranges::all_of(s.pointers, [&](const std::string& p) {
                 return p.starts_with(extensions) && p.size() > extensions.size() && p.find('/', extensions.size()) == std::string::npos;
             })) {
             throw std::invalid_argument(f.at("pointer") + " must be /extensions/<key> for omfx");
         }
         s.form = f.text("form");
         const std::string place = f.text("place", "tab");
         if (place != "tab" && place != "metadata") throw std::invalid_argument(f.at("place") + " must be tab or metadata");
         s.metadata = place == "metadata";
         if (const auto in = f.texts("in"); !in.empty()) {
             s.in_editor = std::ranges::find(in, "editor") != in.end();
             s.in_export = std::ranges::find(in, "export") != in.end();
             if (static_cast<std::size_t>(s.in_editor) + static_cast<std::size_t>(s.in_export) != in.size()) throw std::invalid_argument(f.at("in") + " knows editor and export");
         }
         const auto has = [&](const AssetForms* forms) { return into.asset_forms.owner_of(forms->id) == owner; };
         if (!s.form.empty() && !std::ranges::any_of(std::as_const(into.asset_forms).all(), has)) throw std::invalid_argument(f.at("form") + ": the plugin has no assetForms");
         into.asset_sections.add(owner, std::move(s));
     }},
    {"assetContainers",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         AssetContainer c;
         c.id = f.required("fileType");
         c.name = f.required("name");
         c.noun = f.text("noun", c.noun);
         c.manifest = f.text("manifest", c.manifest);
         c.model = f.text("model");
         c.texture = f.text("texture");
         c.mesh = f.text("mesh");
         c.character = f.text("character");
         c.sounds = f.text("sounds");
         c.fields = container_fields(f, AssetContainer::kWords);
         c.states = container_rows(f, "states");
         c.variants = container_rows(f, "variants");
         if (const Value* gather = f.field("gather")) {
             Fields g(*gather, f.at("gather"));
             c.gather_into = pointers(g, "into").front();
             c.gathered = g.texts("fields");
             g.finish();
         }
         const auto need_model = f.texts("needModel");
         for (auto& [type, title] : f.pairs("types")) {
             const bool needs = std::ranges::find(need_model, type) != need_model.end();
             c.types.push_back({std::move(type), std::move(title), needs});
         }
         c.texture_type = f.text("textureType");
         c.folder_by = f.text("folderBy");
         c.open_in = f.text("openIn");
         c.file_name = f.text("fileName", c.file_name);
         c.id_list = f.text("idList");
         if (const Value* example = f.field("example")) {
             Fields e(*example, f.at("example"));
             c.example_id = e.text("id");
             c.example_name = e.text("name");
             e.finish();
         }
         places<5>(f, "tabs", {{{"states", &c.states_tab}, {"variants", &c.variants_tab}, {"sounds", &c.sounds_tab}, {"fx", &c.fx_tab}, {"character", &c.character_tab}}});
         places<2>(f, "menu", {{{"export", &c.export_order}, {"editor", &c.editor_order}}});
         places<2>(f, "textureMenu", {{{"export", &c.texture_export_order}, {"editor", &c.texture_editor_order}}});
         if (c.model.empty() && c.texture.empty()) throw std::invalid_argument(f.at("model") + " or texture is missing");
         if ((c.states_tab >= 0 && !c.states.there()) || (c.variants_tab >= 0 && !c.variants.there()) || (c.character_tab >= 0 && c.character.empty())) {
             throw std::invalid_argument(f.at("tabs") + " names something the container does not have");
         }
         // What a tab edits has to have a place in the manifest, or a save would lose it.
         const std::initializer_list<std::pair<int, std::string_view>> tabs{{c.states_tab, "$states"}, {c.variants_tab, "$variants"}, {c.sounds_tab, "$sounds"}, {c.fx_tab, "$fx"}, {c.character_tab, "$character"}};
         for (const auto& [order, word] : tabs) {
             const auto fills = [&](const auto& field) { return field.second.string() && (*field.second.string() == word || *field.second.string() == std::string(word) + "?"); };
             if (order >= 0 && !std::ranges::any_of(c.fields, fills)) throw std::invalid_argument(f.at("tabs") + ": no field is " + std::string(word));
         }
         if (c.sounds_tab >= 0 && !c.sounds.ends_with('/')) throw std::invalid_argument(f.at("sounds") + " must be a folder, with a slash at its end");
         if (!into.file_types.find(c.id)) throw std::invalid_argument("no file type " + c.id);
         into.asset_containers.add(owner, std::move(c));
     }},
    {"numericIds",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         NumericIds n;
         n.id = f.required("id");
         n.title = f.required("title");
         n.file_type = f.required("fileType");
         n.type = lower(f.required("type"));
         n.folder = lower(f.required("folder"));
         n.number = pointers(f, "number");
         n.first = f.integer("first", 1);
         n.textures_only = f.flag("texturesOnly", false);
         n.warning = f.text("warning");
         if (const Value* reserved = f.field("reserved")) {
             if (!reserved->array()) throw std::invalid_argument(f.at("reserved") + " must be a list");
             for (const Value& e : *reserved->array()) {
                 Fields r(e, f.at("reserved"));
                 n.reserved.push_back({r.integer("number", -1), r.required("object"), r.text("name")});
                 if (n.reserved.back().number < 0) throw std::invalid_argument(r.at("number") + " is missing");
                 r.finish();
             }
         }
         if (!into.file_types.find(n.file_type)) throw std::invalid_argument("no file type " + n.file_type);
         into.numeric_ids.add(owner, std::move(n));
     }},
    {"objectGroups",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         ObjectGroups g;
         g.id = f.required("id");
         g.title = f.required("title");
         g.label = f.text("label", "group");
         g.prefix = f.required("prefix");
         g.pointers = pointers(f, "pointer");
         into.object_groups.add(owner, std::move(g));
     }},
    {"heldItems",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         HeldItemSource s;
         s.id = f.required("id");
         s.title = f.required("title");
         s.folder = lower(f.required("folder"));
         s.grip = f.texts("grip");
         if (const Value* frame = f.field("frame")) {
             Fields g(*frame, f.at("frame"));
             s.frame = {g.numbers("position", {}), g.numbers("rotation", {}), g.numbers("scale", {1, 1, 1})};
             s.fit = g.flag("fit", false);
             g.finish();
         }
         if (const Value* defaults = f.field("defaults")) {
             Fields d(*defaults, f.at("defaults"));
             s.defaults_file = d.required("file");
             const Value* grips = d.field("grips");
             if (!grips || !grips->array()) throw std::invalid_argument(d.at("grips") + " must be a list");
             for (const Value& e : *grips->array()) {
                 Fields g(e, d.at("grips"));
                 s.defaults.push_back({g.texts("when"), g.pairs("is"), g.required("grip")});
                 g.finish();
             }
             d.finish();
         }
         if (s.grip.empty() && s.defaults.empty()) throw std::invalid_argument(f.at("grip") + " is missing");
         into.held_items.add(owner, std::move(s));
     }},
    {"fxContainers",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         FxContainer c;
         c.id = f.required("id");
         c.title = f.required("title");
         c.name = f.text("name", c.title);
         c.extension = lower(f.required("extension"));
         if (!c.extension.starts_with('.')) throw std::invalid_argument(f.at("extension") + " must begin with a dot");
         c.target = f.text("target");
         c.folder = lower(f.text("folder"));
         c.self_contained = f.flag("selfContained", false);
         const Value* manifest = f.field("manifest");
         if (!manifest || !manifest->object() || manifest->object()->empty()) throw std::invalid_argument(f.at("manifest") + " must be an object with fields");
         for (const auto& [key, v] : *manifest->object()) {
             const std::string where = f.at("manifest") + "/" + key;
             if (key == "extensions") throw std::invalid_argument(where + " comes from the FX itself");
             if (!v.string() && !v.is_number() && !v.boolean()) throw std::invalid_argument(where + " must be a text, a number, true or false");
             if (v.string() && v.string()->starts_with('$') && std::ranges::find(FxContainer::kWords, *v.string()) == std::end(FxContainer::kWords)) {
                 throw std::invalid_argument(where + ": nothing is called " + *v.string());
             }
         }
         c.manifest = *manifest->object();
         into.fx_containers.add(owner, std::move(c));
     }},
    {"textureContainers",
     [](Fields& f, const std::string& owner, const Files&, Contributions& into) {
         TextureContainer c;
         c.id = f.required("id");
         c.extension = lower(f.required("extension"));
         if (!c.extension.starts_with('.')) throw std::invalid_argument(f.at("extension") + " must begin with a dot");
         c.texture = f.text("texture", c.texture);
         c.manifest = f.text("manifest", c.manifest);
         c.checksum = f.text("checksum");
         c.written = f.text("written");
         for (const char* key : {"checksum", "written"}) {
             const std::string pointer = f.text(key);
             if (!pointer.empty() && !pointer.starts_with('/')) throw std::invalid_argument(f.at(key) + " must be a JSON pointer");
         }
         into.texture_containers.add(owner, std::move(c));
     }},
    {"uiHosts",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         const auto there = [&](std::string file) {
             if (!file.empty() && !files.own->read(file)) throw std::invalid_argument("the plugin has no " + file);
             return file;
         };
         UiHost h;
         h.id = f.required("id");
         h.target = f.required("target");
         h.files = files.own;
         h.host = there(f.required("host"));
         h.widgets = there(f.text("widgets"));
         h.looks = there(f.text("looks"));
         h.fixture = f.required("fixture");
         h.font = f.text("font");
         if (!into.targets.find(h.target)) throw std::invalid_argument("no game target " + h.target);
         for (const UiHost* other : into.ui_hosts.all()) {
             if (other->target == h.target) throw std::invalid_argument("the game target " + h.target + " has a UI host");
         }
         into.ui_hosts.add(owner, std::move(h));
     }},
    {"agentTools",
     [](Fields& f, const std::string& owner, const Files& files, Contributions& into) {
         AgentTools g;
         g.id = f.required("id");
         g.summary = f.required("summary");
         const std::string file = f.required("file");
         const Value json = json_file(file, *files.own);
         Fields all(json, file);
         const Value* tools = all.field("tools");
         if (!tools || !tools->array() || tools->array()->empty()) throw std::invalid_argument(all.at("tools") + " must be a list of tools");
         for (std::size_t i = 0; i < tools->array()->size(); ++i) {
             AgentTool t = agent_tool((*tools->array())[i], std::format("{}/{}", all.at("tools"), i), into);
             if (std::ranges::contains(g.tools, t.name, &AgentTool::name)) throw std::invalid_argument(file + " has two tools " + t.name);
             g.tools.push_back(std::move(t));
         }
         all.finish();
         into.agent_tools.add(owner, std::move(g));
     }},
    {"guides", [](Fields& f, const std::string& owner, const Files& files, Contributions& into) { into.guides.add(owner, agent_page(f, files)); }},
    {"knowledge", [](Fields& f, const std::string& owner, const Files& files, Contributions& into) { into.knowledge.add(owner, agent_page(f, files)); }},
};

}  // namespace

bool AssetContainer::Rows::own() const {
    return std::ranges::any_of(fields, [](const auto& f) { return f.second.string() && f.second.string()->starts_with("$file"); });
}

const FileType* Contributions::type_of(const fs::path& file) const {
    const std::string extension = lower(to_utf8(file.extension()));
    for (const FileType* t : file_types.all()) {
        if (t->extension == extension) return t;
    }
    return nullptr;
}

void Contributions::add_core_file_types() {
    for (const FileType& t : {
             FileType{"omo", "Model", ".omo", 0},
             FileType{"omt", "Texture", ".omt", 1},
             FileType{"omsc", "Scene", ".omsc", 2},
             FileType{"omui", "UI Document", ".omui", 3, true, "UI"},
             FileType{"sbui", "Exported UI Document", ".sbui", 0, false},
             FileType{"omp", "Project", ".omp", 0, false},
             FileType{"omanim", "Animation", ".omanim", 6},
             FileType{"omanimgraph", "Animation Graph", ".omanimgraph", 5},
             FileType{"omchar", "Character", ".omchar", 4},
             FileType{"omfx", "Particle Library", ".omfx", 0, false, "FX"},
         }) {
        file_types.add(kCoreId, t);
    }
}

void Contributions::remove_owner(std::string_view owner) {
    commands.remove_owner(owner);
    menu_entries.remove_owner(owner);
    file_types.remove_owner(owner);
    containers.remove_owner(owner);
    targets.remove_owner(owner);
    templates.remove_owner(owner);
    themes.remove_owner(owner);
    preference_pages.remove_owner(owner);
    asset_sections.remove_owner(owner);
    held_items.remove_owner(owner);
    texture_actions.remove_owner(owner);
    fx_containers.remove_owner(owner);
    texture_containers.remove_owner(owner);
    ui_hosts.remove_owner(owner);
    asset_containers.remove_owner(owner);
    numeric_ids.remove_owner(owner);
    object_groups.remove_owner(owner);
    asset_forms.remove_owner(owner);
    agent_tools.remove_owner(owner);
    guides.remove_owner(owner);
    knowledge.remove_owner(owner);
}

std::optional<ApiVersion> ApiVersion::parse(std::string_view text) {
    ApiVersion v{};
    const char* const end = text.data() + text.size();
    auto r = std::from_chars(text.data(), end, v.major);
    if (r.ec != std::errc{} || r.ptr == end || *r.ptr != '.') return std::nullopt;
    r = std::from_chars(r.ptr + 1, end, v.minor);
    return r.ec == std::errc{} && r.ptr == end && v.major >= 0 && v.minor >= 0 ? std::optional(v) : std::nullopt;
}

Manifest Manifest::parse(const Value& json) {
    Fields f(json, "plugin.json");
    f.field("$schema");
    Manifest m;
    m.id = f.required("id");
    m.name = f.text("name", m.id);
    m.version = f.required("version");
    const std::string api = f.required("api");
    const auto version = ApiVersion::parse(api);
    if (!version) throw std::invalid_argument("plugin.json/api must look like \"1.0\"");
    m.api = *version;
    m.requires_ids = f.texts("requires");
    m.logic = f.text("logic");
    if (const Value* c = f.field("contributes")) m.contributes = *c;
    // Contributions of a newer contract are not looked at: the version already says that it does not load.
    if (kPluginApi.serves(m.api)) f.finish();
    return m;
}

void register_contributions(const Manifest& manifest, std::shared_ptr<const PluginSource> beside,
                            std::shared_ptr<const PluginSource> whole, Contributions& into) {
    const Files files{std::move(beside), std::move(whole)};
    if (manifest.contributes.is_null()) return;
    const Object* kinds = manifest.contributes.object();
    if (!kinds) throw std::invalid_argument("plugin.json/contributes must be an object");
    for (const auto& [kind, items] : *kinds) {
        if (std::ranges::find(kKinds, kind, [](const auto& k) { return k.first; }) == std::end(kKinds)) {
            throw std::invalid_argument("plugin.json/contributes has an unknown kind " + kind);
        }
    }
    // In the order of the table: what others refer to comes first, however the manifest is written.
    for (const auto& [kind, handle] : kKinds) {
        const Value* items = manifest.contributes.find(kind);
        if (!items) continue;
        if (!items->array()) throw std::invalid_argument(std::format("plugin.json/contributes/{} must be a list", kind));
        for (std::size_t i = 0; i < items->array()->size(); ++i) {
            Fields f((*items->array())[i], std::format("plugin.json/contributes/{}/{}", kind, i));
            handle(f, manifest.id, files, into);
            f.finish();
        }
    }
}

}  // namespace mason::editor
