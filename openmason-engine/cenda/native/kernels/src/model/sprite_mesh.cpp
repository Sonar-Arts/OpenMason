// Cenda sprite mesh: a sprite's opaque pixels as a closed, textured, extruded mesh (the item model). Rules in
// cenda/sprite_mesh.h. No exception leaves this file.
#include "model_internal.hpp"
#include "cenda/sprite_mesh.h"

#include "omformat/omo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

static_assert(sizeof(co_sprite_mesh_params) == 32, "co_sprite_mesh_params layout (cenda/sprite_mesh.h)");
static_assert(sizeof(co_sprite_mesh_info) == 72 && offsetof(co_sprite_mesh_info, dir_quads) == 24 &&
                      offsetof(co_sprite_mesh_info, bounds_min) == 48 &&
                      offsetof(co_sprite_mesh_info, bounds_max) == 60,
              "co_sprite_mesh_info layout (cenda/sprite_mesh.h)");

static_assert(sizeof(co_sprite_transition) == 48 && offsetof(co_sprite_transition, starts) == 32,
              "co_sprite_transition layout (cenda/sprite_mesh.h)");

struct co_sprite_mesh {
    int32_t width = 0;
    int32_t height = 0;
    int32_t opaque_pixels = 0;
    std::array<int32_t, CO_SPRITE_DIR_COUNT> dir_quads{};
    std::array<float, 3> bounds_min{};
    std::array<float, 3> bounds_max{};
    std::vector<float> positions;   // 3 per vertex
    std::vector<float> uvs;         // 2 per vertex
    std::vector<float> normals;     // 3 per vertex
    std::vector<int32_t> indices;   // 3 per triangle
    std::vector<int32_t> tri_faces; // 1 per triangle
    std::vector<int32_t> quad_dirs; // 1 per quad
    std::vector<int32_t> texels;    // 4 per quad
    std::vector<uint32_t> picture;  // a transition's
};

namespace {

std::string& last_error() { return cenda::model::co_error_message(); }  // the one store behind co_last_error

int32_t fail(int32_t code, const std::string& message) {
    last_error() = message;
    return code;
}

void clear_error() { last_error().clear(); }

template <typename F>
auto guarded(const char* fn, F&& body) -> decltype(body()) {
    try {
        return body();
    } catch (const std::exception& e) {
        fail(CO_ERR_ARG, std::string(fn) + ": " + e.what());
    } catch (...) {
        fail(CO_ERR_ARG, std::string(fn) + ": unknown error");
    }
    if constexpr (std::is_pointer_v<decltype(body())>) {
        return nullptr;
    } else {
        return static_cast<decltype(body())>(CO_ERR_ARG);
    }
}

using Vec3 = std::array<float, 3>;
using Vec2 = std::array<float, 2>;

// The layout of sprite_mesh.h: every coordinate from integer grid indices, one expression each, so shared corners
// are bit-identical. The picture faces -Z (Open Mason's model standard): column c's left edge (seen from the front)
// is at origin_x - c * size, so the image's right is -X; front at center_z - depth/2.
struct Grid {
    int32_t w = 0;
    int32_t h = 0;
    float ox = 0, oy = 0, sx = 1, sy = 1, z_front = 0, z_back = 0;

    [[nodiscard]] float x(int32_t column) const { return ox - static_cast<float>(column) * sx; }
    // Grid line k counted from the bottom of the image.
    [[nodiscard]] float line(int32_t k) const { return oy + static_cast<float>(k) * sy; }
    // Top / bottom edge of image row `row`.
    [[nodiscard]] float top(int32_t row) const { return line(h - row); }
    [[nodiscard]] float bottom(int32_t row) const { return line(h - 1 - row); }
    [[nodiscard]] float u(int32_t column) const { return static_cast<float>(column) / static_cast<float>(w); }
    [[nodiscard]] float v(int32_t row) const { return static_cast<float>(row) / static_cast<float>(h); }
};

struct Builder {
    co_sprite_mesh& m;

