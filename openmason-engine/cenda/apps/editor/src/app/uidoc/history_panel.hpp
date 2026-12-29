// The steps to undo and redo. Java: HistoryPanel.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class HistoryPanel {
public:
    static constexpr const char* kTitle = "History###uiHistory";
    explicit HistoryPanel(Shared& shared) : s_(shared) {}
    void draw();

private:
    Shared& s_;
};

}  // namespace mason::editor::uiwork
