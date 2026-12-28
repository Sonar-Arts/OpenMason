// Records as documents store them: reading one with everything that is wrong with it reported, and writing one as the
// format wants it (docs/ui-program/omui-sbui-wire-contract.md section 3).
#pragma once

#include "value.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

using ValueMap = std::map<std::string, Value, std::less<>>;

// `v` with the fields of every object in it sorted.
Value canonical(const Value& v);
Value value_of(const ValueMap& m);

// What is wrong with a document, and where: a UiDiagnostic. `code` is a UiDiagnostic.Code by name, `entry` an archive
// entry, `pointer` a JSON pointer into it.
struct Finding {
    enum class Severity { kError, kWarning, kInfo } severity = Severity::kError;
    std::string code, entry, pointer, message;

    bool is_error() const { return severity == Severity::kError; }
    friend bool operator==(const Finding&, const Finding&) = default;
};

class Findings {
public:
    std::vector<Finding> list;

    void error(std::string_view code, std::string_view entry, std::string_view pointer, std::string message) { add(Finding::Severity::kError, code, entry, pointer, std::move(message)); }
    void warning(std::string_view code, std::string_view entry, std::string_view pointer, std::string message) { add(Finding::Severity::kWarning, code, entry, pointer, std::move(message)); }
    void info(std::string_view code, std::string_view entry, std::string_view pointer, std::string message) { add(Finding::Severity::kInfo, code, entry, pointer, std::move(message)); }
    void add(const Findings& more) { list.insert(list.end(), more.list.begin(), more.list.end()); }
    bool has_errors() const;
    // Throws a FormatError that says `what` could not be done, when there are errors.
    void throw_if_errors(std::string_view what) const;

private:
    void add(Finding::Severity severity, std::string_view code, std::string_view entry, std::string_view pointer, std::string message) {
        list.push_back({severity, std::string(code), std::string(entry), std::string(pointer), std::move(message)});
    }
};

// A document that cannot be read, written or changed as asked.
class FormatError : public std::runtime_error {
public:
    FormatError(const std::string& what, Findings why) : std::runtime_error(what), findings(std::move(why)) {}
    Findings findings;
};

// The words of an enum on the wire, in the order of its values.
template <typename E>
struct Words;

template <typename E>
std::string_view word(E e) { return Words<E>::names[static_cast<std::size_t>(e)]; }

template <typename E>
std::optional<E> from_word(std::string_view name) {
    std::size_t i = 0;
    for (const std::string_view w : Words<E>::names) {
        if (w == name) return static_cast<E>(i);
        i++;
    }
    return std::nullopt;
}

template <typename Strings>
std::string bracketed(const Strings& words) {  // "[a, b]"
    std::string out = "[";
    for (const auto& w : words) out.append(out.size() > 1 ? ", " : "").append(w);
    return out + "]";
}

std::string pointer_escaped(std::string_view key);
// A number as canonical JSON has it: as ECMAScript prints it.
std::string number_text(double n);

// The fields of one object. With `findings`, what is missing, of another kind or out of range is reported and takes its
// default; without, it takes its default (values in range or not: the data comes from a program, and the validator looks
// at it later). A reader refers to the one it came from, which has to stay where it is.
class RecordReader {
public:
    RecordReader(const Value* v, std::string_view entry, Findings* findings) : entry_(entry), findings_(findings) { open(v); }

    bool reports() const { return findings_ != nullptr; }
    std::string_view entry() const { return entry_; }
    Findings* findings() const { return findings_; }
    std::string pointer() const;
    std::string pointer(std::string_view key) const { return pointer() + "/" + pointer_escaped(key); }

    bool has(std::string_view key) const;
    const Value* raw(std::string_view key);  // null when absent

    std::string required_text(std::string_view key);
    std::optional<std::string> optional_text(std::string_view key);
    std::string text(std::string_view key) { return optional_text(key).value_or(std::string()); }  // "" is none
    std::vector<std::string> texts(std::string_view key);
    int required_int(std::string_view key, int min, int max);
    int optional_int(std::string_view key, int fallback, int min, int max);
    int64_t optional_long(std::string_view key, int64_t fallback, int64_t min);
    double required_number(std::string_view key, double min, double max);
    double optional_number(std::string_view key, double fallback, double min, double max);
    bool flag(std::string_view key, bool fallback);