    void quad(int32_t dir, const std::array<Vec3, 4>& p, const std::array<Vec2, 4>& t, int32_t x0, int32_t y0,
              int32_t x1, int32_t y1) {
        // FRONT -Z, BACK +Z, RIGHT (the image's right) -X, LEFT +X, TOP +Y, BOTTOM -Y.
        static constexpr std::array<Vec3, CO_SPRITE_DIR_COUNT> kNormals{{
                {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 0.0f},
                {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}};
        const auto q = static_cast<int32_t>(m.quad_dirs.size());
        const int32_t base = q * 4;
        const Vec3& n = kNormals[static_cast<size_t>(dir)];
        for (size_t c = 0; c < 4; ++c) {
            m.positions.insert(m.positions.end(), p[c].begin(), p[c].end());
            m.uvs.insert(m.uvs.end(), t[c].begin(), t[c].end());
            m.normals.insert(m.normals.end(), n.begin(), n.end());
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        m.tri_faces.insert(m.tri_faces.end(), {q, q});
        m.quad_dirs.push_back(dir);
        m.texels.insert(m.texels.end(), {x0, y0, x1, y1});
        ++m.dir_quads[static_cast<size_t>(dir)];
    }
};

struct Rect {
    int32_t x0, y0, x1, y1;  // texels, half open
};

int32_t validate(const uint32_t* argb, int32_t width, int32_t height, const co_sprite_mesh_params& p) {
    const std::string fn = "co_sprite_mesh_build";
    if (width < 0 || height < 0) {
        return fail(CO_ERR_ARG, fn + ": negative size " + std::to_string(width) + " x " + std::to_string(height));
    }
    const int64_t pixels = static_cast<int64_t>(width) * static_cast<int64_t>(height);
    if (pixels > CO_SPRITE_MESH_MAX_PIXELS) {
        return fail(CO_ERR_RANGE, fn + ": " + std::to_string(width) + " x " + std::to_string(height) +
                                          " exceeds CO_SPRITE_MESH_MAX_PIXELS");
    }
    if (pixels > 0 && argb == nullptr) return fail(CO_ERR_ARG, fn + ": null pixels");
    auto positive = [](float f) { return std::isfinite(f) && f > 0.0f; };
    if (!positive(p.pixel_size_x) || !positive(p.pixel_size_y)) {
        return fail(CO_ERR_ARG, fn + ": pixel sizes must be finite and > 0");
    }
    if (!positive(p.depth)) return fail(CO_ERR_ARG, fn + ": depth must be finite and > 0");
    if (!std::isfinite(p.origin_x) || !std::isfinite(p.origin_y) || !std::isfinite(p.center_z)) {
        return fail(CO_ERR_ARG, fn + ": origin / center_z must be finite");
    }
    if (p.alpha_threshold < 0 || p.alpha_threshold > 256) {
        return fail(CO_ERR_ARG, fn + ": alpha_threshold " + std::to_string(p.alpha_threshold) + " not in 0 .. 256");
    }
    if ((p.flags & ~static_cast<int32_t>(CO_SPRITE_MESH_NO_MERGE)) != 0) {
        return fail(CO_ERR_ARG, fn + ": unknown flags " + std::to_string(p.flags));
    }
    return CO_OK;
}

using Mask = std::vector<uint8_t>;  // 1 per pixel

Mask opaque_pixels(const uint32_t* argb, size_t count, int32_t threshold) {
    Mask out(count, 0);
    for (size_t i = 0; i < count; ++i) out[i] = static_cast<int32_t>((argb[i] >> 24) & 0xFFu) >= threshold ? 1 : 0;
    return out;
}

// `opaque`: the pixels there are; `hides`: those that hide the wall of a neighbour.
void build(co_sprite_mesh& m, const Mask& opaque, const Mask& hides, const co_sprite_mesh_params& p) {
    const int32_t w = m.width;
    const int32_t h = m.height;
    const bool merge = (p.flags & CO_SPRITE_MESH_NO_MERGE) == 0;
    const auto at = [w](int32_t x, int32_t y) { return static_cast<size_t>(y) * static_cast<size_t>(w) +
                                                       static_cast<size_t>(x); };

    for (const uint8_t o : opaque) m.opaque_pixels += o;
    if (m.opaque_pixels == 0) return;
    // The outside of the image is transparent.
    const auto in = [&](const Mask& mask, int32_t x, int32_t y) {
        return x >= 0 && y >= 0 && x < w && y < h && mask[at(x, y)] != 0;
    };
    const auto wall = [&](int32_t x, int32_t y, int32_t dx, int32_t dy) {
        return in(opaque, x, y) && !in(hides, x + dx, y + dy);
    };

    Grid g;
    g.w = w;
    g.h = h;
    g.ox = p.origin_x;
    g.oy = p.origin_y;
    g.sx = p.pixel_size_x;
    g.sy = p.pixel_size_y;
    const float half = p.depth * 0.5f;
    g.z_front = p.center_z - half;
    g.z_back = p.center_z + half;
    const float zf = g.z_front;
    const float zb = g.z_back;

    // Front rectangles: greedy, row-major, width first then height.
    std::vector<Rect> rects;
    {
        std::vector<uint8_t> covered(opaque.size(), 0);
        const auto free_px = [&](int32_t x, int32_t y) { return opaque[at(x, y)] != 0 && covered[at(x, y)] == 0; };
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                if (!free_px(x, y)) continue;
                int32_t x1 = x + 1;
                int32_t y1 = y + 1;
                if (merge) {
                    while (x1 < w && free_px(x1, y)) ++x1;
                    for (;;) {
                        if (y1 >= h) break;
                        bool row_ok = true;
                        for (int32_t xx = x; xx < x1 && row_ok; ++xx) row_ok = free_px(xx, y1);
                        if (!row_ok) break;
                        ++y1;
                    }
                }
                for (int32_t yy = y; yy < y1; ++yy) {
                    for (int32_t xx = x; xx < x1; ++xx) covered[at(xx, yy)] = 1;
                }
                rects.push_back({x, y, x1, y1});
            }
        }
    }

