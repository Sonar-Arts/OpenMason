#include "asset/container.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <stdexcept>

namespace mason::editor::asset {

namespace {

void log_all(const std::vector<std::string>& notes) {
    for (const std::string& line : notes) log_warning("{}", line);
}

}  // namespace

AssetState read_container(const AssetContainer& c, std::span<const std::byte> file, const std::string& name) {
    std::vector<std::string> notes;
    AssetState out;
    static_cast<Contents&>(out) = read(c, file, name, Check::none, &notes);
    log_all(notes);
    return out;
}

std::string write_container(const AssetContainer& c, const AssetState& s) { return write(c, s); }

std::vector<FxBinding> known_fx_bindings(const Value& list) {
    std::vector<std::string> notes;
    std::vector<FxBinding> out = read_fx_bindings(list, nullptr, &notes);
    log_all(notes);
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

std::string human_bytes(std::size_t n) {
    constexpr std::size_t kKilo = 1024, kMega = kKilo * 1024;
    if (n < kKilo) return std::to_string(n) + " B";
    const std::size_t unit = n < kMega ? kKilo : kMega;
    const std::size_t tenths = (20 * n + unit) / (2 * unit);  // half up, as Java rounds
    return std::format("{}.{} {}", tenths / 10, tenths % 10, unit == kKilo ? "KB" : "MB");
}

std::string folder_part(const AssetContainer& c, const AssetState& s) {
    const std::string_view key = std::string_view(c.folder_by).substr(c.folder_by.empty() ? 0 : 1);
    const auto field = std::ranges::find(c.fields, key, [](const auto& f) { return std::string_view(f.first); });
    if (field == c.fields.end()) return s.manifest.at_pointer(c.folder_by).as_string();
    if (word_of(field->second).word == "$type") return s.type;
    const Value& there = s.manifest.at_pointer(c.folder_by);
    const Value* usual = field->second.find("keep");
    return there.is_null() && usual != nullptr ? usual->as_string() : there.as_string();
}

}  // namespace mason::editor::asset
