#include "uidoc/document_commands.hpp"

#include "style.hpp"
#include "uidoc/widgets.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

// The first with that name, or the end.
template <typename List>
auto named(List& list, std::string_view name) {
    return std::ranges::find_if(list, [&](const auto& x) { return x.name == name; });
}

// In place of the one with its name, whose fields from a newer version it keeps; else last.
template <typename T>
void define(std::vector<T>& list, T next) {
    if (const auto at = named(list, next.name); at != list.end()) {
        next.unknown = std::move(at->unknown);
        *at = std::move(next);
    } else {
        list.push_back(std::move(next));
    }
}

ui::Component& require_component(Edit& e) {
    const author::Manifest& m = e.doc.manifest;
    if (!m.is_component) throw Refused("Only a component document has parameters, events and slots; '" + m.document_id + "' is a screen");
    if (!e.doc.document.component) e.doc.document.component.emplace();
    return *e.doc.document.component;
}

void require_local_name(const std::string& name, const std::string& what) {
    if (!author::is_local_id(name)) throw Refused("'" + name + "' is not a valid " + what + " name (letter or _, then letters, digits, _ -; at most 64)");
}

template <typename T>
Command remove_named(const std::string& what, const std::string& name, std::vector<T> ui::Component::*list) {
    return {"Remove " + what + " " + name, [=](Edit& e) {
                std::vector<T>& all = require_component(e).*list;
                const auto at = named(all, name);
                if (at == all.end()) throw Refused("This component has no " + what + " '" + name + "'");
                all.erase(at);
            }};
}

bool is_host_id(std::string_view id) {
    const auto fits = [](std::string_view s, std::string_view more) {
        return !s.empty() && std::ranges::all_of(s, [&](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || more.contains(c); });
    };
    const std::size_t colon = id.find(':');
    return colon != std::string_view::npos && fits(id.substr(0, colon), "_.-") && fits(id.substr(colon + 1), "_./-");
}

std::string text(int n) { return std::to_string(n); }

}  // namespace

Command set_display_name(const std::string& name) {
    return {"Rename document", [=](Edit& e) { e.doc.manifest.display_name = name; }, "displayName"};
}

// --- The contract of a component -------------------------------------------------------------------------------

Command set_component_param(const std::string& name, ui::ValueType type, const std::optional<ui::Value>& default_value, int index) {
    return {"Set parameter " + name, [=](Edit& e) {
                std::vector<ui::Param>& all = require_component(e).params;
                require_local_name(name, "parameter");
                if (default_value && !ui::accepts(type, *default_value)) {
                    throw Refused("The default of parameter '" + name + "' is not a " + std::string(ui::word(type)));
                }
                ui::Param next{name, type, default_value ? std::optional(ui::canonical(*default_value)) : std::nullopt};
                auto to = all.end();
                if (const auto at = named(all, name); at != all.end()) {
                    next.unknown = at->unknown;
                    to = all.erase(at);
                }
                if (index >= 0) to = all.begin() + std::min(index, static_cast<int>(all.size()));
                all.insert(to, std::move(next));
            }, "componentParam:" + name};
}

Command remove_component_param(const std::string& name) { return remove_named("parameter", name, &ui::Component::params); }

Command set_component_event(const std::string& name, const std::vector<ui::Param>& args) {
    return {"Set event " + name, [=](Edit& e) {
                ui::Component& c = require_component(e);
                require_local_name(name, "event");
                Names seen;
                for (const ui::Param& a : args) {
                    require_local_name(a.name, "event argument");
                    if (!seen.insert(a.name).second) throw Refused("Event '" + name + "' lists argument '" + a.name + "' twice");
                }
                define(c.signals, ui::SignalDef{name, args});
            }};
}

Command remove_component_event(const std::string& name) { return remove_named("event", name, &ui::Component::signals); }

Command set_component_slot(const std::string& name, const std::string& host) {
    return {"Set slot " + name, [=](Edit& e) {
                ui::Component& c = require_component(e);
                require_local_name(name, "slot");
                if (find(*e.root(), host) == nullptr) {
                    throw Refused("Slot '" + name + "' needs an element of this component as its host; there is no '" + host + "'");
                }
                define(c.slots, ui::Slot{name, host});
            }};
}

