// The Mason settings store (mason/settings.h).

#include "mason/settings.h"

#include "json_util.hpp"
#include "omo_json.hpp"  // the JSON layout of every file the engine's Java side ever wrote

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
namespace json = cenda::omformat::json;
using cenda::omformat::jackson::Writer;

namespace {

thread_local std::string t_error;

int32_t fail(int32_t code, std::string why) {
    t_error = std::move(why);
    return code;
}

struct Value {
    double number = 0;  // BOOL 0 / 1, INT, FLOAT (always a float's value)
    std::string text;   // TEXT; LISTS as compact JSON
    bool operator==(const Value&) const = default;
};

struct Setting {
    std::string name;
    int32_t type = MST_BOOL;
    int32_t flags = 0;
    double min = 0, max = 0, step = 0;
    std::vector<std::string> choices;
    Value fallback, value;
    int64_t changed = 0;

    bool has(int32_t flag) const { return (flags & flag) != 0; }
    bool numeric() const { return type == MST_INT || type == MST_FLOAT; }
    bool textual() const { return type == MST_TEXT || type == MST_LISTS; }
};

std::string number_text(double v) {
    char buf[32];
    // A whole number in full ("260"), never "2.6e+02".
    const bool whole = v == std::rint(v) && std::abs(v) < 1e15;
    const auto r = whole ? std::to_chars(buf, buf + sizeof buf, static_cast<int64_t>(v))
                         : std::to_chars(buf, buf + sizeof buf, v);
    return {buf, r.ptr};
}

// Compared as what the setting holds: the float nearest 0.6 is above 0.6 and still within 0 .. 0.6.
bool in_range(const Setting& s, double v) {
    if (s.type == MST_FLOAT) {
        const auto f = static_cast<float>(v);
        return f >= static_cast<float>(s.min) && f <= static_cast<float>(s.max);
    }
    return v >= s.min && v <= s.max;
}

std::string range_rule(const Setting& s) {
    if (std::isinf(s.min)) return "must be at most " + number_text(s.max);
    if (std::isinf(s.max)) return "must be at least " + number_text(s.min);
    return "must be between " + number_text(s.min) + " and " + number_text(s.max);
}

std::string choice_rule(const Setting& s) {
    std::string out = "must be one of ";
    for (std::size_t i = 0; i < s.choices.size(); ++i) {
        if (i > 0) out += ", ";
        out += s.choices[i];
    }
    return out;
}

bool blank(std::string_view text) { return text.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos; }

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same_ignoring_case(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

// Brings a number under its setting's rule. False = refused, with the reason in `why`.
bool take_number(const Setting& s, double v, Value& out, std::string& why) {
    if (!std::isfinite(v)) {
        why = "must be a finite number";
        return false;
    }
    if (s.type == MST_BOOL) {
        out.number = v != 0 ? 1 : 0;
        return true;
    }
    if (s.type == MST_INT && v != std::rint(v)) {
        why = "must be a whole number";
        return false;
    }
    v = std::clamp(v, s.min, s.max);
    if (s.step > 0) {
        const double base = std::isinf(s.min) ? 0 : s.min;
        v = base + std::floor((v - base) / s.step + 0.5) * s.step;
        if (v > s.max) v -= s.step;
    }
    if (s.type == MST_FLOAT) {
        const auto f = static_cast<float>(v);
        if (!std::isfinite(f)) {
            why = "must be a finite number";
            return false;
        }
        v = f;
    } else if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) {
        why = "is too large";
        return false;
    }
    out.number = v;
    return true;
}

// {"name": ["text", ...]} without whatever does not fit that shape, as compact JSON.
bool take_lists(yyjson_val* root, Value& out, std::string& why) {
    if (!yyjson_is_obj(root)) {
        why = "must be an object of lists";
        return false;
    }
    json::MutDocPtr doc(yyjson_mut_doc_new(nullptr));
    if (!doc) throw std::bad_alloc();
    yyjson_mut_val* lists = yyjson_mut_obj(doc.get());
    yyjson_mut_doc_set_root(doc.get(), lists);
    std::size_t i = 0, n = 0;
    yyjson_val *key = nullptr, *value = nullptr;
    yyjson_obj_foreach(root, i, n, key, value) {
        if (!yyjson_is_arr(value)) continue;
        yyjson_mut_val* list = yyjson_mut_arr(doc.get());
        std::size_t j = 0, m = 0;
        yyjson_val* entry = nullptr;
        yyjson_arr_foreach(value, j, m, entry) {
            if (yyjson_is_str(entry)) yyjson_mut_arr_add_strn(doc.get(), list, yyjson_get_str(entry), yyjson_get_len(entry));
        }
        yyjson_mut_obj_add(lists, yyjson_mut_strn(doc.get(), yyjson_get_str(key), yyjson_get_len(key)), list);
    }
    std::size_t length = 0;
    const json::CharPtr text(yyjson_mut_write(doc.get(), 0, &length));
    if (!text) throw std::bad_alloc();
    out.text.assign(text.get(), length);
    return true;
}

bool take_text(const Setting& s, std::string_view v, Value& out, std::string& why) {
    if (s.type == MST_LISTS) {
        const json::DocPtr doc(yyjson_read(v.data(), v.size(), 0));
        return take_lists(doc ? yyjson_doc_get_root(doc.get()) : nullptr, out, why);
    }
    if (!s.choices.empty()) {
        for (const std::string& choice : s.choices) {
            if (s.has(MST_IGNORE_CASE) ? same_ignoring_case(choice, v) : choice == v) {
                out.text = choice;
                return true;
            }
        }
        out.text = s.fallback.text;
    } else if (blank(v) && s.has(MST_REQUIRED)) {
        out.text = s.fallback.text;
    } else if (blank(v) && s.has(MST_OPTIONAL)) {
        out.text.clear();
    } else {
        out.text = v;
    }
    return true;
}

fs::path from_utf8(const char* text) {
    const std::string_view s(text);
    return fs::path(std::u8string(s.begin(), s.end()));
}

}  // namespace

