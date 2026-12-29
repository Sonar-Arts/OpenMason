// "Export FX": the format, what a game keeps in an FX, then "Export..." to a file or "Deploy to Game". The Java editor's
// FxExportWindow, control for control; the rules are fx/fx_export's.
#pragma once

#include "app/file_dialog.hpp"
#include "fx/fx_export.hpp"

namespace mason::editor {

class FxExportWindow {
public:
    // folder: where the dialog for a file begins.
    FxExportWindow(const Contributions& known, const GameTargets& targets, FileDialog& dialog, std::function<fs::path()> folder)
        : export_(known, targets), dialog_(dialog), folder_(std::move(folder)) {}

    // notes: shown at the top.
    void show(cenda::omformat::omfx::Document document, std::vector<std::string> notes);
    void draw();
    void close() { export_.close(); }
    bool is_open() const { return export_.is_open(); }
    fx::FxExport& state() { return export_; }

private:
    void draw_tabs();
    void draw_export();

    fx::FxExport export_;
    FileDialog& dialog_;
    std::function<fs::path()> folder_;
    bool center_ = false;
};

}  // namespace mason::editor
