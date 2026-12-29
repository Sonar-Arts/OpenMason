// Edits of UI documents recorded from the Java editor (*.steps, by UiDocStepsFixtureTest; OpenMason #210).

#include "editor_uidoc_steps.hpp"

int main() {
    using namespace mason::editor::uidoc::replay;
    replay_all(".steps", [] { return std::make_unique<Steps>(); });
    return failures == 0 ? 0 : 1;
}
