// Where a document's components and shared scripts come from: a project, an export's collected assets, a caller's data.
#pragma once

#include "archive.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace mason::ui::author {

// Both by dependency id, null or none when there is no such asset. A function may be empty: nothing of its kind is there.
struct DocumentSource {
    std::function<std::shared_ptr<const Archive>(const std::string& dependency_id)> component = {};
    std::function<std::optional<std::string>(const std::string& dependency_id)> script = {};

    std::shared_ptr<const Archive> find_component(const std::string& id) const { return component ? component(id) : nullptr; }
    std::optional<std::string> find_script(const std::string& id) const { return script ? script(id) : std::nullopt; }
};

}  // namespace mason::ui::author
