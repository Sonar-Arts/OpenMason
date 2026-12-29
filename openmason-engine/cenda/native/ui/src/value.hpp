// The one structured value of the UI runtime: document props, styles, host data, script arguments.
// Immutable and cheap to copy; compounds are shared. It crosses the C ABI in the CL value encoding
// (mason/lua_host.h), the encoding Lua values already use: there is no second wire format.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mason::ui {

class Value;
using Array = std::vector<Value>;
using Field = std::pair<std::string, Value>;
// Fields keep their order; two objects are equal when they hold the same fields in any order.
using Object = std::vector<Field>;

class Value {
public:
    Value() = default;  // null
    Value(bool b) : data_(b) {}
    Value(double n) : data_(n == 0.0 ? 0.0 : n) {}  // folds -0.0
    Value(int n) : Value(static_cast<double>(n)) {}
    Value(std::string s) : data_(std::move(s)) {}
    Value(std::string_view s) : data_(std::string(s)) {}
    Value(const char* s) : data_(std::string(s)) {}
    Value(Array a) : data_(std::make_shared<const Array>(std::move(a))) {}
    Value(Object o) : data_(std::make_shared<const Object>(std::move(o))) {}

    bool is_null() const { return data_.index() == 0; }
    const bool* boolean() const { return std::get_if<bool>(&data_); }
    const double* number() const { return std::get_if<double>(&data_); }
    const std::string* string() const { return std::get_if<std::string>(&data_); }
    const Array* array() const { return compound<Array>(); }
    const Object* object() const { return compound<Object>(); }

    bool is_true() const { return boolean() != nullptr && *boolean(); }
    // The field `key` of an object, or null (the pointer) when absent or not an object.
    const Value* field(std::string_view key) const;
    // "null", "boolean", "number", "string", "array", "object".
    std::string_view type_name() const;

    friend bool operator==(const Value& a, const Value& b);

private:
    template <typename T>
    const T* compound() const {
        const auto* p = std::get_if<std::shared_ptr<const T>>(&data_);
        return p == nullptr ? nullptr : p->get();
    }

    std::variant<std::monostate, bool, double, std::string, std::shared_ptr<const Array>, std::shared_ptr<const Object>>
        data_;
};

// Whole and exactly representable (|n| <= 2^53): what counts as an int.
bool is_integral(double n);
// As Java prints a double / float in the runtime's messages ("12.5", "3.0").
std::string java_text(double n);
std::string java_text(float n);
std::string java_text(const Value& value);  // "Obj[fields={id=Num[value=3.0]}]": how findings print a value

// CL value encoding. decode reads one value at `at` and moves it on; it throws std::runtime_error on bytes that are
// not an encoded value (truncated, unknown tag, nested deeper than max_depth, a Lua reference).
inline constexpr int kValueDepth = 32;      // what Lua values may nest (CL_MAX_DEPTH)
inline constexpr int kDocumentDepth = 1024;  // a document: two levels per node
void encode(const Value& value, std::vector<uint8_t>& out);
Value decode(std::span<const uint8_t> bytes, std::size_t& at, int max_depth = kValueDepth);

}  // namespace mason::ui
