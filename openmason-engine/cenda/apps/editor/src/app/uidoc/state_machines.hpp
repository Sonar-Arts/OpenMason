// The state machines of the document, below the key in the Timeline. Which clip a state shows and which one plays on the way into it; showing a
// state is no edit. Java: StateMachineSection.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class StateMachines {
public:
    void draw(UiDocument& d, Screen* screen, bool design);

private:
    void machine(UiDocument& d, Screen* screen, bool design, const ui::StateMachine& m);
    void add_state(UiDocument& d, const ui::StateMachine& m, const std::vector<std::string>& names);
    void transitions(UiDocument& d, const ui::StateMachine& m, const std::vector<std::string>& names, const std::vector<std::string>& clips);

    std::string new_id_, new_state_;
};

}  // namespace mason::editor::uiwork
