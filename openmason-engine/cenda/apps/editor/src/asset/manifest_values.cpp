#include "asset/manifest_values.hpp"

#include "asset/container.hpp"
#include "omformat/omo.hpp"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace mason::editor::asset {

const Value* given(const Value& object, std::string_view key) {
    const Value* v = object.find(key);
    return v == nullptr || v->is_null() ? nullptr : v;
}

std::string text_of(const Value& v) {
    if (v.string()) return *v.string();
    if (v.boolean()) return *v.boolean() ? "true" : "false";
    if (v.is_integer()) return std::to_string(v.as_integer(0));
    return v.is_number() ? cenda::omformat::omo::java_double(v.as_number(0)) : "";
}

double number_of(const Value& v) {
    if (v.boolean()) return *v.boolean() ? 1 : 0;
    if (!v.string()) return v.as_number(0);
    const std::string text = trimmed(*v.string());
    double out = 0;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), out);
    return end.ec == std::errc{} && end.ptr == text.data() + text.size() ? out : 0;
}

bool flag_of(const Value& v) {
    if (v.string()) return trimmed(*v.string()) == "true";
    return v.boolean() ? *v.boolean() : v.as_number(0) != 0;
}

std::optional<std::string> text_at(const Value& object, std::string_view key) {
    const Value* v = given(object, key);
    return v == nullptr ? std::nullopt : std::optional(text_of(*v));
}

Value manifest_in(const std::string& zip) {
    const std::vector<cenda::omformat::ZipEntry> entries = cenda::omformat::read_zip(std::as_bytes(std::span(zip)));
    const auto found = std::ranges::find(entries, "manifest.json", &cenda::omformat::ZipEntry::name);
    if (found == entries.end()) return {};
    std::string error;
    auto manifest = parse_json({reinterpret_cast<const char*>(found->data.data()), found->data.size()}, &error);
    if (!manifest) throw std::runtime_error("manifest.json: " + error);
    return std::move(*manifest);
}

namespace {

std::vector<std::string> ids_in(const Value& list, std::string_view key) {
    std::vector<std::string> out;
    if (!list.array()) return out;
    for (const Value& e : *list.array()) {
        if (const Value* id = key.empty() ? &e : given(e, key); id != nullptr && !id->is_null()) out.push_back(text_of(*id));
    }
    return out;
}

}  // namespace

ClipInfo clip_info(const std::string& omanim) {
    ClipInfo out;
    try {
        const Value manifest = manifest_in(omanim);
        out.name = text_at(manifest, "name");
        if (const Value* v = given(manifest, "fps")) out.fps = static_cast<float>(number_of(*v));
        if (const Value* v = given(manifest, "duration")) out.duration = static_cast<float>(number_of(*v));
        if (const Value* v = given(manifest, "loop")) out.loop = flag_of(*v), out.says_loop = true;
        out.parts = manifest["requiredParts"].array() ? ids_in(manifest["requiredParts"], "") : ids_in(manifest["tracks"], "partId");
    } catch (const std::exception&) {
        // Whatever could be read counts, as for a clip that says nothing.
    }
    return out;
}

std::vector<std::string> part_ids(const std::string& omo) {
    std::vector<std::string> out;
    try {
        const Value manifest = manifest_in(omo);
        out = ids_in(manifest["parts"], "id");
        std::ranges::move(ids_in(manifest["bones"], "id"), std::back_inserter(out));  // clips may move them too
    } catch (const std::exception&) {
        out.clear();
    }
    return out;
}

std::string missing_parts(const std::vector<std::string>& wanted, const std::vector<std::string>& there) {
    std::vector<std::string> missing;
    for (const std::string& part : wanted) {
        const bool known = std::ranges::find(there, part) != there.end() || std::ranges::find(missing, part) != missing.end();
        if (!known && !trimmed(part).empty()) missing.push_back(part);
    }
    std::string out;
    for (const std::string& part : missing) out += (out.empty() ? "" : ", ") + part;
    return out;
}

std::string trimmed(std::string_view text) {
    const auto shows = [](char c) { return static_cast<unsigned char>(c) > ' '; };
    const auto first = std::ranges::find_if(text, shows);
    const auto last = std::find_if(text.rbegin(), text.rend(), shows).base();
    return first < last ? std::string(first, last) : "";
}

std::string human_bytes(std::size_t n) {
    constexpr std::size_t kKilo = 1024, kMega = kKilo * 1024;
    if (n < kKilo) return std::to_string(n) + " B";
    const std::size_t unit = n < kMega ? kKilo : kMega;
    const std::size_t tenths = (20 * n + unit) / (2 * unit);  // half up, as Java rounds
    return std::format("{}.{} {}", tenths / 10, tenths % 10, unit == kKilo ? "KB" : "MB");
}

std::string shown(float v) { return cenda::omformat::omo::java_float(v); }

double as_written(float v) {
    if (!std::isfinite(v)) return static_cast<double>(v);
    const std::string text = shown(v);
    double out = 0;
    std::from_chars(text.data(), text.data() + text.size(), out);
    return out;
}

Value& holder_of(Value& manifest, std::string_view pointer, std::string* last) {
    Value* at = &manifest;
    std::vector<std::string> names;
    for (std::size_t from = pointer.starts_with('/') ? 1 : 0; from <= pointer.size();) {
        const std::size_t end = std::min(pointer.find('/', from), pointer.size());
        std::string name;
        for (std::size_t i = from; i < end; ++i) {
            const bool escape = pointer[i] == '~' && i + 1 < end;
            name += escape ? (pointer[++i] == '1' ? '/' : '~') : pointer[i];
        }
        names.push_back(std::move(name));
        from = end + 1;
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (!at->object()) *at = Object{};
        if (i + 1 == names.size()) break;
        Value* next = at->find(names[i]);
        at = next != nullptr ? next : &at->set(names[i], Object{});
    }
    if (last != nullptr) *last = names.back();
    return *at;
}

}  // namespace mason::editor::asset
