// A game's settings as typed C++ values over mason/settings.h, which holds them, applies their rules and reads and writes the
// file.
//
//     mason::host::Settings store;
//     mason::host::Setting<float>& volume = store.add<float>("masterVolume", 1.0f, {.min = 0, .max = 1});
//     mason::host::Setting<std::string>& tone = store.add<std::string>("toneMapping", "aces", {.choices = {"aces", "agx"}});
//     store.load("settings.json");
//     volume.get();
//
// A setting is a bool, int32_t, float, std::string, std::optional<std::string> (a text that may be missing) or Lists (named
// lists of texts: key bindings). Any thread may use them. Listeners run on the thread that made the change, once all of the
// change (a whole file) is in place.
#pragma once

#include "mason/host/error.hpp"
#include "mason/settings.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace mason::host {

// In the order of the file.
using Lists = std::vector<std::pair<std::string, std::vector<std::string>>>;

// What a value may be; see mst_setting. flags: MST_IGNORE_CASE ... MST_RETIRED.
struct SettingRule {
    double min = -std::numeric_limits<double>::infinity();
    double max = std::numeric_limits<double>::infinity();
    double step = 0;
    std::vector<std::string> choices = {};
    int32_t flags = 0;
};

namespace detail {

template <class T>
inline constexpr bool is_number = std::is_same_v<T, bool> || std::is_same_v<T, int32_t> || std::is_same_v<T, float>;

template <class T>
inline constexpr bool is_setting =
    is_number<T> || std::is_same_v<T, std::string> || std::is_same_v<T, std::optional<std::string>> || std::is_same_v<T, Lists>;

inline void write_json(std::string& out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(c));
            out += code;
        } else {
            out += c;
        }
    }
    out += '"';
}

inline std::string lists_to_json(const Lists& lists) {
    std::string out = "{";
    for (const auto& [name, texts] : lists) {
        if (out.size() > 1) out += ',';
        write_json(out, name);
        out += ":[";
        for (size_t i = 0; i < texts.size(); i++) {
            if (i > 0) out += ',';
            write_json(out, texts[i]);
        }
        out += ']';
    }
    return out + "}";
}

// Reads what the store wrote: it has checked that this is an object of lists of texts.
class ListsReader {
public:
    explicit ListsReader(std::string_view json) : json_(json) {}

    Lists read() {
        Lists out;
        expect('{');
        while (!take('}')) {
            if (!out.empty()) expect(',');
            std::string name = text();
            expect(':');
            expect('[');
            std::vector<std::string> texts;
            while (!take(']')) {
                if (!texts.empty()) expect(',');
                texts.push_back(text());
            }
            out.emplace_back(std::move(name), std::move(texts));
        }
        return out;
    }

private:
    char next() {
        if (at_ >= json_.size()) throw Error("lists of settings: the text ends early");
        return json_[at_++];
    }

    bool take(char c) {
        while (at_ < json_.size() && (json_[at_] == ' ' || json_[at_] == '\n' || json_[at_] == '\r' || json_[at_] == '\t')) at_++;
        if (at_ >= json_.size() || json_[at_] != c) return false;
        at_++;
        return true;
    }

    void expect(char c) {
        if (!take(c)) throw Error(std::string("lists of settings: expected ") + c);
    }

    uint32_t code() {
        uint32_t value = 0;
        for (int i = 0; i < 4; i++) {
            const char c = next();
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) throw Error("lists of settings: a broken \\u");
            value = value * 16 + static_cast<uint32_t>(digit);
        }
        return value;
    }

    static void append(std::string& out, uint32_t point) {
        const auto byte = [&](uint32_t b) { out += static_cast<char>(static_cast<unsigned char>(b)); };
        if (point < 0x80) {
            byte(point);
        } else if (point < 0x800) {
            byte(0xC0 | point >> 6);
            byte(0x80 | (point & 63));
        } else if (point < 0x10000) {
            byte(0xE0 | point >> 12);
            byte(0x80 | (point >> 6 & 63));
            byte(0x80 | (point & 63));
        } else {
            byte(0xF0 | point >> 18);
            byte(0x80 | (point >> 12 & 63));
            byte(0x80 | (point >> 6 & 63));
            byte(0x80 | (point & 63));
        }
    }

    std::string text() {
        expect('"');
        std::string out;
        while (true) {
            char c = next();
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            c = next();
            switch (c) {
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t point = code();
                    if (point >= 0xD800 && point < 0xDC00 && json_.substr(at_, 2) == "\\u") {
                        at_ += 2;
                        point = 0x10000 + ((point - 0xD800) << 10) + (code() - 0xDC00);
                    }
                    append(out, point);
                    break;
                }
                default: out += c;
            }
        }
    }

    std::string_view json_;
    size_t at_ = 0;
};

