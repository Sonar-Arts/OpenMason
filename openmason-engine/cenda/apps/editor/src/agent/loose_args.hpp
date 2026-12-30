// Values inside operations, which no schema describes: read as the Java editor reads them, whatever they are.
#pragma once

#include "agent/tool.hpp"

namespace mason::editor::agent {

double loose_number(const Value& v);     // "0.5" is one, true is 1, anything else 0
bool loose_flag(const Value& v);         // "true", and any number but 0
std::string loose_text(const Value& v);  // a number or a flag as it is written; "" for a list or an object
std::vector<std::string> loose_texts(const Value& v);  // one that is no list is a list of one; null: empty

// Without the fields of objects that are null, also within.
Value without_nulls(Value v);

}  // namespace mason::editor::agent
