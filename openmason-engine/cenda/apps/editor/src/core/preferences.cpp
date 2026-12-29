#include "core/preferences.hpp"

#include "core/log.hpp"

#include <charconv>

namespace mason::editor {

Preferences::Preferences(fs::path file) : file_(std::move(file)) {
    if (const auto text = read_file(file_)) values_ = parse_properties(*text);
}

std::string Preferences::text(std::string_view key, std::string_view fallback) const {
    const auto it = values_.find(std::string(key));
    return it == values_.end() ? std::string(fallback) : it->second;
}

double Preferences::number(std::string_view key, double fallback) const {
    const std::string s = text(key);
    double v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() ? v : fallback;
}

int Preferences::integer(std::string_view key, int fallback) const {
    const double v = number(key, fallback);
    return v > -2e9 && v < 2e9 ? static_cast<int>(v) : fallback;
}

bool Preferences::flag(std::string_view key, bool fallback) const {
    const std::string s = lower(text(key));
    return s == "true" ? true : s == "false" ? false : fallback;
}

void Preferences::set(std::string_view key, std::string_view value) {
    const std::string k(key);
    const auto it = values_.find(k);
    if (it != values_.end() && it->second == value) return;
    values_[k] = value;
    changed_.insert(k);
}

void Preferences::set_number(std::string_view key, double value) {
    char buf[32];
    set(key, std::string_view(buf, std::to_chars(buf, buf + sizeof buf, value).ptr));
}

void Preferences::set_float(std::string_view key, float value) {
    char buf[32];
    std::string text(buf, std::to_chars(buf, buf + sizeof buf, value).ptr);
    if (text.find_first_of(".en") == std::string::npos) text += ".0";
    set(key, text);
}

void Preferences::remove(std::string_view key) {
    const std::string k(key);
    if (values_.erase(k)) changed_.insert(k);
}

bool Preferences::save() {
    if (changed_.empty()) return true;
    // The file as it is now, with what changed here.
    Properties merged;
    if (const auto text = read_file(file_)) merged = parse_properties(*text);
    for (const std::string& key : changed_) {
        if (const auto it = values_.find(key); it != values_.end()) merged[key] = it->second;
        else merged.erase(key);
    }
    std::string error;
    if (!write_file(file_, write_properties(merged, "OpenMason Configuration"), &error)) {
        log_error("Preferences not saved: {}", error);
        return false;
    }
    values_ = std::move(merged);
    changed_.clear();
    return true;
}

}  // namespace mason::editor