class SettingBase {
public:
    virtual ~SettingBase() = default;
    SettingBase(const SettingBase&) = delete;
    SettingBase& operator=(const SettingBase&) = delete;

    const std::string& name() const { return name_; }

    // Takes the value from the store; under its lock.
    virtual void refresh() = 0;
    virtual void tell() = 0;

protected:
    explicit SettingBase(std::string name) : name_(std::move(name)) {}

private:
    std::string name_;
};

// The store and its lock. Every call into the store is under it.
struct SettingsCore {
    mst_store* store = mst_create();
    mutable std::mutex mutex;
    std::function<void(const std::string&)> warn;

    SettingsCore() {
        if (store == nullptr) throw std::bad_alloc();
    }
    ~SettingsCore() { mst_destroy(store); }
    SettingsCore(const SettingsCore&) = delete;
    SettingsCore& operator=(const SettingsCore&) = delete;
};

}  // namespace detail

template <class T>
class Setting final : public detail::SettingBase {
public:
    Setting(detail::SettingsCore& core, std::string name, int32_t index, bool chosen)
        : SettingBase(std::move(name)), core_(core), index_(index), chosen_(chosen) {}

    // A plain read for a number, cheap enough for every frame; a copy for a text.
    T get() const {
        if constexpr (detail::is_number<T>) {
            return value_.load(std::memory_order_relaxed);
        } else {
            const std::lock_guard lock(core_.mutex);
            return value_;
        }
    }

    // Takes the value under the setting's rule: brought into its range, an unknown choice replaced by the default, a number that
    // is not finite refused. Returns whether the setting has another value now; its listeners have been called then.
    bool set(const T& value) {
        std::string warning;
        bool changed = false;
        {
            const std::lock_guard lock(core_.mutex);
            const int32_t result = give(value, mst_set_number, mst_set_text);
            if (result < 0) {
                warning = "setting '" + name() + "' " + mst_last_error() + "; ignored";
            } else {
                changed = (result & MST_CHANGED) != 0;
                if (changed) refresh();
                if constexpr (std::is_same_v<T, std::string>) {
                    if ((result & MST_ADJUSTED) != 0 && chosen_ && !same_letters(value, value_)) {
                        warning = "setting '" + name() + "' has no choice '" + value + "'; using '" + value_ + "'";
                    }
                }
            }
        }
        if (!warning.empty() && core_.warn) core_.warn(warning);
        if (changed) tell();
        return changed;
    }

    // Back to the default.
    bool reset() {
        {
            const std::lock_guard lock(core_.mutex);
            if (mst_reset(core_.store, index_) != MST_CHANGED) return false;
            refresh();
        }
        tell();
        return true;
    }

    // Why the value breaks the setting's rule, worded to follow its name ("must be between 30 and 260"), or nothing.
    std::optional<std::string> problem(const T& value) const {
        const std::lock_guard lock(core_.mutex);
        if (give(value, mst_check_number, mst_check_text) == MST_OK) return std::nullopt;
        return std::string(mst_last_error());
    }

    // Called with the new value after every change. Not to be added while another thread changes the setting.
    void on_change(std::function<void(const T&)> listener) { listeners_.push_back(std::move(listener)); }

    void refresh() override {
        if constexpr (detail::is_number<T>) {
            const double number = mst_number(core_.store, index_);
            if constexpr (std::is_same_v<T, bool>) {
                value_.store(number != 0, std::memory_order_relaxed);
            } else {
                value_.store(static_cast<T>(number), std::memory_order_relaxed);
            }
        } else {
            const char* text = mst_text(core_.store, index_);
            if constexpr (std::is_same_v<T, Lists>) {
                value_ = detail::ListsReader(text).read();
            } else if constexpr (std::is_same_v<T, std::optional<std::string>>) {
                value_ = *text == '\0' ? std::nullopt : std::optional<std::string>(text);
            } else {
                value_ = text;
            }
        }
    }

    void tell() override {
        const T now = get();
        for (const auto& listener : listeners_) listener(now);
    }

    static std::string to_text(const T& value) {
        if constexpr (std::is_same_v<T, Lists>) {
            return detail::lists_to_json(value);
        } else if constexpr (std::is_same_v<T, std::optional<std::string>>) {
            return value.value_or("");
        } else if constexpr (std::is_same_v<T, std::string>) {
            return value;
        } else {
            return {};
        }
    }

private:
    static bool same_letters(std::string_view a, std::string_view b) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) { return lower(x) == lower(y); });
    }

    template <class Number, class Text>
    int32_t give(const T& value, Number number, Text text) const {
        if constexpr (detail::is_number<T>) {
            return number(core_.store, index_, static_cast<double>(value));
        } else {
            return text(core_.store, index_, to_text(value).c_str());
        }
    }

    detail::SettingsCore& core_;
    int32_t index_;
    bool chosen_;  // one of several choices
    std::conditional_t<detail::is_number<T>, std::atomic<T>, T> value_{};
    std::vector<std::function<void(const T&)>> listeners_;
};