    Builder b{m};
    for (const Rect& r : rects) {  // FRONT
        const float xl = g.x(r.x0), xr = g.x(r.x1), yt = g.top(r.y0), yb = g.bottom(r.y1 - 1);
        const float ul = g.u(r.x0), ur = g.u(r.x1), vt = g.v(r.y0), vb = g.v(r.y1);
        b.quad(CO_SPRITE_DIR_FRONT, {{{xl, yb, zf}, {xr, yb, zf}, {xr, yt, zf}, {xl, yt, zf}}},
               {{{ul, vb}, {ur, vb}, {ur, vt}, {ul, vt}}}, r.x0, r.y0, r.x1, r.y1);
    }
    for (const Rect& r : rects) {  // BACK: same rectangles, reversed winding, UVs by position
        const float xl = g.x(r.x0), xr = g.x(r.x1), yt = g.top(r.y0), yb = g.bottom(r.y1 - 1);
        const float ul = g.u(r.x0), ur = g.u(r.x1), vt = g.v(r.y0), vb = g.v(r.y1);
        b.quad(CO_SPRITE_DIR_BACK, {{{xl, yb, zb}, {xl, yt, zb}, {xr, yt, zb}, {xr, yb, zb}}},
               {{{ul, vb}, {ul, vt}, {ur, vt}, {ur, vb}}}, r.x0, r.y0, r.x1, r.y1);
    }

