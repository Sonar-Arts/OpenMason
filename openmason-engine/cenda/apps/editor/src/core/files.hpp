// Files on disk: whole-file reads, writes that never leave half a file, Java .properties, and where Open Mason keeps things.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

namespace fs = std::filesystem;

std::optional<std::string> read_file(const fs::path& file);
// Through a temporary file in the same folder, which it makes. False with the reason in `error`.
bool write_file(const fs::path& file, std::string_view content, std::string* error = nullptr);

// Paths as text are UTF-8 on every platform.
std::string to_utf8(const fs::path& p);
fs::path from_utf8(std::string_view s);
std::string with_slashes(const fs::path& p);  // UTF-8 too; the same text on every platform
// Absolute, without "." and "..", links untouched. Never throws.
fs::path normalized(const fs::path& p);
bool is_inside(const fs::path& p, const fs::path& folder);
std::string lower(std::string_view s);

// The folders of the Java editor: both editors work on the same projects, plugins and settings.
struct AppPaths {
    fs::path config;  // ~/.openmason
    fs::path data;    // ~/.local/share/OpenMason, %APPDATA%\OpenMason, ~/Library/Application Support/OpenMason
    std::vector<fs::path> java_layouts = {};  // where the Java editor may have kept its panels, see java_layouts_from

    static AppPaths of_system();
    fs::path projects() const { return data / "Projects"; }
    fs::path plugins() const { return data / "plugins"; }
    fs::path plugin_settings() const { return data / "plugin-settings"; }
};

using Properties = std::map<std::string, std::string>;
// The Java editor writes "openmason-tool/imgui.ini" below the folder it was started in: a checkout, or its openmason-tool. Those
// that are there for `folder` and the folders above it, the one written last first.
std::vector<fs::path> java_layouts_from(const fs::path& folder);

Properties parse_properties(std::string_view text);
std::string write_properties(const Properties& properties, std::string_view comment);

}  // namespace mason::editor
