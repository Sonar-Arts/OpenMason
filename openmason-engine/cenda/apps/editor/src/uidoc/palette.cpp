#include "uidoc/palette.hpp"

#include "core/files.hpp"
#include "uidoc/document_commands.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

std::vector<PaletteItem> widgets(const std::vector<std::string>& types) {
    std::vector<PaletteItem> out;
    for (const std::string& t : types) {
        if (const Widget* const w = find_widget(t)) out.push_back({"widget:" + t, t, t, w->description, std::string(author::widget_feature(t))});
    }
    return out;
}

// What a game's widget is called in a document: by its old bare name when it has one, which needs no row in the manifest.
std::string type_in_documents(const std::string& type) {
    for (const auto& [bare, full] : widget_aliases()) {
        if (full == type) return bare;
    }
    return type;
}

std::vector<PaletteItem> game_widgets() {
    std::vector<std::string> types;
    for (const Widget& w : all_widgets()) {
        if (w.type.contains(':')) types.push_back(type_in_documents(w.type));
    }
    types.insert(types.end(), {"DrawProvider", "Canvas"});
    return widgets(types);
}

// "demo:ui/components/menu_button" -> "Menu Button"
std::string spoken(std::string_view id) {
    std::string out;
    bool begins = true;
    for (const char c : id.substr(id.rfind('/') + 1)) {
        if (c == '_' || c == '-') {
            begins = true;
            continue;
        }
        if (begins && !out.empty()) out += ' ';
        out += begins && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
        begins = false;
    }
    return out;
}

std::vector<PaletteItem> components(const UiDocument* doc, ProjectContext& project) {
    std::vector<PaletteItem> out;
    if (doc != nullptr) {
        for (const author::Dependency& d : doc->archive().dependencies.rows) {
            if (d.kind != ui::DependencyKind::kComponent) continue;
            out.push_back({"component:" + d.id, std::string(kInstance), spoken(d.id), d.id + (d.embedded() ? " (embedded)" : " (shared)"), ""});
        }
    }
    for (const ProjectContext::Entry& e : project.components()) {
        const std::string payload = "component:" + e.document_id;
        if (e.document_id.empty() || (doc != nullptr && e.document_id == doc->id()) || std::ranges::contains(out, payload, &PaletteItem::payload)) continue;
        out.push_back({payload, std::string(kInstance), e.label(), e.document_id + " (project: " + e.relative + ")", ""});
    }
    return out;
}

}  // namespace

std::vector<PaletteSection> palette(const UiDocument* doc, ProjectContext& project) {
    return {{"Layout", widgets({"Box", "ScrollView", "ListView"})},
            {"Common", widgets({"Label", "Button", "Image", "TextField"})},
            {"Game", game_widgets()},
            {"Components", components(doc, project)}};
}

bool matches(const PaletteItem& item, std::string_view query) { return query.empty() || lower(item.label).contains(query) || lower(item.description).contains(query); }

Command place_palette_item(const std::string& payload, ProjectContext& project, const Place& at) {
    constexpr std::string_view kWidget = "widget:", kComponent = "component:";
    if (payload.starts_with(kWidget)) return create_node(payload.substr(kWidget.size()), at);
    const std::string id = payload.substr(kComponent.size());
    try {
        return add_instance(id, project.component_rows(id), at);
    } catch (const std::exception& e) {
        return {"Add component", [why = "Cannot add " + id + ": " + e.what()](Edit&) { throw Refused(why); }};
    }
}

}  // namespace mason::editor::uidoc
