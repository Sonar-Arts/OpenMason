// .sbui archives, what a game ships (wire contract section 6): the source document, a resolution row for each of its
// dependencies, the assets that travel with it and the caches derived from it.
#pragma once

#include "archive.hpp"

namespace mason::ui {

enum class AssetLocation { kSource, kSbui };
template <>
struct Words<AssetLocation> { static constexpr std::string_view names[] = {"source", "sbui"}; };
enum class DerivedKind { kGraphLua, kImage };
template <>
struct Words<DerivedKind> { static constexpr std::string_view names[] = {"graph-lua", "image"}; };

}  // namespace mason::ui

namespace mason::ui::author {

struct SbuiRow {
    Dependency dep;  // without a source hint
    std::optional<AssetLocation> location;
    std::optional<std::string> pack;
};

struct DerivedEntry {
    std::string entry;
    DerivedKind kind = DerivedKind::kGraphLua;
    std::string source, source_sha256, sha256, compiler, compiler_version;
    ValueMap unknown = {};
};

struct SbuiManifest : Requirements {
    struct Source {
        std::string entry, digest;
        Version schema;
        ValueMap unknown = {};
    };
    Version schema;
    std::string asset_id, entry;
    Source source;
    std::vector<SbuiRow> rows;  // sorted by id
    std::vector<DerivedEntry> derived;  // sorted by entry
    ValueMap unknown = {};

    const SbuiRow* find(std::string_view id) const;
};

struct SbuiArchive {
    SbuiManifest manifest;
    Archive source;
    Bytes source_bytes;
    ByteMap assets, derived, extra;
};

SbuiManifest read_sbui_manifest(RecordReader& r);
Value write_sbui_manifest(const SbuiManifest& m, Form form = Form::kCanonical);
// {manifest, source: archive, sourceBytes, assets, derived, extraEntries}
SbuiArchive sbui_from(const Value& v);
Value value_of(const SbuiArchive& a);
Value value_of(const DerivedEntry& e, Form form = Form::kFull);

struct SbuiOptions {
    bool reject_stale = true;  // a derived cache that no longer fits its source is an error, else a warning
    std::map<DerivedKind, std::string> compiler_versions = {};  // the ones in use
    Limits limits = {};
};

struct ReadSbui {
    SbuiArchive archive;
    std::vector<DerivedEntry> stale;
    Findings findings;
};
ReadSbui read_sbui(std::string_view bytes, const SbuiOptions& options);
ReadSbui read_sbui(const Entries& entries, const SbuiOptions& options);
Entries sbui_entries(const SbuiArchive& a);
std::string write_sbui(const SbuiArchive& a);

struct DerivedInput {
    std::string name;  // below derived/
    DerivedKind kind = DerivedKind::kGraphLua;
    std::string source;  // "graph:<id>", "dependency:<id>"
    Bytes bytes;
    std::string compiler, compiler_version;
};

struct ExportOptions {
    std::optional<std::string> asset_id;  // none: the document's id
    ByteMap collected = {};               // the shared assets that travel along, by dependency id
    bool collect_all = false;
    Parts<std::string> packs = {};        // which mounted pack a shared dependency comes from
    std::vector<DerivedInput> derived = {};
};

struct Exported {
    SbuiArchive archive;
    Findings findings;
};
Exported export_sbui(const Archive& source, const ExportOptions& options);
std::string collected_entry(const Dependency& dep);

struct Imported {
    Archive document;
    ByteMap collected;  // by dependency id
};
Imported import_editable(const SbuiArchive& sbui);
// The same with every collected asset embedded in the document.
Imported import_portable(const SbuiArchive& sbui);

// `entry`, or a name like it that no entry in `taken` (collision keys) is, holds or is held by.
std::string free_entry(const std::string& entry, const NameKeys& taken);

// Merges what several need: the highest version, optional only where it is for all.
std::vector<HostRequirement> merged_hosts(const std::vector<HostRequirement>& all);

}  // namespace mason::ui::author
