#include "record.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mason::ui {

namespace {

bool is_canonical(const Value& v) {
    if (const Array* a = v.array()) return std::ranges::all_of(*a, is_canonical);
    if (const Object* o = v.object()) {
        return std::ranges::is_sorted(*o, {}, &Field::first) && std::ranges::all_of(*o, [](const Field& f) { return is_canonical(f.second); });
    }
    return true;
}

std::string found(const Value& v) { return v.number() != nullptr ? number_text(*v.number()) : std::string(v.type_name()); }

std::string range(const std::string& min, const std::string& max) { return "[" + min + ", " + max + "]"; }

}  // namespace

Value canonical(const Value& v) {
    if (is_canonical(v)) return v;
    if (const Array* a = v.array()) {
        Array out;
        out.reserve(a->size());
        for (const Value& item : *a) out.push_back(canonical(item));
        return out;
    }
    ValueMap sorted;
    for (const Field& f : *v.object()) sorted.insert_or_assign(f.first, canonical(f.second));
    return value_of(sorted);
}

Value value_of(const ValueMap& m) { return Object(m.begin(), m.end()); }

bool Findings::has_errors() const { return std::ranges::any_of(list, &Finding::is_error); }

void Findings::throw_if_errors(std::string_view what) const {
    if (has_errors()) throw FormatError(std::string(what), *this);
}

std::string pointer_escaped(std::string_view key) {
    std::string out;
    for (const char c : key) {
        if (c == '~') out += "~0";
        else if (c == '/') out += "~1";
        else out += c;
    }
    return out;
}

std::string number_text(double n) {
    if (n == 0) return "0";
    // The digits and the exponent of the shortest text that reads back as n, closest to it where several do.
    char buf[40];
    const auto end = std::to_chars(buf, buf + sizeof buf, std::abs(n), std::chars_format::scientific);
    const std::string_view text(buf, static_cast<std::size_t>(end.ptr - buf));
    const std::size_t e = text.find('e');
    std::string digits;
    for (const char c : text.substr(0, e)) if (c != '.') digits += c;
    int exponent = 0;
    const std::size_t from = e + (text[e + 1] == '+' ? 2 : 1);
    std::from_chars(text.data() + from, text.data() + text.size(), exponent);

    const int count = static_cast<int>(digits.size());
    std::string out = n < 0 ? "-" : "";
    if (exponent >= 21 || exponent < -6) {
        out += digits[0];
        if (count > 1) out.append(".").append(digits, 1);
        return out + (exponent < 0 ? "e-" : "e+") + std::to_string(std::abs(exponent));
    }
    if (exponent < 0) return out + "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;
    if (count <= exponent + 1) return out + digits + std::string(static_cast<std::size_t>(exponent + 1 - count), '0');
    return out + digits.substr(0, static_cast<std::size_t>(exponent) + 1) + "." + digits.substr(static_cast<std::size_t>(exponent) + 1);
}

// --- Reading ----------------------------------------------------------------------------------------------

void RecordReader::open(const Value* v) {
    static const Object kEmpty;
    object_ = v == nullptr ? nullptr : v->object();
    if (object_ == nullptr) {
        error("WRONG_TYPE", {}, "Expected an object, found " + (v == nullptr ? "nothing" : std::string(v->type_name())));
        object_ = &kEmpty;
    }
    used_.assign(object_->size(), false);
}

std::string RecordReader::pointer() const {
    if (parent_ == nullptr) return {};
    std::string out = parent_->pointer(key_);
    return index_ < 0 ? out : out + "/" + std::to_string(index_);
}

bool RecordReader::has(std::string_view key) const { return std::ranges::find(*object_, key, &Field::first) != object_->end(); }

const Value* RecordReader::raw(std::string_view key) {
    const auto it = std::ranges::find(*object_, key, &Field::first);
    if (it == object_->end()) return nullptr;
    used_[static_cast<std::size_t>(it - object_->begin())] = true;
    return &it->second;
}

void RecordReader::error(std::string_view code, std::string_view key, std::string message) const {
    if (findings_ != nullptr) findings_->error(code, entry_, key.empty() ? pointer() : pointer(key), std::move(message));
}

void RecordReader::missing(std::string_view key) const {
    error("MISSING_FIELD", key, "Required field '" + std::string(key) + "' is missing");
}

void RecordReader::wrong_type(std::string_view key, std::string_view expected, const Value& v) const {
    error("WRONG_TYPE", key, "Expected " + std::string(expected) + ", found " + std::string(v.type_name()));
}

std::string RecordReader::required_text(std::string_view key) {
    if (!has(key)) missing(key);
    return text(key);
}

std::optional<std::string> RecordReader::optional_text(std::string_view key) {
    const Value* v = raw(key);
    if (v == nullptr) return std::nullopt;
    if (v->string() != nullptr) return *v->string();
    wrong_type(key, "string", *v);
    return std::nullopt;
}

const Array* RecordReader::array(std::string_view key) {
    const Value* v = raw(key);
    if (v == nullptr) return nullptr;
    if (v->array() == nullptr) wrong_type(key, "array", *v);
    return v->array();
}

