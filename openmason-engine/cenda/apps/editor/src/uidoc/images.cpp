#include "uidoc/images.hpp"

#include "json.hpp"
#include "uidoc/document_commands.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

using Kind = ui::DependencyKind;
constexpr int kDepth = 8;
constexpr std::string_view kSkipped[] = {"target", "build", "node_modules", "out"};

bool is_picture(Kind k) { return k == Kind::kTexture || k == Kind::kImage; }

void collect(const ProjectContext& project, const fs::path& folder, std::vector<ProjectImage>& out, int depth) {
    if (depth < 0) return;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& p = it->path();
        const std::string name = to_utf8(p.filename());
        std::error_code ignored;
        if (fs::is_directory(p, ignored)) {
            if (!name.starts_with('.') && std::ranges::find(kSkipped, name) == std::end(kSkipped)) collect(project, p, out, depth - 1);
        } else if (const auto kind = image_kind(name, project.game().textures)) {
            out.push_back({p, project.relative(p), *kind, image_id(project, p, *kind)});
        }
    }
}

// One part of a path as a part of an id. A run of dots at either end is one '_'.
std::string clean(std::string_view part) {
    std::string out;
    for (const char c : part) {
        if ((static_cast<unsigned char>(c) & 0xC0U) == 0x80U) continue;  // one '_' for a character, not for each of its bytes
        out += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' ? c : '_';
    }
    if (out.starts_with('.')) out.replace(0, std::min(out.find_first_not_of('.'), out.size()), "_");
    if (out.ends_with('.')) out.replace(out.find_last_not_of('.') + 1, std::string::npos, "_");
    return out;
}

std::optional<fs::path> locate_texture(const ProjectContext& project, const std::string& id) {
    const auto p = project.project();
    if (!p) return std::nullopt;
    for (const Kind kind : {Kind::kTexture, Kind::kImage}) {
        for (const std::string& candidate : p->candidates(id, kind)) {
            fs::path file = project.root() / from_utf8(candidate);
            std::error_code ec;
            if (fs::is_regular_file(file, ec)) return file;
        }
    }
    for (const ProjectImage& i : project_images(project)) {
        if (i.id == id && i.kind != Kind::kSprites) return i.path;
    }
    return std::nullopt;
}

author::Dependency sheet_row(const ProjectContext& project, const std::string& id, const fs::path& file, const std::string& texture) {
    author::Dependency row = project.shared_row(id, Kind::kSprites, file);
    row.requires_ids = {texture};
    return row;
}

}  // namespace

std::vector<ImageChoice> image_choices(const author::Archive& doc, const author::Sources& sources) {
    std::vector<ImageChoice> out;
    for (const author::Dependency& row : doc.dependencies.rows) {
        if (is_picture(row.kind)) out.push_back({row.id, "Textures", row.id, row.kind, false});
    }
    const author::Resolver resolver(doc, sources);
    for (const author::Dependency& row : doc.dependencies.rows) {
        const auto sheet = row.kind == Kind::kSprites ? find_sheet(resolver, row.id) : std::nullopt;
        if (!sheet) continue;
        const auto add = [&](const std::string& name, bool skin) { out.push_back({author::SpriteRef{row.id, name}.text(), row.id, name, Kind::kSprites, skin}); };
        for (const author::SheetSprite& s : sheet->sprites) add(s.name, false);
        for (const author::SheetSkin& s : sheet->skins) add(s.name, true);
    }
    return out;
}

std::optional<author::SpriteSheet> find_sheet(const author::Resolver& resolver, const std::string& sheet) {
    ui::Findings ignored, d;
    const auto asset = resolver.resolve_one(sheet, ignored);
    if (!asset) return std::nullopt;
    auto out = author::read_sprites(asset->bytes.text(), sheet, d);
    return d.has_errors() ? std::nullopt : std::move(out);
}

