#include "view/program.hpp"

#include "mason/program.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace mason::editor {

unsigned build_program(const char* what, const std::string& vertex, const std::string& geometry, const std::string& fragment) {
    const std::array<std::pair<int32_t, const std::string*>, 3> sources = {
        {{MPR_VERTEX, &vertex}, {MPR_GEOMETRY, &geometry}, {MPR_FRAGMENT, &fragment}}};
    std::array<uint32_t, 3> stages{};
    const uint32_t program = mpr_program_create();
    bool ok = program != 0;
    for (size_t i = 0; i < sources.size() && ok; i++) {
        const auto& [kind, text] = sources[i];
        if (text->empty()) continue;
        stages[i] = mpr_stage(kind, text->data(), static_cast<int64_t>(text->size()));
        ok = stages[i] != 0;
    }
    if (ok) {
        ok = mpr_program_link(program, stages.data(), static_cast<int32_t>(stages.size())) == MPR_OK;
        stages = {};  // the link deleted them
    }
    if (!ok) {
        const std::string why = mpr_last_error();
        for (const uint32_t stage : stages) mpr_stage_destroy(stage);
        mpr_program_destroy(program);
        throw std::runtime_error(std::string(what) + ": " + why);
    }
    return program;
}

}  // namespace mason::editor
