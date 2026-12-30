#include "view/eyes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor {

namespace {

constexpr float kTurn = 0.25f, kZoom = 2;  // degrees: a pixel, a step of the wheel

float radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180; }

Mat4 times(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t k = 0; k < 4; ++k) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        }
    }
    return out;
}

}  // namespace

void EyesView::turn(float dx, float dy) {
    yaw = std::remainder(yaw - dx * kTurn, 360.f);
    pitch = std::clamp(pitch - dy * kTurn, -Camera::kMaxPitch, Camera::kMaxPitch);
}

void EyesView::zoom(float wheel) { fov = std::clamp(fov - wheel * kZoom, kMinFov, kMaxFov); }

bool EyesView::look(const CharacterDocument& character, const float* skin, const float* world, const Pose& pose, float aspect) {
    problem_ = "Nothing is posed yet";
    if (!skin || !world) return false;
    Vec3 eyes{};
    const Handle<cr_mask, cr_mask_destroy> arms(cr_mask_create(character.rig(), 0));
    if (cc_char_eyes_point(character.definition(), character.rig(), skin, world, eyes.data()) < 0 ||
        cc_char_view_mask(character.definition(), character.rig(), CC_VIEW_FIRST_PERSON, arms.get(), nullptr) < 0) {
        problem_ = cc_last_error();
        return false;
    }
    // It looks to -Z; yaw about Y, then pitch about X.
    const float sy = std::sin(radians(yaw)), cy = std::cos(radians(yaw)), sp = std::sin(radians(pitch)), cp = std::cos(radians(pitch));
    Mat4 turned{cy, 0, -sy, 0, sy * sp, cp, cy * sp, 0, sy * cp, -sp, cy * cp, 0, 0, 0, 0, 1};
    lens_.view = look_at(eyes, {eyes[0] - turned[8], eyes[1] - turned[9], eyes[2] - turned[10]}, {turned[4], turned[5], turned[6]});
    lens_.projection = perspective(radians(fov), aspect, 0.05f, 400);
    cr_first_person_desc desc{};
    desc.fov_y_deg = fov;
    Mat4 pull{};
    if (cr_first_person_projection(lens_.view.data(), lens_.projection.data(), &desc, lens_.models.data(), pull.data()) < 0) {
        problem_ = cr_last_error();
        return false;
    }
    // The arms turn with the look, about the eyes.
    if (!arms_follow) turned = identity();
    Mat4 to = identity(), back = identity();
    for (std::size_t c = 0; c < 3; ++c) {
        to[12 + c] = eyes[c];
        back[12 + c] = -eyes[c];
    }
    const Mat4 base = times(times(pull, to), times(turned, back));
    if (!pose(base.data(), skin_, world_)) return false;
    if (cr_palette_hide(character.rig(), arms.get(), world_.data(), skin_.data()) < 0) {
        problem_ = cr_last_error();
        return false;
    }
    problem_.clear();
    return true;
}

}  // namespace mason::editor