struct mst_store {
    std::vector<Setting> settings;
    std::unordered_map<std::string, int32_t> by_name;
    int64_t revision = 0;
    std::string problems;
    std::string written;

    Setting* at(int32_t i) {
        return i >= 0 && static_cast<std::size_t>(i) < settings.size() ? &settings[static_cast<std::size_t>(i)] : nullptr;
    }
    const Setting* at(int32_t i) const { return const_cast<mst_store*>(this)->at(i); }

    int32_t put(Setting& s, Value v) {
        if (v == s.value) return 0;
        s.value = std::move(v);
        s.changed = ++revision;
        return MST_CHANGED;
    }

    void problem(const Setting& s, std::string_view what) {
        problems += s.name;
        problems += ' ';
        problems += what;
        problems += '\n';
    }

    // One value of the file. Returns how many problems it had (0 or 1).
    int32_t read(Setting& s, yyjson_val* v) {
        Value taken;
        std::string why;
        bool adjusted = false;
        switch (s.type) {
            case MST_BOOL:
                if (!yyjson_is_bool(v)) {
                    why = "must be true or false";
                } else {
                    taken.number = yyjson_get_bool(v) ? 1 : 0;
                }
                break;
            case MST_INT:
            case MST_FLOAT: {
                if (!yyjson_is_num(v)) {
                    why = "must be a number";
                    break;
                }
                double n = yyjson_get_num(v);
                if (s.type == MST_INT) {
                    n = std::trunc(n);
                    if (n < std::numeric_limits<int32_t>::min() || n > std::numeric_limits<int32_t>::max()) {
                        why = "is too large";
                        break;
                    }
                }
                // A value between two steps is rounded without a word, as mst_check_number accepts it.
                if (take_number(s, n, taken, why)) adjusted = !in_range(s, n);
                break;
            }
            case MST_TEXT: {
                const std::string_view text(yyjson_is_str(v) ? yyjson_get_str(v) : "", yyjson_get_len(v));
                if (!yyjson_is_str(v) || text.find('\0') != std::string_view::npos) {
                    why = "must be a text";
                } else if (take_text(s, text, taken, why)) {
                    adjusted = !s.choices.empty() && !same_ignoring_case(taken.text, text);
                }
                break;
            }
            default:
                take_lists(v, taken, why);
                break;
        }
        if (!why.empty()) {
            problem(s, why + "; ignored");
            return 1;
        }
        if (adjusted) {
            problem(s, (s.numeric() ? range_rule(s) + "; using " + number_text(taken.number)
                                    : choice_rule(s) + "; using " + taken.text));
        }
        put(s, std::move(taken));
        return adjusted ? 1 : 0;
    }