    // Walls of one direction along X columns (+-X) or Y rows (+-Y): runs of pixels that are opaque with a
    // transparent neighbour (dx, dy); merged unless NO_MERGE.
    const auto column_walls = [&](int32_t dir, int32_t dx) {
        for (int32_t x = 0; x < w; ++x) {
            int32_t y = 0;
            while (y < h) {
                if (!wall(x, y, dx, 0)) {
                    ++y;
                    continue;
                }
                int32_t y1 = y + 1;
                if (merge) {
                    while (y1 < h && wall(x, y1, dx, 0)) ++y1;
                }
                const float yt = g.top(y), yb = g.bottom(y1 - 1);
                const float vt = g.v(y), vb = g.v(y1);
                if (dx > 0) {  // RIGHT (-X): plane X(x+1); front edge -> u(x+1)
                    const float px = g.x(x + 1);
                    const float uf = g.u(x + 1), ub = g.u(x);
                    b.quad(dir, {{{px, yb, zf}, {px, yb, zb}, {px, yt, zb}, {px, yt, zf}}},
                           {{{uf, vb}, {ub, vb}, {ub, vt}, {uf, vt}}}, x, y, x + 1, y1);
                } else {  // LEFT (+X): plane X(x); front edge -> u(x)
                    const float px = g.x(x);
                    const float uf = g.u(x), ub = g.u(x + 1);
                    b.quad(dir, {{{px, yb, zb}, {px, yb, zf}, {px, yt, zf}, {px, yt, zb}}},
                           {{{ub, vb}, {uf, vb}, {uf, vt}, {ub, vt}}}, x, y, x + 1, y1);
                }
                y = y1;
            }
        }
    };
    const auto row_walls = [&](int32_t dir, int32_t dy) {
        for (int32_t y = 0; y < h; ++y) {
            int32_t x = 0;
            while (x < w) {
                if (!wall(x, y, 0, dy)) {
                    ++x;
                    continue;
                }
                int32_t x1 = x + 1;
                if (merge) {
                    while (x1 < w && wall(x1, y, 0, dy)) ++x1;
                }
                const float xl = g.x(x), xr = g.x(x1);
                const float ul = g.u(x), ur = g.u(x1);
                if (dy < 0) {  // TOP (+Y, towards image row y-1): plane top(y); front edge -> v(y)
                    const float py = g.top(y);
                    const float vf = g.v(y), vbk = g.v(y + 1);
                    b.quad(dir, {{{xl, py, zf}, {xr, py, zf}, {xr, py, zb}, {xl, py, zb}}},
                           {{{ul, vf}, {ur, vf}, {ur, vbk}, {ul, vbk}}}, x, y, x1, y + 1);
                } else {  // BOTTOM (-Y): plane bottom(y); front edge -> v(y+1)
                    const float py = g.bottom(y);
                    const float vf = g.v(y + 1), vbk = g.v(y);
                    b.quad(dir, {{{xl, py, zb}, {xr, py, zb}, {xr, py, zf}, {xl, py, zf}}},
                           {{{ul, vbk}, {ur, vbk}, {ur, vf}, {ul, vf}}}, x, y, x1, y + 1);
                }
                x = x1;
            }
        }
    };
    column_walls(CO_SPRITE_DIR_RIGHT, 1);
    column_walls(CO_SPRITE_DIR_LEFT, -1);
    row_walls(CO_SPRITE_DIR_TOP, -1);
    row_walls(CO_SPRITE_DIR_BOTTOM, 1);

    // Bounds over every vertex.
    m.bounds_min = {m.positions[0], m.positions[1], m.positions[2]};
    m.bounds_max = m.bounds_min;
    for (size_t i = 0; i < m.positions.size(); i += 3) {
        for (size_t k = 0; k < 3; ++k) {
            const float c = m.positions[i + k];
            if (c < m.bounds_min[k]) m.bounds_min[k] = c;
            if (c > m.bounds_max[k]) m.bounds_max[k] = c;
        }
    }
}

}  // namespace

