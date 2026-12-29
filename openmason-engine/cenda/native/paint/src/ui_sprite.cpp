#include "ui_sprite.hpp"

#include "ui_looks.hpp"

#include <algorithm>
#include <cmath>

namespace mason::ui {

namespace {

constexpr double kNever = std::numeric_limits<double>::infinity();

double number(const Value& v, std::string_view key, double fallback) {
    const Value* f = v.field(key);
    return f == nullptr || f->number() == nullptr ? fallback : *f->number();
}
int whole(const Value& v, std::string_view key) { return static_cast<int>(number(v, key, 0)); }

// The position of the field's word in `words`; none when absent or another.
std::optional<std::size_t> word(const Value* f, std::initializer_list<std::string_view> words) {
    const std::string* s = f == nullptr ? nullptr : f->string();
    const auto it = s == nullptr ? words.end() : std::ranges::find(words, *s);
    return it == words.end() ? std::nullopt : std::optional(static_cast<std::size_t>(it - words.begin()));
}
std::optional<ImageScale> scale_mode(const Value* f) {
    const auto i = word(f, {"stretch", "nine-slice", "tile", "integer"});
    return i ? std::optional(static_cast<ImageScale>(*i)) : std::nullopt;
}

Sprite read_sprite(const Value& v) {
    Sprite s;
    if (const Value* name = v.field("name"); name != nullptr && name->string() != nullptr) s.name = *name->string();
    s.x = whole(v, "x");
    s.y = whole(v, "y");
    s.w = whole(v, "w");
    s.h = whole(v, "h");
    s.logical_width = number(v, "logicalWidth", 0);
    s.logical_height = number(v, "logicalHeight", 0);
    s.pivot_x = number(v, "pivotX", 0.5);
    s.pivot_y = number(v, "pivotY", 0.5);
    if (const Value* slice = v.field("slice")) s.slice = {whole(*slice, "left"), whole(*slice, "top"), whole(*slice, "right"), whole(*slice, "bottom")};
    const std::initializer_list<std::string_view> fills = {"stretch", "tile", "hidden"};
    s.edges = static_cast<SpriteFill>(word(v.field("edges"), fills).value_or(0));
    s.center = static_cast<SpriteFill>(word(v.field("center"), fills).value_or(0));
    s.scale = scale_mode(v.field("scale"));
    if (const auto i = word(v.field("sampling"), {"nearest", "linear"})) s.linear = *i == 1;
    s.tint = parse_color(v.field("tint"), 0xFFFFFFFF);
    s.opacity = number(v, "opacity", 1);
    if (const Value* frames = v.field("frames"); frames != nullptr && frames->array() != nullptr) {
        for (const Value& f : *frames->array()) s.frames.push_back({whole(f, "x"), whole(f, "y"), number(f, "duration", 0)});
    }
    s.loop = static_cast<SpriteLoop>(word(v.field("loop"), {"loop", "once", "ping-pong"}).value_or(0));
    const Value* usable = v.field("sliceUsable");
    s.slice_usable = usable == nullptr || usable->is_true();
    return s;
}

const mp_object* object_at(const Value& address) {
    // The host writes the address as a number: a 64-bit process uses at most 52 bits of one, which a double holds.
    return address.number() == nullptr ? nullptr : reinterpret_cast<const mp_object*>(static_cast<uintptr_t>(*address.number()));
}

template <typename T>
sk_sp<T> held(const Value* address) {
    const auto* object = address == nullptr ? nullptr : paint::get<sk_sp<T>>(object_at(*address));
    return object == nullptr ? nullptr : *object;
}

}  // namespace

// --- Resolving ----------------------------------------------------------------------------------------------

std::optional<Picture> Picture::read(const Value& value) {
    Picture p;
    p.texture_ = held<SkImage>(value.field("texture"));
    if (!p.texture_) return std::nullopt;
    const Value* regions = value.field("regions");
    if (const Object* o = regions == nullptr ? nullptr : regions->object()) {
        for (const auto& [state, sprite] : *o) p.regions_.emplace(state, read_sprite(sprite));
        if (!p.regions_.contains("normal")) return std::nullopt;
    } else {
        Sprite whole_texture;
        whole_texture.w = p.texture_->width();
        whole_texture.h = p.texture_->height();
        p.regions_.emplace("normal", std::move(whole_texture));
    }
    return p;
}

const Sprite& Picture::region(const Element& e) const {
    const std::string_view state = !e.enabled_in_hierarchy() ? "disabled" : e.states.contains("active") ? "pressed"
        : e.states.contains("hover") ? "hover" : e.states.contains("focus-visible") ? "focused" : "normal";
    const auto it = regions_.find(state);
    return it == regions_.end() ? still() : it->second;
}

sk_sp<SkImage> Picture::cut(int x, int y, int w, int h) const {
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > texture_->width() || y + h > texture_->height()) return nullptr;
    if (w == texture_->width() && h == texture_->height()) return texture_;
    sk_sp<SkImage>& cut = cuts_[{x, y, w, h}];
    if (!cut) cut = texture_->makeSubset(nullptr, SkIRect::MakeXYWH(x, y, w, h), {});
    return cut;
}

