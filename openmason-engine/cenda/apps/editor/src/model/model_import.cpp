#include "model/model_import.hpp"

#include "model/handle.hpp"

#include "cenda/model_import.h"

#include <miniz.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

using Doc = Handle<co_doc, co_doc_destroy>;
using Bytes = Handle<co_bytes, co_bytes_destroy>;
using Texture = Handle<co_omt, co_omt_destroy>;
using ImportResult = Handle<co_import_result, co_import_result_destroy>;

[[noreturn]] void import_failed() {
    const char* why = co_import_last_error();
    throw std::runtime_error(why && *why ? why : "model import failed");
}

[[noreturn]] void model_failed(const char* fallback) {
    const char* why = co_last_error();
    throw std::runtime_error(why && *why ? why : fallback);
}

std::string bytes_of(const co_bytes* bytes) {
    if (!bytes) model_failed("the engine returned no bytes");
    const std::int64_t size = co_bytes_size(bytes);
    const std::uint8_t* data = co_bytes_data(bytes);
    if (size < 0 || (size > 0 && data == nullptr)) model_failed("the engine returned invalid bytes");
    if (size == 0) return {};
    return {reinterpret_cast<const char*>(data), static_cast<std::size_t>(size)};
}

// The next UTF-8 code point, or the first byte when the sequence is malformed.
std::size_t utf8_at(std::string_view text, std::size_t at, std::uint32_t& code) {
    const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(text[i])); };
    const std::uint32_t first = byte(at);
    if (first < 0x80) {
        code = first;
        return 1;
    }
    std::size_t length = 0;
    std::uint32_t value = 0, minimum = 0;
    if ((first & 0xe0u) == 0xc0u) {
        length = 2, value = first & 0x1fu, minimum = 0x80;
    } else if ((first & 0xf0u) == 0xe0u) {
        length = 3, value = first & 0x0fu, minimum = 0x800;
    } else if ((first & 0xf8u) == 0xf0u) {
        length = 4, value = first & 0x07u, minimum = 0x10000;
    } else {
        code = first;
        return 1;
    }
    if (at + length > text.size()) {
        code = first;
        return 1;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const std::uint32_t next = byte(at + i);
        if ((next & 0xc0u) != 0x80u) {
            code = first;
            return 1;
        }
        value = (value << 6) | (next & 0x3fu);
    }
    if (value < minimum || value > 0x10ffffu || (value >= 0xd800u && value <= 0xdfffu)) {
        code = first;
        return 1;
    }
    code = value;
    return length;
}

// Character.isWhitespace, as used by String.isBlank in the Java service.
bool java_whitespace(std::uint32_t c) {
    return c == 0x20 || (c >= 0x09 && c <= 0x0d) || (c >= 0x1c && c <= 0x1f) || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x2006) || (c >= 0x2008 && c <= 0x200a) || c == 0x2028 || c == 0x2029 ||
           c == 0x205f || c == 0x3000;
}

bool blank(std::string_view text) {
    if (text.empty()) return true;
    for (std::size_t i = 0; i < text.size();) {
        std::uint32_t code = 0;
        const std::size_t length = utf8_at(text, i, code);
        if (!java_whitespace(code)) return false;
        i += length;
    }
    return true;
}

std::string_view trimmed(std::string_view text) {
    // String.trim removes code units up to U+0020; all of them are one byte in UTF-8.
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= 0x20) text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= 0x20) text.remove_suffix(1);
    return text;
}

// The Java service's ASCII file-name rule, including one underscore per UTF-16 code unit.
std::string sanitize(std::string_view name) {
    if (blank(name)) return "clip";
    const std::string_view text = trimmed(name);
    constexpr std::string_view reserved = "/\\:*?\"<>|";
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        std::uint32_t code = 0;
        const std::size_t length = utf8_at(text, i, code);
        const bool replace = code < 32 || code > 126 ||
                             (code < 128 && reserved.find(static_cast<char>(code)) != std::string_view::npos);
        if (replace) {
            out.append(code > 0xffff ? std::size_t{2} : std::size_t{1}, '_');
        } else {
            out.append(text.substr(i, length));
        }
        i += length;
    }
    if (out == ".") return "clip";
    return out;
}

struct PngFree {
    void operator()(void* p) const { mz_free(p); }
};

// BlankModelFactory's 16 x 16 light-gray swatch, encoded with the miniz already used by the editor.
std::string blank_texture() {
    constexpr std::size_t width = 16, height = 16;
    constexpr unsigned char gray = 192, opaque = 255;
    std::vector<unsigned char> rgba(width * height * 4, gray);
    for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = opaque;
    std::size_t size = 0;
    void* raw = tdefl_write_image_to_png_file_in_memory_ex(rgba.data(), static_cast<int>(width), static_cast<int>(height),
                                                           4, &size, MZ_DEFAULT_LEVEL, MZ_FALSE);
    if (raw == nullptr) throw std::runtime_error("cannot encode the blank texture");
    std::unique_ptr<void, PngFree> png(raw);
    if (size == 0) throw std::runtime_error("cannot encode the blank texture");
    const std::string png_bytes(static_cast<const char*>(png.get()), size);

    Texture texture(co_omt_create());
    if (!texture) model_failed("cannot create the blank texture");
    co_omt_layer layer{};
    layer.name = "Texture";
    layer.data_file = "layer_0.png";
    layer.png = reinterpret_cast<const std::uint8_t*>(png_bytes.data());
    layer.png_size = static_cast<std::int64_t>(png_bytes.size());
    layer.opacity = 1.f;
    layer.visible = 1;
    if (co_omt_layers_set(texture.get(), &layer, 1) != CO_OK) model_failed("cannot fill the blank texture");
    Bytes archive(co_omt_write(texture.get()));
    if (!archive) model_failed("cannot write the blank texture");
    return bytes_of(archive.get());
}

}  // namespace