    void write(Writer& w, const Setting& s) const {
        w.key(s.name);
        switch (s.type) {
            case MST_BOOL:
                w.boolean(s.value.number != 0);
                break;
            case MST_INT:
                w.integer(static_cast<int64_t>(s.value.number));
                break;
            case MST_FLOAT:
                w.number(static_cast<float>(s.value.number));
                break;
            case MST_TEXT:
                if (s.has(MST_OPTIONAL) && s.value.text.empty()) {
                    w.null();
                } else {
                    w.string(s.value.text);
                }
                break;
            default: {
                const json::DocPtr doc(yyjson_read(s.value.text.data(), s.value.text.size(), 0));
                if (!doc) throw std::bad_alloc();
                w.value(yyjson_doc_get_root(doc.get()));
            }
        }
    }

    const std::string& write_all() {
#ifdef _WIN32
        Writer w(true);
#else
        Writer w(false);
#endif
        w.begin_object();
        for (const Setting& s : settings) {
            if (s.has(MST_RETIRED) || (s.has(MST_OMIT_DEFAULT) && s.value == s.fallback)) continue;
            write(w, s);
        }
        w.end_object();
        written = w.take();
        return written;
    }
};

namespace {

// Runs a call that may allocate; no exception crosses the C boundary.
template <typename F>
auto guarded(decltype(std::declval<F>()()) on_failure, F&& call) noexcept -> decltype(call()) {
    try {
        t_error.clear();
        return call();
    } catch (const std::exception&) {
        t_error.clear();  // the message could not be allocated either
        return on_failure;
    }
}

int32_t unknown(int32_t setting) { return fail(MST_ERR_ARG, "no setting " + std::to_string(setting) + " of this type"); }

}  // namespace

extern "C" {

int32_t mst_abi_version(void) { return MST_ABI_VERSION; }

const char* mst_last_error(void) { return t_error.c_str(); }

mst_store* mst_create(void) { return new (std::nothrow) mst_store; }

void mst_destroy(mst_store* store) { delete store; }

int32_t mst_add(mst_store* store, const mst_setting* d) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        if (store == nullptr || d == nullptr || d->name == nullptr || *d->name == '\0') {
            return fail(MST_ERR_ARG, "a setting needs a name");
        }
        Setting s;
        s.name = d->name;
        s.type = d->type;
        s.flags = d->flags;
        if (s.type < MST_BOOL || s.type > MST_LISTS) return fail(MST_ERR_ARG, s.name + " has an unknown type");
        if (store->by_name.contains(s.name)) return fail(MST_ERR_ARG, s.name + " is already a setting");
        std::string why;
        if (s.textual()) {
            if (s.has(MST_REQUIRED) && s.has(MST_OPTIONAL)) {
                return fail(MST_ERR_ARG, s.name + " cannot be both required and optional");
            }
            if (d->choice_count < 0 || (d->choice_count > 0 && (d->choices == nullptr || s.type != MST_TEXT))) {
                return fail(MST_ERR_ARG, s.name + " has bad choices");
            }
            for (int32_t i = 0; i < d->choice_count; ++i) {
                if (d->choices[i] == nullptr) return fail(MST_ERR_ARG, s.name + " has bad choices");
                s.choices.emplace_back(d->choices[i]);
            }
            const std::string_view text = d->text != nullptr ? d->text : s.type == MST_LISTS ? "{}" : "";
            if (!s.choices.empty() && std::ranges::find(s.choices, text) == s.choices.end()) {
                return fail(MST_ERR_ARG, s.name + ": the default " + choice_rule(s));
            }
            s.fallback.text = text;  // what a blank required text falls back to while it is taken itself
            if (!take_text(s, text, s.fallback, why)) return fail(MST_ERR_ARG, s.name + ": the default " + why);
        } else {
            if (s.numeric()) {
                s.min = d->min;
                s.max = d->max;
                s.step = d->step;
                if (!(s.min <= s.max) || !(s.step >= 0) || std::isinf(s.step)) {
                    return fail(MST_ERR_ARG, s.name + " has a bad range");
                }
            }
            if (!take_number(s, d->number, s.fallback, why)) return fail(MST_ERR_ARG, s.name + ": the default " + why);
        }
        s.value = s.fallback;
        const auto index = static_cast<int32_t>(store->settings.size());
        store->settings.reserve(store->settings.size() + 1);  // the last thing that can fail comes before the map
        store->by_name.emplace(s.name, index);
        store->settings.push_back(std::move(s));
        return index;
    });
}

