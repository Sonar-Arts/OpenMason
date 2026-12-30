#include "ui_host/texture_container.hpp"

#include "json.hpp"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <span>

namespace mason::ui::host {

std::optional<std::string> unwrap_texture(const TextureContainer& c, const std::string& file) {
    using cenda::omformat::ZipEntry;
    std::vector<ZipEntry> entries;
    try {
        entries = cenda::omformat::read_zip(std::as_bytes(std::span(file)));
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto text = [&](const std::string& name) -> std::optional<std::string> {
        const auto at = std::ranges::find(entries, name, &ZipEntry::name);
        return at == entries.end() ? std::nullopt : std::optional(std::string(reinterpret_cast<const char*>(at->data.data()), at->data.size()));
    };
    const auto manifest = text(c.manifest);
    auto texture = text(c.texture);
    if (!manifest || !texture) return std::nullopt;
    Findings findings;
    const auto fields = author::parse_json(*manifest, c.manifest, findings);
    return fields && fields->object() != nullptr ? std::move(texture) : std::nullopt;
}

std::string plain_texture(std::string bytes, const Containers& known) {
    for (const TextureContainer& c : known) {
        if (auto omt = unwrap_texture(c, bytes)) return std::move(*omt);
    }
    return bytes;
}

std::vector<std::string> extensions_of(const Containers& known) {
    std::vector<std::string> out;
    for (const TextureContainer& c : known) out.push_back(c.extension);
    return out;
}

author::SizeOf texture_sizes(const Containers& known) {
    return [known](const std::string& bytes) -> std::optional<author::Size> {
        for (const TextureContainer& c : known) {
            if (const auto omt = unwrap_texture(c, bytes)) return author::texture_size(*omt, nullptr);
        }
        return std::nullopt;
    };
}

}  // namespace mason::ui::host
