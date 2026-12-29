#include "uidoc/texture_files.hpp"

#include "core/log.hpp"
#include "core/value.hpp"
#include "omformat/zip_archive.hpp"
#include "uidoc/images.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <stdexcept>

namespace mason::editor::uidoc {

namespace {

using cenda::omformat::ZipEntry;

std::string text_of(const ZipEntry& e) { return {reinterpret_cast<const char*>(e.data.data()), e.data.size()}; }

void put_text(ZipEntry& e, std::string_view text) {
    const std::span bytes = std::as_bytes(std::span(text));
    e.data.assign(bytes.begin(), bytes.end());
}

struct Content {
    std::vector<ZipEntry> entries;
    std::size_t texture = 0, manifest = 0;
    Value fields;  // of the manifest
};

std::optional<Content> content_of(const TextureContainer& c, const std::string& file) {
    Content out;
    try {
        out.entries = cenda::omformat::read_zip(std::as_bytes(std::span(file)));
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto place = [&](const std::string& name) { return static_cast<std::size_t>(std::ranges::find(out.entries, name, &ZipEntry::name) - out.entries.begin()); };
    out.texture = place(c.texture);
    out.manifest = place(c.manifest);
    if (out.texture == out.entries.size() || out.manifest == out.entries.size()) return std::nullopt;
    auto fields = parse_json(text_of(out.entries[out.manifest]));
    if (!fields || !fields->object()) return std::nullopt;
    out.fields = std::move(*fields);
    return out;
}

// As java.time.Instant prints it: with 0, 3, 6 or 9 digits of a second.
std::string instant_now() {
    const auto now = std::chrono::time_point_cast<std::chrono::microseconds>(std::chrono::system_clock::now());
    const auto day = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day date(day);
    const long long us = (now - day).count(), s = us / 1'000'000, part = us % 1'000'000;
    std::string out = std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()), s / 3600,
                                  s / 60 % 60, s % 60);
    if (part % 1000 != 0) out += std::format(".{:06}", part);
    else if (part != 0) out += std::format(".{:03}", part / 1000);
    return out + "Z";
}

void set_at(Value& fields, std::string_view pointer, Value v) {
    if (pointer.empty()) return;
    const std::size_t end = pointer.rfind('/');
    Value* at = &fields;
    for (std::size_t from = 1; from <= end;) {
        const std::size_t next = pointer.find('/', from);
        at = at->find(pointer.substr(from, next - from));
        if (at == nullptr || !at->object()) return;
        from = next + 1;
    }
    at->set(pointer.substr(end + 1), std::move(v));
}

std::string name_of(const fs::path& p) { return to_utf8(p.filename()); }

std::string content_or_throw(const fs::path& file) {
    auto content = read_file(file);
    if (!content) throw std::runtime_error(name_of(file) + " cannot be read");
    return std::move(*content);
}

void write_or_throw(const fs::path& file, std::string_view content) {
    std::string error;
    if (!write_file(file, content, &error)) throw std::runtime_error(error);
}

const TextureContainer& known_container(const fs::path& file, const Containers& known) {
    const TextureContainer* c = container_of(name_of(file), known);
    if (c == nullptr) throw std::runtime_error("No texture container is registered for " + name_of(file));
    return *c;
}

}  // namespace

const TextureContainer* container_of(std::string_view file_name, const Containers& known) {
    const std::string name = lower(file_name);
    const auto it = std::ranges::find_if(known, [&](const TextureContainer& c) { return name.ends_with(c.extension); });
    return it == known.end() ? nullptr : &*it;
}

std::optional<std::string> unwrap_texture(const TextureContainer& c, const std::string& file) {
    const auto content = content_of(c, file);
    return content ? std::optional(text_of(content->entries[content->texture])) : std::nullopt;
}

std::optional<std::string> rewrap_texture(const TextureContainer& c, const std::string& file, const std::string& omt) {
    auto content = content_of(c, file);
    if (!content) return std::nullopt;
    set_at(content->fields, c.checksum, author::Bytes(omt).sha256());
    set_at(content->fields, c.written, instant_now());
    put_text(content->entries[content->manifest], write_json(content->fields));
    put_text(content->entries[content->texture], omt);
    content->entries[content->texture].precompressed = true;  // it is a ZIP itself
    const std::vector<std::byte> out = cenda::omformat::write_zip(content->entries);
    return std::string(reinterpret_cast<const char*>(out.data()), out.size());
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

fs::path omt_source_for(const fs::path& container, const Containers& known) {
    const fs::path omt = omt_sibling_of(container, known);
    const auto embedded = unwrap_texture(known_container(container, known), content_or_throw(container));
    if (!embedded) throw std::runtime_error(name_of(container) + " is not a readable texture container");
    if (!fs::is_regular_file(omt)) {
        write_or_throw(omt, *embedded);
    } else if (fs::last_write_time(container) > fs::last_write_time(omt) && read_file(omt) != embedded) {
        fs::path stale = omt;
        stale += ".stale";
        fs::copy_file(omt, stale, fs::copy_options::overwrite_existing);
        write_or_throw(omt, *embedded);
        log_warning("{} is newer than its layered source; refreshed {} (previous layers kept as {})", name_of(container), name_of(omt), name_of(stale));
    }
    return omt;
}

fs::path omt_sibling_of(const fs::path& container, const Containers& known) {
    const std::string name = name_of(container);
    const TextureContainer* c = container_of(name, known);
    const std::size_t dot = name.rfind('.');
    const std::size_t stem = c != nullptr ? name.size() - c->extension.size() : dot != std::string::npos && dot > 0 ? dot : name.size();
    return container.parent_path() / from_utf8(name.substr(0, stem) + ".omt");
}

std::optional<fs::path> container_sibling_of(const fs::path& omt, const Containers& known) {
    const std::string name = name_of(omt);
    if (!lower(name).ends_with(".omt")) return std::nullopt;
    for (const TextureContainer& c : known) {
        fs::path file = omt.parent_path() / from_utf8(name.substr(0, name.size() - 4) + c.extension);
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) return file;
    }
    return std::nullopt;
}

void rewrap_container(const fs::path& container, const fs::path& omt, const Containers& known) {
    const auto file = rewrap_texture(known_container(container, known), content_or_throw(container), content_or_throw(omt));
    if (!file) throw std::runtime_error("Could not re-export " + name_of(container) + " from " + name_of(omt));
    write_or_throw(container, *file);
}

std::string TextureLinks::edit(const EditableTexture& t, const Open& open, const Containers& known) {
    if (!t.ok()) return t.problem;
    if (!open) return "The Texture Editor is not available";
    if (!t.container) return open(t.file);
    fs::path omt;
    try {
        omt = omt_source_for(t.file, known);
    } catch (const std::exception& e) {
        return "Cannot open the layered source of " + name_of(t.file) + ": " + e.what();
    }
    opened_[normalized(omt)] = t.file;
    return open(omt);
}

std::vector<fs::path> TextureLinks::saved(const fs::path& file, const Containers& known) const {
    std::vector<fs::path> changed{file};
    if (const auto container = container_for(file, known)) {
        rewrap_container(*container, file, known);
        changed.push_back(*container);
    }
    return changed;
}

std::optional<fs::path> TextureLinks::container_for(const fs::path& omt, const Containers& known) const {
    const auto it = opened_.find(normalized(omt));
    return it != opened_.end() ? std::optional(it->second) : container_sibling_of(omt, known);
}

}  // namespace mason::editor::uidoc