const Picture* Assets::picture(const std::string& component, const std::string& reference) {
    if (!images_) return nullptr;
    const auto [it, added] = pictures_[component].try_emplace(reference);
    if (added) it->second = Picture::read(images_(component, reference));
    return it->second ? &*it->second : nullptr;
}

sk_sp<SkTypeface> Assets::typeface(const std::string& component, const std::string& reference) {
    if (!typefaces_) return nullptr;
    const auto [it, added] = faces_[component].try_emplace(reference);
    if (added) {
        const Value address = typefaces_(component, reference);
        it->second = held<SkTypeface>(&address);
    }
    return it->second;
}

// --- Drawing ------------------------------------------------------------------------------------------------

namespace {

// Two modulating tints as one.
uint32_t multiply(uint32_t a, uint32_t b) {
    if (a == 0xFFFFFFFF) return b;
    if (b == 0xFFFFFFFF) return a;
    uint32_t out = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8) {
        out |= static_cast<uint32_t>(round_half_up(static_cast<float>((a >> shift & 0xFFu) * (b >> shift & 0xFFu)) / 255.0f)) << shift;
    }
    return out;
}

// Nearest sampling reads this much of a texel further in. A texel edge exactly on a pixel centre would otherwise be
// broken one way by the GPU and another by the raster path.
constexpr float kNearestBias = 1.0f / 64;

void draw_patch(SkCanvas& c, const Picture& picture, const Patch& p, const SkSamplingOptions& sampling, bool biased, SkPaint& paint) {
    const bool tiled = p.tile_x || p.tile_y;
    const auto w = static_cast<float>(p.sw), h = static_cast<float>(p.sh);
    if (!tiled && !biased) {
        const auto x = static_cast<float>(p.sx), y = static_cast<float>(p.sy);
        c.drawImageRect(picture.texture().get(), SkRect::MakeLTRB(x, y, x + w, y + h), sk(p.to), sampling, &paint, SkCanvas::kStrict_SrcRectConstraint);
        return;
    }
    const sk_sp<SkImage> image = picture.cut(p.sx, p.sy, p.sw, p.sh);
    if (!image || p.to.empty()) return;
    const float kx = tiled ? p.tile_kx : 1, ky = tiled ? p.tile_ky : 1, bias = biased ? kNearestBias : 0;
    const SkMatrix local = SkMatrix::MakeAll(kx, 0, kx * -bias, 0, ky, ky * -bias, 0, 0, 1);
    const auto tile = [](bool on) { return on ? SkTileMode::kRepeat : SkTileMode::kClamp; };
    paint.setShader(image->makeShader(tile(p.tile_x), tile(p.tile_y), sampling, &local));
    SkAutoCanvasRestore restore(&c, true);
    c.translate(p.to.x, p.to.y);
    if (!tiled) c.scale(p.to.width / w, p.to.height / h);
    c.drawRect(tiled ? SkRect::MakeWH(p.to.width, p.to.height) : SkRect::MakeWH(w, h), paint);
    paint.setShader(nullptr);
}

}  // namespace

double draw_sprite(SkCanvas& c, const Picture& picture, const Sprite& s, const Rect& to, const ComputedStyle& style, float scale,
                   std::optional<double> time, const SpritePaint& how) {
    if (to.empty()) return kNever;
    int x = s.x, y = s.y;
    double next = kNever;
    if (s.frames.size() > 1 && time) {
        const FrameTime f = frame_at(s.frames, s.loop, *time);
        x = s.frames[f.index].x;
        y = s.frames[f.index].y;
        next = f.next;
    }
    ImageScale mode = scale_mode(style.get("-sb-image-scale")).value_or(s.scale.value_or(s.slice == SpriteSlice{} ? ImageScale::kStretch : ImageScale::kNineSlice));
    if (mode == ImageScale::kNineSlice && (s.slice == SpriteSlice{} || !s.slice_usable)) mode = ImageScale::kStretch;
    // The sheet's author knows whether the art is pixel art: a sprite's own sampling beats the element's.
    const std::string_view styled = style.keyword("-sb-sampling", "nearest");
    const bool linear = s.linear.value_or(styled == "linear");
    const bool biased = !linear && (s.linear || styled != "nearest-raw");  // raw: Skia's own nearest draw and exact geometry

    const uint32_t tint = multiply(s.tint, how.tint);
    const float opacity = static_cast<float>(std::min(1.0, s.opacity)) * how.opacity;
    SkPaint paint = paint_of(0xFF000000);
    if (tint != 0xFFFFFFFF) paint.setColorFilter(SkColorFilters::Blend(tint, SkBlendMode::kModulate));
    if (opacity < 1) paint.setAlphaf(opacity);
    paint.setImageFilter(how.filter);
    const auto k = [&](double logical, int texels) { return static_cast<float>(logical * static_cast<double>(scale) / texels); };
    const SkSamplingOptions sampling(linear ? SkFilterMode::kLinear : SkFilterMode::kNearest);
    for (const Patch& p : lay_out_sprite(s, x, y, mode, to, k(s.layout_width(), s.w), k(s.layout_height(), s.h), biased)) {
        draw_patch(c, picture, p, sampling, biased, paint);
    }
    return next;
}

}  // namespace mason::ui
