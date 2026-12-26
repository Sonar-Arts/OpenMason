// What of a model is drawn (mmd_plan).
#pragma once

#include "abi.hpp"

#include <cstdint>
#include <string>
#include <vector>

struct mmd_plan {
    // Appends to the last batch when it goes on where that one ends, with the same material.
    class Merged {
    public:
        explicit Merged(std::vector<mmd_batch>& into) : out_(into), from_(into.size()) {}
        void add(int32_t material, int32_t first, int32_t count);

    private:
        std::vector<mmd_batch>& out_;
        size_t from_;  // nothing before it is touched
    };

    // The batches of all parts one after another; part p's are [starts[p], starts[p + 1]).
    struct List {
        std::vector<mmd_batch> batches;
        std::vector<int32_t> starts;
    };
    // The plan under one choice of vertex groups; the first is everything.
    struct View {
        std::vector<uint64_t> hidden;
        std::vector<uint64_t> kept;
        List lit;
        List all;
    };

    int32_t part_count = 0;
    const co_mask_plan* mask = nullptr;
    std::vector<int32_t> materials;
    std::vector<View> views;

    [[nodiscard]] bool has_view(int32_t view) const { return view >= 0 && static_cast<size_t>(view) < views.size(); }
};