    template <typename E>
    std::optional<E> optional_enum(std::string_view key) {
        const std::optional<std::string> name = optional_text(key);
        if (!name) return std::nullopt;
        const std::optional<E> e = from_word<E>(*name);
        if (!e) error("UNKNOWN_ENUM", key, "'" + *name + "' is not one of " + bracketed(Words<E>::names));
        return e;
    }
    template <typename E>
    E optional_enum(std::string_view key, E fallback) { return optional_enum<E>(key).value_or(fallback); }
    template <typename E>
    E required_enum(std::string_view key, E fallback) {
        if (!has(key)) return missing(key), fallback;
        return optional_enum<E>(key, fallback);
    }

    std::vector<RecordReader> records(std::string_view key);
    std::optional<RecordReader> record(std::string_view key);  // null counts as absent
    ValueMap free_map(std::string_view key);
    // Every field nobody asked for, kept for the writer.
    ValueMap unknown();

    template <typename Fn>
    auto list(std::string_view key, Fn&& read) {
        std::vector<decltype(read(*this))> out;
        std::vector<RecordReader> all = records(key);
        out.reserve(all.size());
        for (RecordReader& r : all) out.push_back(read(r));
        return out;
    }

    void error(std::string_view code, std::string_view key, std::string message) const;  // at field `key`; "": here
    void missing(std::string_view key) const;

private:
    RecordReader(const RecordReader* parent, std::string_view key, std::ptrdiff_t index)
        : parent_(parent), key_(key), index_(index), entry_(parent->entry_), findings_(parent->findings_) {}
    void open(const Value* v);
    void wrong_type(std::string_view key, std::string_view expected, const Value& found) const;
    const Array* array(std::string_view key);

    const Object* object_ = nullptr;
    std::vector<bool> used_;
    const RecordReader* parent_ = nullptr;
    std::string_view key_;
    std::ptrdiff_t index_ = -1;
    std::string_view entry_;
    Findings* findings_ = nullptr;
};

// How a record is written: as the format has it, or with the fields that have their default too, for a reader that does
// not know the defaults (the Java records).
enum class Form { kCanonical, kFull };

// Fields in the order they are put. What is absent, empty or its default is left out.
class RecordWriter {
public:
    explicit RecordWriter(Form form = Form::kCanonical) : form_(form) {}

    RecordWriter& put(std::string_view key, Value v);
    RecordWriter& text(std::string_view key, const std::string& s) { return s.empty() ? *this : put(key, s); }
    RecordWriter& text(std::string_view key, const std::optional<std::string>& s) { return s ? put(key, *s) : *this; }
    template <typename T>
    RecordWriter& put_unless(std::string_view key, const T& v, const T& fallback) {
        return v == fallback && form_ == Form::kCanonical ? *this : put(key, Value(v));
    }
    template <typename E>
    RecordWriter& word_unless(std::string_view key, E e, E fallback) {
        return e == fallback && form_ == Form::kCanonical ? *this : put(key, word(e));
    }
    RecordWriter& texts(std::string_view key, const std::vector<std::string>& v);
    RecordWriter& map(std::string_view key, const ValueMap& m);
    template <typename T, typename Fn>
    RecordWriter& list(std::string_view key, const std::vector<T>& items, Fn&& write) {
        if (items.empty()) return *this;
        Array out;
        out.reserve(items.size());
        for (const T& item : items) out.push_back(write(item));
        return put(key, std::move(out));
    }
    // Fields that are already there win.
    RecordWriter& unknown(const ValueMap& m);
    Form form() const { return form_; }
    Value build() { return std::move(fields_); }

private:
    Form form_;
    Object fields_;
};

// Java's canonical orders: sorted, without duplicates; sorted by a key, equal ones as they were.
std::vector<std::string> sorted_unique(std::vector<std::string> v);

}  // namespace mason::ui
