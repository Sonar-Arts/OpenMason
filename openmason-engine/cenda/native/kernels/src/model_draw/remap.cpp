// A pose carried over between two skeletons of the same shape (mmd_remap).

#include "abi.hpp"

#include "../rig/rig_internal.hpp"

#include <algorithm>
#include <vector>

using namespace mason::model_draw;

struct mmd_remap {
    std::vector<int32_t> from;  // the host's joint of each of the model's
    int32_t reads = 0;          // host joints it needs
};

extern "C" {

mmd_remap* mmd_remap_create(const cr_rig* model, const cr_rig* host) {
    if (model == nullptr || host == nullptr || host->joints.empty()) {
        fail(MMD_ERR_ARG, "null rig, or a host without joints");
        return nullptr;
    }
    mmd_remap* remap = nullptr;
    contained([&] {
        auto made = std::make_unique<mmd_remap>();
        const auto root = std::find_if(host->joints.begin(), host->joints.end(), [](const cenda::rig::Joint& j) {
            return j.kind == CR_JOINT_PART && j.parent < 0;
        });
        const auto fallback = static_cast<int32_t>(root != host->joints.end() ? root - host->joints.begin() : 0);
        for (const cenda::rig::Joint& j : model->joints) {
            int32_t at = j.kind == CR_JOINT_BONE ? cr_rig_find(host, j.id.c_str()) : -1;
            if (at < 0) at = cr_rig_find(host, j.name.c_str());
            if (at < 0 && j.kind == CR_JOINT_PART) at = fallback;
            if (at < 0) return fail(MMD_ERR_ARG, "bone '" + j.name + "' is not in the host's skeleton");
            made->from.push_back(at);
            made->reads = std::max(made->reads, at + 1);
        }
        remap = made.release();
        return static_cast<int32_t>(MMD_OK);
    });
    return remap;
}

void mmd_remap_destroy(mmd_remap* remap) { delete remap; }

int32_t mmd_remap_joints(const mmd_remap* remap, int32_t* out) {
    if (remap == nullptr) return fail(MMD_ERR_ARG, "null remap");
    if (out != nullptr) std::copy(remap->from.begin(), remap->from.end(), out);
    return static_cast<int32_t>(remap->from.size());
}

int32_t mmd_remap_apply(const mmd_remap* remap, const float* host_joints, int32_t host_joint_count, float* out) {
    if (remap == nullptr || host_joints == nullptr || out == nullptr) return fail(MMD_ERR_ARG, "null remap, pose or output");
    if (host_joint_count < remap->reads) return fail(MMD_ERR_ARG, "the host's pose has fewer joints than its skeleton");
    for (const int32_t j : remap->from) {
        std::copy_n(host_joints + static_cast<size_t>(j) * 16, 16, out);
        out += 16;
    }
    return MMD_OK;
}

}  // extern "C"
