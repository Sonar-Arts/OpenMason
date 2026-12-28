#include "sprites.hpp"

#include "json.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <array>
#include <set>

namespace mason::ui::author {

namespace {

constexpr int kMaxSize = 16384, kVersion = 1;
constexpr std::string_view kFormat = "omui-sprites";

using Names = std::set<std::string, std::less<>>;

void check_name(const RecordReader& r, const std::string& name, Names& names) {
    if (!is_local_id(name)) r.error("INVALID_ID", "name", "Invalid sprite name '" + name + "'");
    else if (!names.insert(name).second) r.error("DUPLICATE_ID", "name", "Two sprites or skins are named '" + name + "'");
}

SheetSprite read_sprite(RecordReader& r) {
    SheetSprite s;
    s.name = r.required_text("name");
    s.x = r.required_int("x", 0, kMaxSize);
    s.y = r.required_int("y", 0, kMaxSize);
    s.w = r.required_int("w", 1, kMaxSize);
    s.h = r.required_int("h", 1, kMaxSize);
    s.logical_width = r.optional_number("logicalWidth", 0, 0, kMaxSize);
    s.logical_height = r.optional_number("logicalHeight", 0, 0, kMaxSize);
    s.pivot_x = r.optional_number("pivotX", 0.5, 0, 1);
    s.pivot_y = r.optional_number("pivotY", 0.5, 0, 1);
    if (auto slice = r.record("slice")) {
        s.slice = {slice->optional_int("left", 0, 0, kMaxSize), slice->optional_int("top", 0, 0, kMaxSize), slice->optional_int("right", 0, 0, kMaxSize),
                   slice->optional_int("bottom", 0, 0, kMaxSize)};
        slice->unknown();
    }
    s.edges = r.optional_enum("edges", SheetFill::kStretch);
    if (s.edges == SheetFill::kHidden) {
        r.error("INVALID_VALUE", "edges", "Edges stretch or tile; only the centre can be hidden");
        s.edges = SheetFill::kStretch;
    }
    s.center = r.optional_enum("center", SheetFill::kStretch);
    s.scale = r.optional_enum<SheetScale>("scale");
    s.sampling = r.optional_enum<SheetSampling>("sampling");
    s.tint = r.optional_text("tint");
    if (s.tint && !is_hex_color(*s.tint)) {
        r.error("INVALID_VALUE", "tint", "Expected \"#RRGGBB\" or \"#RRGGBBAA\"");
        if (r.reports()) s.tint.reset();
    }
    s.opacity = r.optional_number("opacity", 1, 0, 1);
    s.frames = r.list("frames", [](RecordReader& f) {
        const double duration = f.required_number("duration", 0, kMaxSeconds);
        if (duration <= 0 && f.has("duration")) f.error("INVALID_VALUE", "duration", "A frame must last longer than 0 s");
        return SheetFrame{f.required_int("x", 0, kMaxSize), f.required_int("y", 0, kMaxSize), duration, f.unknown()};
    });
    s.loop = r.optional_enum("loop", Loop::kLoop);
    s.unknown = r.unknown();
    return s;
}

// Its states and the sprite each names; null: the normal one.
std::array<std::pair<std::string_view, const std::string*>, 5> states(const SheetSkin& s) {
    const auto of = [](const std::optional<std::string>& region) { return region ? &*region : nullptr; };
    return {{{"normal", &s.normal}, {"hover", of(s.hover)}, {"pressed", of(s.pressed)}, {"disabled", of(s.disabled)}, {"focused", of(s.focused)}}};
}

template <typename T>
const T* named(const std::vector<T>& items, std::string_view name) {
    const auto it = std::ranges::find(items, name, &T::name);
    return it == items.end() ? nullptr : &*it;
}

}  // namespace

std::vector<std::string> SheetSkin::regions() const {
    std::vector<std::string> out;
    for (const auto& [state, region] : states(*this)) if (region != nullptr) out.push_back(*region);
    return out;
}

const SheetSprite* SpriteSheet::sprite(std::string_view name) const { return named(sprites, name); }
const SheetSkin* SpriteSheet::skin(std::string_view name) const { return named(skins, name); }

SpriteSheet read_sprites(RecordReader& r) {
    SpriteSheet s;
    if (r.reports()) {
        const std::string format = r.required_text("format");
        if (!format.empty() && format != kFormat) r.error("INVALID_VALUE", "format", "Expected \"" + std::string(kFormat) + "\", found \"" + format + "\"");
        const int version = r.required_int("version", 1, 1'000'000);
        if (version > kVersion) r.error("UNSUPPORTED_SCHEMA_VERSION", "version", "Sprite sheet version " + std::to_string(version) + " is newer than this reader (" + std::to_string(kVersion) + ")");
    }
    s.texture = r.required_text("texture");
    if (!s.texture.empty() && !is_logical_id(s.texture)) r.error("INVALID_ID", "texture", "'" + s.texture + "' is not a dependency id");
    s.width = r.required_int("width", 1, kMaxSize);
    s.height = r.required_int("height", 1, kMaxSize);
    Names names;
    s.sprites = r.list("sprites", [&](RecordReader& sr) {
        SheetSprite sprite = read_sprite(sr);
        check_name(sr, sprite.name, names);
        return sprite;
    });
    s.skins = r.list("skins", [&](RecordReader& kr) {
        SheetSkin skin{kr.required_text("name"), kr.required_text("normal"), kr.optional_text("hover"), kr.optional_text("pressed"), kr.optional_text("disabled"), kr.optional_text("focused"), kr.unknown()};
        check_name(kr, skin.name, names);
        for (const auto& [state, region] : states(skin)) {
            if (region != nullptr && s.sprite(*region) == nullptr) kr.error("UNRESOLVED_REFERENCE", state, "Skin '" + skin.name + "' names no sprite '" + *region + "'");
        }
        return skin;
    });
    std::ranges::stable_sort(s.sprites, {}, &SheetSprite::name);
    std::ranges::stable_sort(s.skins, {}, &SheetSkin::name);
    s.unknown = r.unknown();
    return s;
}

std::optional<SpriteSheet> read_sprites(std::string_view json, std::string_view entry, Findings& d) {
    const auto v = parse_json(json, entry, d);
    if (!v) return std::nullopt;
    RecordReader r(&*v, entry, &d);
    return read_sprites(r);
}

Value write_sprite(const SheetSprite& s, Form form) {
    RecordWriter w(form);
    w.put("name", s.name).put("x", s.x).put("y", s.y).put("w", s.w).put("h", s.h).put_unless("logicalWidth", s.logical_width, 0.0)
        .put_unless("logicalHeight", s.logical_height, 0.0).put_unless("pivotX", s.pivot_x, 0.5).put_unless("pivotY", s.pivot_y, 0.5);
    if (!s.slice.none()) {
        w.put("slice", RecordWriter(form).put_unless("left", s.slice.left, 0).put_unless("top", s.slice.top, 0).put_unless("right", s.slice.right, 0)
                           .put_unless("bottom", s.slice.bottom, 0).build());
    }
    w.word_unless("edges", s.edges, SheetFill::kStretch).word_unless("center", s.center, SheetFill::kStretch);
    if (s.scale) w.put("scale", word(*s.scale));
    if (s.sampling) w.put("sampling", word(*s.sampling));
    return w.text("tint", s.tint).put_unless("opacity", s.opacity, 1.0).list("frames", s.frames, [form](const SheetFrame& f) {
        return RecordWriter(form).put("x", f.x).put("y", f.y).put("duration", f.duration).unknown(f.unknown).build();
    }).word_unless("loop", s.loop, Loop::kLoop).unknown(s.unknown).build();
}

Value write_sprites(const SpriteSheet& s, Form form) {
    RecordWriter w(form);
    if (form == Form::kCanonical) w.put("format", kFormat).put("version", kVersion);
    return w.put("texture", s.texture).put("width", s.width).put("height", s.height)
        .list("sprites", s.sprites, [form](const SheetSprite& sprite) { return write_sprite(sprite, form); })
        .list("skins", s.skins, [form](const SheetSkin& k) {
            return RecordWriter(form).put("name", k.name).put("normal", k.normal).text("hover", k.hover).text("pressed", k.pressed).text("disabled", k.disabled)
                .text("focused", k.focused).unknown(k.unknown).build();
        }).unknown(s.unknown).build();
}

SheetCheck check_sprites(const SpriteSheet& s, int width, int height, std::string_view entry) {
    SheetCheck out;
    const std::string size = std::to_string(width) + "x" + std::to_string(height);
    if (s.width != width || s.height != height) {
        out.findings.warning("TEXTURE_SIZE_CHANGED", entry, "/width", "Texture '" + s.texture + "' is now " + size + "; the regions were authored for "
                             + std::to_string(s.width) + "x" + std::to_string(s.height));
    }
    const auto outside = [&](int x, int y, const SheetSprite& sprite) {
        return x < 0 || y < 0 || sprite.w <= 0 || sprite.h <= 0 || int64_t{x} + sprite.w > width || int64_t{y} + sprite.h > height;
    };
    const auto rect = [](int x, int y, const SheetSprite& sprite) {
        return std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(sprite.w) + "x" + std::to_string(sprite.h);
    };
    for (std::size_t i = 0; i < s.sprites.size(); i++) {
        const SheetSprite& sprite = s.sprites[i];
        const std::string p = "/sprites/" + std::to_string(i);
        if (outside(sprite.x, sprite.y, sprite)) {
            out.regions.push_back(sprite.name);
            out.findings.error("SPRITE_REGION_INVALID", entry, p, "Sprite '" + sprite.name + "' (" + rect(sprite.x, sprite.y, sprite) + ") lies outside the " + size + " texture; it is not drawn");
        }
        for (std::size_t f = 0; f < sprite.frames.size(); f++) {
            const SheetFrame& frame = sprite.frames[f];
            if (!outside(frame.x, frame.y, sprite)) continue;
            out.regions.push_back(sprite.name);
            out.findings.error("SPRITE_REGION_INVALID", entry, p + "/frames/" + std::to_string(f), "Frame " + std::to_string(f) + " of '" + sprite.name + "' ("
                               + rect(frame.x, frame.y, sprite) + ") lies outside the " + size + " texture; the sprite is not drawn");
        }
        if (const std::string problem = slice_problem(sprite); !problem.empty()) {
            out.slices.push_back(sprite.name);
            out.findings.error("SPRITE_SLICE_INVALID", entry, p + "/slice", "Sprite '" + sprite.name + "': " + problem + "; it draws stretched until the slice is fixed");
        }
    }
    out.regions = sorted_unique(std::move(out.regions));
    out.slices = sorted_unique(std::move(out.slices));
    return out;
}

std::string slice_problem(const SheetSprite& s) {
    const auto insets = [](const char* what, int a, int b, const char* side, int size) {
        return std::string(what) + " insets (" + std::to_string(a) + " + " + std::to_string(b) + ") exceed the " + side + " " + std::to_string(size);
    };
    if (s.slice.left + s.slice.right > s.w && !s.slice.none()) return insets("left + right", s.slice.left, s.slice.right, "width", s.w);
    if (s.slice.top + s.slice.bottom > s.h && !s.slice.none()) return insets("top + bottom", s.slice.top, s.slice.bottom, "height", s.h);
    return {};
}

}  // namespace mason::ui::author
