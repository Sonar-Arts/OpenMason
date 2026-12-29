// The ops of a batch (op_batch.hpp): what fields each has, and how it runs. Each is a thin adapter over the editor's own commands, so a
// tool edits exactly as the panels do.
#pragma once

#include "uidoc/op_batch.hpp"

namespace mason::editor::uidoc {

// --- Reading an op ---------------------------------------------------------------------------------------------

bool blank(std::string_view s);
bool given(const Value& o, std::string_view field);      // there, and not null
std::string text_of(const Value& v);                     // of anything that is no list or object: "5", "true", "null"
inline std::string text(const Value& o, std::string_view field) { return text_of(o[field]); }
inline std::string text_or_none(const Value& o, std::string_view field) { return o[field].is_null() ? std::string() : text(o, field); }
inline int whole(const Value& o, std::string_view field) { return static_cast<int>(o[field].as_integer(0)); }
std::vector<std::string> texts(const Value& o, std::string_view field);
std::optional<ui::Value> value_or_none(const Value& o, std::string_view field);  // null is none, too

// What a value must look like. What it means is only checked when the op runs.
enum class Shape {
    string, nullable_string, integer, boolean, any, object, strings,
    key,      // of an element, or $alias
    keys,     // one or a list of them
    rule,     // its index or its selector
    bindings  // [{target, path, mode?, converter?}]
};
std::string_view expected(Shape s);  // "a string"
bool accepts(Shape s, const Value& v);

// --- What an op works on ------------------------------------------------------------------------------------------

class OpScope {
public:
    OpScope(Edit& e, const OpBatch::Aliases& known, const OpSources& from) : edit(e), sources(from), aliases_(known) {}

    Edit& edit;
    const OpSources& sources;

    void run(const Command& c) { c.apply(edit); }  // as a part of the batch's step
    std::string key(const Value& o, std::string_view field) const;  // the first, when an alias stands for several
    Keys keys(const Value& o, std::string_view field) const;
    // Of the document itself: what is inside a component is refused, with what to do instead. `what`: the op.
    const ui::Node& document_node(const std::string& key, std::string_view what) const;
    Keys document_nodes(Keys keys, std::string_view what) const;
    // A key inside a component has to name something there, so that a slip makes no override of nothing.
    void require_inner(const std::string& key) const;
    // "before" or "after" a sibling, else in "parent" (the root), "slot" and "index" (the end).
    Place place(const Value& o) const;

private:
    Keys resolve(const std::string& raw) const;
    ArchivePtr component(const std::string& id, const ArchivePtr& owner, const ArchivePtr& document) const;

    const OpBatch::Aliases& aliases_;
};

// --- The ops ------------------------------------------------------------------------------------------------------

struct Op {
    std::string name;
    std::vector<std::pair<std::string, Shape>> fields;
    std::vector<std::string> required;
    bool binds = false;                                // takes "as"
    std::function<void(const Value&)> check;           // what shapes cannot say; throws std::invalid_argument
    std::function<void(OpScope&, const Value&)> apply;  // may throw Refused

    std::optional<Shape> shape(std::string_view field) const;
    std::string usage() const;
};
const std::vector<Op>& all_ops();
const Op* find_op(std::string_view name);
std::string_view closest_op(std::string_view name);  // "": none is like it

}  // namespace mason::editor::uidoc
