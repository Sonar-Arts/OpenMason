// What the debug-draw files share (mason/debug_draw.h): errors, and the shapes a buffer holds.
#pragma once

#include "mason/debug_draw.h"

#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <vector>

namespace mason::debug_draw {

int32_t fail(int32_t code, const std::string& text);

// Nothing a function throws (memory) may cross the C ABI.
template <typename F>
int32_t contained(F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return fail(MDD_ERR_MEMORY, e.what());
    }
}

struct Line {
    double from[3];
    double to[3];
    uint32_t color;  // RGBA8, red in the lowest byte
    float width;     // as attribute 3
    float left;      // seconds
};

// A model's draw with its own copy of what `draw` points at, the mesh and the plan apart.
struct Model {
    mmd_draw draw{};
    std::vector<float> joints;
    std::vector<float> weights;
    std::vector<uint64_t> parts;
    float model[16];
    double origin[3];
    float color[4];
    bool through = false;
};

}  // namespace mason::debug_draw

struct mdd_buffer {
    mutable std::mutex mutex;
    std::vector<mason::debug_draw::Line> lines;
    std::vector<mason::debug_draw::Model> models;
    size_t shown = 0;  // the lines a draw has seen: the first ones
};
