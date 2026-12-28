// The assets a document uses: where they are looked for, which one an id resolves to, and what in a document refers to
// them (docs/ui-program/ui-asset-resolution.md).
#pragma once

#include "archive.hpp"
#include "sbui.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

enum class AssetOrigin { kDocument, kExport, kProject, kPack, kPackaged };
template <>
struct Words<AssetOrigin> { static constexpr std::string_view names[] = {"DOCUMENT", "EXPORT", "PROJECT", "PACK", "PACKAGED"}; };

}  // namespace mason::ui

namespace mason::ui::author {

// Something is there, but cannot be read or written.
struct IoFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// --- Files ------------------------------------------------------------------------------------------------

// Replaces the file, or leaves it as it was. Throws an IoFailure.
void write_file(const std::filesystem::path& file, std::string_view bytes);
std::filesystem::path path_from(std::string_view utf8);

// Files under one folder by portable relative path. Nothing leads out of it, symbolic links included.
class ProjectFolder {
public:
    explicit ProjectFolder(const std::filesystem::path& root);

    std::optional<Bytes> read(const std::string& relative) const;  // none: no such file
    void write(const std::string& relative, const Bytes& bytes) const;
    void remove(const std::string& relative) const;

private:
    std::filesystem::path resolve(const std::string& relative) const;
    std::filesystem::path root_;
};

// The file names assets have by convention: "stonebreak:ui/panel" is stonebreak/ui/panel.omt.
struct AssetNames {
    std::vector<std::string> containers = {};  // extensions of a game's own texture files, tried before ".omt"

    std::vector<std::string> extensions(DependencyKind kind) const;  // preferred first
    std::vector<std::string> candidates(const std::string& id, DependencyKind kind) const;
    // `hint`: a path whose extension is kept; empty: none.
    std::string file(const std::string& id, DependencyKind kind, const std::string& hint) const;
};

// --- Sources ----------------------------------------------------------------------------------------------

struct Found {
    Bytes bytes;
    std::string location;     // inside the source
    std::string sha256 = {};  // from who keeps the bytes to himself and gives none; empty: that of the bytes
};

// One place shared assets are found by id.
struct AssetSource {
    std::string name;
    AssetOrigin origin = AssetOrigin::kProject;
    std::optional<std::string> pack;  // it serves only the rows that name this pack; none: only those that name none
    // `hint` (empty: none) is a path in a project. Throws an IoFailure.
    std::function<std::optional<Found>(const std::string& id, DependencyKind kind, const std::string& hint)> find;
};
using Sources = std::vector<AssetSource>;  // the first that has an asset owns it

// What a game ships: read(path) is asked for `prefix` + the names of the convention.
using ReadFile = std::function<std::optional<Bytes>(const std::string& path)>;
AssetSource mounted_source(const std::optional<std::string>& pack, std::string prefix, AssetNames names, ReadFile read);

// The files of a project: where a row's hint says, else by convention below `folder_of_ui` ("UI/").
struct Project {
    ProjectFolder folder;
    std::string folder_of_ui;
    AssetNames names = {};

    AssetSource source() const;  // refers to this project
    std::optional<Found> find(const std::string& id, DependencyKind kind, const std::string& hint) const;
    std::vector<std::string> candidates(const std::string& id, DependencyKind kind) const;
    std::string convention_path(const std::string& id, DependencyKind kind, const std::string& hint) const;
    // Where a new file goes. The hint of an imported document is somebody else's path: it counts only below folder_of_ui.
    std::string placement(const std::string& id, DependencyKind kind, const std::string& hint, bool imported) const;
};

// --- Resolution -------------------------------------------------------------------------------------------

struct Asset {
    std::string id;  // a fallback's own
    DependencyKind kind = DependencyKind::kImage;
    Bytes bytes;
    std::string sha256;
    AssetOrigin origin = AssetOrigin::kDocument;
    std::string source, location;

    std::string text() const { return source + ":" + location; }  // "project:textures/panel.omt"
};

struct Resolution {
    std::map<std::string, Asset> assets;  // by the id asked for; the ones that are missing are not here
    Findings findings;

    const Asset* find(const std::string& id) const;
};

// Ids through one document's dependency table. An embedded asset only ever comes from the archive.
class Resolver {
public:
    using Entry = std::function<std::optional<Found>(const std::string& entry)>;

    // `table`: the entry the rows are from. The sources have to outlive the resolver.
    Resolver(std::string_view table, const std::vector<SbuiRow>& rows, Entry document, Entry exported, const Sources& sources);
    Resolver(const Archive& doc, const Sources& sources);       // `doc` has to outlive it too
    Resolver(const SbuiArchive& sbui, const Sources& sources);  // by the rows of the export, never those of its source

    // The asset itself, or for an optional one that is missing the first of its fallbacks that is not.
    std::optional<Asset> resolve(const std::string& id, Findings& findings) const;
    std::optional<Asset> resolve_one(const std::string& id, Findings& findings) const;  // without fallbacks
    std::vector<Asset> candidates(const std::string& id) const;  // from every source that has it
    Resolution resolve_all() const;

private:
    const SbuiRow* row(const std::string& id, Findings& findings) const;
    std::optional<Asset> locate(const SbuiRow& row, Findings& findings) const;
    std::vector<const AssetSource*> eligible(const SbuiRow& row) const;
    std::string looked_in(const SbuiRow& row) const;

    std::string table_;
    std::map<std::string, SbuiRow> rows_;
    Entry document_, exported_;
    const Sources& sources_;
};

// --- References of a document -----------------------------------------------------------------------------

using Ids = std::set<std::string>;
Ids referenced(const Archive& a);  // of the ids in its table
using SpriteRefs = std::map<std::string, Ids>;  // names of sprites by sheet
SpriteRefs sprite_refs(const Archive& a);  // to the sheets in its table
// The rows `roots` need, themselves included; with `fallbacks` also what may stand in for them.
Ids closure(const Archive& a, const Ids& roots, bool fallbacks = false);
Ids scripts_mentioning(const Archive& a, const Ids& ids);  // Lua is never rewritten
// The document with ids renamed, in the table and wherever they are used.
Archive remap(const Archive& a, const std::map<std::string, std::string>& renames);

// --- Textures ---------------------------------------------------------------------------------------------

// The texture a sprite sheet draws from: the one its row requires, so that a rename keeps them together.
struct SpriteBinding {
    std::string texture, problem;  // empty: none
};
using FindRow = std::function<const Dependency*(const std::string& id)>;
// `authored`: the id in the sheet itself, which counts when the row requires no texture; null: no sheet at hand.
SpriteBinding sprite_binding(const std::string& sheet, const std::string* authored, const FindRow& row);

struct Size {
    int width = 0, height = 0;
};
using SizeOf = std::function<std::optional<Size>(const std::string& bytes)>;
// Of a PNG or an .omt; `container` is asked about anything else. None: no texture.
std::optional<Size> texture_size(const std::string& bytes, const SizeOf& container);

}  // namespace mason::ui::author
