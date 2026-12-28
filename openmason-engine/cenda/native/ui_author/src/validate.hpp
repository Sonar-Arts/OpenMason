// What a document must satisfy to be saved, exported or run, beyond being readable.
#pragma once

#include "archive.hpp"

#include <functional>

namespace mason::ui::author {

void validate(const Archive& a, Findings& findings);
void check_features(const std::vector<std::string>& features, Findings& findings);  // the reader supports them all
// Components that contain themselves, whichever way around. `lookup` gives null for a component that is not at hand.
void check_component_cycles(const Archive& root, const std::function<const Archive*(const std::string&)>& lookup, Findings& findings);

}  // namespace mason::ui::author
