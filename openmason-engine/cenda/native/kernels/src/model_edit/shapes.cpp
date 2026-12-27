// The primitives, corner for corner what files made with them hold. Fronts face -Z. Not all of them wind outward: the round
// ones, the wedge and the pyramid's base do not.
#include "common.hpp"

#include <array>
#include <cmath>

namespace mason::edit {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Shape {
    std::vector<float> positions, uvs;
    std::vector<int32_t> indices, faces;
    int32_t face = 0;  // the next one

    int32_t vertex(V3 p, float u, float v) {
        positions.insert(positions.end(), {p.x, p.y, p.z});
        uvs.insert(uvs.end(), {u, v});
        return size32(positions.size() / 3) - 1;
    }
    void triangle(int32_t a, int32_t b, int32_t c) {
        indices.insert(indices.end(), {a, b, c});
        faces.push_back(face);
    }
    // Lower left, lower right, upper right, upper left of its texture.
    void quad(V3 a, V3 b, V3 c, V3 d) {
        const int32_t v = vertex(a, 0, 1);
        vertex(b, 1, 1);
        vertex(c, 1, 0);
        vertex(d, 0, 0);
        square(v, v + 1, v + 2, v + 3);
    }
    void square(int32_t a, int32_t b, int32_t c, int32_t d) {
        triangle(a, b, c);
        triangle(c, d, a);
        ++face;
    }
    // Points on a circle of the size's width and depth.
    struct Circle {
        std::vector<float> cos, sin;
        explicit Circle(int32_t n) {
            for (int32_t i = 0; i <= n; ++i) {
                const double a = 2.0 * kPi * i / n;
                cos.push_back(static_cast<float>(std::cos(a)));
                sin.push_back(static_cast<float>(std::sin(a)));
            }
        }
    };
    // One face round its middle, looking up or down.
    void disc(const Circle& circle, float rx, float y, float rz, bool up) {
        const int32_t n = size32(circle.cos.size()) - 1;
        const int32_t middle = vertex({0, y, 0}, 0.5f, 0.5f);
        for (int32_t i = 0; i < n; ++i) {
            const float c = circle.cos[static_cast<size_t>(i)], s = circle.sin[static_cast<size_t>(i)];
            vertex({rx * c, y, rz * s}, 0.5f + 0.5f * c, up ? 0.5f - 0.5f * s : 0.5f + 0.5f * s);
        }
        disc_faces(middle, middle + 1, n, up);
    }
    void disc_faces(int32_t middle, int32_t ring, int32_t n, bool up) {
        for (int32_t i = 0; i < n; ++i) {
            const int32_t a = ring + i, b = ring + (i + 1) % n;
            triangle(middle, up ? b : a, up ? a : b);
        }
        ++face;
    }
    // Quads between the rows of a grid of vertices that has one more each way.
    void grid(int32_t rows, int32_t columns) {
        for (int32_t i = 0; i < rows; ++i) {
            for (int32_t j = 0; j < columns; ++j) {
                const int32_t here = i * (columns + 1) + j, below = (i + 1) * (columns + 1) + j;
                square(here, below, below + 1, here + 1);
            }
        }
    }
};

// Part of an ellipsoid, from the top down to `arc`.
void dome(Shape& s, int32_t stacks, int32_t slices, double arc, float rx, float ry, float rz) {
    const Shape::Circle circle(slices);
    for (int32_t i = 0; i <= stacks; ++i) {
        const double phi = arc * i / stacks;
        const auto sin_phi = static_cast<float>(std::sin(phi)), cos_phi = static_cast<float>(std::cos(phi));
        for (int32_t j = 0; j <= slices; ++j) {
            const auto k = static_cast<size_t>(j);
            s.vertex({rx * sin_phi * circle.cos[k], ry * cos_phi, rz * sin_phi * circle.sin[k]},
                     static_cast<float>(j) / static_cast<float>(slices), static_cast<float>(i) / static_cast<float>(stacks));
        }
    }
    s.grid(stacks, slices);
}

Shape make(int32_t kind, V3 size) {
    Shape s;
    const float w = size.x / 2.0f, h = size.y / 2.0f, d = size.z / 2.0f;
    switch (kind) {
        case MED_CUBE:  // front, back, left, right, top, bottom
            s.quad({w, -h, -d}, {-w, -h, -d}, {-w, h, -d}, {w, h, -d});
            s.quad({-w, -h, d}, {w, -h, d}, {w, h, d}, {-w, h, d});
            s.quad({-w, -h, -d}, {-w, -h, d}, {-w, h, d}, {-w, h, -d});
            s.quad({w, -h, d}, {w, -h, -d}, {w, h, -d}, {w, h, d});
            s.quad({-w, h, d}, {w, h, d}, {w, h, -d}, {-w, h, -d});
            s.quad({-w, -h, -d}, {w, -h, -d}, {w, -h, d}, {-w, -h, d});
            break;
        case MED_PYRAMID: {
            const V3 fl{w, -h, -d}, fr{-w, -h, -d}, bl{-w, -h, d}, br{w, -h, d};  // as seen from each side
            for (const auto& [a, b] : {std::pair{fl, fr}, std::pair{bl, br}, std::pair{fr, bl}, std::pair{br, fl}}) {
                const int32_t top = s.vertex({0, h, 0}, 0.5f, 0);
                s.vertex(a, 0, 1);
                s.vertex(b, 1, 1);
                s.triangle(top, top + 1, top + 2);
                ++s.face;
            }
            const int32_t v = s.vertex(bl, 0, 0);
            s.vertex(br, 1, 0);
            s.vertex(fl, 1, 1);
            s.vertex(fr, 0, 1);
            s.square(v, v + 1, v + 2, v + 3);
            break;
        }
        case MED_PANE: {
            constexpr float t = 0.005f;  // two sides that do not fight over depth
            s.quad({w, -h, -t}, {-w, -h, -t}, {-w, h, -t}, {w, h, -t});
            s.quad({-w, -h, t}, {w, -h, t}, {w, h, t}, {-w, h, t});
            break;
        }
        case MED_SPRITE:
            s.quad({w, -h, 0}, {-w, -h, 0}, {-w, h, 0}, {w, h, 0});
            break;
        case MED_CROSS:  // the front and back of two panes
            s.quad({w, -h, d}, {-w, -h, -d}, {-w, h, -d}, {w, h, d});
            s.quad({-w, -h, -d}, {w, -h, d}, {w, h, d}, {-w, h, -d});
            s.quad({w, -h, -d}, {-w, -h, d}, {-w, h, d}, {w, h, -d});
            s.quad({-w, -h, d}, {w, -h, -d}, {w, h, -d}, {-w, h, d});
            break;
        case MED_WEDGE: {  // bottom, back, slope, left, right
            s.quad({-w, -h, d}, {w, -h, d}, {w, -h, -d}, {-w, -h, -d});
            s.quad({w, -h, d}, {-w, -h, d}, {-w, h, d}, {w, h, d});
            s.quad({-w, -h, -d}, {w, -h, -d}, {w, h, d}, {-w, h, d});
            const std::array<V3, 3> sides[2] = {{{{-w, -h, -d}, {-w, -h, d}, {-w, h, d}}}, {{{w, -h, d}, {w, -h, -d}, {w, h, d}}}};
            for (const auto& side : sides) {
                const int32_t v = s.vertex(side[0], 0, 1);
                s.vertex(side[1], 1, 1);
                s.vertex(side[2], 1, 0);
                s.triangle(v, v + 1, v + 2);
                ++s.face;
            }
            break;
        }
        case MED_CYLINDER: {
            constexpr int32_t n = 12;
            const Shape::Circle circle(n);
            for (size_t i = 0; i < n; ++i) {
                const float x0 = w * circle.cos[i], z0 = d * circle.sin[i];
                const float x1 = w * circle.cos[i + 1], z1 = d * circle.sin[i + 1];
                s.quad({x0, -h, z0}, {x1, -h, z1}, {x1, h, z1}, {x0, h, z0});
            }
            s.disc(circle, w, h, d, true);
            s.disc(circle, w, -h, d, false);
            break;
        }
        case MED_CONE: {
            constexpr int32_t n = 12;
            const Shape::Circle circle(n);
            for (size_t i = 0; i < n; ++i) {
                const int32_t top = s.vertex({0, h, 0}, 0.5f, 0);
                s.vertex({w * circle.cos[i], -h, d * circle.sin[i]}, 0, 1);
                s.vertex({w * circle.cos[i + 1], -h, d * circle.sin[i + 1]}, 1, 1);
                s.triangle(top, top + 1, top + 2);
                ++s.face;
            }
            s.disc(circle, w, -h, d, false);
            break;
        }
        case MED_SPHERE:
            dome(s, 8, 12, kPi, w, h, d);
            break;
        case MED_HEMISPHERE: {
            constexpr int32_t n = 12;
            dome(s, 4, n, kPi / 2.0, w, size.y, d);
            const Shape::Circle circle(n);
            const int32_t ring = size32(s.positions.size() / 3);
            for (size_t i = 0; i < n; ++i) {
                s.vertex({w * circle.cos[i], 0, d * circle.sin[i]}, 0.5f + 0.5f * circle.cos[i], 0.5f + 0.5f * circle.sin[i]);
            }
            s.disc_faces(s.vertex({0, 0, 0}, 0.5f, 0.5f), ring, n, false);
            break;
        }
        case MED_TORUS: {
            constexpr int32_t around = 16, tube = 8;
            const Shape::Circle big(around), small(tube);
            const float rx = w - h, rz = d - h;  // the tube is as thick as the shape is high
            for (size_t i = 0; i <= around; ++i) {
                for (size_t j = 0; j <= tube; ++j) {
                    s.vertex({(rx + h * small.cos[j]) * big.cos[i], h * small.sin[j], (rz + h * small.cos[j]) * big.sin[i]},
                             static_cast<float>(i) / static_cast<float>(around), static_cast<float>(j) / static_cast<float>(tube));
                }
            }
            s.grid(around, tube);
            break;
        }
        default: throw Refused(MED_ERR_RANGE, "no shape " + std::to_string(kind));
    }
    return s;
}

}  // namespace

med_geometry shape(int32_t kind, const float* size) {
    thread_local Shape made;
    made = make(kind, at(size, 0));
    return {made.positions.data(),         made.uvs.data(),
            made.indices.data(),           made.faces.data(),
            size32(made.positions.size() / 3), size32(made.indices.size()),
            size32(made.faces.size()),     made.face};
}

}  // namespace mason::edit
