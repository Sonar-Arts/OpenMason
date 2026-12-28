// The editor's one structured value: JSON documents, plugin manifests, and what crosses the plugin host API. It has the
// kinds of the CL value encoding (mason/lua_host.h), so no language binding needs a second wire format.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mason::editor {

class Value;
using Array = std::vector<Value>;
using Field = std::pair<std::string, Value>;
using Object = std::vector<Field>;  // fields keep their order

class Value {
public:
    Value() = default;  // null
    Value(bool b) : data_(b) {}
    Value(int n) : data_(static_cast<std::int64_t>(n)) {}
    Value(std::int64_t n) : data_(n) {}
    Value(float n) : Value(static_cast<double>(n)) {}
    Value(double n) : data_(n) {}
    Value(std::string s) : data_(std::move(s)) {}
    Value(std::string_view s) : data_(std::string(s)) {}
    Value(const char* s) : data_(std::string(s)) {}
    Value(Array a) : data_(std::move(a)) {}
    Value(Object o) : data_(std::move(o)) {}

    bool is_null() const { return data_.index() == 0; }
    bool is_integer() const { return std::holds_alternative<std::int64_t>(data_); }
    bool is_number() const { return is_integer() || std::holds_alternative<double>(data_); }
    const bool* boolean() const { return std::get_if<bool>(&data_); }
    const std::string* string() const { return std::get_if<std::string>(&data_); }
    const Array* array() const { return std::get_if<Array>(&data_); }
    const Object* object() const { return std::get_if<Object>(&data_); }
    Array* array() { return std::get_if<Array>(&data_); }
    Object* object() { return std::get_if<Object>(&data_); }

    // The value when it is of that kind, else `fallback`.
    bool as_bool(bool fallback) const;
    std::int64_t as_integer(std::int64_t fallback) const;
    double as_number(double fallback) const;
    std::string as_string(std::string_view fallback = {}) const;

    // A field of an object; a null value when there is none.
    const Value& operator[](std::string_view key) const;
    const Value* find(std::string_view key) const;
    Value* find(std::string_view key);
    // Replaces the field in its place or appends it. A null value becomes an object first.
    Value& set(std::string_view key, Value value);
    void erase(std::string_view key);
    // RFC 6901 ("/states/0/name"); a null value when nothing is there.
    const Value& at_pointer(std::string_view pointer) const;

    // "null", "boolean", "integer", "number", "string", "array", "object".
    std::string_view kind() const;

    friend bool operator==(const Value&, const Value&) = default;

private:
    std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object> data_;
};

// Nothing on malformed text, with the reason and its place in `error`.
std::optional<Value> parse_json(std::string_view text, std::string* error = nullptr);
// The layout of every JSON file Open Mason writes ("key" : value, two spaces), so a file read and written unchanged keeps
// its bytes.
std::string write_json(const Value& value);

// CL encoding. decode throws std::runtime_error on bytes that are no encoded value.
void encode(const Value& value, std::vector<std::uint8_t>& out);
Value decode(std::span<const std::uint8_t> bytes, std::size_t& at);

}  // namespace mason::editor
