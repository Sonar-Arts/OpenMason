// The operations of mua_call: each file *_ops.cpp adds its own.
#pragma once

#include "record.hpp"

#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace mason::ui::author {

// Asks the caller of an operation (mason/ui_author.h lists the questions); null when it does not answer.
using Ask = std::function<Value(std::string_view question, const Value& about)>;

struct Args {
    const Value& values;  // an array
    const Ask& ask;

    const Value& at(std::size_t i) const;  // null when there are fewer
    const std::string& text(std::size_t i) const;  // "" when it is none
    bool flag(std::size_t i) const { return at(i).is_true(); }
    double number(std::size_t i) const;  // 0 when it is none
};

using Ops = std::map<std::string, std::function<Value(const Args&)>, std::less<>>;

void add_format_ops(Ops& ops);
void add_asset_ops(Ops& ops);
void add_graph_ops(Ops& ops);
void add_graph_edit_ops(Ops& ops);
void add_check_ops(Ops& ops);

Value value_of(const Findings& f);  // [[severity, code, entry, pointer, message]]
Findings findings_from(const Value& v);
inline Value optional_text(const std::string& s) { return s.empty() ? Value() : Value(s); }  // empty: nil
template <typename Strings>
Value text_list(const Strings& all) {
    Array out;
    for (const auto& s : all) out.push_back(Value(s));
    return out;
}

}  // namespace mason::ui::author
