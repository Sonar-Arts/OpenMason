// What is wrong with the document, and while its preview runs, what its scripts print, ask for and call. Java: DiagnosticsPanel.
#pragma once

#include "app/uidoc/shared.hpp"
#include "uidoc/diagnostics.hpp"

namespace mason::editor::uiwork {

class DiagnosticsPanel {
public:
    static constexpr const char* kTitle = "Diagnostics###uiDiagnostics";
    explicit DiagnosticsPanel(Shared& shared) : s_(shared), diagnostics_(shared.project) {}
    void draw();
    int errors();  // of the document in front, for the status bar of the designer

private:
    const std::vector<Trouble>& troubles();
    void problems(const std::vector<Trouble>& all);
    void console(Stage& stage);

    Shared& s_;
    Diagnostics diagnostics_;
    bool shows_errors_ = true, shows_warnings_ = true, shows_infos_ = false;
    std::size_t console_seen_ = 0;
};

}  // namespace mason::editor::uiwork
