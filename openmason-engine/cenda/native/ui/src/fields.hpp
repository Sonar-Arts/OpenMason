// Reading the fields of an object value: what is missing or of another kind takes its default.
#pragma once

#include "value.hpp"

namespace mason::ui {

inline std::string text(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    const std::string* s = f == nullptr ? nullptr : f->string();
    return s == nullptr ? std::string() : *s;
}

inline double number(const Value& v, std::string_view key, double fallback) {
    const Value* f = v.field(key);
    const double* n = f == nullptr ? nullptr : f->number();
    return n == nullptr ? fallback : *n;
}

// Every element of an array field through `read`.
template <typename Fn>
auto list_of(const Value& v, std::string_view key, Fn&& read) {
    std::vector<decltype(read(v))> out;
    const Value* f = v.field(key);
    if (const Array* a = f == nullptr ? nullptr : f->array()) {
        out.reserve(a->size());
        for (const Value& item : *a) out.push_back(read(item));
    }
    return out;
}

}  // namespace mason::ui
