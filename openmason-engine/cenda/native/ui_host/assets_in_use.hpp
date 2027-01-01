// The assets one running document uses: its components, sheets, scripts, pictures and fonts, found through its table of dependencies. What
// a component refers to is looked for in the table of the component right after that of the document.
#pragma once

#include "assets.hpp"
#include "document_source.hpp"
#include "sprites.hpp"
#include "ui_host/paint_objects.hpp"

#include <map>

namespace mason::ui::host {

using ArchivePtr = std::shared_ptr<const author::Archive>;
using SheetPtr = std::shared_ptr<const Sheet>;

// `first`, then those of `more` whose name it does not have.
author::Sources with_fallback(author::Sources first, const author::Sources& more);

class AssetsInUse {
public:
    AssetsInUse(ArchivePtr document, author::Sources sources, Containers containers = {});
    // Of an export: by the rows of its own table.
    AssetsInUse(std::shared_ptr<const author::SbuiArchive> exported, author::Sources sources, Containers containers = {});
    AssetsInUse(const AssetsInUse&) = delete;
    AssetsInUse& operator=(const AssetsInUse&) = delete;

    // By dependency id; null (none) when it is not there or cannot be read.
    ArchivePtr component(const std::string& id);
    SheetPtr sheet(const std::string& id);
    std::optional<std::string> script(const std::string& id);
    author::DocumentSource source();  // the first and the last of them. Refers to this
    const author::Sources& sources() const { return sources_; }

    // For a reference made in `component` ("": the document). Null when it leads nowhere.
    TexturePtr texture(const std::string& component, const std::string& id);
    Typeface typeface(const std::string& component, const std::string& id);
    // {texture, regions} as the runtime reads it, of a texture, a sprite ("sheet#name") or a skin; null value: none.
    Value image(const std::string& component, const std::string& reference);
    const author::SpriteSheet* sprites(const std::string& sheet);
    std::optional<std::pair<double, double>> pivot(const std::string& reference);  // of a sprite, in 0..1

    // Every problem so far, each once: first of finding assets, then of sprites.
    std::vector<Finding> findings() const;
    // Finds everything in the document's table now. An error: something it needs is missing.
    std::vector<Finding> check();
    // Looks again at everything found or missed so far; the ids that lead to other bytes now, sorted.
    std::vector<std::string> refresh();
    std::vector<author::Asset> found() const;
    std::vector<TexturePtr> textures() const;
    int revision() const { return revision_; }  // changes when references may lead elsewhere

private:
    struct Table {
        std::shared_ptr<const void> owner;  // what the resolver refers to
        std::map<std::string, author::Dependency, std::less<>> rows;
        author::Resolver resolver;
    };
    struct SheetInUse {
        std::string id;
        author::SpriteSheet sheet;
        TexturePtr texture;
        author::SheetCheck check;
        std::map<std::string, Value> images;
    };
    using TablePtr = std::shared_ptr<const Table>;

    TablePtr table_of(const ArchivePtr& document) const;
    std::string scoped(const std::string& component, const std::string& reference) const;  // the key it is remembered by
    std::vector<const Table*> order(const std::string& component) const;
    const std::optional<author::Asset>& resolve(const std::string& component, const std::string& id);
    std::optional<author::Asset> resolve_now(const std::string& component, const std::string& id);
    const author::SpriteSheet* parsed(const std::string& id, const author::Asset& asset);
    std::shared_ptr<SheetInUse> sheet_in_use(const std::string& component, const std::string& id);
    Value sprite(SheetInUse& sheet, const std::string& name);
    void drop_lookups();
    void report(std::vector<Finding>& into, const std::vector<Finding>& found);

    const author::Sources sources_;
    const Containers containers_;
    std::vector<TablePtr> tables_;  // the document's, then of its components as they were loaded
    std::map<std::string, TablePtr, std::less<>> component_tables_;
    std::map<std::string, ArchivePtr> components_;
    std::map<std::string, SheetPtr> sheets_;
    std::map<std::string, std::optional<author::Asset>> resolved_;  // by id, or component + '\0' + id where that differs
    std::map<std::string, std::optional<author::SpriteSheet>> parsed_;  // by content
    std::map<std::string, std::shared_ptr<SheetInUse>> sheets_in_use_;
    std::map<std::string, TexturePtr> textures_;
    std::map<std::string, Typeface> typefaces_;
    std::map<std::string, Value> images_;
    std::vector<Finding> resolution_findings_, sprite_findings_;
    int revision_ = 0;
};

}  // namespace mason::ui::host
