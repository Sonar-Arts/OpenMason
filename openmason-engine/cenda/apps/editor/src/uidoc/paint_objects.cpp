#include "uidoc/paint_objects.hpp"

#include "core/embedded.hpp"
#include "core/log.hpp"
#include "ui_host/log.hpp"

namespace mason::editor::uidoc {

namespace {
// What the shared code has to say goes to the editor's log.
[[maybe_unused]] const bool logged = [] {
    ui::host::set_log([](void*, ui::host::LogLevel level, const std::string& line) {
        Log::instance().write(level == ui::host::LogLevel::error ? Level::error : level == ui::host::LogLevel::warning ? Level::warning : Level::info, line);
    });
    return true;
}();
}  // namespace

Typeface tool_typeface() {
    static const Typeface face = typeface_from(embedded_file("/fonts/JetBrainsMono-Regular.ttf").value_or(""));
    return face;
}

}  // namespace mason::editor::uidoc
