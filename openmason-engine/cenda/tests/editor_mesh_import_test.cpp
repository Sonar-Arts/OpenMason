// The editor's glTF / OBJ import, without a window (ctest editor_meshes).
#include "editor_mesh_test.hpp"

#include "model/model_import.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace mesh_test {

namespace {

class TempFolder {
public:
    TempFolder()
        : path_(fs::temp_directory_path() /
                ("mason-editor-import-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {}
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

std::array<float, 3> extent(const MeshDocument& document) {
    const auto xyz = document.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    std::array<float, 3> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max()};
    std::array<float, 3> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest()};
    for (std::size_t i = 0; i + 2 < xyz.size(); i += 3) {
        for (std::size_t c = 0; c < 3; ++c) {
            low[c] = std::min(low[c], xyz[i + c]);
            high[c] = std::max(high[c], xyz[i + c]);
        }
    }
    return {high[0] - low[0], high[1] - low[1], high[2] - low[2]};
}

}  // namespace

void imports() {
    const fs::path fixtures = MASON_IMPORT_FIXTURES;
    const Imported cube = import_model(fixtures / "morph_cube.gltf", {});
    MeshDocument document("x", cube.omo);
    CHECK(!document.state()->parts.empty());
    CHECK(document.state()->faces > 0);
    CHECK(cube.parts == static_cast<int>(document.state()->parts.size()));
    CHECK(cube.faces == document.state()->faces);
    CHECK(cube.shape_keys == 2);

    ImportOptions scaled_options;
    scaled_options.unit_scale = 2;
    const Imported scaled = import_model(fixtures / "morph_cube.gltf", scaled_options);
    MeshDocument scaled_document("x", scaled.omo);
    const std::array<float, 3> ordinary_size = extent(document), scaled_size = extent(scaled_document);
    for (std::size_t c = 0; c < 3; ++c) CHECK(std::abs(scaled_size[c] - 2.f * ordinary_size[c]) < 1e-4f);

    ImportOptions triangle_options;
    triangle_options.merge_quads = false;
    const Imported triangles = import_model(fixtures / "morph_cube.gltf", triangle_options);
    MeshDocument triangle_document("x", triangles.omo);
    CHECK(triangle_document.state()->faces > document.state()->faces);

    bool missing_threw = false;
    try {
        (void)import_model(fixtures / "file-that-is-not-there.gltf", {});
    } catch (const std::runtime_error&) {
        missing_threw = true;
    }
    CHECK(missing_threw);

    const Imported animated = import_model(fixtures / "animation.gltf", {});
    CHECK(animated.clips.size() == 1);
    if (animated.clips.empty()) return;
    TempFolder temporary;
    const fs::path folder = temporary.path() / "clips";
    const std::vector<fs::path> first = write_clips(animated, folder);
    CHECK(first.size() == 1);
    if (first.size() != 1) return;
    CHECK(first[0].filename() == "animation - Wiggle.omanim");
    CHECK(write_file(first[0], "keep"));
    const std::vector<fs::path> second = write_clips(animated, folder);
    CHECK(second.size() == 1 && second[0].filename() == "animation - Wiggle (2).omanim");
    CHECK(read_file(first[0]).value_or("") == "keep");
    const std::vector<fs::path> third = write_clips(animated, folder);
    CHECK(third.size() == 1 && third[0].filename() == "animation - Wiggle (3).omanim");

    Imported named = animated;
    named.clips[0].name = "bad/name";
    const std::vector<fs::path> safe = write_clips(named, temporary.path() / "safe");
    CHECK(safe.size() == 1 && safe[0].filename() == "animation - bad_name.omanim");
}

}  // namespace mesh_test