extern "C" {

int32_t co_sprite_mesh_default_params(co_sprite_mesh_params* out) {
    if (out == nullptr) return fail(CO_ERR_ARG, "co_sprite_mesh_default_params: null out");
    *out = co_sprite_mesh_params{1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 10, 0};
    clear_error();
    return CO_OK;
}

co_sprite_mesh* co_sprite_mesh_build(const uint32_t* argb, int32_t width, int32_t height,
                                     const co_sprite_mesh_params* params) {
    return guarded("co_sprite_mesh_build", [&]() -> co_sprite_mesh* {
        co_sprite_mesh_params p{};
        if (params != nullptr) {
            p = *params;
        } else {
            co_sprite_mesh_default_params(&p);
        }
        if (validate(argb, width, height, p) != CO_OK) return nullptr;
        auto m = std::make_unique<co_sprite_mesh>();
        m->width = width;
        m->height = height;
        if (static_cast<int64_t>(width) * height > 0) {
            const Mask opaque = opaque_pixels(argb, static_cast<size_t>(width) * static_cast<size_t>(height), p.alpha_threshold);
            build(*m, opaque, opaque, p);
        }
        clear_error();
        return m.release();
    });
}

co_sprite_mesh* co_sprite_mesh_build_transition(const co_sprite_transition* transition,
                                                const co_sprite_mesh_params* params) {
    return guarded("co_sprite_mesh_build_transition", [&]() -> co_sprite_mesh* {
        const std::string fn = "co_sprite_mesh_build_transition";
        if (transition == nullptr) {
            fail(CO_ERR_ARG, fn + ": null transition");
            return nullptr;
        }
        const co_sprite_transition& t = *transition;
        co_sprite_mesh_params p{};
        co_sprite_mesh_default_params(&p);
        if (params != nullptr) p = *params;
        if (validate(t.from, t.from_width, t.from_height, p) != CO_OK || validate(t.to, t.to_width, t.to_height, p) != CO_OK) {
            return nullptr;
        }
        const int32_t w = std::max(t.from_width, t.to_width);
        const int32_t h = std::max(t.from_height, t.to_height);
        const auto count = static_cast<size_t>(w) * static_cast<size_t>(h);
        if (count > CO_SPRITE_MESH_MAX_PIXELS) {
            fail(CO_ERR_RANGE, fn + ": the canvas exceeds CO_SPRITE_MESH_MAX_PIXELS");
            return nullptr;
        }
        if (!(t.length > 0.0f && t.length <= 1.0f) || (count > 0 && t.starts == nullptr)) {
            fail(CO_ERR_ARG, fn + ": null starts, or a length not in 0 .. 1");
            return nullptr;
        }
        constexpr float kRounding = 1e-5f;
        for (size_t i = 0; i < count; ++i) {
            if (!(t.starts[i] >= 0.0f && t.starts[i] + t.length <= 1.0f + kRounding)) {
                fail(CO_ERR_ARG, fn + ": start " + std::to_string(t.starts[i]) + " not in 0 .. 1 - length");
                return nullptr;
            }
        }
        auto m = std::make_unique<co_sprite_mesh>();
        m->width = w;
        m->height = h;
        m->picture.assign(count * 3, 0);
        const auto put = [&](const uint32_t* argb, int32_t from_w, int32_t from_h, size_t band) {
            const int32_t left = (w - from_w) / 2;
            const int32_t top = (h - from_h) / 2;
            for (int32_t y = 0; y < from_h; ++y) {
                for (int32_t x = 0; x < from_w; ++x) {
                    const uint32_t pixel = argb[static_cast<size_t>(y) * static_cast<size_t>(from_w) + static_cast<size_t>(x)];
                    if (static_cast<int32_t>(pixel >> 24) < p.alpha_threshold) continue;
                    m->picture[band * count + static_cast<size_t>(y + top) * static_cast<size_t>(w)
                               + static_cast<size_t>(x + left)] = pixel;
                }
            }
        };
        put(t.from, t.from_width, t.from_height, 0);
        put(t.to, t.to_width, t.to_height, 1);
        const auto steps = [](float v) { return static_cast<uint32_t>(std::lround(std::min(v, 1.0f) * 65535.0f)); };
        const uint32_t length = steps(t.length);
        for (size_t i = 0; i < count; ++i) {
            const uint32_t start = steps(t.starts[i]);
            m->picture[2 * count + i] = (length & 0xFFu) << 24 | start << 8 | length >> 8;
        }
        // A pixel of alpha 0 is not there for the picture, whatever the threshold.
        const Mask from = opaque_pixels(m->picture.data(), count, 1);
        const Mask to = opaque_pixels(m->picture.data() + count, count, 1);
        Mask either(count);
        Mask both(count);
        for (size_t i = 0; i < count; ++i) {
            either[i] = from[i] | to[i];
            both[i] = from[i] & to[i];
        }
        if (count > 0) build(*m, either, both, p);
        clear_error();
        return m.release();
    });
}

void co_sprite_mesh_destroy(co_sprite_mesh* m) { delete m; }

int32_t co_sprite_mesh_centre(co_sprite_mesh_params* params, int32_t width, int32_t height, float right, float up) {
    if (params == nullptr) return fail(CO_ERR_ARG, "co_sprite_mesh_centre: null argument");
    params->origin_x = (static_cast<float>(width) * params->pixel_size_x) / 2.0f + params->pixel_size_x / 2.0f - right;
    params->origin_y = -(static_cast<float>(height) * params->pixel_size_y) / 2.0f - params->pixel_size_y / 2.0f + up;
    clear_error();
    return CO_OK;
}

co_bytes* co_sprite_mesh_write(const co_sprite_mesh* m, const char* name, const char* render_layer, const uint8_t* png,
                               int64_t png_size) {
    namespace omo = cenda::omformat::omo;
    if (m == nullptr || render_layer == nullptr || png == nullptr || png_size <= 0) {
        fail(CO_ERR_ARG, "co_sprite_mesh_write: a mesh, a render layer and a picture are needed");
        return nullptr;
    }
    return guarded("co_sprite_mesh_write", [&]() -> co_bytes* {
        omo::Document d;
        const std::string_view given = name == nullptr ? std::string_view() : std::string_view(name);
        d.object_name = given.find_first_not_of(" \t\r\n") == std::string_view::npos ? "sprite" : std::string(given);
        omo::Mesh mesh;
        mesh.vertices = m->positions;
        mesh.tex_coords = m->uvs;
        mesh.indices = m->indices;
        mesh.triangle_to_face_id = m->tri_faces;
        mesh.uv_mode = "FLAT";
        d.mesh = std::move(mesh);
        omo::FaceTextures faces;
        const auto w = static_cast<float>(m->width), h = static_cast<float>(m->height);
        for (size_t q = 0; q < m->quad_dirs.size(); ++q) {
            const auto at = [&](size_t i) { return static_cast<float>(m->texels[q * 4 + i]); };
            faces.mappings.push_back({static_cast<int32_t>(q), CO_SPRITE_MATERIAL, at(0) / w, at(1) / h, at(2) / w, at(3) / h,
                                      0, false});
        }
        omo::Material material;
        material.material_id = CO_SPRITE_MATERIAL;
        material.name = d.object_name;
        material.texture_file = CO_SPRITE_MATERIAL_FILE;
        material.render_layer = render_layer;
        faces.materials.push_back(std::move(material));
        d.face_textures = std::move(faces);
        const auto* bytes = reinterpret_cast<const std::byte*>(png);
        d.images.push_back({CO_SPRITE_MATERIAL_FILE, {bytes, bytes + png_size}});
        auto out = std::make_unique<co_bytes>();
        out->data = omo::write(d);
        clear_error();
        return out.release();
    });
}

int32_t co_sprite_mesh_info_get(const co_sprite_mesh* m, co_sprite_mesh_info* out) {
    if (m == nullptr || out == nullptr) return fail(CO_ERR_ARG, "co_sprite_mesh_info_get: null argument");
    co_sprite_mesh_info info{};
    info.width = m->width;
    info.height = m->height;
    info.opaque_pixels = m->opaque_pixels;
    info.quad_count = static_cast<int32_t>(m->quad_dirs.size());
    info.vertex_count = info.quad_count * 4;
    info.triangle_count = info.quad_count * 2;
    for (size_t d = 0; d < CO_SPRITE_DIR_COUNT; ++d) info.dir_quads[d] = m->dir_quads[d];
    for (size_t k = 0; k < 3; ++k) {
        info.bounds_min[k] = m->bounds_min[k];
        info.bounds_max[k] = m->bounds_max[k];
    }
    *out = info;
    clear_error();
    return CO_OK;
}

int64_t co_sprite_mesh_array(const co_sprite_mesh* m, int32_t which, const void** out_data) {
    if (out_data != nullptr) *out_data = nullptr;
    if (m == nullptr) {
        fail(CO_ERR_ARG, "co_sprite_mesh_array: null mesh");
        return -1;
    }
    const auto give = [&](const auto& vec) -> int64_t {
        if (out_data != nullptr) *out_data = vec.empty() ? nullptr : static_cast<const void*>(vec.data());
        clear_error();
        return static_cast<int64_t>(vec.size());
    };
    switch (which) {
        case CO_SPRITE_A_POSITIONS: return give(m->positions);
        case CO_SPRITE_A_UVS: return give(m->uvs);
        case CO_SPRITE_A_NORMALS: return give(m->normals);
        case CO_SPRITE_A_INDICES: return give(m->indices);
        case CO_SPRITE_A_TRI_FACE_IDS: return give(m->tri_faces);
        case CO_SPRITE_A_QUAD_DIRS: return give(m->quad_dirs);
        case CO_SPRITE_A_QUAD_TEXELS: return give(m->texels);
        case CO_SPRITE_A_PICTURE: return give(m->picture);
        default:
            fail(CO_ERR_ARG, "co_sprite_mesh_array: unknown array " + std::to_string(which));
            return -1;
    }
}

}  // extern "C"
