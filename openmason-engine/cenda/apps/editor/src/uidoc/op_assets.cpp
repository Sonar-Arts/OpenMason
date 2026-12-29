#include "uidoc/op_assets.hpp"

#include "json.hpp"
#include "uidoc/animation_commands.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/images.hpp"
#include "uidoc/op_json.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <array>

namespace mason::editor::uidoc {

namespace {

std::string kinds() {
    std::string out;
    for (const std::string_view k : ui::Words<ui::DependencyKind>::names) out.append(out.empty() ? "" : ", ").append(k);
    return out;
}

void require_id(const std::string& id) {
    if (!author::is_logical_id(id)) throw Refused("'" + id + "' is not a dependency id (namespace:path, lowercase)");
}

const author::Dependency& row_of(const OpScope& s, const std::string& id) {
    const author::Dependencies& table = s.edit.doc.dependencies;
    if (const author::Dependency* row = table.find(id)) return *row;
    Keys all;
    for (const author::Dependency& r : table.rows) all.push_back(r.id);
    throw Refused("'" + id + "' is not a dependency of this document; rows: " + ui::bracketed(all));
}

bool lies_in(const fs::path& file, const fs::path& folder) {
    const auto [in_folder, in_file] = std::mismatch(folder.begin(), folder.end(), file.begin(), file.end());
    return in_folder == folder.end();
}

// A file of the project by its path there. Nothing leads out of it, symbolic links included.
fs::path project_file(const ProjectContext* project, const std::string& relative) {
    if (project == nullptr || project->root().empty()) throw Refused("A path needs an open project (or add the asset by id + kind)");
    fs::path root = fs::absolute(project->root()).lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    const fs::path file = (root / author::path_from(relative)).lexically_normal();
    bool inside = false;
    try {
        inside = lies_in(file, root) && (!fs::exists(file) || lies_in(fs::canonical(file), fs::canonical(root)));
    } catch (const fs::filesystem_error& e) {
        throw Refused("Cannot read " + relative + ": " + e.what());
    }
    if (!inside) throw Refused("'" + relative + "' is outside the project");
    if (!fs::is_regular_file(file)) throw Refused("No project file '" + relative + "' (paths are project-relative, e.g. UI/mygame/ui/textures/panel.omt)");
    return file;
}

// The row of an asset that the project or the game has.
author::Dependency shared(const ProjectContext* project, const std::string& id, ui::DependencyKind kind) {
    for (const author::AssetSource& source : project == nullptr ? author::Sources() : project->sources()) {
        try {
            const std::optional<author::Found> found = source.find(id, kind, "");
            if (!found) continue;
            author::Dependency row;
            row.id = id;
            row.kind = kind;
            row.sha256 = found->sha256.empty() ? found->bytes.sha256() : found->sha256;
            row.size = static_cast<std::int64_t>(found->bytes.size());
            if (source.origin == ui::AssetOrigin::kProject) row.source_hint = found->location;
            return row;
        } catch (const author::IoFailure& e) {
            throw Refused("Cannot read " + id + " from " + source.name + ": " + e.what());
        }
    }
    throw Refused("No " + std::string(ui::word(kind)) + " '" + id + "' in the project or the game's packaged assets (add a project file with path instead)");
}

author::Dependency with_options(author::Dependency row, const Value& o) {
    const auto optional_text = [&](std::string_view field) { return given(o, field) ? std::optional(text(o, field)) : std::nullopt; };
    if (o.find("optional") != nullptr) row.optional = o["optional"].as_bool(false);
    if (o.find("fallback") != nullptr) row.fallback = optional_text("fallback");
    if (o.find("requires") != nullptr) row.requires_ids = ui::sorted_unique(texts(o, "requires"));
    if (o.find("license") != nullptr) row.license = optional_text("license");
    if (row.fallback) require_id(*row.fallback);
    for (const std::string& id : row.requires_ids) require_id(id);
    return row;
}

void replace_row(OpScope& s, author::Dependency row) {
    const auto at = std::ranges::find(s.edit.doc.dependencies.rows, row.id, &author::Dependency::id);
    *at = std::move(row);
}

const ProjectContext& project_of(const OpScope& s) {
    if (s.sources.project == nullptr) throw Refused("This op needs the project's asset sources (an open UI editor)");
    return *s.sources.project;
}

author::Project writable_project(const OpScope& s) {
    std::optional<author::Project> project = s.sources.project == nullptr ? std::nullopt : s.sources.project->project();
    if (!project) throw Refused("This op writes into the project: open a project first");
    return *std::move(project);
}

// Works an edit of the assets out and runs it as a part of the batch.
void edit_assets(OpScope& s, const std::function<author::AssetEdit()>& plan) {
    std::optional<author::AssetEdit> edit;
    try {
        edit = plan();
    } catch (const ui::FormatError& e) {
        throw Refused(first_reason(e));
    }
    s.run(asset_edit(*std::move(edit)));
}

std::string first_error(const ui::Findings& findings) {
    const auto error = std::ranges::find_if(findings.list, &ui::Finding::is_error);
    if (error == findings.list.end()) return "the sheet did not parse";
    return (error->pointer.empty() ? "" : error->pointer + ": ") + error->message;
}

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : ", ") + n;
    return out;
}

