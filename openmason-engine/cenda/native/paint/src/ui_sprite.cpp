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

// --- Frames -------------------------------------------------------------------------------------------------

FrameTime frame_at(const std::vector<SpriteFrame>& frames, SpriteLoop loop, double time) {
    const std::size_t n = frames.size(), steps = loop == SpriteLoop::kPingPong && n > 1 ? 2 * n - 2 : n;  // 0 1 2 1, 0 1 2 1, ...
    const auto index = [&](std::size_t step) { return step < n ? step : 2 * n - 2 - step; };
    double period = 0;
    for (std::size_t i = 0; i < steps; i++) period += frames[index(i)].duration;
    if (n <= 1 || !(period > 0)) return {};
    const double t = std::max(0.0, time);
    if (loop == SpriteLoop::kOnce && t >= period) return {n - 1, kNever};
    const double cycle = loop == SpriteLoop::kOnce ? 0 : std::floor(t / period) * period, local = t - cycle;
    double end = 0;
    for (std::size_t i = 0; i < steps; i++) {
        end += frames[index(i)].duration;
        if (local < end) return {index(i), loop == SpriteLoop::kOnce && i == steps - 1 ? kNever : cycle + end};
    }
    return {0, cycle + period + frames.front().duration};  // rounding at the very end of a cycle
}

// --- Geometry -----------------------------------------------------------------------------------------------

namespace {

float edge(float v, bool snap) { return snap ? round_half_up(v) : v; }
// Corners and tiles keep whole device pixels per texel from 1 up; below there is no whole mapping.
float texel_scale(float k, bool snap) { return snap && k >= 1 ? round_half_up(k) : k; }

// The largest whole multiple of the source that fits, or whole fraction when not even one does.
float integer_scale(float fit) {
    if (!(fit > 0)) return 0;
    return fit >= 1 ? std::floor(fit) : 1 / static_cast<float>(std::ceil(static_cast<double>(1 / fit) - 1e-6));
}

Rect snapped(const Rect& r, bool snap) {
    const float x = edge(r.x, snap), y = edge(r.y, snap);
    return {x, y, edge(r.right(), snap) - x, edge(r.bottom(), snap) - y};
}

void nine_slice(std::vector<Patch>& out, const Sprite& s, int x, int y, const Rect& to, float kx, float ky, bool snap) {
    const float cx = texel_scale(kx, snap), cy = texel_scale(ky, snap);
    float l = static_cast<float>(s.slice.left) * cx, r = static_cast<float>(s.slice.right) * cx;
    float t = static_cast<float>(s.slice.top) * cy, b = static_cast<float>(s.slice.bottom) * cy;
    // Corners that do not fit shrink together; edges and centre then get no space.
    float fit = 1;
    if (l + r > to.width) fit = std::min(fit, to.width / (l + r));
    if (t + b > to.height) fit = std::min(fit, to.height / (t + b));
    l *= fit, r *= fit, t *= fit, b *= fit;
    const float x3 = edge(to.right(), snap), y3 = edge(to.bottom(), snap);
    const float x1 = std::min(edge(to.x + l, snap), x3), y1 = std::min(edge(to.y + t, snap), y3);
    const float dx[] = {edge(to.x, snap), x1, std::max(edge(to.right() - r, snap), x1), x3};
    const float dy[] = {edge(to.y, snap), y1, std::max(edge(to.bottom() - b, snap), y1), y3};
    const int sx[] = {x, x + s.slice.left, x + s.w - s.slice.right, x + s.w};
    const int sy[] = {y, y + s.slice.top, y + s.h - s.slice.bottom, y + s.h};
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            Patch p{sx[col], sy[row], sx[col + 1] - sx[col], sy[row + 1] - sy[row], {dx[col], dy[row], dx[col + 1] - dx[col], dy[row + 1] - dy[row]}};
            const bool centre = col == 1 && row == 1;
            if (p.sw <= 0 || p.sh <= 0 || p.to.empty() || (centre && s.center == SpriteFill::kHidden)) continue;
            p.tile_x = col == 1 && (centre ? s.center : s.edges) == SpriteFill::kTile;
            p.tile_y = row == 1 && (centre ? s.center : s.edges) == SpriteFill::kTile;
            p.tile_kx = p.tile_x ? cx * fit : p.to.width / static_cast<float>(p.sw);
            p.tile_ky = p.tile_y ? cy * fit : p.to.height / static_cast<float>(p.sh);
            out.push_back(p);
        }
    }
}

}  // namespace

std::vector<Patch> lay_out_sprite(const Sprite& s, int x, int y, ImageScale mode, const Rect& to, float kx, float ky, bool snap) {
    std::vector<Patch> out;
    if (s.w <= 0 || s.h <= 0 || to.empty()) return out;
    const auto w = static_cast<float>(s.w), h = static_cast<float>(s.h);
    if (mode == ImageScale::kNineSlice) {
        nine_slice(out, s, x, y, to, kx, ky, snap);
    } else if (mode == ImageScale::kInteger) {
        const float k = integer_scale(std::min(to.width / w, to.height / h));
        out.push_back({x, y, s.w, s.h, {round_half_up(to.x + (to.width - w * k) * static_cast<float>(s.pivot_x)),
            round_half_up(to.y + (to.height - h * k) * static_cast<float>(s.pivot_y)), w * k, h * k}});
    } else if (mode == ImageScale::kTile) {
        out.push_back({x, y, s.w, s.h, snapped(to, snap), true, true, texel_scale(kx, snap), texel_scale(ky, snap)});
    } else {
        out.push_back({x, y, s.w, s.h, snapped(to, snap)});
    }
    return out;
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