Command remove_component_slot(const std::string& name) { return remove_named("slot", name, &ui::Component::slots); }

Command set_host_requirement(bool provider, const std::string& id, std::optional<int> version, bool optional) {
    const std::string what = provider ? "provider" : "host API";
    return {(version ? "Declare " : "Remove ") + what + " " + id, [=](Edit& e) {
                if (!is_host_id(id)) throw Refused("'" + id + "' is not a host contract id (namespace:name, lowercase)");
                if (version && *version < 1) throw Refused(what + " version must be 1 or more, not " + text(*version));
                std::vector<author::HostRequirement>& list = provider ? e.doc.manifest.providers : e.doc.manifest.host_apis;
                const std::size_t had = std::erase_if(list, [&](const author::HostRequirement& h) { return h.id == id; });
                if (!version && had == 0) throw Refused("The document declares no " + what + " " + id);
                if (version) list.insert(std::ranges::upper_bound(list, id, {}, &author::HostRequirement::id), {id, *version, optional});
            }, "host:" + what + ":" + id};
}

// --- Style sheets ----------------------------------------------------------------------------------------------

namespace {

void attach(Edit& e, const std::string& id, bool on) {
    std::vector<std::string>& sheets = e.doc.document.style_sheets;
    if (const auto at = std::ranges::find(sheets, id); at != sheets.end()) sheets.erase(at);
    if (on) sheets.push_back(id);
}

Command edit_sheet(const std::string& sheet, std::string label, std::string merge, std::function<void(ui::Sheet&)> what) {
    return {std::move(label), [sheet, what = std::move(what)](Edit& e) {
                const auto at = e.doc.styles.find(sheet);
                if (at == e.doc.styles.end()) throw Refused("Style sheet '" + sheet + "' is not part of this document (shared sheets are edited in their own file)");
                what(at->second);
            }, std::move(merge)};
}

void require_selector(const ui::Sheet& s, const std::string& selector) {
    const std::string problem = ui::selector_problem(selector, {s.custom_states.begin(), s.custom_states.end()});
    if (!problem.empty()) throw Refused("Selector: " + problem);
}

ui::Rule& require_rule(ui::Sheet& s, int index) {
    if (index < 0 || index >= static_cast<int>(s.rules.size())) throw Refused("No rule #" + text(index));
    return s.rules[static_cast<std::size_t>(index)];
}

template <typename T>
void move_item(std::vector<T>& list, int from, int to) {
    T item = std::move(list[static_cast<std::size_t>(from)]);
    list.erase(list.begin() + from);
    list.insert(list.begin() + to, std::move(item));
}

int moved_index(int index, int delta, std::size_t size) { return std::max(0, std::min(static_cast<int>(size) - 1, index + delta)); }

ui::ValueMap canonical(ui::ValueMap map) {
    for (auto& [key, value] : map) value = ui::canonical(value);
    return map;
}

}  // namespace

Command add_style_sheet(const std::string& id) {
    return {"Add style sheet " + id, [=](Edit& e) {
                if (!author::is_part_id(id)) throw Refused("'" + id + "' is not a valid sheet id (lowercase, digits, _ - /)");
                if (e.doc.styles.contains(id)) throw Refused("A sheet named '" + id + "' already exists");
                ui::Sheet sheet;
                sheet.id = id;
                e.doc.styles.emplace(id, std::move(sheet));
                attach(e, id, true);
            }};
}

Command attach_style_sheet(const std::string& id, bool on) {
    return {(on ? "Attach " : "Detach ") + id, [=](Edit& e) { attach(e, id, on); }};
}

Command move_style_sheet(const std::string& id, int delta) {
    return {"Reorder style sheets", [=](Edit& e) {
                std::vector<std::string>& sheets = e.doc.document.style_sheets;
                const auto at = std::ranges::find(sheets, id);
                if (at == sheets.end()) return;
                const int from = static_cast<int>(at - sheets.begin());
                move_item(sheets, from, moved_index(from, delta, sheets.size()));
            }};
}

