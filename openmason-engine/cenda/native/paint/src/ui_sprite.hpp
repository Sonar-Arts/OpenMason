// What an asset reference draws: a whole texture, a sprite region or a skin with a region per interaction state
// (docs/ui-program/ui-sprites.md). Resolving references through the host, drawing.
#pragma once

#include "instance.hpp"
#include "paint_internal.hpp"
#include "sprite.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::ui {

// A value per living element; those of dead elements go as the table grows.
template <typename T>
class PerElement {
public:
    T& operator[](const Element& e) {
        const auto [it, added] = values_.try_emplace(e.weak_from_this());
        if (added && values_.size() > limit_) {
            std::erase_if(values_, [](const auto& v) { return v.first.expired(); });
            limit_ = std::max<std::size_t>(64, 2 * values_.size());
        }
        return it->second;
    }
    std::size_t size() const { return values_.size(); }

private:
    std::map<std::weak_ptr<const Element>, T, std::owner_less<>> values_;
    std::size_t limit_ = 64;
};

class Picture {
public:
    // {texture: the address of an mp_object image, regions: {normal, hover, pressed, disabled, focused}}; a region is a
    // sprite as the sheet codec writes it, plus sliceUsable: false when the slice does not fit. No regions: the whole
    // texture. None when `value` is not that.
    static std::optional<Picture> read(const Value& value);

    const sk_sp<SkImage>& texture() const { return texture_; }
    const Sprite& still() const { return regions_.at("normal"); }  // what layout measures
    // Disabled beats pressed beats hover beats keyboard focus; a state without a region shows the normal one.
    const Sprite& region(const Element& e) const;
    // The pixels of (x, y, w, h) alone, so that tiling and filtering never reach the neighbours. Null outside the texture.
    sk_sp<SkImage> cut(int x, int y, int w, int h) const;

private:
    sk_sp<SkImage> texture_;
    std::map<std::string, Sprite, std::less<>> regions_;
    mutable std::map<std::array<int, 4>, sk_sp<SkImage>> cuts_;
};

// References resolved through the host, each asked for once per component until forget().
class Assets {
public:
    // Null when the reference resolves to nothing. `component` is the id of the component the element was authored in,
    // empty for the document.
    using Resolve = std::function<Value(const std::string& component, const std::string& reference)>;

    // `images` answers with what Picture::read takes, `typefaces` with the address of an mp_object typeface.
    Assets(Resolve images, Resolve typefaces) : images_(std::move(images)), typefaces_(std::move(typefaces)) {}

    const Picture* picture(const std::string& component, const std::string& reference);
    sk_sp<SkTypeface> typeface(const std::string& component, const std::string& reference);
    // Assets changed: everything is asked for again. Not during a paint, whose pictures it frees.
    void forget() { pictures_.clear(), faces_.clear(); }

private:
    template <typename T>
    using ByReference = std::map<std::string, std::map<std::string, T>>;  // component -> reference
    Resolve images_, typefaces_;
    ByReference<std::optional<Picture>> pictures_;
    ByReference<sk_sp<SkTypeface>> faces_;
};

// How the element colours a sprite it draws without a layer of its own.
struct SpritePaint {
    uint32_t tint = 0xFFFFFFFF;
    float opacity = 1;
    sk_sp<SkImageFilter> filter = nullptr;
};
// Draws `s` into `to` with the fill mode and sampling `style` asks for. `time`: seconds since the sprite started, none
// to hold its still region. Returns when, on that clock, it changes next.
double draw_sprite(SkCanvas& c, const Picture& picture, const Sprite& s, const Rect& to, const ComputedStyle& style, float scale,
                   std::optional<double> time, const SpritePaint& how);

}  // namespace mason::ui
