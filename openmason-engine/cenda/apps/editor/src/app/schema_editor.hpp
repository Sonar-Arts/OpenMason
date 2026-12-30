// An editor made from a schema (plugin/schema.hpp): a row a field, the widget by its type.
#pragma once

#include "plugin/schema.hpp"

#include <functional>

namespace mason::editor {

struct SchemaEditor {
    bool read_only = false;
    bool as_preferences = false;  // rows as in the preferences, a path on a line of its own
    bool labels_right = false;    // rows as ImGui makes them: a field as wide as usual, its name behind it
    // Opens a picker for a "folder" or "file" field and later calls back with what was picked. None = the path is typed.
    std::function<void(bool folder, std::function<void(std::string)>)> pick = {};

    std::string empty_path = {};  // what an empty path says of itself

    // True when `value` changed. Fields the schema does not describe are left as they are.
    bool draw(const Schema& schema, Value& value) const;
    // One of its fields, with its label.
    bool field(const std::string& name, const Schema& schema, Value& value) const;
    static bool is_path(const Schema& schema) { return schema.type == Schema::Type::string && (schema.format == "folder" || schema.format == "file"); }

private:
    bool widget(const Schema& schema, Value& value, const std::string& label = "##v") const;
    bool rows(const Schema& schema, Value& value) const;
};

}  // namespace mason::editor
