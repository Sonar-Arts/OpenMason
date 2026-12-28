// An editor made from a schema (plugin/schema.hpp): a row a field, the widget by its type.
#pragma once

#include "plugin/schema.hpp"

#include <functional>

namespace mason::editor {

struct SchemaEditor {
    bool read_only = false;
    // Opens a picker for a "folder" or "file" field and later calls back with what was picked. None = the path is typed.
    std::function<void(bool folder, std::function<void(std::string)>)> pick;

    // True when `value` changed. Fields the schema does not describe are left as they are.
    bool draw(const Schema& schema, Value& value) const;

private:
    bool field(const std::string& name, const Schema& schema, Value& value) const;
    bool widget(const Schema& schema, Value& value) const;
    bool rows(const Schema& schema, Value& value) const;
};

}  // namespace mason::editor