std::vector<ProjectImage> project_images(const ProjectContext& project) {
    std::vector<ProjectImage> out;
    if (const fs::path root = project.root(); !root.empty()) collect(project, root, out, kDepth);
    std::ranges::sort(out, {}, &ProjectImage::relative);
    return out;
}

std::optional<Kind> image_kind(std::string_view file_name, const Containers& known) {
    const std::string name = lower(file_name);
    if (name.ends_with(".sprites.json")) return Kind::kSprites;
    if (name.ends_with(".omt") || container_of(name, known) != nullptr) return Kind::kTexture;
    return name.ends_with(".png") ? std::optional(Kind::kImage) : std::nullopt;
}

std::string image_id(const ProjectContext& project, const fs::path& file, Kind kind) {
    const author::AssetNames names{extensions_of(project.game().textures)};
    if (const fs::path ui = project.ui_folder(); !ui.empty()) {
        if (std::string id = convention_id(ui, file, names); author::is_logical_id(id)) return id;
    }
    std::string path = lower(project.relative(file));
    if (path.empty()) path = lower(to_utf8(file.filename()));
    for (const std::string& extension : names.extensions(kind)) {
        if (!path.ends_with(extension)) continue;
        path.resize(path.size() - extension.size());
        break;
    }
    std::string id;
    for (std::size_t from = 0; from <= path.size();) {
        const std::size_t end = std::min(path.find('/', from), path.size());
        const std::string part = clean(std::string_view(path).substr(from, end - from));
        if (!part.empty()) id += (id.empty() ? "" : "/") + part;
        from = end + 1;
    }
    return "project:" + (id.empty() ? "image" : id);
}

// --- Steps -------------------------------------------------------------------------------------------------

Command add_image(const ProjectContext& project, const ProjectImage& file) { return ensure_dependency(project.shared_row(file.id, file.kind, file.path)); }

Command add_sheet(const ProjectContext& project, const ProjectImage& sheet) {
    const std::string texture = read_sheet(sheet.path).texture;
    std::vector<Command> steps;
    if (const auto file = locate_texture(project, texture)) {
        const Kind kind = image_kind(to_utf8(file->filename()), project.game().textures).value_or(Kind::kTexture);
        steps.push_back(ensure_dependency(project.shared_row(texture, kind, *file)));
    }
    steps.push_back(ensure_dependency(sheet_row(project, sheet.id, sheet.path, texture)));
    steps.push_back({"Check texture", [texture, relative = sheet.relative](Edit& e) {
                         if (e.doc.dependencies.find(texture) != nullptr) return;
                         throw Refused("Sprite sheet " + relative + " draws from '" + texture + "', which is neither listed by this document nor found in the project");
                     }});
    return compound("Add sprite sheet " + sheet.id, std::move(steps));
}

author::SpriteSheet read_sheet(const fs::path& file) {
    const std::string name = to_utf8(file.filename());
    const auto content = read_file(file);
    if (!content) throw std::runtime_error(to_utf8(file) + " cannot be read");
    ui::Findings d;
    auto sheet = author::read_sprites(*content, name, d);
    if (!sheet) d.error("MALFORMED_JSON", name, "", "Not a sprite sheet");
    if (d.has_errors()) throw std::runtime_error(reason(ui::FormatError("Sprite sheet " + name, d)));
    return std::move(*sheet);
}

Command new_sheet(const author::Archive& doc, const ProjectContext& project, const std::string& texture) {
    const auto p = project.project();
    if (!p) throw Refused("Open a project to create sprite sheets");
    const author::Dependency* row = doc.dependencies.find(texture);
    if (row == nullptr || !is_picture(row->kind)) throw Refused("'" + texture + "' is not a texture of this document");
    ui::Findings ignored;
    const author::Sources sources = project.sources();
    const auto asset = author::Resolver(doc, sources).resolve_one(texture, ignored);
    const auto size = asset ? author::texture_size(asset->bytes.text(), texture_sizes(project.game().textures)) : std::nullopt;
    if (!size) throw Refused("Texture '" + texture + "' does not resolve to a readable texture");

    const std::string id = texture + "_sprites";
    const fs::path file = project.root() / from_utf8(p->convention_path(id, Kind::kSprites, ""));
    if (!fs::is_regular_file(file)) {
        author::SpriteSheet sheet;
        sheet.texture = texture;
        sheet.width = size->width;
        sheet.height = size->height;
        author::write_file(file, author::write_json(author::write_sprites(sheet)));
    }
    return ensure_dependency(sheet_row(project, id, file, texture));
}

