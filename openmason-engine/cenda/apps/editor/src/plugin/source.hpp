// Where a plugin's files come from: a folder, or an archive (.zip, or the .jar of a plugin that also serves the Java editor).
// An archive is read entry by entry: a game's plugin may carry the whole game.
#pragma once

#include "core/files.hpp"

#include <memory>
#include <vector>

namespace mason::editor {

class PluginSource {
public:
    virtual ~PluginSource() = default;
    // Nothing when there is no such file, or `path` leads out of the source.
    virtual std::optional<std::string> read(std::string_view path) const = 0;
    // The files directly in or anywhere below `folder` ("" = all), as paths for read, sorted.
    virtual std::vector<std::string> list(std::string_view folder) const = 0;
    virtual const fs::path& location() const = 0;
};

std::shared_ptr<PluginSource> open_folder(fs::path folder);
// Null with the reason when it is no readable archive.
std::shared_ptr<PluginSource> open_archive(const fs::path& file, std::string* error);

// A folder of another source, as a source of its own. "" = the source itself.
std::shared_ptr<PluginSource> open_inside(std::shared_ptr<const PluginSource> source, std::string folder);

// An archive in memory (a game's asset container).
std::shared_ptr<PluginSource> open_archive(std::string bytes, const fs::path& name, std::string* error);

}  // namespace mason::editor
