// The fields of a container's manifest, read as Jackson hands them to the Java parsers: a number is a text too, "true" is true.
#pragma once

#include "core/value.hpp"

namespace mason::editor::asset {

// A field that is there and not null.
const Value* given(const Value& object, std::string_view key);
std::string text_of(const Value& v);  // asText
double number_of(const Value& v);     // asDouble
bool flag_of(const Value& v);         // asBoolean
std::optional<std::string> text_at(const Value& object, std::string_view key);  // none where nothing is given

// The manifest.json of a ZIP in memory; null when there is none. Throws std::runtime_error.
Value manifest_in(const std::string& zip);

}  // namespace mason::editor::asset