Command save_sheet(const std::string& sheet, const author::SpriteSheet& content, const ProjectContext& project) {
    const std::string label = "Edit sprite sheet " + sheet;
    return {label, [label, sheet, next = author::Bytes(author::write_json(author::write_sprites(content))), &project](Edit& e) {
                const author::Dependency* row = e.doc.dependencies.find(sheet);
                if (row == nullptr || row->kind != Kind::kSprites) throw Refused("'" + sheet + "' is not a sprite sheet of this document");
                author::AssetEdit edit{label, e.doc, e.doc, {}, {}};
                if (row->embedded()) {
                    edit.after.assets.insert_or_assign(row->entry.value_or(""), next);
                } else {
                    ui::Findings ignored;
                    const author::Sources sources = project.sources();
                    const auto asset = author::Resolver(e.doc, sources).resolve_one(sheet, ignored);
                    if (!asset || asset->origin != ui::AssetOrigin::kProject) {
                        throw Refused("Sprite sheet '" + sheet + "' is not a project file" + (asset ? " (it comes from " + asset->text() + ")" : "") + "; embed it to edit it here");
                    }
                    edit.writes.push_back({asset->location, asset->bytes, next});
                }
                for (author::Dependency& r : edit.after.dependencies.rows) {
                    if (r.id != sheet) continue;
                    r.sha256 = next.sha256();
                    r.size = static_cast<std::int64_t>(next.size());
                }
                e.apply(std::move(edit));
            }};
}

// --- "Edit texture" ----------------------------------------------------------------------------------------

EditableTexture editable_texture(const author::Archive& doc, const std::string& ref, const ProjectContext& project) {
    if (ref.find_first_not_of(" \t\r\n") == std::string::npos || ref == "none") return {"", {}, false, "No texture selected"};
    const author::Sources sources = project.sources();
    const author::Resolver resolver(doc, sources);
    std::string id = ref;
    if (const auto sprite = author::parse_sprite_ref(ref)) {
        const auto sheet = find_sheet(resolver, sprite->sheet);
        const author::SpriteBinding b =
            author::sprite_binding(sprite->sheet, sheet ? &sheet->texture : nullptr, [&](const std::string& row) { return doc.dependencies.find(row); });
        if (b.texture.empty()) return {"", {}, false, b.problem};
        id = b.texture;
    }
    const auto none = [&](const std::string& why) { return EditableTexture{id, {}, false, "'" + id + "' " + why}; };
    const author::Dependency* row = doc.dependencies.find(id);
    if (row == nullptr || !is_picture(row->kind)) return none("is not a texture of this document");
    if (row->embedded()) return none("is an embedded snapshot; extract it to the project (UI Assets) to edit the shared texture");
    ui::Findings ignored;
    const auto asset = resolver.resolve_one(id, ignored);
    if (!asset) return none("does not resolve");
    if (asset->origin != ui::AssetOrigin::kProject || project.root().empty()) return none("comes from " + asset->text() + ", not from this project");
    const fs::path file = project.root() / from_utf8(asset->location);
    if (lower(asset->location).ends_with(".png")) return none("is a flat PNG; the Texture Editor edits OMT textures (import the PNG into one to keep layers)");
    return {id, file, container_of(asset->location, project.game().textures) != nullptr, {}};
}

}  // namespace mason::editor::uidoc