Command add_rule(const std::string& sheet, const std::string& selector, const ui::ValueMap& style) {
    return edit_sheet(sheet, "Add rule " + selector, "", [=](ui::Sheet& s) {
        require_selector(s, selector);
        s.rules.push_back({selector, canonical(style), {}});
    });
}

Command remove_rule(const std::string& sheet, int index) {
    return edit_sheet(sheet, "Delete rule", "", [=](ui::Sheet& s) {
        require_rule(s, index);
        s.rules.erase(s.rules.begin() + index);
    });
}

Command move_rule(const std::string& sheet, int index, int delta) {
    return edit_sheet(sheet, "Reorder rules", "", [=](ui::Sheet& s) {
        require_rule(s, index);
        move_item(s.rules, index, moved_index(index, delta, s.rules.size()));
    });
}

Command set_rule_selector(const std::string& sheet, int index, const std::string& selector) {
    return edit_sheet(sheet, "Edit selector", "", [=](ui::Sheet& s) {
        require_selector(s, selector);
        require_rule(s, index).selector = selector;
    });
}

Command set_rule_declaration(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Value>& value) {
    return edit_sheet(sheet, (value ? "Set " : "Remove ") + property, "rule:" + sheet + ":" + text(index) + ":" + property,
                      [=](ui::Sheet& s) { put(require_rule(s, index).style, property, value); });
}

Command set_rule_transition(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Transition>& transition) {
    return edit_sheet(sheet, (transition ? "Set " : "Remove ") + property + " transition", "transition:" + sheet + ":" + text(index) + ":" + property, [=](ui::Sheet& s) {
        const std::string curve = transition ? ui::bezier_problem(transition->easing) : "";
        if (transition && (!(transition->duration >= 0) || !(transition->delay >= 0) || !curve.empty())) {
            throw Refused("A transition needs a duration and delay of 0 s or more" + (curve.empty() ? "" : " and " + curve));
        }
        std::vector<ui::Transition>& all = require_rule(s, index).transitions;
        std::erase_if(all, [&](const ui::Transition& t) { return t.property == property; });
        if (transition) all.insert(std::ranges::upper_bound(all, transition->property, {}, &ui::Transition::property), *transition);
    });
}

Command set_variable(const std::string& sheet, const std::string& name, const std::optional<ui::Value>& value) {
    return edit_sheet(sheet, (value ? "Set " : "Remove ") + name, "var:" + sheet + ":" + name, [=](ui::Sheet& s) { put(s.variables, name, value); });
}

// --- Scripts and graphs ----------------------------------------------------------------------------------------

Command set_code_behind(const std::string& module) {
    return {module.empty() ? "Remove code-behind" : "Set code-behind " + module, [=](Edit& e) { e.doc.document.code_behind = module; }};
}

Command set_script(const std::string& id, const std::string& source) {
    return {"Edit script " + id, [=](Edit& e) {
                if (!author::is_part_id(id)) throw Refused("'" + id + "' is not a valid script id");
                e.doc.scripts.insert_or_assign(id, source);
            }, "script:" + id};
}

Command create_code_behind(const std::string& id, const std::string& source) {
    return compound("Add code-behind " + id, {set_script(id, source), set_code_behind(id)});
}

namespace {

ui::Value comparable(const author::Graph& g) { return author::write_graph(g, ui::Form::kFull); }
const std::string& comparable(const std::string& source) { return source; }

template <typename T>
bool same_part(const T* a, const T* b) { return a == nullptr || b == nullptr ? a == b : comparable(*a) == comparable(*b); }

// What `ours` changed since `base`, put into `theirs`. Those both changed differently are noted in `conflicts` and taken from ours.
template <typename T>
author::Parts<T> merged(const author::Parts<T>& base, const author::Parts<T>& theirs, const author::Parts<T>& ours, std::vector<std::string>* conflicts) {
    const auto part = [](const author::Parts<T>& parts, const std::string& id) {
        const auto at = parts.find(id);
        return at == parts.end() ? nullptr : &at->second;
    };
    author::Parts<T> out = theirs;
    const auto take = [&](const std::string& id) {
        const T *before = part(base, id), *mine = part(ours, id), *now = part(theirs, id);
        if (same_part(before, mine)) return;
        if (conflicts != nullptr && !same_part(before, now) && !same_part(mine, now)) conflicts->push_back(id);
        if (mine == nullptr) out.erase(id);
        else out.insert_or_assign(id, *mine);
    };
    for (const auto& [id, p] : base) take(id);
    for (const auto& [id, p] : ours) {
        if (!base.contains(id)) take(id);
    }
    return out;
}

bool is_graph_layout(const std::string& entry) { return entry.starts_with("editor/graphs/"); }

}  // namespace