double mst_number(const mst_store* store, int32_t setting) {
    const Setting* s = store != nullptr ? store->at(setting) : nullptr;
    return s != nullptr && !s->textual() ? s->value.number : 0;
}

const char* mst_text(const mst_store* store, int32_t setting) {
    const Setting* s = store != nullptr ? store->at(setting) : nullptr;
    return s != nullptr && s->textual() ? s->value.text.c_str() : nullptr;
}

int32_t mst_set_number(mst_store* store, int32_t setting, double value) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        Setting* s = store != nullptr ? store->at(setting) : nullptr;
        if (s == nullptr || s->textual()) return unknown(setting);
        Value taken;
        std::string why;
        if (!take_number(*s, value, taken, why)) return fail(MST_ERR_VALUE, std::move(why));
        const double given = s->type == MST_FLOAT ? static_cast<double>(static_cast<float>(value)) : value;
        const int32_t adjusted = taken.number != given ? MST_ADJUSTED : 0;
        return store->put(*s, std::move(taken)) | adjusted;
    });
}

int32_t mst_set_text(mst_store* store, int32_t setting, const char* value) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        Setting* s = store != nullptr ? store->at(setting) : nullptr;
        if (s == nullptr || !s->textual() || value == nullptr) return unknown(setting);
        Value taken;
        std::string why;
        if (!take_text(*s, value, taken, why)) return fail(MST_ERR_VALUE, std::move(why));
        const int32_t adjusted = s->type == MST_TEXT && taken.text != value ? MST_ADJUSTED : 0;
        return store->put(*s, std::move(taken)) | adjusted;
    });
}

int32_t mst_reset(mst_store* store, int32_t setting) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        Setting* s = store != nullptr ? store->at(setting) : nullptr;
        return s == nullptr ? unknown(setting) : store->put(*s, s->fallback);
    });
}

int32_t mst_check_number(const mst_store* store, int32_t setting, double value) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        const Setting* s = store != nullptr ? store->at(setting) : nullptr;
        if (s == nullptr || s->textual()) return unknown(setting);
        if (s->numeric() && std::isfinite(value) && !in_range(*s, value)) return fail(MST_ERR_VALUE, range_rule(*s));
        Value taken;
        std::string why;
        return take_number(*s, value, taken, why) ? MST_OK : fail(MST_ERR_VALUE, std::move(why));
    });
}

int32_t mst_check_text(const mst_store* store, int32_t setting, const char* value) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        const Setting* s = store != nullptr ? store->at(setting) : nullptr;
        if (s == nullptr || !s->textual() || value == nullptr) return unknown(setting);
        if (!s->choices.empty() && std::ranges::find(s->choices, std::string_view(value)) == s->choices.end()) {
            return fail(MST_ERR_VALUE, choice_rule(*s));
        }
        if (s->has(MST_REQUIRED) && blank(value)) return fail(MST_ERR_VALUE, "must not be blank");
        Value taken;
        std::string why;
        return take_text(*s, value, taken, why) ? MST_OK : fail(MST_ERR_VALUE, std::move(why));
    });
}

int64_t mst_revision(const mst_store* store) { return store != nullptr ? store->revision : 0; }