class Settings {
public:
    // warn hears of values that were refused or replaced; without one they go to stderr.
    explicit Settings(std::function<void(const std::string&)> warn = {}) {
        core_.warn = warn ? std::move(warn) : [](const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); };
    }

    // Declares a setting; the file lists them in this order. It lives as long as the store. Throws Error for a name that is
    // taken or a default that breaks the setting's own rule. Declare all of them before other threads come in.
    template <class T>
    Setting<T>& add(std::string name, const std::type_identity_t<T>& initial = {}, const SettingRule& rule = {}) {
        static_assert(detail::is_setting<T>, "a setting is a bool, int32_t, float, std::string, std::optional<std::string> or Lists");
        std::vector<const char*> choices;
        for (const std::string& choice : rule.choices) choices.push_back(choice.c_str());
        const std::string text = Setting<T>::to_text(initial);
        mst_setting d{};
        d.name = name.c_str();
        d.flags = rule.flags;
        d.min = rule.min;
        d.max = rule.max;
        d.step = rule.step;
        if constexpr (detail::is_number<T>) {
            d.type = std::is_same_v<T, bool> ? MST_BOOL : std::is_same_v<T, float> ? MST_FLOAT : MST_INT;
            d.number = static_cast<double>(initial);
        } else {
            d.type = std::is_same_v<T, Lists> ? MST_LISTS : MST_TEXT;
            if constexpr (std::is_same_v<T, std::optional<std::string>>) d.flags |= MST_OPTIONAL;
            d.text = text.c_str();
        }
        if (!choices.empty()) {
            d.choices = choices.data();
            d.choice_count = static_cast<int32_t>(choices.size());
        }
        const std::lock_guard lock(core_.mutex);
        const int32_t index = mst_add(core_.store, &d);
        if (index < 0) throw Error(mst_last_error());
        auto setting = std::make_unique<Setting<T>>(core_, std::move(name), index, !choices.empty());
        setting->refresh();
        Setting<T>& out = *setting;
        settings_.push_back(std::move(setting));
        return out;
    }

    // False when there is no such file. Throws Error when it cannot be read or is no JSON object; nothing has changed then.
    // Single values that are wrong are reported to `warn`, and the rest of the file still counts.
    bool load(const std::filesystem::path& file) {
        const std::string path = utf8(file);
        return read(path, [&] { return mst_load(core_.store, path.c_str()); }) != MST_ERR_MISSING;
    }

    void load_json(std::string_view json) {
        read("settings", [&] { return mst_read(core_.store, json.data(), static_cast<int64_t>(json.size())); });
    }

    // Replaces the file once the new one is complete. Throws Error when it cannot be written.
    void save(const std::filesystem::path& file) {
        const std::string path = utf8(file);
        const std::lock_guard lock(core_.mutex);
        if (mst_save(core_.store, path.c_str()) < 0) throw Error(path + ": " + mst_last_error());
    }

    std::string to_json() const {
        const std::lock_guard lock(core_.mutex);
        const char* json = mst_write(core_.store);
        if (json == nullptr) throw std::bad_alloc();
        return json;
    }

private:
    static std::string utf8(const std::filesystem::path& file) {
        const std::u8string text = file.u8string();
        return {reinterpret_cast<const char*>(text.data()), text.size()};
    }

    template <class Read>
    int32_t read(const std::string& what, const Read& from) {
        std::vector<detail::SettingBase*> changed;
        std::string problems;
        int32_t result = 0;
        {
            const std::lock_guard lock(core_.mutex);
            const int64_t before = mst_revision(core_.store);
            result = from();
            if (result < 0 && result != MST_ERR_MISSING) throw Error(what + ": " + mst_last_error());
            if (result > 0) problems = mst_problems(core_.store);
            std::vector<int32_t> numbers(settings_.size() + 1);
            const int32_t count = mst_changed(core_.store, before, numbers.data(), static_cast<int32_t>(settings_.size()));
            for (int32_t i = 0; i < count; i++) {
                changed.push_back(settings_[static_cast<size_t>(numbers[static_cast<size_t>(i)])].get());
                changed.back()->refresh();
            }
        }
        for (size_t at = 0; at < problems.size();) {
            const size_t end = std::min(problems.find('\n', at), problems.size());
            if (end > at && core_.warn) core_.warn(what + ": " + problems.substr(at, end - at));
            at = end + 1;
        }
        for (detail::SettingBase* setting : changed) setting->tell();
        return result;
    }

    detail::SettingsCore core_;
    std::vector<std::unique_ptr<detail::SettingBase>> settings_;
};

}  // namespace mason::host