Command replace_graphs(const author::Archive& edited, ArchivePtr base) {
    return {"Edit behavior graphs", [edited = std::make_shared<const author::Archive>(edited), base = std::move(base)](Edit& e) {
                author::Archive& d = e.doc;
                const std::string &ours = edited->document.code_behind, &theirs = d.document.code_behind;
                std::vector<std::string> conflicts;
                if (base == nullptr) {
                    d.graphs = edited->graphs;
                    for (const auto& [id, source] : edited->scripts) d.scripts.insert_or_assign(id, source);
                    if (!ours.empty()) d.document.code_behind = ours;
                } else {
                    const std::string& before = base->document.code_behind;
                    d.graphs = merged(base->graphs, d.graphs, edited->graphs, nullptr);
                    d.scripts = merged(base->scripts, d.scripts, edited->scripts, &conflicts);
                    if (ours != before && theirs != before && ours != theirs) conflicts.push_back("code-behind");
                    if (ours != before) d.document.code_behind = ours;
                }
                if (!conflicts.empty()) {
                    throw Refused("Not saved: " + joined(conflicts, ", ") + " changed both here and in the document since the graph editor opened it; apply or undo the other change, "
                                  "then save again (the graph edits are kept)");
                }
                std::erase_if(d.editor, [](const auto& entry) { return is_graph_layout(entry.first); });
                for (const auto& [entry, bytes] : edited->editor) {
                    if (is_graph_layout(entry)) d.editor.insert_or_assign(entry, bytes);
                }
            }};
}

Command put_clip(const ui::Clip& clip) {
    return {"Edit animation " + clip.id, [=](Edit& e) { e.doc.animations.insert_or_assign(clip.id, clip); }, "clip:" + clip.id};
}

// --- Dependencies ----------------------------------------------------------------------------------------------

void ensure(Edit& e, const author::Dependency& row, const author::Bytes* embedded) {
    std::vector<author::Dependency>& rows = e.doc.dependencies.rows;
    if (e.doc.dependencies.find(row.id) != nullptr) return;
    rows.insert(std::ranges::upper_bound(rows, row.id, {}, &author::Dependency::id), row);
    if (embedded != nullptr && row.entry) e.doc.assets.emplace(*row.entry, *embedded);
}

Command ensure_dependency(const author::Dependency& row) {
    return {"Add dependency " + row.id, [=](Edit& e) { ensure(e, row); }};
}

Command add_instance(const std::string& component, const std::vector<author::Dependency>& rows, const Place& at) {
    return {"Add " + sanitized(component), [=](Edit& e) {
                for (const author::Dependency& row : rows) ensure(e, row);
                if (e.doc.dependencies.find(component) == nullptr) throw Refused("Component " + component + " is not a dependency of this document");
                require_container(e.require(at.parent), at.slot);
                const Keys taken = ids(*e.root());
                auto node = std::make_shared<ui::Node>(*make_node(fresh_id(sanitized(component), {taken.begin(), taken.end()}), std::string(kInstance)));
                node->instance = ui::ComponentUse{component, {}, {}, {}};
                e.set_root(insert(e.root(), at, node));
                e.selection = {node->id};
            }};
}

Command asset_edit(author::AssetEdit edit) {
    std::string label = edit.label;
    return {std::move(label), [edit = std::make_shared<const author::AssetEdit>(std::move(edit))](Edit& e) {
                if (!same(edit->before, e.doc)) throw Refused(edit->label + " was planned against an older version of the document");
                e.apply(*edit);
            }};
}

}  // namespace mason::editor::uidoc
