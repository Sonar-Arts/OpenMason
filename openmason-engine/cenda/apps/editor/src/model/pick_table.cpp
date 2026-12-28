#include "model/pick_table.hpp"

#include <algorithm>
#include <tuple>

namespace mason::editor {

PickTable pick_table(const ModelAsset& m) {
    PickTable out;
    out.triangles.resize(m.indices.size() / 3);
    out.vertices.assign(static_cast<std::size_t>(m.vertex_count()), -1);

    using Place = std::tuple<int, float, float, float>;
    std::map<Place, std::int32_t> places;
    std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> edges;
    for (std::size_t f = 0; f < m.faces.size(); ++f) {
        const mmd_face& face = m.faces[f];
        const auto first = static_cast<std::size_t>(face.first / 3);
        const std::size_t end = std::min(out.triangles.size(), first + static_cast<std::size_t>(face.count / 3));
        // A side only one triangle of the face has is an edge of it.
        std::map<std::pair<std::int32_t, std::int32_t>, int> sides;
        const auto side = [&](std::size_t t, std::size_t k) {
            const auto vertex = [&](std::size_t corner) {
                const auto v = static_cast<std::size_t>(m.indices[t * 3 + corner % 3]);
                std::int32_t& id = out.vertices[v];
                if (id < 0) {
                    const float* p = &m.positions[v * 3];
                    id = places.try_emplace({face.part, p[0], p[1], p[2]}, static_cast<std::int32_t>(places.size())).first->second;
                }
                return id;
            };
            return std::pair(std::minmax({vertex(k), vertex(k + 1)}));
        };
        for (std::size_t t = first; t < end; ++t) {
            for (std::size_t k = 0; k < 3; ++k) ++sides[side(t, k)];
        }
        for (std::size_t t = first; t < end; ++t) {
            out.triangles[t].face = static_cast<std::int32_t>(f);
            for (std::size_t k = 0; k < 3; ++k) {
                const auto s = side(t, k);
                if (sides[s] == 1) out.triangles[t].edges[k] = edges.try_emplace(s, static_cast<std::int32_t>(edges.size())).first->second;
            }
        }
    }
    return out;
}

}  // namespace mason::editor
