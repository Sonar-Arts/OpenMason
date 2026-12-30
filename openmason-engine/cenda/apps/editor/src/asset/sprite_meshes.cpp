#include "asset/sprite_meshes.hpp"

#include "asset/container.hpp"
#include "cenda/sprite_mesh.h"
#include "core/log.hpp"
#include "model/handle.hpp"
#include "omformat/omo.hpp"
#include "paint/texture_document.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor::asset {

namespace om = cenda::omformat::omo;
using cenda::omformat::RgbaImage;
using cenda::omformat::ZipEntry;

namespace {

constexpr const char* kPicture = CO_SPRITE_MATERIAL_FILE;

std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }

// How Java2D lays a picture over another with an opacity: in bytes, by its tables for a * b / 255 and 255 * b / a.
class JavaOver {
public:
    explicit JavaOver(float opacity) : opacity_(static_cast<unsigned>(static_cast<double>(opacity) * 255 + 0.5)) {}

    void lay(std::span<unsigned char> under, const unsigned char* over) const {
        const unsigned mine = product(opacity_, over[3]);
        if (mine == 0) return;
        const unsigned left = mine == 255 ? 0 : product(255 - mine, under[3]), all = mine + left;
        for (std::size_t c = 0; c < 3; ++c) {
            const unsigned sum = mine == 255 ? over[c] : product(mine, over[c]) + product(left, under[c]);
            under[c] = static_cast<unsigned char>(all < 255 ? quotient(sum, all) : sum);
        }
        under[3] = static_cast<unsigned char>(all);
    }

private:
    static unsigned product(unsigned a, unsigned b) { return a == 0 || b == 0 ? 0 : (a * 0x00010101U * b + 0x00800000U) >> 24; }
    static unsigned quotient(unsigned value, unsigned by) { return value >= by ? 255 : (0x00800000U + value * ((0xFF000000U + by / 2) / by)) >> 24; }

    unsigned opacity_;
};

// The visible layers over each other. One that has another size starts in the same corner.
RgbaImage composite(const std::string& omt) {
    const om::omt::Texture t = om::omt::read(bytes_of(omt));
    if (t.width <= 0 || t.height <= 0) throw std::runtime_error("the texture has no size");
    RgbaImage out{t.width, t.height, std::vector<unsigned char>(static_cast<std::size_t>(t.width) * static_cast<std::size_t>(t.height) * 4)};
    for (const om::omt::Layer& layer : t.layers) {
        RgbaImage image;
        if (!layer.visible || !(layer.opacity > 0) || !cenda::omformat::decode_image(layer.png, image)) continue;
        const JavaOver over(std::min(layer.opacity, 1.0f));
        for (int y = 0; y < std::min(out.height, image.height); ++y) {
            for (int x = 0; x < std::min(out.width, image.width); ++x) {
                const auto at = [&](const RgbaImage& i) { return (static_cast<std::size_t>(y) * static_cast<std::size_t>(i.width) + static_cast<std::size_t>(x)) * 4; };
                over.lay(std::span(out.pixels).subspan(at(out), 4), &image.pixels[at(image)]);
            }
        }
    }
    return out;
}

using Mesh = Handle<co_sprite_mesh, co_sprite_mesh_destroy>;

Mesh meshed(const RgbaImage& picture, const SpriteLayout& layout) {
    constexpr float kLift = 0.3f;
    std::vector<std::uint32_t> argb;
    for (std::size_t i = 0; i < picture.pixels.size(); i += 4) {
        const auto byte = [&](std::size_t c) { return static_cast<std::uint32_t>(picture.pixels[i + c]); };
        argb.push_back(byte(3) << 24 | byte(0) << 16 | byte(1) << 8 | byte(2));
    }
    co_sprite_mesh_params p{};
    p.pixel_size_x = p.pixel_size_y = layout.cell;
    p.depth = layout.depth;
    co_sprite_mesh_centre(&p, picture.width, picture.height, 0, kLift);
    p.center_z = -0.0f;
    p.alpha_threshold = layout.visible;
    p.flags = layout.merged ? 0 : CO_SPRITE_MESH_NO_MERGE;
    Mesh mesh(co_sprite_mesh_build(argb.data(), picture.width, picture.height, &p));
    if (!mesh) throw std::runtime_error(co_last_error());
    return mesh;
}

