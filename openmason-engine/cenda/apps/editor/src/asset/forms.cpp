#include "asset/forms.hpp"

#include "asset/form_values.hpp"
#include "asset/objects.hpp"
#include "core/log.hpp"
#include "plugin/logic.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace mason::editor::asset {

namespace {

constexpr std::size_t kMemory = 64u * 1024 * 1024;
constexpr auto kLongest = std::chrono::seconds(1);  // a call; what an editor can bear once

// `mason` for the scripts, and the functions called from here. What is open while a script's function runs (a list, a table, a strip) is begun and
// ended here, so that nothing of the host is on the stack when a script fails.
constexpr std::string_view kPrelude = R"lua(
local host, forms, empty, list = __host, {}, "\1list", { __name = "list" }
local agents, none, null = {}, "\1null", setmetatable({}, { __name = "null" })
local order, usual = "\1order", "\1form"
__host, __cenda_traceback = nil, nil

local function take(v)
  if type(v) ~= "table" then return v end
  if v[empty] then return setmetatable({}, list) end
  if v[none] then return null end
  local names, mark = v[order], order
  if not names then names, mark = v[usual], usual end
  v[mark] = nil
  for k, e in pairs(v) do if type(e) == "table" then v[k] = take(e) end end
  if v[1] ~= nil then return setmetatable(v, list) end
  return names and setmetatable(v, { order = names, mark = mark }) or v
end
local function give(v)
  if type(v) ~= "table" then return v end
  if v == null then return { [none] = true } end
  local meta, out = getmetatable(v), v
  if next(v) == nil then return meta == list and { [empty] = true } or v end
  if meta and meta.order then
    out = { [meta.mark] = meta.order }
    for name, x in pairs(v) do out[name] = x end
  end
  for k, e in pairs(v) do
    local g = type(e) == "table" and give(e) or e
    if g ~= e then
      if out == v then out = {}; for name, x in pairs(v) do out[name] = x end end
      out[k] = g
    end
  end
  return out
end
local function calls(space, own)
  return setmetatable(own, { __index = function(all, name)
    local fn = function(...) return take(host(space .. name, ...)) end
    rawset(all, name, fn)
    return fn
  end })
end

mason = {
  form = function(name, form)
    if type(name) ~= "string" or type(form) ~= "table" then error("needs a name and a table of functions", 2) end
    if forms[name] then error("the form " .. name .. " is already there", 2) end
    host("form", name, form.draw ~= nil)
    forms[name] = form
  end,
  agent = function(kind, functions)
    if type(kind) ~= "string" or type(functions) ~= "table" then error("needs a file type and a table of functions", 2) end
    if agents[kind] then error("somebody tells agents about " .. kind .. " already", 2) end
    for name in pairs(functions) do
      if not ({ describe = 1, manifest = 1, patch = 1, export = 1 })[name] then error("agents have no use for " .. tostring(name), 2) end
      host("agent", kind, name)
    end
    agents[kind] = functions
  end,
  null = null,
  list = function(t) return setmetatable(t or {}, list) end,
  object = function(names, t) return setmetatable(t, { order = names, mark = order }) end,
  names = function(t)
    local out, there, rest, meta = {}, {}, {}, getmetatable(t)
    for _, name in ipairs(meta and meta.order or {}) do
      if t[name] ~= nil and not there[name] then out[#out + 1] = name; there[name] = true end
    end
    for name in pairs(t) do if not there[name] then rest[#rest + 1] = name end end
    table.sort(rest)
    return table.move(rest, 1, #rest, #out + 1, out)
  end,
  objects = calls("objects.", {}),
}

local edited
local g = calls("g.", { control = 13, label = 12, caption = 11 })
local ui
ui = calls("ui.", {
  edit = function(label) edited = label or edited or "" end,
  input = function(label, text, hint, enter)
    if not enter then return host("ui.input", label, text, hint) end
    local use = host("ui.input", label, text, hint, true) or {}
    return use.text, use.entered or false
  end,
  combo = function(label, shown, draw) if host("ui.begin_combo", label, shown) then draw() host("ui.end_combo") end end,
  popup = function(id, draw) if host("ui.begin_popup", id) then draw() host("ui.end_popup") end end,
  table = function(id, options, draw) if host("ui.begin_table", id, options) then draw() host("ui.end_table") end end,
  group = function(draw) host("ui.begin_group") draw() host("ui.end_group") end,
  scope = function(id, draw) host("ui.begin_scope", id) draw() host("ui.end_scope") end,
  rounding = function(r, draw) host("ui.begin_rounding", r) draw() host("ui.end_rounding") end,
  strip = function(id, w, h, parts)
    local places = {}
    for i, p in ipairs(parts) do places[i] = { id = p.id, x = p.x, y = p.y, w = p.w, h = p.h, selected = p.selected and true or false } end
    local use = host("ui.begin_strip", id, w, h, places) or {}
    if use.states then
      g.theme = use.theme
      for i, p in ipairs(parts) do if p.paint then p.paint(g, p.x, p.y, p.w, p.h, use.states[i]) end end
    end
    host("ui.end_strip")
    return { hovered = use.hovered, clicked = use.clicked, right = use.right }
  end,
})

function __load(name, all, asset)
  local load = forms[name].load
  if load then return give(load(take(all), asset)) end
end
function __check(name, form, asset)
  local check = forms[name].check
  if check then return check(take(form), asset) end
end
function __write(name, form, all, asset)
  local write = forms[name].write
  if not write then return end
  all = take(all)
  write(take(form), all, asset)
  return give(all)
end
function __draw(name, form, asset)
  local draw = forms[name].draw
  if not draw then return end
  edited, form = nil, take(form)
  draw(ui, form, asset)
  if edited then return edited, give(form) end
end
function __tell(kind, what, asset, first, second)
  first, second = take(first), take(second)
  if what == "patch" then
    agents[kind].patch(first, second, asset)
    return give(first), give(second)
  end
  if what == "export" then return give(agents[kind].export(first, asset)) end
  local one, more = agents[kind][what](first, second, asset)
  return give(one), give(more)
end
)lua";

const std::string& home(const AssetSection& s) { return s.pointers.back(); }

const std::string& found(const AssetSection& s, const Value& manifest) {
    const auto it = std::ranges::find_if(s.pointers, [&](const std::string& p) { return !manifest.at_pointer(p).is_null(); });
    return it == s.pointers.end() ? home(s) : *it;
}

// An object in which this is one of the fields.
Schema holding(const std::string& name, const Schema& schema) {
    Schema s;
    s.properties.emplace_back(name, schema);
    return s;
}

// The arguments of a call from a script, by position.
const Value& at(const std::vector<Value>& a, std::size_t i) {
    static const Value none;
    return i < a.size() ? a[i] : none;
}

}  // namespace

struct Forms::Impl {
    Impl(const Contributions& k, ObjectIndex& o)
        : known(k), objects(o), script(kPrelude, [this](std::string_view name, const std::vector<Value>& a) { return serve(name, a); }, kMemory, kLongest) {
        load_function = script.reference("__load");
        check_function = script.reference("__check");
        write_function = script.reference("__write");
        draw_function = script.reference("__draw");
        tell_function = script.reference("__tell");
        for (const AssetForms* f : known.asset_forms.all()) {
            for (const auto& [file, text] : f->scripts) script.run(text, file);
        }
        for (const AssetSection* s : known.asset_sections.all()) {
            if (!s->form.empty() && !names.contains(s->form)) throw std::runtime_error("section " + s->id + ": no script has a form " + s->form);
        }
        for (const auto& [type, what] : told) {
            if (!known.asset_containers.find(type)) throw std::runtime_error("a script tells agents about " + type + ", which is no asset container");
        }
    }

    const Contributions& known;
    ObjectIndex& objects;
    std::set<std::string> names, drawn;  // of the forms there are, and of those with something to draw
    std::set<std::pair<std::string, std::string>, std::less<>> told;  // file types, and the functions for agents
    std::map<std::string, int> slow;  // sections, and how often in a row drawing one took too long: not a second of every frame
    std::map<std::string, std::string> logged;  // by section: what was wrong last, so that it is not said in every frame
    FormUi* ui = nullptr;           // while something is drawn
    std::string file_type;          // of the asset a script is asked about
    LuaScript script;               // after what its host functions use
    int load_function = 0, check_function = 0, write_function = 0, draw_function = 0, tell_function = 0;

    // What is asked in every frame. A slow disk may hold up one or two: pictures are read while something is drawn, and kept.
    std::vector<Value> draw(const AssetContainer& c, const AssetSection& section, const std::vector<Value>& arguments) {
        constexpr int kTries = 3;
        int& times = slow[section.id];
        if (times >= kTries) throw LuaTooLong("it took too long and was stopped");
        try {
            std::vector<Value> out = call(draw_function, c, arguments);
            times = 0;
            return out;
        } catch (const LuaTooLong&) {
            ++times;
            throw;
        }
    }

    void say(const AssetSection& section, const char* what, const std::exception& e) {
        std::string text = "Asset section " + section.id + " failed to " + what + ": " + e.what();
        if (std::exchange(logged[section.id], text) != text) log_error("{}", text);
    }

    std::vector<Value> call(int function, const AssetContainer& c, const std::vector<Value>& arguments) {
        objects.all();  // looks at the game's files now: a script has no time for that
        file_type = c.id;
        return script.call(function, arguments);
    }

    Value serve(std::string_view name, const std::vector<Value>& a) {
        if (name == "form") {
            names.insert(at(a, 0).as_string());
            if (at(a, 1).as_bool(false)) drawn.insert(at(a, 0).as_string());
            return {};
        }
        if (name == "agent") return told.emplace(at(a, 0).as_string(), at(a, 1).as_string()), Value();
        constexpr std::string_view kObjects = "objects.", kUi = "ui.";
        if (name.starts_with(kObjects)) return ask(name.substr(kObjects.size()), a);
        if (!ui) throw std::runtime_error(std::string(name) + " is only there while something is drawn");
        return ui->call(name.starts_with(kUi) ? name.substr(kUi.size()) : name, a);
    }

    const NumericIds* numbers(const Value& type) const { return objects.numbers_of(file_type, type.as_string()); }

    static Object described(const ObjectIndex::Object& o) { return {{"id", o.id}, {"name", o.name}, {"type", o.type}, {"file", o.file_type}}; }

    Value ask(std::string_view what, const std::vector<Value>& a) {
        const std::string text = at(a, 0).as_string();
        if (what == "list") {
            Array out;
            for (const ObjectIndex::Object& o : objects.all()) out.push_back(described(o));
            return packed(out, "");
        }
        if (what == "values") return packed(values(at(a, 0)));
        if (what == "groups") {
            std::set<std::string> sorted;
            for (const ObjectGroups* g : known.object_groups.all()) {
                for (std::string& name : objects.groups(*g)) sorted.insert(std::move(name));
            }
            return packed(Array(sorted.begin(), sorted.end()), "");
        }
        if (what == "members") {
            const ObjectGroups* const kind = objects.group_of(text);
            for (const ObjectGroups* g : known.object_groups.all()) {
                if (kind && g != kind) continue;
                if (const std::vector<std::string> ids = objects.members(*g, text); !ids.empty()) return Array(ids.begin(), ids.end());
            }
            return packed(Array{});
        }
        if (what == "describe") return objects.describe(text);
        if (what == "number") {
            const NumericIds* const n = numbers(at(a, 0));
            if (!n) return {};
            Array taken;
            for (const ObjectIndex::Taken& t : objects.taken(*n)) taken.push_back(Object{{"number", t.number}, {"object", t.object}, {"name", t.name}});
            return packed(Object{{"title", n->title}, {"next", objects.next_free(*n)}, {"taken", std::move(taken)}}, "");
        }
        if (what == "holder") {
            const NumericIds* const n = numbers(at(a, 0));
            const auto h = n ? objects.holder(*n, static_cast<int>(std::clamp<std::int64_t>(at(a, 1).as_integer(-1), -1, INT32_MAX)), at(a, 2).as_string()) : std::nullopt;
            return h ? Value(Object{{"object", h->object}, {"name", h->name}}) : Value();
        }
        if (what == "recent") return packed(Array(objects.recents.all().begin(), objects.recents.all().end()), "");
        if (what == "used") return objects.recents.used(text), Value();
        if (what == "json") return packed(objects.json(text));
        if (what == "refresh") return objects.refresh(), Value();
        if (what == "revision") return objects.all(), static_cast<std::int64_t>(objects.revision());
        throw std::invalid_argument("mason.objects has no " + std::string(what));
    }

    Value values(const Value& pointers) {
        std::vector<std::string> wanted;
        if (const Array* list = pointers.array()) {
            for (const Value& p : *list) wanted.push_back(p.as_string());
        } else {
            wanted.push_back(pointers.as_string());
        }
        Array out;
        for (const ObjectIndex::Object& o : objects.all()) {
            for (const std::string& p : wanted) {
                const Value& v = o.manifest->at_pointer(p);
                if (v.is_null()) continue;
                Object one = described(o);
                one.emplace_back("value", v);
                out.push_back(std::move(one));
                break;
            }
        }
        return out;
    }
};

Forms::Forms(const Contributions& known, ObjectIndex& objects) : impl_(std::make_unique<Impl>(known, objects)) {}
Forms::~Forms() = default;

namespace {

Value about(const AssetState& s, bool exporting) {
    Array states;
    for (const State& state : s.states) states.push_back(state.name);
    return Object{{"id", s.id}, {"type", s.type}, {"model", s.model}, {"states", std::move(states)}, {"opened", s.opened}, {"exporting", exporting}};
}

}  // namespace

std::vector<const AssetSection*> Forms::sections(std::string_view file_type, bool exporting) const {
    std::vector<const AssetSection*> out;
    for (const AssetSection* s : impl_->known.asset_sections.all()) {
        if (s->file_type == file_type && (exporting ? s->in_export : s->in_editor)) out.push_back(s);
    }
    std::ranges::stable_sort(out, {}, &AssetSection::order);
    return out;
}

bool Forms::draws(const AssetSection& section) const { return impl_->drawn.contains(section.form); }

void Forms::load(const AssetContainer& c, AssetState& s, bool exporting) {
    s.forms.clear();
    s.opened = ++opened;
    for (const AssetSection* section : sections(c.id, exporting)) {
        impl_->slow.erase(section->id);
        impl_->logged.erase(section->id);
        const std::string& pointer = found(*section, s.manifest);
        if (section->form.empty()) {
            s.forms[section->id] = s.manifest.at_pointer(pointer);
            continue;
        }
        try {
            const Value& all = s.manifest.at_pointer(parted(pointer).first);
            const auto out = impl_->call(impl_->load_function, c, {section->form, all.object() ? packed(all) : Value(Object{}), packed(about(s, exporting), "")});
            s.forms[section->id] = unpacked(at(out, 0));
        } catch (const std::exception& e) {
            impl_->say(*section, "load", e);
        }
    }
}

std::vector<const AssetSection*> Forms::write(const AssetContainer& c, AssetState& s, bool exporting) {
    std::vector<const AssetSection*> failed;
    const Value before = s.manifest;
    std::set<std::string> holders;
    for (const AssetSection* section : sections(c.id, exporting)) {
        const auto form = s.forms.find(section->id);
        if (form == s.forms.end()) continue;  // it could not be loaded
        const auto [above, name] = parted(home(*section));
        try {
            // Where it is written. An older place is given up for it.
            const auto put = [&](const std::function<void(Value& holder)>& change) {
                const std::string from = found(*section, s.manifest);
                Value moved;
                if (from != home(*section)) {
                    moved = s.manifest.at_pointer(from);
                    const auto [old_above, old_name] = parted(from);
                    if (Value* v = object_at(s.manifest, old_above, false)) v->erase(old_name);
                }
                Value& holder = *object_at(s.manifest, above, true);
                if (!moved.is_null()) holder.set(name, std::move(moved));
                holders.insert(above);
                change(holder);
            };
            if (section->form.empty()) {
                put([&](Value& holder) {
                    if (form->second.is_null()) holder.erase(name);
                    else holder.set(name, form->second);
                });
                continue;
            }
            Value all = s.manifest.at_pointer(above);
            if (!all.object()) all = Object{};
            if (const std::string& from = found(*section, s.manifest); from != home(*section)) all.set(name, s.manifest.at_pointer(from));
            const auto out = impl_->call(impl_->write_function, c, {section->form, packed(form->second, kFormOrder), packed(all), packed(about(s, exporting), "")});
            if (out.empty()) continue;
            const Schema around = holding(name, section->schema);
            Value now = unpacked(out[0], all, &around);
            if (!now.object()) throw std::runtime_error("write left no object");
            // What a table cannot hold, null, is still there where nothing took its place; but not among what is gathered.
            Value ordered = Object{};
            for (const auto& [key, v] : *all.object()) {
                const Value* const is = now.find(key);
                if (is || (v.is_null() && above != c.gather_into)) ordered.set(key, is ? *is : Value());
            }
            for (auto& [key, v] : *now.object()) ordered.set(key, std::move(v));
            put([&](Value& holder) { holder = std::move(ordered); });
        } catch (const std::exception& e) {
            impl_->say(*section, "write; its data is kept as loaded", e);
            failed.push_back(section);
        }
    }
    for (const std::string& pointer : holders) {
        if (pointer.empty()) continue;
        if (Value* holder = object_at(s.manifest, pointer, false); holder && pointer == c.gather_into) arrange(*holder, c.gathered);
        prune(s.manifest, pointer, before);
    }
    return failed;
}

std::string Forms::check(const AssetContainer& c, const AssetSection& section, const AssetState& s, bool exporting) {
    const auto form = s.forms.find(section.id);
    if (form == s.forms.end()) return {};
    if (section.form.empty()) {
        if (form->second.is_null()) return {};
        const std::vector<std::string> wrong = section.schema.check(form->second);
        return wrong.empty() ? std::string() : wrong.front();
    }
    try {
        return at(impl_->call(impl_->check_function, c, {section.form, packed(form->second, kFormOrder), packed(about(s, exporting), "")}), 0).as_string();
    } catch (const std::exception& e) {
        impl_->say(section, "validate", e);
        return "section '" + section.title + "' failed to validate (see the log)";
    }
}

std::optional<Forms::Edit> Forms::draw(const AssetContainer& c, const AssetSection& section, const AssetState& s, FormUi& ui, bool exporting) {
    const auto form = s.forms.find(section.id);
    if (section.form.empty()) throw std::logic_error("section " + section.id + " has no script");
    if (form == s.forms.end()) throw std::runtime_error("it could not be loaded");  // that was logged
    struct Drawing {
        FormUi*& now;
        ~Drawing() { now = nullptr; }
    } const drawing{impl_->ui};
    impl_->ui = &ui;
    try {
        const auto out = impl_->draw(c, section, {section.form, packed(form->second, kFormOrder), packed(about(s, exporting), "")});
        if (out.empty()) return std::nullopt;
        return Edit{unpacked(at(out, 1)), out[0].as_string()};
    } catch (const std::exception& e) {
        impl_->say(section, "render", e);
        throw;
    }
}

bool Forms::tells(std::string_view file_type, std::string_view what) const { return impl_->told.contains(std::pair(std::string(file_type), std::string(what))); }

std::vector<Value> Forms::tell(const AssetContainer& c, std::string_view what, const std::vector<Value>& arguments, const AssetState& s, bool exporting) {
    if (!tells(c.id, what)) return {};
    std::vector<Value> all{Value(c.id), Value(what), packed(about(s, exporting), "")};
    for (const Value& v : arguments) all.push_back(packed(with_marked_nulls(v)));
    try {
        std::vector<Value> out = impl_->call(impl_->tell_function, c, all);
        for (Value& v : out) v = without_marked_nulls(unpacked(std::move(v)));
        return out;
    } catch (const std::exception& e) {
        const std::string why = without_trace(e.what());
        if (why.contains(".lua:")) log_error("The scripts for {} failed to {}: {}", c.id, what, e.what());  // that is none it meant
        throw std::runtime_error(why);
    }
}

}  // namespace mason::editor::asset
