// The GL state guard (mason/gl_state.h) as the native passes use it: a StateGuard on the stack of every
// function that changes GL state, with what the function's contract says it leaves behind.
#pragma once

#include "gl_api.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace mason {

// State a pass may leave at its reset value (0, or unit 0) instead of restoring what it found.
enum StateReset : uint32_t {
    kResetsProgram = 1u << 0,
    kResetsVertexArray = 1u << 1,
    kResetsActiveTexture = 1u << 2,
    kResetsBuffers = 1u << 3,   // generic buffer bindings
    kResetsTextures = 1u << 4,  // textures and samplers of any unit
    kResetsIndexed = 1u << 5,   // indexed uniform and storage buffers
    kResetsDepth = 1u << 6,     // depth test and depth writes off; not the func
    kResetsBlend = 1u << 7,     // blending off; not the func or the equation
    // What a draw or a dispatch ends with when it does not read GL back to restore it.
    kResetsObjects = kResetsProgram | kResetsVertexArray | kResetsActiveTexture | kResetsBuffers
};

// State a pass changes for good, because that is what it is for.
enum StateLeft : uint32_t {
    kLeavesProgram = 1u << 0,
    kLeavesVertexArray = 1u << 1,
    kLeavesActiveTexture = 1u << 2,
    kLeavesFramebuffers = 1u << 3,
    kLeavesViewport = 1u << 4,
    kLeavesDepth = 1u << 5,
    kLeavesBlend = 1u << 6,
    kLeavesRaster = 1u << 7,  // culling, scissor, polygon offset, colour mask
    kLeavesBuffers = 1u << 8,
    // For a pass the host draws inside of: what those draws bind is not the pass's.
    kLeavesTextures = 1u << 9,  // textures and samplers, but for the units of checks_unit
    kLeavesIndexed = 1u << 10,
    kLeavesHostDraws = kLeavesVertexArray | kLeavesBuffers | kLeavesTextures | kLeavesIndexed
};

struct StateSnapshot;

class StateGuard {
public:
    explicit StateGuard(const char* pass, uint32_t resets = 0, uint32_t leaves = 0);
    ~StateGuard();
    StateGuard(const StateGuard&) = delete;
    StateGuard& operator=(const StateGuard&) = delete;

    // The pass leaves this texture unit's bindings, or this indexed buffer binding, as they are.
    StateGuard& leaves_unit(int32_t unit);
    StateGuard& leaves_uniform_buffer(uint32_t binding);
    // The unit's bindings may end at 0.
    StateGuard& resets_unit(int32_t unit);
    // The unit's bindings are the pass's to restore, whatever kLeavesTextures says.
    StateGuard& checks_unit(int32_t unit);
    // Checks now instead of at the end of the scope.
    void finish();
    // Checks nothing: the pass ends in another call (keep the guard in the object and finish() there).
    void cancel();

private:
    std::unique_ptr<StateSnapshot> before_;
    const char* pass_;
    uint32_t resets_;
    uint32_t leaves_;
    std::vector<int32_t> units_;
    std::vector<int32_t> reset_units_;
    std::vector<int32_t> checked_units_;
    std::vector<uint32_t> uniform_buffers_;
};

// The guard of a pass that begins in one call and ends in another: a member of the pass's object. An
// object destroyed inside its pass checks nothing.
class SplitGuard {
public:
    SplitGuard() = default;
    ~SplitGuard() { cancel(); }
    SplitGuard(const SplitGuard&) = delete;
    SplitGuard& operator=(const SplitGuard&) = delete;

    StateGuard& begin(const char* pass, uint32_t resets = 0, uint32_t leaves = 0) {
        cancel();
        return guard_.emplace(pass, resets, leaves);
    }
    [[nodiscard]] bool open() const { return guard_.has_value(); }
    void end() { guard_.reset(); }
    void cancel() {
        if (guard_.has_value()) guard_->cancel();
        guard_.reset();
    }

private:
    std::optional<StateGuard> guard_;
};

}  // namespace mason