std::vector<std::string> RecordReader::texts(std::string_view key) {
    std::vector<std::string> out;
    const Array* items = array(key);
    if (items == nullptr) return out;
    out.reserve(items->size());
    for (std::size_t i = 0; i < items->size(); i++) {
        const Value& item = (*items)[i];
        if (item.string() != nullptr) out.push_back(*item.string());
        else if (findings_ != nullptr) findings_->error("WRONG_TYPE", entry_, pointer(key) + "/" + std::to_string(i), "Expected a string, found " + std::string(item.type_name()));
    }
    return out;
}

int RecordReader::required_int(std::string_view key, int min, int max) {
    if (!has(key)) return missing(key), min;
    return optional_int(key, min, min, max);
}

int RecordReader::optional_int(std::string_view key, int fallback, int min, int max) {
    const Value* v = raw(key);
    if (v == nullptr) return fallback;
    const double* n = v->number();
    if (n != nullptr && is_integral(*n) && (findings_ == nullptr || (*n >= min && *n <= max))) return static_cast<int>(*n);
    error("INVALID_VALUE", key, "Expected an integer in " + range(std::to_string(min), std::to_string(max)) + ", found " + found(*v));
    return fallback;
}

int64_t RecordReader::optional_long(std::string_view key, int64_t fallback, int64_t min) {
    const Value* v = raw(key);
    if (v == nullptr) return fallback;
    const double* n = v->number();
    if (n != nullptr && is_integral(*n) && (findings_ == nullptr || *n >= static_cast<double>(min))) return static_cast<int64_t>(*n);
    error("INVALID_VALUE", key, "Expected an integer >= " + std::to_string(min) + ", found " + found(*v));
    return fallback;
}

double RecordReader::required_number(std::string_view key, double min, double max) {
    if (!has(key)) return missing(key), min;
    return optional_number(key, min, min, max);
}

double RecordReader::optional_number(std::string_view key, double fallback, double min, double max) {
    const Value* v = raw(key);
    if (v == nullptr) return fallback;
    const double* n = v->number();
    if (n != nullptr && (findings_ == nullptr || (*n >= min && *n <= max))) return *n;
    error("INVALID_VALUE", key, "Expected a number in " + range(java_text(min), java_text(max)) + ", found " + found(*v));
    return fallback;
}

bool RecordReader::flag(std::string_view key, bool fallback) {
    const Value* v = raw(key);
    if (v == nullptr) return fallback;
    if (v->boolean() != nullptr) return *v->boolean();
    wrong_type(key, "boolean", *v);
    return fallback;
}

std::vector<RecordReader> RecordReader::records(std::string_view key) {
    std::vector<RecordReader> out;
    const Array* items = array(key);
    if (items == nullptr) return out;
    out.reserve(items->size());
    for (const Value& item : *items) {
        RecordReader r(this, key, static_cast<std::ptrdiff_t>(out.size()));
        r.open(&item);
        out.push_back(std::move(r));
    }
    return out;
}

std::optional<RecordReader> RecordReader::record(std::string_view key) {
    const Value* v = raw(key);
    if (v == nullptr || v->is_null()) return std::nullopt;
    RecordReader r(this, key, -1);
    r.open(v);
    return r;
}

ValueMap RecordReader::free_map(std::string_view key) {
    ValueMap out;
    const Value* v = raw(key);
    if (v == nullptr) return out;
    if (v->object() == nullptr) wrong_type(key, "object", *v);
    else for (const Field& f : *v->object()) out.insert_or_assign(f.first, canonical(f.second));
    return out;
}

ValueMap RecordReader::unknown() {
    ValueMap out;
    for (std::size_t i = 0; i < used_.size(); i++) if (!used_[i]) out.insert_or_assign((*object_)[i].first, canonical((*object_)[i].second));
    if (findings_ != nullptr) for (const auto& [key, value] : out) findings_->info("UNKNOWN_FIELD_PRESERVED", entry_, pointer(key), "Unknown field preserved");
    return out;
}

// --- Writing ----------------------------------------------------------------------------------------------

RecordWriter& RecordWriter::put(std::string_view key, Value v) {
    fields_.emplace_back(std::string(key), std::move(v));
    return *this;
}

RecordWriter& RecordWriter::texts(std::string_view key, const std::vector<std::string>& v) {
    return v.empty() ? *this : put(key, Array(v.begin(), v.end()));
}

RecordWriter& RecordWriter::map(std::string_view key, const ValueMap& m) { return m.empty() ? *this : put(key, value_of(m)); }

RecordWriter& RecordWriter::unknown(const ValueMap& m) {
    const auto known = static_cast<std::ptrdiff_t>(fields_.size());
    for (const auto& [key, value] : m) {
        if (std::find_if(fields_.begin(), fields_.begin() + known, [&k = key](const Field& f) { return f.first == k; }) == fields_.begin() + known) put(key, value);
    }
    return *this;
}

std::vector<std::string> sorted_unique(std::vector<std::string> v) {
    std::ranges::sort(v);
    const auto rest = std::ranges::unique(v);
    v.erase(rest.begin(), rest.end());
    return v;
}

}  // namespace mason::ui
