#include "model/animation_player.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor {

namespace {

[[noreturn]] void refused() { throw std::runtime_error(cm_last_error()); }

AnimationState::Vector vector_of(const Value& v) {
    const auto at = [&](const char* i) { return static_cast<float>(v.at_pointer(i).as_number(0)); };
    return {at("/0"), at("/1"), at("/2")};
}

}  // namespace

// --- Time ---

float AnimationPlayer::snapped(float seconds) const {
    const auto s = document_.state();
    return std::clamp(std::floor(seconds * s->fps + 0.5f) / s->fps, 0.f, s->duration);
}

void AnimationPlayer::seek(float seconds) { time_ = std::clamp(seconds, 0.f, document_.state()->duration); }
void AnimationPlayer::seek_frame(float seconds) { time_ = snapped(seconds); }

void AnimationPlayer::step(int frames) {
    playing = false;
    seek_frame(time_ + static_cast<float>(frames) / document_.state()->fps);
}

void AnimationPlayer::advance(float seconds) {
    const float duration = document_.state()->duration;
    if (playing && duration > 0) time_ = std::fmod(time_ + seconds, duration);
    time_ = std::min(time_, duration);  // it may have become shorter
}

// --- The pose ---

void AnimationPlayer::take_shapes() {
    shapes_.clear();
    weights_.clear();
    const cr_morphs* const all = document_.model().model().morphs.get();
    const cm_clip* const baked = cm_author_clip(document_.session());
    if (!baked) refused();
    for (int i = 0; all && i < cr_morphs_target_count(all); ++i) {
        float usual[3]{};  // its weight, the lowest, the highest
        if (cr_morphs_target_params(all, i, usual) < 0) throw std::runtime_error(cr_last_error());
        const char* const name = cr_morphs_target_name(all, i);
        const int track = cm_clip_morph_find(baked, name);
        shapes_.push_back({name, usual[1], usual[2], track >= 0});
        weights_.push_back(track >= 0 ? cm_clip_morph_sample(baked, track, time_) : usual[0]);
    }
}

void AnimationPlayer::pose() {
    const Posed wanted{document_.revision(), time_, stage(), in_place};
    if (posed_ == wanted) return;
    posed_ = {};
    const CharacterDocument& model = document_.model();
    const cm_author* const session = document_.session();
    const std::size_t joints = model.joints().size();
    locals_.resize(joints * 9);
    if (cm_author_pose(session, time_, stage(), locals_.data()) < 0) refused();
    base_ = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (in_place) {
        float way[4]{};  // and how far it turned, in degrees
        if (cm_author_root_motion(session, time_, way) < 0) refused();
        const float turn = -way[3] * std::numbers::pi_v<float> / 180, s = std::sin(turn), c = std::cos(turn);
        base_[0] = base_[10] = c;
        base_[2] = -s;
        base_[8] = s;
        for (std::size_t r = 0; r < 3; ++r) base_[12 + r] = -(base_[r] * way[0] + base_[4 + r] * way[1] + base_[8 + r] * way[2]);
    }
    pose_again(nullptr, skin_, world_);
    overlay_.reset(cc_char_overlay(model.definition(), model.rig(), nullptr, locals_.data(), nullptr, nullptr));
    if (!overlay_) throw std::runtime_error(cc_last_error());
    take_shapes();

    handles_.clear();
    const auto parsed = parse_json(cm_author_handles(session, time_));
    const Array* const all = parsed ? parsed->array() : nullptr;
    for (const Value& h : all ? *all : Array{}) {
        AnimationHandle handle{h["effector"].as_string(), h["kind"].as_string(), vector_of(h["target"]), vector_of(h["end"]), {}, static_cast<float>(h["weight"].as_number(0))};
        if (h.find("pole")) handle.pole = vector_of(h["pole"]);
        handles_.push_back(std::move(handle));
    }
    posed_ = wanted;
}

bool AnimationPlayer::pose_again(const float* moved, std::vector<float>& skin, std::vector<float>& world) const {
    if (locals_.empty()) return false;
    Matrix to = base_;
    for (std::size_t c = 0; moved && c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            to[c * 4 + r] = 0;
            for (std::size_t k = 0; k < 4; ++k) to[c * 4 + r] += moved[k * 4 + r] * base_[c * 4 + k];
        }
    }
    skin.resize(locals_.size() / 9 * 16);
    world.resize(skin.size());
    if (cr_rig_pose_locals(document_.model().rig(), locals_.data(), nullptr, 0, to.data(), skin.data(), world.data(), nullptr) < 0) {
        throw std::runtime_error(cr_last_error());
    }
    return true;
}

const AnimationHandle* AnimationPlayer::handle(std::string_view effector) const {
    const auto it = std::ranges::find(handles_, effector, &AnimationHandle::effector);
    return it == handles_.end() ? nullptr : &*it;
}

// --- Another character's clip ---

RetargetSource::RetargetSource(const fs::path& character, const fs::path& clip, const fs::path& project, const Contributions& known)
    : clip_file_(clip), character_(character, project, known) {
    const auto bytes = read_file(clip);
    if (!bytes) throw std::runtime_error(to_utf8(clip.filename()) + " cannot be read");
    clip_.reset(cm_clip_read(reinterpret_cast<const std::uint8_t*>(bytes->data()), static_cast<std::int64_t>(bytes->size()), nullptr));
    cm_header h{};
    if (!clip_ || cm_clip_header_get(clip_.get(), &h) < 0) refused();
    duration_ = h.duration;
    player_.reset(cm_author_create(clip_.get(), character_.rig(), character_.definition()));
    if (!player_) refused();
}

const float* RetargetSource::pose(float seconds) {
    skin_.resize(character_.joints().size() * 16);
    if (cm_author_compose(player_.get(), duration_ > 0 ? std::fmod(seconds, duration_) : 0, CM_STAGE_FINAL, nullptr, skin_.data(), nullptr) < 0) refused();
    return skin_.data();
}

void RetargetSource::bake_onto(AnimationDocument& animation, const std::string& layer) const {
    const CharacterDocument& to = animation.model();
    const Handle<cc_retargeter, cc_retarget_destroy> way(cc_retarget_create(character_.rig(), character_.definition(), to.rig(), to.definition()));
    if (!way) throw std::runtime_error(cc_last_error());
    animation.bake(clip_.get(), way.get(), layer);
}

}  // namespace mason::editor
