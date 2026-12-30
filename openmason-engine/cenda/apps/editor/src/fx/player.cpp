#include "fx/player.hpp"

#include "fx/fx_document.hpp"
#include "omformat/omfx_wire.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>

namespace mason::editor::fx {

namespace {

constexpr int kBudget = 60'000, kInstances = 4096;
constexpr std::uint64_t kSeed = 0x5EED0FFA57;
constexpr float kLongestStep = 0.25f, kPause = 0.6f;
constexpr std::size_t kLines = 12;

int check(int status) {
    if (status < 0) throw std::runtime_error(mfx_last_error());
    return status;
}

template <typename Call>
int with_wire(const auto& value, const Call& call) {
    const omfx::Bytes wire = omfx::encode(value);
    return check(call(reinterpret_cast<const std::uint8_t*>(wire.data()), static_cast<std::int64_t>(wire.size())));
}

}  // namespace

ReadyFx make_ready(mfx_system* particles, mfx_world* world, const omfx::Document& d) {
    ReadyFx out;
    for (const omfx::Effect& e : d.effects) {
        std::vector<int> spawned;
        for (const omfx::SubEmitter& s : e.sub_emitters) spawned.push_back(s.effect == e.name ? -1 : out.effects.at(s.effect));
        out.effects[e.name] = with_wire(e, [&](const std::uint8_t* wire, std::int64_t size) { return mfx_system_compile(particles, wire, size, spawned.data(), static_cast<int>(spawned.size())); });
    }
    std::vector<int> played;
    for (const omfx::Emitter& e : d.system.emitters) played.push_back(out.effects.at(e.effect));
    out.system = with_wire(d.system, [&](const std::uint8_t* wire, std::int64_t size) { return mfx_world_compile(world, wire, size, played.data(), static_cast<int>(played.size())); });
    return out;
}

std::uint32_t pack_color(const std::array<float, 4>& c) {
    std::uint32_t out = 0;
    for (const float v : c) out = out << 8 | static_cast<std::uint32_t>(std::floor(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f));
    return out;
}

std::array<float, 4> unpack_color(std::uint32_t rgba) {
    const auto part = [rgba](unsigned shift) { return static_cast<float>(rgba >> shift & 0xFF) / 255.f; };
    return {part(24), part(16), part(8), part(0)};
}

Player::Player(bool gpu) : gpu_(gpu) { rebuild(); }
Player::~Player() = default;

void Player::rebuild() {
    slot_ = -1;
    effects_.clear();
    world_.reset();
    gpu_decided_ = false;
    particles_.reset(mfx_system_create(kBudget, kSeed), mfx_system_destroy);
    if (!particles_) throw std::runtime_error(mfx_last_error());
    // Solid below 0, as long as there is a floor.
    const auto heights = [](void* user, const std::int32_t*, const std::int32_t* y, const std::int32_t*, std::int32_t count, float* out) {
        const bool floor = static_cast<const Collider*>(user)->floor;
        for (int i = 0; i < count; ++i) out[i] = floor && y[i] < 0 ? 1.f : 0.f;
    };
    check(mfx_system_collider(particles_.get(), heights, &collider_));
    world_.reset(mfx_world_create(particles_.get(), kInstances));
    if (!world_) throw std::runtime_error(mfx_last_error());
}

void Player::set_floor(bool there) {
    collider_.floor = there;
    restart();
}

int Player::ready_effect(const omfx::Effect& e) {
    const auto known = effects_.find(e.name);
    if (known != effects_.end() && known->second.effect == e) return known->second.id;
    std::vector<int> targets;
    for (const omfx::SubEmitter& s : e.sub_emitters) {
        const omfx::Effect* const target = find_effect(*shown_, s.effect);
        targets.push_back(!target || s.effect == e.name ? -1 : ready_effect(*target));
    }
    if (e.simulation == omfx::Simulation::gpu && !std::exchange(gpu_decided_, true)) check(mfx_system_gpu(particles_.get(), gpu_));
    const int count = static_cast<int>(targets.size());
    if (known != effects_.end()) {
        with_wire(e, [&](const std::uint8_t* wire, std::int64_t size) { return mfx_system_replace(particles_.get(), known->second.id, wire, size, targets.data(), count); });
        known->second.effect = e;
        return known->second.id;
    }
    const int id = with_wire(e, [&](const std::uint8_t* wire, std::int64_t size) { return mfx_system_compile(particles_.get(), wire, size, targets.data(), count); });
    effects_.insert_or_assign(e.name, Compiled{id, e});
    return id;
}

int Player::compile_system() {
    std::vector<int> effects;
    for (const omfx::Emitter& e : system_.emitters) effects.push_back(effects_.at(e.effect).id);
    return with_wire(system_, [&](const std::uint8_t* wire, std::int64_t size) {
        return mfx_world_compile(world_.get(), wire, size, effects.data(), static_cast<int>(effects.size()));
    });
}

void Player::ready_effects() {
    for (const omfx::Effect& e : shown_->effects) ready_effect(e);
}

bool Player::show(const std::shared_ptr<const omfx::Document>& d, const std::set<std::string>& muted, const std::set<std::string>& soloed) {
    omfx::System next = filtered(d->system, muted, soloed);
    if (slot_ >= 0 && shown_ == d && next == system_) return false;
    const bool another = slot_ < 0 || !shown_ || shown_->system.name != d->system.name;
    shown_ = d;
    system_ = std::move(next);
    if (another) {
        restart();
        return true;
    }
    ready_effects();
    check(mfx_instance_retarget(world_.get(), slot_, compile_system()));
    apply_parameters();
    return false;
}

void Player::restart() {
    rebuild();
    start();
}

void Player::start() {
    replay_in_ = -1;
    if (!shown_) return;
    ready_effects();
    slot_ = check(mfx_world_play(world_.get(), compile_system(), 0, static_cast<double>(kHeight), 0));
    apply_parameters();
}

void Player::tell(int outputs) {
    const mfx_output* const all = mfx_world_outputs(world_.get());
    for (int i = 0; i < outputs; ++i) {
        const mfx_output& o = all[i];
        const auto index = static_cast<std::size_t>(o.index);
        std::string what;
        if (o.kind == MFX_CUE) what = "sound " + system_.cues.at(index).sound;
        else if (o.kind == MFX_EVENT) what = "event " + system_.handlers.at(index).forward.value_or("");
        else what = "sound " + system_.handlers.at(index).sound.value_or("");
        log_.push_front(std::format("{:.2f}s {}", time(), what));
        if (log_.size() > kLines) log_.pop_back();
    }
}

float Player::step(float seconds) {
    if (!playing || !shown_) return 0;
    const float dt = std::min(seconds * speed, kLongestStep);
    check(mfx_system_wind(particles_.get(), wind, 0, 0));
    mfx_instance now{};
    const bool alive = slot_ >= 0 && mfx_instance_get(world_.get(), slot_, &now) == MFX_OK && (now.flags & MFX_INSTANCE_ALIVE);
    if (!alive && loop) {
        if (replay_in_ < 0) replay_in_ = kPause;
        replay_in_ -= dt;
    }
    for (int phase = MFX_PHASE_START; phase <= MFX_PHASE_RETIRE; ++phase) tell(check(mfx_world_phase(world_.get(), phase, dt)));
    if (!alive && loop && replay_in_ <= 0) {
        if (slot_ >= 0) check(mfx_instance_release(world_.get(), slot_));
        start();
    }
    return dt;
}

// --- Parameters and events ---

void Player::set_parameter(const std::string& name, const Value4& value) {
    parameters_[name] = value;
    apply_parameters();
}

const Player::Value4* Player::parameter(const std::string& name) const {
    const auto it = parameters_.find(name);
    return it == parameters_.end() ? nullptr : &it->second;
}

void Player::reset_parameters() {
    parameters_.clear();
    restart();
}

void Player::apply_parameters() {
    if (slot_ < 0) return;
    for (std::size_t i = 0; i < system_.parameters.size(); ++i) {
        const omfx::Parameter& p = system_.parameters[i];
        const Value4* const given = parameter(p.name);
        if (!given) continue;
        Value4 v = *given;
        if (p.type == omfx::ParameterType::color) v = unpack_color(pack_color(v));
        else std::fill(v.begin() + (p.type == omfx::ParameterType::scalar ? 1 : 3), v.end(), 0.f);
        check(mfx_instance_set(world_.get(), slot_, static_cast<int>(i), v[0], v[1], v[2], v[3]));
    }
}

bool Player::raise(const std::string& event) {
    if (slot_ < 0) return false;
    for (std::size_t i = 0; i < system_.handlers.size(); ++i) {
        const omfx::EventHandler& h = system_.handlers[i];
        if (h.trigger != omfx::EventTrigger::custom || h.source != event) continue;
        check(mfx_instance_raise(world_.get(), slot_, static_cast<int>(i)));
        return true;
    }
    return false;
}

// --- What there is ---

double Player::time() const {
    mfx_instance now{};
    return slot_ >= 0 && mfx_instance_get(world_.get(), slot_, &now) == MFX_OK ? now.time : 0;
}

mfx_system_info Player::info() const {
    mfx_system_info out{};
    check(mfx_system_get(particles_.get(), &out));
    return out;
}

std::optional<FxBox> bounds_of(mfx_system* particles) {
    mfx_particles all{};
    check(mfx_system_particles(particles, &all));
    if (all.live == 0) return std::nullopt;
    FxBox box{};
    for (std::size_t c = 0; c < 3; ++c) {
        const auto [low, high] = std::ranges::minmax(std::span(all.position[c], static_cast<std::size_t>(all.live)));
        box.low[c] = static_cast<double>(low);
        box.high[c] = static_cast<double>(high);
    }
    return box;
}

}  // namespace mason::editor::fx
