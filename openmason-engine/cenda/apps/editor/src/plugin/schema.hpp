// The part of JSON Schema (2020-12) plugins describe their data with: preference pages, and the sections they add to an
// asset file. The editor checks values against a schema and draws an editor from it (app/schema_editor.hpp).
//
// Understood: type (one, or one with "null"), title, description, default, enum, minimum, maximum, properties, required,
// items, format ("folder", "file", "multiline", "color": how a string or array of numbers is edited). Any other keyword of
// the standard is an error, so that a schema never promises a check that is not made; "x-..." and "$..." are ignored.
#pragma once

#include "core/value.hpp"

#include <limits>

namespace mason::editor {

class Schema {
public:
    enum class Type { any, boolean, integer, number, string, array, object };

    // Throws std::invalid_argument that names the place.
    static Schema parse(const Value& json, const std::string& where = "schema");

    // What is wrong with `value`, each with its place ("/hardness: must be at least 0"); empty = nothing.
    std::vector<std::string> check(const Value& value) const;
    // The default, or for an object without one its fields' defaults.
    Value defaults() const;

    Type type = Type::any;
    bool nullable = false;
    std::string title, description, format;
    Value fallback;
    Array choices;
    double minimum = -std::numeric_limits<double>::infinity();
    double maximum = std::numeric_limits<double>::infinity();
    std::vector<std::pair<std::string, Schema>> properties;
    std::vector<std::string> required;
    std::vector<Schema> items;  // one, or none

private:
    void check(const Value& value, const std::string& where, std::vector<std::string>& out) const;
};

}  // namespace mason::editor
