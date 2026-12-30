// Reading a tool's arguments, and refusals that teach. A Refusal names the argument; what is of another type counts as left out where it may be.
#pragma once

#include "agent/tool.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace mason::editor::agent {

std::string need_text(const Value& args, std::string_view key);                // not blank
std::optional<std::string> text_of(const Value& args, std::string_view key);   // nothing for a blank one
double need_number(const Value& args, std::string_view key);
std::optional<double> number_of(const Value& args, std::string_view key);
int need_int(const Value& args, std::string_view key);
std::optional<int> int_of(const Value& args, std::string_view key);
int int_or(const Value& args, std::string_view key, int fallback);
bool need_flag(const Value& args, std::string_view key);
bool flag_or(const Value& args, std::string_view key, bool fallback);
std::vector<int> need_ints(const Value& args, std::string_view key);           // not empty
std::optional<std::vector<int>> ints_of(const Value& args, std::string_view key);
std::optional<std::vector<float>> floats_of(const Value& args, std::string_view key);
std::array<float, 3> need_vec3(const Value& args, std::string_view key);
std::optional<std::array<float, 3>> vec3_of(const Value& args, std::string_view key);
std::array<int, 4> need_rgba(const Value& args, std::string_view key);
std::vector<std::string> texts_of(const Value& args, std::string_view key);    // blank ones left out
std::optional<std::vector<std::pair<std::string, std::string>>> text_map_of(const Value& args, std::string_view key);
int int_at(const Array& numbers, std::size_t index, std::string_view name);

// "No part 'bdy'. Did you mean 'body'? Known parts: ..."
Refusal unknown_entity(std::string_view kind, std::string_view given, std::span<const std::string> known, std::string_view list_tool);
Refusal out_of_range(std::string_view what, long long given, long long low, long long high, std::string_view context, std::string_view list_tool);
Refusal invalid_choice(std::string_view what, std::string_view given, std::span<const std::string> valid);
// The one that may have been meant; "" when none is close.
std::string closest(std::string_view given, std::span<const std::string> candidates);

// An object that leaves out what is not there, as every result does.
class Fields {
public:
    Fields& add(std::string_view key, Value value) { return fields_.emplace_back(std::string(key), std::move(value)), *this; }
    template <typename T>
    Fields& maybe(std::string_view key, const std::optional<T>& value) {
        if (value) add(key, Value(*value));
        return *this;
    }
    Fields& unless_empty(std::string_view key, std::string_view text) { return text.empty() ? *this : add(key, text); }
    // Takes them out: at the end of a chain of add.
    operator Value() { return Value(std::move(fields_)); }
    operator Reply() { return Reply(std::move(fields_)); }

private:
    Object fields_;
};

}  // namespace mason::editor::agent