// The sheet an op is about, which is made when it names a texture that has none.
std::string sheet_of(OpScope& s, const Value& o, const ProjectContext& project) {
    if (given(o, "id")) {
        const std::string id = text(o, "id");
        const author::Dependency* row = s.edit.doc.dependencies.find(id);
        if (row == nullptr || row->kind != ui::DependencyKind::kSprites) {
            throw Refused("'" + id + "' is not a sprite sheet of this document (add it with add_dependency {path}, or pass texture to create one)");
        }
        return id;
    }
    if (project.root().empty()) throw Refused("Creating a sprite sheet needs an open project");
    const std::string texture = text(o, "texture");
    try {
        s.run(new_sheet(s.edit.doc, project, texture));
    } catch (const Refused&) {
        throw;
    } catch (const std::exception& e) {
        throw Refused("Cannot create the sprite sheet of " + texture + ": " + e.what());
    }
    return texture + "_sprites";
}

}  // namespace

ui::DependencyKind dependency_kind(std::string_view word) {
    std::string lower(word);
    std::ranges::transform(lower, lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    if (const auto kind = ui::from_word<ui::DependencyKind>(lower)) return *kind;
    throw Refused("Unknown kind '" + std::string(word) + "'; kinds: " + kinds());
}

// --- Rows ---------------------------------------------------------------------------------------------------------

void add_dependency(OpScope& s, const Value& o) {
    const ProjectContext* project = s.sources.project;
    author::Dependency row;
    if (given(o, "path")) {
        const std::string path = text(o, "path");
        const fs::path file = project_file(project, path);
        const std::optional<ui::DependencyKind> kind =
            given(o, "kind") ? std::optional(dependency_kind(text(o, "kind"))) : image_kind(to_utf8(file.filename()), project->game().textures);
        if (!kind) throw Refused("Cannot tell the kind of " + path + ": pass kind (" + kinds() + ")");
        const std::string id = given(o, "id") ? text(o, "id") : image_id(*project, file, *kind);
        require_id(id);
        const bool sheet = *kind == ui::DependencyKind::kSprites;
        try {
            if (sheet) s.run(add_sheet(*project, {file, project->relative(file), *kind, id}));
            row = sheet ? row_of(s, id) : project->shared_row(id, *kind, file);
        } catch (const Refused&) {
            throw;
        } catch (const std::exception& e) {
            throw Refused("Cannot read " + std::string(sheet ? "sprite sheet " : "") + path + ": " + e.what());
        }
    } else {
        const std::string id = text(o, "id");
        require_id(id);
        if (!given(o, "kind")) throw Refused("add_dependency by id needs kind (" + kinds() + "), or pass path");
        row = shared(project, id, dependency_kind(text(o, "kind")));
    }

    const author::Dependency* listed = s.edit.doc.dependencies.find(row.id);
    if (listed != nullptr && listed->kind != row.kind) {
        throw Refused("'" + row.id + "' is already listed as a " + std::string(ui::word(listed->kind)) + " dependency");
    }
    const bool options = std::ranges::any_of(std::array{"optional", "fallback", "requires", "license"}, [&](const char* f) { return o.find(f) != nullptr; });
    if (listed == nullptr) s.run(ensure_dependency(with_options(row, o)));
    else if (options) replace_row(s, with_options(*listed, o));
    if (o["embed"].as_bool(false)) embed_dependency(s, row.id);
}

void set_dependency(OpScope& s, const Value& o) { replace_row(s, with_options(row_of(s, text(o, "id")), o)); }

void remove_dependency(OpScope& s, const Value& o) {
    author::Archive& doc = s.edit.doc;
    const author::Dependency row = row_of(s, text(o, "id"));
    if (!o["force"].as_bool(false)) {
        std::vector<std::string> users;
        if (author::referenced(doc).contains(row.id)) users.emplace_back("the document's content");
        for (const author::Dependency& other : doc.dependencies.rows) {
            if (std::ranges::find(other.requires_ids, row.id) != other.requires_ids.end()) users.push_back("row " + other.id + " (requires)");
            if (other.fallback == row.id) users.push_back("row " + other.id + " (fallback)");
        }
        if (doc.document.code_behind == row.id) users.emplace_back("the code-behind");
        if (!users.empty()) throw Refused("'" + row.id + "' is still used by " + joined(users) + " (pass force:true to remove it anyway)");
    }
    std::erase_if(doc.dependencies.rows, [&](const author::Dependency& r) { return r.id == row.id; });
    if (row.entry && std::ranges::none_of(doc.dependencies.rows, [&](const author::Dependency& r) { return r.entry == row.entry; })) doc.assets.erase(*row.entry);
}

void embed_dependency(OpScope& s, const std::string& id) {
    const ProjectContext& project = project_of(s);
    const author::Sources sources = project.sources();
    edit_assets(s, [&] { return author::embed(s.edit.doc, id, sources, {extensions_of(project.game().textures)}); });
}

void refresh_dependency(OpScope& s, const Value& o) {
    const author::Sources sources = project_of(s).sources();
    edit_assets(s, [&] { return author::refresh(s.edit.doc, text(o, "id"), sources); });
}

void extract_dependency(OpScope& s, const Value& o) {
    const author::Project project = writable_project(s);
    const std::string collision = text_or_none(o, "collision");
    const author::Collision policy = collision == "keep_project" ? author::Collision::kKeepProject : collision == "replace" ? author::Collision::kReplace : author::Collision::kFail;
    edit_assets(s, [&] { return author::extract(s.edit.doc, text(o, "id"), project, policy); });
}

void relink_dependency(OpScope& s, const Value& o) {
    const author::Project project = writable_project(s);
    project_file(s.sources.project, text(o, "path"));  // it is there, and inside the project
    edit_assets(s, [&] { return author::relink(s.edit.doc, text(o, "id"), text(o, "path"), project); });
}

// --- Sprite sheets ------------------------------------------------------------------------------------------------

void put_sprite_sheet(OpScope& s, const Value& o) {
    static const ProjectContext kNoProject([] { return fs::path(); });
    const ProjectContext& project = s.sources.project == nullptr ? kNoProject : *s.sources.project;
    const std::string id = sheet_of(s, o, project);
    const author::Sources sources = project.sources();
    const author::Resolver resolver(s.edit.doc, sources);
    const std::optional<author::SpriteSheet> now = find_sheet(resolver, id);
    if (!now) throw Refused("Sprite sheet '" + id + "' does not resolve to a readable sheet");

    // It draws from the texture its row requires, else from the one it was made for.
    const std::vector<std::string>& required = row_of(s, id).requires_ids;
    const std::string texture = required.empty() ? now->texture : required.front();
    ui::Findings unused;
    const std::optional<author::Asset> picture = resolver.resolve_one(texture, unused);
    const std::optional<author::Size> size = picture ? author::texture_size(picture->bytes.text(), texture_sizes(project.game().textures)) : std::nullopt;
    const author::Size measured = size.value_or(author::Size{now->width, now->height});

    ui::ValueMap fields;
    const ui::Value was = author::write_sprites(*now);
    for (const auto& [key, value] : *was.object()) fields.insert_or_assign(key, value);
    fields.insert_or_assign("width", given(o, "width") ? whole(o, "width") : measured.width);
    fields.insert_or_assign("height", given(o, "height") ? whole(o, "height") : measured.height);
    for (const char* list : {"sprites", "skins"}) if (o.find(list) != nullptr) fields.insert_or_assign(list, document_value(o[list]));

    ui::Findings findings;
    const std::optional<author::SpriteSheet> next = author::read_sprites(author::write_json(ui::value_of(fields)), id, findings);
    if (!next || findings.has_errors()) throw Refused("Not a sprite sheet: " + first_error(findings));
    if (size) {
        const author::SheetCheck check = author::check_sprites(*next, measured.width, measured.height, id);
        if (!check.regions.empty()) {
            throw Refused("Sprites outside the " + std::to_string(measured.width) + "x" + std::to_string(measured.height) + " texture '" + texture + "': " + joined(check.regions));
        }
        if (!check.slices.empty()) throw Refused("Slices larger than their region (left + right > w or top + bottom > h): " + joined(check.slices));
    }
    s.run(save_sheet(id, *next, project));
}

// --- Graphs and state machines ------------------------------------------------------------------------------------

namespace {

// The part of a document an op brings along, from its JSON.
template <typename Read>
auto part(const Value& json, const std::string& entry, const std::string& what, Read read) {
    ui::Findings findings;
    const ui::Value value = document_value(json);
    ui::RecordReader r(&value, entry, &findings);
    auto out = read(r);
    if (findings.has_errors()) throw Refused(what + ": " + findings.list.front().message);
    return out;
}

}  // namespace

void put_graph(OpScope& s, const Value& o) {
    const std::string id = text(o["graph"], "id");
    if (!author::is_part_id(id)) throw Refused("graph.id '" + id + "' is not a valid graph id (lowercase, digits, _ - /)");
    author::Graph graph = part(o["graph"], author::graph_entry(id), "Graph '" + id + "'", [&](ui::RecordReader& r) { return author::read_graph(r, {}, &id); });
    s.edit.doc.graphs.insert_or_assign(id, std::move(graph));
}

void remove_graph(OpScope& s, const Value& o) {
    author::Archive& doc = s.edit.doc;
    const std::string id = text(o, "id");
    const auto graph = doc.graphs.find(id);
    if (graph == doc.graphs.end()) {
        Keys all;
        for (const auto& [name, unused] : doc.graphs) all.push_back(name);
        throw Refused("No graph '" + id + "'; graphs: " + ui::bracketed(all));
    }
    doc.graphs.erase(graph);
    std::erase_if(doc.editor, [&](const auto& entry) { return entry.first.starts_with(std::string(author::kEditor) + "graphs/" + id + "."); });
}

void put_state_machine_op(OpScope& s, const Value& o) {
    const std::string id = text(o["machine"], "id");
    if (!author::is_part_id(id)) throw Refused("machine.id '" + id + "' is not a valid id (lowercase, digits, _ - /)");
    s.run(put_state_machine(
        part(o["machine"], author::state_machine_entry(id), "State machine '" + id + "'", [&](ui::RecordReader& r) { return ui::read_state_machine(r, &id); }), ""));
}

}  // namespace mason::editor::uidoc