int32_t mst_changed(const mst_store* store, int64_t since, int32_t* out, int32_t capacity) {
    if (store == nullptr || (out == nullptr && capacity > 0)) return MST_ERR_ARG;
    int32_t count = 0;
    for (std::size_t i = 0; i < store->settings.size(); ++i) {
        if (store->settings[i].changed <= since) continue;
        if (count < capacity) out[count] = static_cast<int32_t>(i);
        ++count;
    }
    return count;
}

int32_t mst_read(mst_store* store, const char* text, int64_t length) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        if (store == nullptr || text == nullptr || length < 0) return fail(MST_ERR_ARG, "no text");
        store->problems.clear();
        std::string_view in(text, static_cast<std::size_t>(length));
        if (in.starts_with("\xEF\xBB\xBF")) in.remove_prefix(3);  // an editor's byte order mark
        // Numbers no double holds stay text and are refused by their setting instead of failing the file; what follows
        // the object is not ours to judge.
        yyjson_read_err error{};
        const json::DocPtr doc(yyjson_read_opts(const_cast<char*>(in.data()), in.size(),
                                                YYJSON_READ_BIGNUM_AS_RAW | YYJSON_READ_STOP_WHEN_DONE, nullptr, &error));
        if (!doc) {
            if (error.code == YYJSON_READ_ERROR_MEMORY_ALLOCATION) return MST_ERR_ALLOC;
            return fail(MST_ERR_DATA, std::string("not JSON: ") + (error.msg != nullptr ? error.msg : "unreadable")
                                          + " at byte " + std::to_string(error.pos));
        }
        yyjson_val* root = yyjson_doc_get_root(doc.get());
        if (!yyjson_is_obj(root)) return fail(MST_ERR_DATA, "not a JSON object");
        int32_t problems = 0;
        std::size_t i = 0, n = 0;
        yyjson_val *key = nullptr, *value = nullptr;
        yyjson_obj_foreach(root, i, n, key, value) {
            if (yyjson_is_null(value)) continue;
            const auto found = store->by_name.find(std::string(yyjson_get_str(key), yyjson_get_len(key)));
            if (found != store->by_name.end()) problems += store->read(*store->at(found->second), value);
        }
        return problems;
    });
}

int32_t mst_load(mst_store* store, const char* path) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        if (store == nullptr || path == nullptr) return fail(MST_ERR_ARG, "no file named");
        store->problems.clear();
        const fs::path file = from_utf8(path);
        std::error_code ec;
        const fs::file_status status = fs::status(file, ec);
        if (status.type() == fs::file_type::not_found) return fail(MST_ERR_MISSING, "there is no such file");
        if (fs::is_directory(status)) return fail(MST_ERR_IO, "it is a folder");
        std::ifstream in(file, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (!in.is_open() || in.bad()) return fail(MST_ERR_IO, "it could not be read");
        return mst_read(store, text.data(), static_cast<int64_t>(text.size()));
    });
}

const char* mst_problems(const mst_store* store) { return store != nullptr ? store->problems.c_str() : ""; }

const char* mst_write(mst_store* store) {
    return guarded(static_cast<const char*>(nullptr),
                   [&]() -> const char* { return store != nullptr ? store->write_all().c_str() : nullptr; });
}

int32_t mst_save(mst_store* store, const char* path) {
    return guarded(MST_ERR_ALLOC, [&]() -> int32_t {
        if (store == nullptr || path == nullptr) return fail(MST_ERR_ARG, "no file named");
        const std::string& text = store->write_all();
        std::error_code ec;
        fs::path file = from_utf8(path);
        if (const fs::path real = fs::canonical(file, ec); !ec) file = real;  // write through a link, not over it
        fs::path beside = file;
        beside += ".tmp";
        std::ofstream out(beside, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        std::string why = "it could not be written";
        if (out) {
            fs::rename(beside, file, ec);
            if (!ec) return MST_OK;
            why += ": " + ec.message();
        }
        fs::remove(beside, ec);
        return fail(MST_ERR_IO, std::move(why));
    });
}

}  // extern "C"
