// Values on their way to a script and back. A Lua table knows neither the order of its fields nor whether it is an empty list, and has no null; a game's
// files want all three. So a table carries marks: the names of its fields in kOrder or kFormOrder, and kEmptyList in place of an empty list (the prelude
// in forms.cpp).
#pragma once

#include "plugin/schema.hpp"

namespace mason::editor::asset {

inline constexpr std::string_view kOrder = "\1order", kEmptyList = "\1list";
inline constexpr std::string_view kFormOrder = "\1form";  // in a form, where the names came to stand by chance: a schema knows better

Value packed(const Value& v, std::string_view mark = kOrder);  // "" = the order does not matter
// For scripts that have to see null: it is an object with this mark on its way, and mason.null there.
inline constexpr std::string_view kNull = "\1null";
Value with_marked_nulls(const Value& v);
Value without_marked_nulls(Value v);
// What a script gives back in place of `before`. Fields are in the order the table is marked with, else as the schema has them, then as they were, then
// by name. A part the script left alone is as it was, nulls and all; numbers are of the kind the schema wants.
Value unpacked(Value v, const Value& before = {}, const Schema* schema = nullptr);

// A JSON pointer without its last name, and that name.
std::pair<std::string, std::string> parted(const std::string& pointer);
// The object at a pointer. make: with everything on the way to it; else null when it is not there.
Value* object_at(Value& root, const std::string& pointer, bool make);
// Its fields in this order, the others behind.
void arrange(Value& object, const std::vector<std::string>& order);
// Takes away an object that is empty, and those around it that are empty by that and were not there before.
void prune(Value& root, std::string pointer, const Value& before);

}  // namespace mason::editor::asset