std::string omo_of(const Mesh& mesh, const RgbaImage& picture, const std::string& name) {
    const std::string png = paint::write_png(paint::pixels_of(picture));
    const Handle<co_bytes, co_bytes_destroy> omo(co_sprite_mesh_write(mesh.get(), trimmed(name).empty() ? nullptr : name.c_str(), "OPAQUE",
                                                                      reinterpret_cast<const std::uint8_t*>(png.data()), static_cast<std::int64_t>(png.size())));
    if (!omo) throw std::runtime_error(co_last_error());
    return {reinterpret_cast<const char*>(co_bytes_data(omo.get())), static_cast<std::size_t>(co_bytes_size(omo.get()))};
}

Blob mesh_of(const RgbaImage& picture, const std::string& name) {
    std::string omo = sprite_mesh(picture, name, {}).omo;
    return omo.empty() ? nullptr : blob(omo);
}

bool same_picture(const RgbaImage& a, const RgbaImage& b) { return a.width == b.width && a.height == b.height && a.pixels == b.pixels; }

bool same_pixels(const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
    RgbaImage x, y;
    return cenda::omformat::decode_image(a, x) && cenda::omformat::decode_image(b, y) && same_picture(x, y);
}

bool shows(const std::string& omo, const RgbaImage& picture) {
    try {
        const om::Document d = om::read(bytes_of(omo));
        const om::Image* png = d.image(kPicture);
        RgbaImage image;
        return png != nullptr && cenda::omformat::decode_image(png->data, image) && same_picture(image, picture);
    } catch (const std::exception&) {
        return false;  // a damaged one is replaced
    }
}

// True when it is another one now.
bool renew(Blob& mesh, const Blob& omt, const std::string& name, bool again, std::string* note) {
    const auto say = [&](const std::string& what) {
        log_warning("{}", what);
        if (note != nullptr) *note += (note->empty() ? "" : "; ") + what;
    };
    Blob made;
    try {
        if (omt && !omt->empty()) {
            const RgbaImage picture = composite(*omt);
            if (!again && mesh && shows(*mesh, picture)) return false;
            made = mesh_of(picture, name);
        }
    } catch (const std::exception& e) {
        say("No mesh could be made of the picture of " + name + ": " + e.what());
        return false;
    }
    if (!made) say("Nothing can be seen in the picture of " + name + ", so it has no mesh");
    if (made == mesh || (made && mesh && same_mesh(*made, *mesh))) return false;
    mesh = std::move(made);
    return true;
}

}  // namespace

RgbaImage sprite_picture(const std::string& omt) { return composite(omt); }

SpriteMesh sprite_mesh(const RgbaImage& picture, const std::string& name, const SpriteLayout& layout) {
    const Mesh mesh = meshed(picture, layout);
    co_sprite_mesh_info i{};
    if (co_sprite_mesh_info_get(mesh.get(), &i) != CO_OK) throw std::runtime_error(co_last_error());
    return {i.opaque_pixels, i.quad_count, i.triangle_count, i.vertex_count, std::to_array(i.dir_quads), std::to_array(i.bounds_min), std::to_array(i.bounds_max),
            i.quad_count > 0 ? omo_of(mesh, picture, name) : std::string()};
}

Blob sprite_mesh(const std::string& omt, const std::string& name) { return mesh_of(composite(omt), name); }

bool same_mesh(const std::string& a, const std::string& b) {
    if (a == b) return true;
    try {
        std::vector<ZipEntry> left = cenda::omformat::read_zip(bytes_of(a)), right = cenda::omformat::read_zip(bytes_of(b));
        std::ranges::sort(left, {}, &ZipEntry::name);
        std::ranges::sort(right, {}, &ZipEntry::name);
        return !left.empty() && std::ranges::equal(left, right, [](const ZipEntry& x, const ZipEntry& y) {
            return x.name == y.name && (x.data == y.data || (x.name.ends_with(".png") && same_pixels(x.data, y.data)));
        });
    } catch (const std::exception&) {
        return false;
    }
}

int make_meshes(const AssetContainer& c, AssetState& s, bool again, std::string* note) {
    if (c.mesh.empty() || s.model) return 0;
    const std::string name = trimmed(s.name);
    if (!c.states.there() || !c.states.own() || s.states.empty()) return renew(s.mesh, s.content.bytes, name, again, note) ? 1 : 0;
    int changed = 0;
    for (std::size_t i = 0; i < s.states.size(); ++i) {
        State& state = s.states[i];
        const bool usual = static_cast<int>(i) == s.default_state;
        if (renew(state.mesh, state.content.bytes, usual ? name : name + " (" + trimmed(state.name) + ")", again, note)) ++changed;
    }
    return changed;
}

}  // namespace mason::editor::asset