Imported import_model(const fs::path& file, const ImportOptions& options) {
    co_import_options native{};
    co_import_options_default(&native);
    native.unit_scale = options.unit_scale <= 0.f ? 1.f : options.unit_scale;
    native.axis = options.openmason_axes ? CO_IMPORT_AXIS_OPENMASON : CO_IMPORT_AXIS_KEEP;
    native.flags = 0;
    if (options.merge_quads) native.flags |= static_cast<std::uint32_t>(CO_IMPORT_MERGE_QUADS);
    if (options.part_per_node) native.flags |= static_cast<std::uint32_t>(CO_IMPORT_SPLIT_PARTS);
    if (options.animations) native.flags |= static_cast<std::uint32_t>(CO_IMPORT_ANIMATIONS);
    if (options.shape_keys) native.flags |= static_cast<std::uint32_t>(CO_IMPORT_MORPHS);
    if (options.vertex_groups) native.flags |= static_cast<std::uint32_t>(CO_IMPORT_VERTEX_GROUPS);
    native.max_texture_size = std::max(0, options.max_texture);

    const std::string path = to_utf8(file);
    co_import_result* raw = nullptr;
    const std::int32_t rc = co_import_file(path.c_str(), &native, &raw);
    ImportResult result(raw);
    if (rc != CO_OK || !result) import_failed();

    Imported out;
    out.name = to_utf8(file.stem());
    co_import_counts counts{};
    if (co_import_result_counts(result.get(), &counts) != CO_OK) import_failed();
    out.parts = static_cast<int>(counts.parts);
    out.bones = static_cast<int>(counts.bones);
    out.faces = static_cast<int>(counts.faces);
    out.vertices = static_cast<int>(counts.vertices);
    out.triangles = static_cast<int>(counts.triangles);
    out.materials = static_cast<int>(counts.materials);
    out.shape_keys = static_cast<int>(counts.morphs);
    out.vertex_groups = static_cast<int>(counts.vertex_groups);
    out.max_influences = static_cast<int>(counts.max_influences);

    const std::int32_t clip_count = co_import_result_clip_count(result.get());
    if (clip_count < 0) import_failed();
    for (std::int32_t i = 0; i < clip_count; ++i) {
        const char* name = nullptr;
        const std::uint8_t* data = nullptr;
        std::int64_t size = 0;
        if (co_import_result_clip(result.get(), i, &name, &data, &size) != CO_OK) import_failed();
        if (size < 0 || (size > 0 && data == nullptr)) throw std::runtime_error("the importer returned an invalid clip");
        std::string bytes;
        if (size > 0) bytes.assign(reinterpret_cast<const char*>(data), static_cast<std::size_t>(size));
        out.clips.push_back({name ? std::string(name) : "Clip " + std::to_string(static_cast<int>(i) + 1), std::move(bytes)});
    }

    const std::int32_t warning_count = co_import_result_warning_count(result.get());
    if (warning_count < 0) import_failed();
    for (std::int32_t i = 0; i < warning_count; ++i) {
        if (const char* warning = co_import_result_warning(result.get(), i)) out.warnings.emplace_back(warning);
    }

    Doc doc(co_import_result_take_doc(result.get()));
    if (!doc) throw std::runtime_error("the importer returned no document");
    const std::uint8_t* texture = nullptr;
    const std::int64_t texture_size = co_doc_texture(doc.get(), &texture);
    if (texture_size < 0 || (texture_size > 0 && texture == nullptr)) model_failed("the model texture is invalid");
    if (texture_size == 0) {
        const std::string blank = blank_texture();
        if (co_doc_set_texture(doc.get(), reinterpret_cast<const std::uint8_t*>(blank.data()),
                               static_cast<std::int64_t>(blank.size())) != CO_OK) {
            model_failed("cannot attach the blank texture");
        }
    }
    Bytes archive(co_doc_write(doc.get()));
    if (!archive) model_failed("cannot write the imported model");
    out.omo = bytes_of(archive.get());
    return out;
}

std::vector<fs::path> write_clips(const Imported& model, const fs::path& folder) {
    if (folder.empty()) throw std::runtime_error("the clip folder is empty");
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) throw std::runtime_error("cannot create " + to_utf8(folder) + ": " + ec.message());

    std::vector<fs::path> out;
    for (const Imported::Clip& clip : model.clips) {
        const std::string base = sanitize(model.name) + " - " + sanitize(clip.name);
        fs::path target = folder / from_utf8(base + ".omanim");
        for (int n = 2;; ++n) {
            const bool exists = fs::exists(target, ec);
            if (ec) throw std::runtime_error("cannot inspect " + to_utf8(target) + ": " + ec.message());
            if (!exists) break;
            target = folder / from_utf8(base + " (" + std::to_string(n) + ").omanim");
        }
        std::string error;
        if (!write_file(target, clip.omanim, &error)) {
            if (!error.empty()) throw std::runtime_error(error);
            throw std::runtime_error("cannot write " + to_utf8(target));
        }
        out.push_back(std::move(target));
    }
    return out;
}

}  // namespace mason::editor
