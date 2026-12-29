// The values tools exchange (core/value.hpp) as those documents hold (native/ui value.hpp), and back.
#pragma once

#include "core/value.hpp"
#include "record.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mason::editor::uidoc {

namespace ui = mason::ui;

ui::Value document_value(const Value& v);  // objects sorted, as a document stores them
// The fields of an object in their order; none for one that is null, which clears.
std::vector<std::pair<std::string, std::optional<ui::Value>>> clearing_fields(const Value& object);

Value tool_value(const ui::Value& v);  // whole numbers as integers
Value tool_value(const ui::ValueMap& m);
template <typename Strings>
Value tool_strings(const Strings& strings) {
    Array out;
    for (const auto& s : strings) out.emplace_back(std::string(s));
    return out;
}

}  // namespace mason::editor::uidoc
