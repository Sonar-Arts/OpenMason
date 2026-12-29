// The editor's settings: ~/.openmason/config.properties, shared with the Java editor. A save rewrites only what changed
// here, so neither editor loses the other's settings.
#pragma once

#include "core/files.hpp"

#include <set>

namespace mason::editor {

class Preferences {
public:
    explicit Preferences(fs::path file);

    std::string text(std::string_view key, std::string_view fallback = {}) const;
    double number(std::string_view key, double fallback) const;
    int integer(std::string_view key, int fallback) const;
    bool flag(std::string_view key, bool fallback) const;
    const Properties& all() const { return values_; }

    void set(std::string_view key, std::string_view value);
    void set(std::string_view key, const char* value) { set(key, std::string_view(value)); }
    void set(std::string_view key, int value) { set(key, std::to_string(value)); }
    void set(std::string_view key, bool value) { set(key, std::string_view(value ? "true" : "false")); }
    void set_number(std::string_view key, double value);
    void set_float(std::string_view key, float value);  // written as Java does: "3.0"
    void remove(std::string_view key);

    bool dirty() const { return !changed_.empty(); }
    bool save();

private:
    fs::path file_;
    Properties values_;
    std::set<std::string> changed_;
};

namespace pref {
inline constexpr std::string_view kProjectsFolder = "projects.base.folder";
inline constexpr std::string_view kVsync = "performance.vsync.enabled";
inline constexpr std::string_view kMouseSensitivity = "camera.mouse.sensitivity";
inline constexpr std::string_view kPanSensitivity = "camera.pan.sensitivity";
inline constexpr std::string_view kSnapStep = "viewport.grid.snapping.increment";
inline constexpr std::string_view kVertexSize = "viewport.vertex.point.size";
inline constexpr std::string_view kGizmoDisplay = "viewport.gizmo.display.mode";  // MANUAL_TOGGLE or AUTO_SHOW_ON_SELECT
inline constexpr std::string_view kTheme = "ui.shell.theme";      // the Java editor keeps its own in Theme.ini
inline constexpr std::string_view kDensity = "ui.shell.density";
inline constexpr std::string_view kDisplayScale = "ui.shell.display_scale";  // follow the display's; the Java editor never does
inline constexpr std::string_view kWindowWidth = "ui.shell.window.width";
inline constexpr std::string_view kWindowHeight = "ui.shell.window.height";
inline constexpr std::string_view kWindowMaximized = "ui.shell.window.maximized";
inline constexpr std::string_view kLayoutPrefix = "ui.shell.layout.";  // + workspace id: its layout version
inline constexpr std::string_view kKeybindPrefix = "keybind.";
}  // namespace pref

}  // namespace mason::editor
