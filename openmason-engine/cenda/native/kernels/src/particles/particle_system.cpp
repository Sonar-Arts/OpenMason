// The particle simulation (particle_system.hpp). In what order things happen, random numbers above all, is part of the
// result: the same seed and steps give the particles the Java simulation gave (ctest editor_fx replays recordings of it).

#include "particle_system.hpp"

#include "fx_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace mason::particles {

using omfx::Shape;
using omfx::Trigger;

// A second version for AVX2, taken where the processor has it: the same operations on more particles at once, so the
// same results (nothing fuses: -ffp-contract=off).
#if defined(__x86_64__) && defined(__linux__) && defined(__GNUC__) && !defined(__clang__) && !defined(__SANITIZE_ADDRESS__)
#define MASON_WIDE __attribute__((target_clones("avx2", "default")))
#else
#define MASON_WIDE
#endif
#if defined(_MSC_VER)
#define MASON_ALONE __restrict
#else
#define MASON_ALONE __restrict__
#endif

namespace {

float length_of(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// u and v, square to `direction` and to each other.
void basis(Vec3 direction, Vec3& u, Vec3& v) {
    const Vec3 helper = std::fabs(direction.x) < 0.9F ? Vec3{1.F, 0.F, 0.F} : Vec3{0.F, 1.F, 0.F};
    u = cross(direction, helper);
    const float length = length_of(u);
    u = {u.x / length, u.y / length, u.z / length};
    v = cross(direction, u);
}

// A speed after friction. What lies on the ground for long would creep down to numbers a processor takes a hundred times
// longer to multiply, and stay there: those are 0. (Java kept them: the one difference to it.)
float slowed(float v, float friction) {
    v *= friction;
    return std::fabs(v) < std::numeric_limits<float>::min() ? std::copysign(0.F, v) : v;
}

uint32_t scale_rgb(uint32_t c, float s) {
    const auto part = [&](unsigned shift) {
        return static_cast<uint32_t>(round_int(static_cast<float>((c >> shift) & 0xFFU) * s)) << shift;
    };
    return part(24) | part(16) | part(8) | (c & 0xFFU);
}

float budget_of(omfx::Priority p) {
    return p == omfx::Priority::ambient ? 0.6F : p == omfx::Priority::normal ? 0.9F : 1.F;
}

int32_t gpu_capacity_of(int32_t max_live) {
    const int32_t want = max_live == 0 ? kDefaultGpuCapacity : std::min(kMaxGpuCapacity, max_live);
    return static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(std::max(64, want))));
}

}  // namespace

// ---- effects -------------------------------------------------------------------------------------

Segment segment(const std::vector<float>& keys, float t) {
    size_t k = 0;
    while (k + 1 < keys.size() && keys[k + 1] <= t) k++;
    if (k + 1 >= keys.size()) return {k, 0.F};
    const float span = keys[k + 1] - keys[k];
    if (span <= 0.F || t <= keys[k]) return {k, 0.F};
    return {k, min_of(1.F, (t - keys[k]) / span)};
}

Compiled::Compiled(const omfx::Effect& e, int32_t id_, uint32_t serial_, std::vector<int32_t> targets_)
    : source(e), id(id_), serial(serial_), life_span(e.lifetime.span()), speed_span(e.speed.span()),
      start_span(e.start_size.span()), end_span(e.end_size.span()), targets(std::move(targets_)),
      budget(budget_of(e.priority)), gpu_capacity(gpu_capacity_of(e.max_live)), programs(particles::compile(e)) {
    direction = {e.direction[0], e.direction[1], e.direction[2]};
    const float length = length_of(direction);
    direction = length < 1e-6F ? Vec3{0.F, 1.F, 0.F} : Vec3{direction.x / length, direction.y / length, direction.z / length};
    basis(direction, u, v);
    cos_spread = static_cast<float>(std::cos(static_cast<double>(e.spread) * (kPi / 180.0)));

    std::vector<omfx::ColorKey> keys = e.color_keys;
    if (keys.empty()) keys = {{0.F, e.color_start}, {1.F, e.color_end}};
    for (const omfx::ColorKey& k : keys) {
        color_t.push_back(k.t);
        for (int shift = 24; shift >= 0; shift -= 8) {
            color_rgba.push_back(static_cast<float>((k.rgba >> static_cast<unsigned>(shift)) & 0xFFU) / 255.F);
        }
    }
    for (const omfx::SizeKey& k : e.size_keys) {
        size_t_keys.push_back(k.t);
        size_v.push_back(k.scale);
    }
    inv_fade_in = e.fade_in > 0.F ? 1.F / e.fade_in : 0.F;
    inv_fade_out = e.fade_out > 0.F ? 1.F / e.fade_out : 0.F;
    rot_min = radians(e.rotation.min);
    rot_span = radians(e.rotation.span());
    spin_min = radians(e.spin.min);
    spin_span = radians(e.spin.span());
    textured = e.sprite == omfx::Sprite::texture;
    animate = textured && e.animate;
    stretched = e.orientation == omfx::Orientation::velocity;
    if (textured) frames.assign(e.textures.size(), MFX_FRAME_MISSING);
    else frames = {e.sprite == omfx::Sprite::square ? MFX_FRAME_SQUARE : MFX_FRAME_SOFT_DISC};
    for (const omfx::SubEmitter& s : e.sub_emitters) has[static_cast<size_t>(s.trigger)] = true;
    max_live = e.max_live == 0 ? std::numeric_limits<int32_t>::max() : e.max_live;
}

void Compiled::resolve(const SpriteLayout* sprites) {
    if (!textured) return;
    for (size_t i = 0; i < frames.size(); i++) {
        const int32_t layer = sprites != nullptr ? sprites->layer_of(source.textures[i]) : -1;
        frames[i] = layer >= 0 && layer < MFX_FIRST_PROCEDURAL_FRAME ? layer : MFX_FRAME_MISSING;
    }
}

float Compiled::size_scale(float t) const {
    if (size_t_keys.empty()) return 1.F;
    const auto [k, w] = segment(size_t_keys, t);
    return w == 0.F ? size_v[k] : size_v[k] + (size_v[k + 1] - size_v[k]) * w;
}

float Compiled::fade(float t) const {
    float f = t < source.fade_in ? t * inv_fade_in : 1.F;
    const float left = 1.F - t;
    if (left < source.fade_out) f = min_of(f, left * inv_fade_out);
    return f;
}

System::System(int32_t capacity, uint64_t seed) : capacity_(capacity), random_(seed), program_random_(0) {
    set_seed(seed);
    events_.reserve(kEventCapacity);
    events_scratch_.resize(kEventCapacity);
    allocate(std::min(capacity, kInitialSlots));
}

void System::set_seed(uint64_t seed) {
    random_.set_seed(seed);
    program_random_.set_seed(seed ^ 0x6A09E667F3BCC909ULL);
}

std::unique_ptr<Compiled> System::make(const omfx::Effect& effect, int32_t id, std::vector<int32_t> targets) {
    if (targets.size() != effect.sub_emitters.size()) throw std::invalid_argument(effect.name + ": one target per sub-emitter");
    for (int32_t& t : targets) {
        if (t < 0) t = id;
        if (t != id && t >= effect_count()) throw std::invalid_argument(effect.name + ": no such sub-emitter target");
    }
    auto c = std::make_unique<Compiled>(effect, id, ++serials_, std::move(targets));
    for (const std::string& name : c->programs.custom_names) {
        const auto found = std::find(custom_names.begin(), custom_names.end(), name);
        c->custom.push_back(static_cast<size_t>(found - custom_names.begin()));
        if (found == custom_names.end()) {
            custom_names.push_back(name);
            custom.emplace_back(static_cast<size_t>(slots_));
        }
    }
    float children = 0.F;
    for (const int32_t t : c->targets) {
        if (t != id) children = std::max(children, at(t).chain_life);
    }
    c->chain_life = effect.lifetime.max + children;
    c->resolve(sprites_.get());
    for (const Program* p : {c->programs.spawn ? &*c->programs.spawn : nullptr, &c->programs.update,
                             c->programs.emitter ? &*c->programs.emitter : nullptr}) {
        if (p == nullptr) continue;
        lanes_.resize(std::max(lanes_.size(), static_cast<size_t>(p->lane_registers) * static_cast<size_t>(kChunk)));
        uniforms_.resize(std::max(uniforms_.size(), static_cast<size_t>(p->uniform_registers)));
    }
    return c;
}

// An effect on the GPU has what it spawns there too.
void System::promote(Compiled& c) {
    c.gpu = true;
    for (const int32_t t : c.targets) {
        if (!at(t).gpu) promote(at(t));
    }
}

int32_t System::compile(const omfx::Effect& effect, std::vector<int32_t> targets) {
    const int32_t id = effect_count();
    if (id >= std::numeric_limits<int16_t>::max()) throw std::length_error("too many distinct effects in one particle system");
    effects_.push_back(make(effect, id, std::move(targets)));
    group_.resize(effects_.size() + 1);
    if (gpu_ && effect.simulation == omfx::Simulation::gpu) promote(at(id));
    return id;
}

void System::replace(int32_t id, const omfx::Effect& effect, std::vector<int32_t> targets) {
    auto next = make(effect, id, std::move(targets));
    next->live = at(id).live;
    effects_[static_cast<size_t>(id)] = std::move(next);
    if (gpu_ && effect.simulation == omfx::Simulation::gpu) promote(at(id));
}

void System::set_sprites(std::shared_ptr<const SpriteLayout> sprites) {
    if (sprites == sprites_) return;
    sprites_ = std::move(sprites);
    for (const auto& e : effects_) e->resolve(sprites_.get());
}

// ---- the pool ------------------------------------------------------------------------------------

void System::allocate(int32_t slots) {
    slots_ = slots;
    const auto n = static_cast<size_t>(slots);
    for (std::vector<float>& c : columns) c.resize(n);
    for (std::vector<float>& c : custom) c.resize(n);
    tint.resize(n);
    effect_id.resize(n);
    frame_offset.resize(n);
    owner.resize(n);
    order_.resize(n);
}

int64_t System::memory_bytes() const {
    return static_cast<int64_t>(slots_) * static_cast<int64_t>(sizeof(float))
           * static_cast<int64_t>(columns.size() + 5 + custom.size());
}

// The last particle takes the place of a dead one.
void System::kill(int32_t i) {
    const auto to = static_cast<size_t>(i);
    at(effect_id[to]).live--;
    const auto last = static_cast<size_t>(--live_);
    if (to == last) return;
    for (std::vector<float>& c : columns) c[to] = c[last];
    for (std::vector<float>& c : custom) c[to] = c[last];
    tint[to] = tint[last];
    effect_id[to] = effect_id[last];
    frame_offset[to] = frame_offset[last];
    owner[to] = owner[last];
}

void System::clear_particles() {
    if (gpu_) gpu_->clear();
    live_ = 0;
    events_.clear();
    keyed_ = false;
    for (const auto& e : effects_) e->live = 0;
    if (world_ != nullptr) world_->cleared();
}

void System::clear() {
    clear_particles();
    emitters_.clear();
}

// ---- surroundings --------------------------------------------------------------------------------

Vec3 System::relative(Point p) const {
    return {static_cast<float>(p.x - anchor_.x), static_cast<float>(p.y - anchor_.y), static_cast<float>(p.z - anchor_.z)};
}

void System::set_anchor(Point anchor) {
    const Vec3 d = relative(anchor);
    anchor_ = anchor;
    if (d.x == 0.F && d.y == 0.F && d.z == 0.F) return;
    const float by[3] = {d.x, d.y, d.z};
    for (size_t axis = 0; axis < 3; axis++) {
        float* p = columns[kPx + axis].data();
        for (int32_t i = 0; i < live_; i++) p[i] -= by[axis];
    }
}

void System::set_viewer(const Point* viewer) {
    has_viewer_ = viewer != nullptr;
    if (viewer != nullptr) viewer_ = *viewer;
}

void System::set_collider(mfx_collider collider, void* user) {
    collider_ = collider;
    collider_user_ = user;
}

// ---- owners --------------------------------------------------------------------------------------

void System::set_world(World* world) { world_ = world; }

void System::retag_owners(int32_t slot_tag, std::span<const int32_t> map) {
    for (int32_t i = 0; i < live_; i++) {
        int32_t& o = owner[static_cast<size_t>(i)];
        const int32_t e = o & 0xFF;
        if (static_cast<int32_t>(static_cast<uint32_t>(o) >> 8U) != slot_tag || e == kDerived) continue;
        const int32_t to = static_cast<size_t>(e) < map.size() ? map[static_cast<size_t>(e)] : -1;
        o = (slot_tag << 8) | (to < 0 ? kDerived : to);
    }
}

void System::clear_owners() { std::fill_n(owner.begin(), live_, 0); }

// ---- the GPU -------------------------------------------------------------------------------------

void System::start_gpu() {
    if (!gpu_) gpu_ = std::make_unique<GpuQueue>();
    for (const auto& e : effects_) {
        if (e->source.simulation == omfx::Simulation::gpu) promote(*e);
    }
}

void System::fall_back_to_cpu() {
    if (!gpu_) return;
    const std::unique_ptr<GpuQueue> queue = std::move(gpu_);
    for (const auto& e : effects_) e->gpu = false;
    // Owners stop counting what is spawned again right here. Particles already on the GPU are lost.
    queue->settle(world_);
    for (const GpuRequest& r : queue->requests) {
        Spawn s;
        s.at = relative({r.x, r.y, r.z});
        s.direction = {r.dx, r.dy, r.dz};
        s.count = r.count;
        s.tint = r.tint;
        s.pre_age = r.pre_age;
        s.inherited = {r.ivx, r.ivy, r.ivz};
        s.owner = r.owner;
        s.size_scale = r.size_scale;
        s.speed_scale = r.speed_scale;
        spawn(r.effect, s);
    }
    flush_events();
}

int32_t System::spawn_gpu(const Compiled& e, const Spawn& s) {
    const int32_t n = std::min(s.count, e.gpu_capacity);
    GpuRequest r{};
    r.effect = e.id;
    r.count = n;
    r.tint = s.tint;
    r.owner = s.owner;
    r.x = anchor_.x + static_cast<double>(s.at.x);
    r.y = anchor_.y + static_cast<double>(s.at.y);
    r.z = anchor_.z + static_cast<double>(s.at.z);
    r.dx = s.direction.x;
    r.dy = s.direction.y;
    r.dz = s.direction.z;
    r.pre_age = s.pre_age;
    r.ivx = s.inherited.x;
    r.ivy = s.inherited.y;
    r.ivz = s.inherited.z;
    r.size_scale = s.size_scale;
    r.speed_scale = s.speed_scale;
    if (!gpu_->request(r)) {
        dropped += s.count;
        return 0;
    }
    dropped += s.count - n;
    spawned += n;
    if (s.owner != 0 && world_ != nullptr) {
        world_->spawned(s.owner, n);
        gpu_->hold(s.owner, n, time_ + static_cast<double>(e.chain_life) + static_cast<double>(step_dt_) + GpuQueue::kReadbackLatency);
    }
    return n;
}

// ---- spawning ------------------------------------------------------------------------------------

int32_t System::burst(int32_t effect, Point where, const Vec3* direction, int32_t count, uint32_t color) {
    Spawn s;
    s.at = relative(where);
    s.direction = at(effect).direction;
    if (direction != nullptr) {
        const float length = length_of(*direction);
        if (length >= 1e-6F) s.direction = {direction->x / length, direction->y / length, direction->z / length};
    }
    s.count = count;
    s.tint = color;
    const int32_t n = spawn(effect, s);
    flush_events();
    return n;
}

int32_t System::spawn(int32_t effect, Spawn s) {
    if (s.count <= 0) return 0;
    Compiled& e = at(effect);
    const omfx::Effect& source = e.source;
    Random& r = random_;
    if (source.lod_distance > 0.F && has_viewer_) {
        const double dx = anchor_.x + static_cast<double>(s.at.x) - viewer_.x, dy = anchor_.y + static_cast<double>(s.at.y) - viewer_.y,
                     dz = anchor_.z + static_cast<double>(s.at.z) - viewer_.z;
        const auto distance = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
        if (distance > source.lod_distance) {
            const float expected = static_cast<float>(s.count) * max_of(0.F, 2.F - distance / source.lod_distance);
            int32_t thinned = to_int(static_cast<double>(expected));
            if (r.unit() < expected - static_cast<float>(thinned)) thinned++;
            lod_skipped += s.count - thinned;
            s.count = thinned;
            if (thinned == 0) return 0;
        }
    }
    if (e.gpu) return spawn_gpu(e, s);

    const int32_t room = std::min(to_int(static_cast<double>(static_cast<float>(capacity_) * e.budget)) - live_, e.max_live - e.live);
    const int32_t n = std::max(0, std::min(s.count, room));
    dropped += s.count - n;
    if (n == 0) return 0;
    spawned += n;
    if (live_ + n > slots_) allocate(std::min(capacity_, std::max(live_ + n, slots_ * 2)));
    e.live += n;
    if (s.owner != 0 && world_ != nullptr) world_->spawned(s.owner, n);

    const Vec3 d = s.direction;
    Vec3 u = e.u, v = e.v;
    if (!(d.x == e.direction.x && d.y == e.direction.y && d.z == e.direction.z)) basis(d, u, v);
    const float one_minus_cos = 1.F - e.cos_spread;
    const int32_t first = live_;
    for (int32_t k = 0; k < n; k++) {
        const int32_t index = live_++;
        const auto i = static_cast<size_t>(index);
        Vec3 p;
        switch (source.shape) {
            case Shape::point: break;
            case Shape::sphere: {
                const float cz = 2.F * r.unit() - 1.F;
                const float phi = r.unit() * kTwoPi;
                const float ring = std::sqrt(max_of(0.F, 1.F - cz * cz));
                const float radius = source.radius * static_cast<float>(std::cbrt(static_cast<double>(r.unit())));
                p = {cosine(phi) * ring * radius, cz * radius, sine(phi) * ring * radius};
                break;
            }
            case Shape::box:
                p.x = (r.unit() * 2.F - 1.F) * source.half[0];
                p.y = (r.unit() * 2.F - 1.F) * source.half[1];
                p.z = (r.unit() * 2.F - 1.F) * source.half[2];
                break;
            case Shape::disc: {
                const float phi = r.unit() * kTwoPi;
                const float radius = source.radius * std::sqrt(r.unit());
                p = {cosine(phi) * radius, 0.F, sine(phi) * radius};
                break;
            }
        }
        // Evenly in the cone around the direction.
        const float cos_t = 1.F - r.unit() * one_minus_cos;
        const float sin_t = std::sqrt(max_of(0.F, 1.F - cos_t * cos_t));
        const float phi = r.unit() * kTwoPi;
        const float cp = cosine(phi) * sin_t, sp = sine(phi) * sin_t;
        const float speed = r.range(source.speed.min, e.speed_span) * s.speed_scale;
        const Vec3 launch{(d.x * cos_t + u.x * cp + v.x * sp) * speed + s.inherited.x,
                          (d.y * cos_t + u.y * cp + v.y * sp) * speed + s.inherited.y,
                          (d.z * cos_t + u.z * cp + v.z * sp) * speed + s.inherited.z};
        const float born = s.pre_age > 0.F ? r.unit() * s.pre_age : 0.F;
        columns[kPx][i] = s.at.x + p.x + launch.x * born;
        columns[kPy][i] = s.at.y + p.y + launch.y * born;
        columns[kPz][i] = s.at.z + p.z + launch.z * born;
        columns[kVx][i] = launch.x;
        columns[kVy][i] = launch.y;
        columns[kVz][i] = launch.z;
        columns[kAge][i] = born;
        columns[kInvLife][i] = 1.F / r.range(source.lifetime.min, e.life_span);
        columns[kSize0][i] = r.range(source.start_size.min, e.start_span) * s.size_scale;
        columns[kSize1][i] = r.range(source.end_size.min, e.end_span) * s.size_scale;
        columns[kRot][i] = r.range(e.rot_min, e.rot_span);
        columns[kSpin][i] = r.range(e.spin_min, e.spin_span);
        tint[i] = source.color_jitter > 0.F ? scale_rgb(s.tint, 1.F - source.color_jitter * r.unit()) : s.tint;
        effect_id[i] = effect;
        owner[i] = s.owner;
        frame_offset[i] = e.textured && !e.animate && e.frames.size() > 1 ? r.below(static_cast<int32_t>(e.frames.size())) : 0;
        if (e.has[static_cast<size_t>(Trigger::birth)]) queue(e, Trigger::birth, index, 0, 0.F);
    }
    for (size_t k = 0; k < e.custom.size(); k++) {
        std::fill_n(custom[e.custom[k]].begin() + first, n, e.programs.custom_defaults[k]);
    }
    if (e.programs.spawn) run(*e.programs.spawn, e, nullptr, first, n, step_dt_);
    return n;
}

// ---- sub-emitter events --------------------------------------------------------------------------

void System::queue(const Compiled& e, Trigger trigger, int32_t index, int32_t key, float dt) {
    const auto i = static_cast<size_t>(index);
    for (size_t s = 0; s < e.source.sub_emitters.size(); s++) {
        const omfx::SubEmitter& sub = e.source.sub_emitters[s];
        if (sub.trigger != trigger) continue;
        const bool trail = trigger == Trigger::trail;
        const float expected = trail ? sub.rate * dt : std::numeric_limits<float>::quiet_NaN();
        if (events_.size() == kEventCapacity) {
            events_dropped++;
            dropped += trail ? to_int(static_cast<double>(expected)) : sub.count;
            continue;
        }
        const int32_t o = owner[i];
        events_.push_back({{columns[kPx][i], columns[kPy][i], columns[kPz][i]},
                           {columns[kVx][i] * sub.inherit, columns[kVy][i] * sub.inherit, columns[kVz][i] * sub.inherit},
                           e.targets[s], trail ? 0 : sub.count, o == 0 ? 0 : o | kDerived, key, expected});
    }
}

// A trail's expected count as a whole number, by one draw; false when it is none.
bool System::rounded(Event& e) {
    if (std::isnan(e.expected)) return true;
    e.count = to_int(static_cast<double>(e.expected));
    if (random_.unit() < e.expected - static_cast<float>(e.count)) e.count++;
    return e.count > 0;
}

// The step runs effect after effect; its events go in the order particle after particle would have given them.
void System::order_events() {
    const auto by_key = [](const Event& a, const Event& b) { return a.key < b.key; };
    if (!std::is_sorted(events_.begin(), events_.end(), by_key)) {
        // Keys take 22 bits: two rounds, without allocating.
        std::array<uint32_t, 2048> starts;
        for (unsigned shift = 0; shift < 22; shift += 11) {
            const auto digit = [&](const Event& e) { return (static_cast<uint32_t>(e.key) >> shift) & 2047U; };
            starts.fill(0);
            for (const Event& e : events_) starts[digit(e)]++;
            uint32_t sum = 0;
            for (uint32_t& s : starts) sum += std::exchange(s, sum);
            for (const Event& e : events_) events_scratch_[starts[digit(e)]++] = e;
            std::copy_n(events_scratch_.begin(), events_.size(), events_.begin());
        }
    }
    size_t kept = 0;
    for (Event& e : events_) {
        if (rounded(e)) events_[kept++] = e;
    }
    events_.resize(kept);
}

void System::flush_events() {
    if (keyed_) {
        keyed_ = false;
        order_events();
    }
    for (size_t q = 0; q < events_.size(); q++) {  // what they spawn may add more
        const Event e = events_[q];
        Spawn s;
        s.at = e.at;
        s.direction = at(e.effect).direction;
        s.count = e.count;
        s.inherited = e.velocity;
        s.owner = e.owner;
        spawn(e.effect, s);
    }
    events_.clear();
}

// ---- emitters ------------------------------------------------------------------------------------

int32_t System::create_emitter(int32_t effect, Point where) {
    Emitter e;
    e.id = emitter_ids_++;
    e.effect = effect;
    e.at = where;
    emitters_.push_back(e);
    return e.id;
}

Emitter* System::emitter(int32_t id) {
    const auto e = std::find_if(emitters_.begin(), emitters_.end(), [id](const Emitter& x) { return x.id == id; });
    return e != emitters_.end() ? &*e : nullptr;
}

void System::remove_emitter(int32_t id) {
    if (Emitter* e = emitter(id)) {
        *e = emitters_.back();
        emitters_.pop_back();
    }
}

int32_t System::emit(const Emitter& m, int32_t count, float pre_age) {
    Spawn s;
    s.at = relative(m.at);
    s.direction = m.aimed ? m.direction : at(m.effect).direction;
    s.count = count;
    s.tint = m.tint;
    s.pre_age = pre_age;
    return spawn(m.effect, s);
}

int32_t System::burst(Emitter& m, int32_t count) {
    const int32_t n = emit(m, count, 0.F);
    flush_events();
    return n;
}

void System::run_emitters(float dt) {
    // Backwards: one that is removed leaves its place to one that has had its turn.
    for (size_t k = emitters_.size(); k-- > 0;) {
        Emitter& m = emitters_[k];
        if (!m.active) continue;
        float part = dt;
        bool stops = false;
        if (m.remaining > 0.F) {
            stops = m.remaining <= dt;
            if (stops) part = m.remaining;
            m.remaining -= dt;
        }
        const float rate = emitter_rate(at(m.effect), m.age, part);
        m.age += dt;
        m.accumulator += rate * m.rate_scale * part;
        const int32_t n = to_int(static_cast<double>(m.accumulator));
        if (n > 0) {
            m.accumulator -= static_cast<float>(n);
            emit(m, n, part);
        }
        if (stops) {
            m.active = false;
            m.remaining = 0.F;
            if (m.remove_when_stopped) remove_emitter(m.id);
        }
    }
}

// ---- the step ------------------------------------------------------------------------------------

void System::update(float dt) {
    if (!(dt > 0.F)) return;
    dt = std::min(dt, kMaxStep);
    step_dt_ = dt;
    time_ += static_cast<double>(dt);
    if (gpu_ && ++gpu_->idle_steps > kGpuIdleLimit) fall_back_to_cpu();
    if (gpu_) {
        gpu_->pending_dt += dt;
        gpu_->wind[0] = wind_.x;
        gpu_->wind[1] = wind_.y;
        gpu_->wind[2] = wind_.z;
        gpu_->deliver(world_);
        gpu_->retire(time_, world_);
    }
    step(dt);
    flush_events();
    run_emitters(dt);
    flush_events();
}

// Ages and deaths first, then each effect's program over its particles.
void System::step(float dt) {
    std::vector<float>&age = columns[kAge], &inv_life = columns[kInvLife];
    for (int32_t index = 0; index < live_;) {
        const auto i = static_cast<size_t>(index);
        const float a = age[i] + dt;
        if (!(a * inv_life[i] >= 1.F)) {
            age[i] = a;
            index++;
            continue;
        }
        const Compiled& e = at(effect_id[i]);
        if (e.has[static_cast<size_t>(Trigger::death)]) queue(e, Trigger::death, index, 2 * index, 0.F);
        if (owner[i] != 0 && world_ != nullptr) {
            world_->died(owner[i], {columns[kPx][i], columns[kPy][i], columns[kPz][i]},
                         {columns[kVx][i], columns[kVy][i], columns[kVz][i]});
        }
        kill(index);  // the one that takes its place is next
    }
    keyed_ = true;
    if (live_ == 0) return;

    std::fill(group_.begin(), group_.end(), 0);
    // Particles born together lie together: count them by runs.
    for (int32_t i = 0; i < live_;) {
        const int32_t first = i, id = effect_id[static_cast<size_t>(i)];
        while (i < live_ && effect_id[static_cast<size_t>(i)] == id) i++;
        group_[static_cast<size_t>(id)] += i - first;
    }
    if (const int32_t only = effect_id[0]; group_[static_cast<size_t>(only)] == live_) {
        run(at(only).programs.update, at(only), nullptr, 0, live_, dt);
        return;
    }
    int32_t sum = 0;
    for (int32_t& g : group_) sum += std::exchange(g, sum);
    for (int32_t i = 0; i < live_; i++) {
        order_[static_cast<size_t>(group_[static_cast<size_t>(effect_id[static_cast<size_t>(i)])]++)] = i;
    }
    int32_t from = 0;  // each group's start has become its end
    for (int32_t id = 0; id < effect_count(); id++) {
        const int32_t to = group_[static_cast<size_t>(id)];
        if (to > from) run(at(id).programs.update, at(id), order_.data(), from, to - from, dt);
        from = to;
    }
}

// ---- programs ------------------------------------------------------------------------------------

struct System::Run {
    const Compiled& effect;
    float dt;
    float emitter_age = 0.F;
    float rate = 0.F;
    const int32_t* indices = nullptr;  // this chunk's particles
    int32_t count = 1;
    bool contiguous = false;
};

void System::run(const Program& program, const Compiled& e, const int32_t* indices, int32_t from, int32_t count, float dt) {
    Run r{e, dt};
    execute(program, program.uniform_code, uniforms_.data(), 1, r);
    std::array<int32_t, kChunk> chunk;
    for (int32_t base = 0; base < count; base += kChunk) {
        r.count = std::min(kChunk, count - base);
        const auto n = static_cast<size_t>(r.count);
        if (indices == nullptr) {
            for (size_t k = 0; k < n; k++) chunk[k] = from + base + static_cast<int32_t>(k);
            r.contiguous = true;
        } else {
            std::copy_n(indices + from + base, n, chunk.begin());
            r.contiguous = chunk[n - 1] - chunk[0] == r.count - 1;  // they ascend, so there is no gap
        }
        r.indices = chunk.data();
        execute(program, program.lane_code, lanes_.data(), kChunk, r);
    }
}

float System::emitter_rate(const Compiled& e, float age, float dt) {
    if (!e.programs.emitter) return e.source.rate;
    Run r{e, dt, age, e.source.rate};
    execute(*e.programs.emitter, e.programs.emitter->uniform_code, uniforms_.data(), 1, r);
    return r.rate;
}

MASON_WIDE void System::execute(const Program& program, const std::vector<int32_t>& code, float* registers, int32_t stride, Run& run) {
    const int32_t n = run.count;
    const int32_t* ix = run.indices;
    const auto column = [&](int32_t c) {
        return c < kBuiltinColumns ? columns[static_cast<size_t>(c)].data()
                                   : custom[run.effect.custom[static_cast<size_t>(c - kBuiltinColumns)]].data();
    };
    for (const int32_t *pc = code.data(), *end = pc + code.size(); pc < end; pc += mpg_op_length(*pc)) {
        const auto reg = [&](int operand) { return registers + static_cast<ptrdiff_t>(pc[operand]) * stride; };
        const auto fill = [&](float v) { std::fill_n(reg(1), n, v); };
        const auto each1 = [&](auto f) {
            float* d = reg(1);
            const float* a = reg(2);
            for (int32_t k = 0; k < n; k++) d[k] = f(a[k]);
        };
        const auto each2 = [&](auto f) {
            float* d = reg(1);
            const float *a = reg(2), *b = reg(3);
            for (int32_t k = 0; k < n; k++) d[k] = f(a[k], b[k]);
        };
        const auto each3 = [&](auto f) {
            float* d = reg(1);
            const float *a = reg(2), *b = reg(3), *c = reg(4);
            for (int32_t k = 0; k < n; k++) d[k] = f(a[k], b[k], c[k]);
        };
        switch (*pc) {
            case MPG_OP_CONST: fill(program.constants[static_cast<size_t>(pc[2])]); break;
            case MPG_OP_DT: fill(run.dt); break;
            case MPG_OP_WINDX: fill(wind_.x); break;
            case MPG_OP_WINDY: fill(wind_.y); break;
            case MPG_OP_WINDZ: fill(wind_.z); break;
            case MPG_OP_EAGE: fill(run.emitter_age); break;
            case MPG_OP_RANDOM: {
                float* d = reg(1);
                for (int32_t k = 0; k < n; k++) d[k] = program_random_.unit();
                break;
            }
            case MPG_OP_LOAD: {
                float* d = reg(1);
                const float* c = column(pc[2]);
                if (run.contiguous) std::copy_n(c + ix[0], n, d);
                else for (int32_t k = 0; k < n; k++) d[k] = c[ix[k]];
                break;
            }
            case MPG_OP_STORE: {
                float* c = column(pc[1]);
                const float* a = reg(2);
                if (run.contiguous) std::copy_n(a, n, c + ix[0]);
                else for (int32_t k = 0; k < n; k++) c[ix[k]] = a[k];
                break;
            }
            case MPG_OP_BCAST: fill(uniforms_[static_cast<size_t>(pc[2])]); break;
            case MPG_OP_ADD: each2([](float a, float b) { return a + b; }); break;
            case MPG_OP_SUB: each2([](float a, float b) { return a - b; }); break;
            case MPG_OP_MUL: each2([](float a, float b) { return a * b; }); break;
            case MPG_OP_DIV: each2([](float a, float b) { return a / b; }); break;
            case MPG_OP_MIN: each2(min_of); break;
            case MPG_OP_MAX: each2(max_of); break;
            case MPG_OP_NEG: each1([](float a) { return -a; }); break;
            case MPG_OP_ABS: each1([](float a) { return std::fabs(a); }); break;
            case MPG_OP_SQRT: each1([](float a) { return std::sqrt(a); }); break;
            case MPG_OP_SIN: case MPG_OP_COS: case MPG_OP_EXP: case MPG_OP_FLOOR: case MPG_OP_SAFEINV:
                each1([op = *pc](float a) { return unary(op, a); });
                break;
            case MPG_OP_LERP: each3([](float a, float b, float t) { return a + (b - a) * t; }); break;
            case MPG_OP_CLAMP: each3([](float v, float lo, float hi) { return min_of(max_of(v, lo), hi); }); break;
            case MPG_OP_CURVE: each1([&keys = program.curves[static_cast<size_t>(pc[3])]](float t) { return curve(keys, t); }); break;
            case MPG_OP_NOISE: each3([](float x, float y, float z) { return noise(x, y, z); }); break;
            case MPG_OP_CURL: {
                float *MASON_ALONE dx = reg(1), *MASON_ALONE dy = reg(2), *MASON_ALONE dz = reg(3);  // never inputs too
                const float *x = reg(4), *y = reg(5), *z = reg(6);
                for (int32_t k = 0; k < n; k++) curl(x[k], y[k], z[k], dx[k], dy[k], dz[k]);
                break;
            }
            case MPG_OP_COLLIDE: move(run.effect, run, reg(1), reg(2), reg(3)); break;
            case MPG_OP_TRAIL:
                for (int32_t k = 0; k < n; k++) queue(run.effect, Trigger::trail, ix[k], 2 * ix[k] + 1, run.dt);
                break;
            case MPG_OP_OUTRATE: run.rate = *reg(1); break;
            default: return;
        }
    }
}

// ---- collision -----------------------------------------------------------------------------------

// Moves a chunk of particles by new velocities through the collider: in sub-steps of at most kCollisionStep blocks, so
// that a fast one skips no wall, each axis on its own (it slides along walls), looking from the particle's edge, so
// that it rests on a surface and not in it. The whole chunk takes a sub-step's axis together: one question to the host
// for all of them.
MASON_WIDE void System::move(const Compiled& e, const Run& run, const float* vx, const float* vy, const float* vz) {
    const auto n = static_cast<size_t>(run.count);
    const int32_t* ix = run.indices;
    const float dt = run.dt;
    const float* in[3] = {vx, vy, vz};
    float* at_p[3] = {columns[kPx].data(), columns[kPy].data(), columns[kPz].data()};
    float* at_v[3] = {columns[kVx].data(), columns[kVy].data(), columns[kVz].data()};
    if (collider_ == nullptr) {
        for (size_t axis = 0; axis < 3; axis++) {
            for (size_t k = 0; k < n; k++) {
                at_p[axis][ix[k]] += in[axis][k] * dt;
                at_v[axis][ix[k]] = in[axis][k];
            }
        }
        return;
    }
    using Floats = std::array<float, kChunk>;
    Floats p[3], v[3], move_by[3], radius, impact;
    std::array<int32_t, kChunk> steps;
    std::array<uint8_t, kChunk> hit[3];
    for (size_t axis = 0; axis < 3; axis++) {
        for (size_t k = 0; k < n; k++) p[axis][k] = at_p[axis][ix[k]];
        for (size_t k = 0; k < n; k++) v[axis][k] = in[axis][k];
        for (size_t k = 0; k < n; k++) move_by[axis][k] = in[axis][k] * dt;
        std::fill_n(hit[axis].begin(), n, uint8_t{0});
    }
    std::fill_n(impact.begin(), n, 0.F);
    {
        const float *age = columns[kAge].data(), *inv_life = columns[kInvLife].data();
        const float *size0 = columns[kSize0].data(), *size1 = columns[kSize1].data();
        const bool scaled = !e.size_t_keys.empty();
        for (size_t k = 0; k < n; k++) {
            const int32_t i = ix[k];
            const float t = age[i] * inv_life[i];
            radius[k] = 0.5F * (size0[i] + (size1[i] - size0[i]) * t) * (scaled ? e.size_scale(t) : 1.F);
        }
    }
    int32_t most = 1;
    for (size_t k = 0; k < n; k++) {
        const float x = std::fabs(move_by[0][k]), y = std::fabs(move_by[1][k]), z = std::fabs(move_by[2][k]);
        steps[k] = 1;
        if (x <= kCollisionStep && y <= kCollisionStep && z <= kCollisionStep) continue;
        const float longest = max_of(x, max_of(y, z));
        if (!(longest > kCollisionStep)) continue;
        steps[k] = std::min(16, to_int(std::ceil(static_cast<double>(longest / kCollisionStep))));
        for (Floats& by : move_by) by[k] /= static_cast<float>(steps[k]);
        most = std::max(most, steps[k]);
    }

    std::array<int32_t, kChunk> asked;  // which particles this axis moves
    std::array<int32_t, kChunk> cells[3];
    std::array<double, kChunk> world[3];
    const double anchor[3] = {anchor_.x, anchor_.y, anchor_.z};
    Floats heights;
    for (int32_t step = 0; step < most; step++) {
        for (size_t axis = 0; axis < 3; axis++) {
            const Floats& by = move_by[axis];
            // Mostly all of them move on this axis, and mostly through air: both go in plain loops.
            size_t questions = 0;
            for (size_t k = 0; k < n; k++) {
                questions += static_cast<size_t>(step < steps[k]) & static_cast<size_t>(hit[axis][k] == 0) & static_cast<size_t>(by[k] != 0.F);
            }
            if (questions == 0) continue;
            const bool all = questions == n;
            if (!all) {
                questions = 0;
                for (size_t k = 0; k < n; k++) {
                    asked[questions] = static_cast<int32_t>(k);
                    questions += static_cast<size_t>(step < steps[k]) & static_cast<size_t>(hit[axis][k] == 0) & static_cast<size_t>(by[k] != 0.F);
                }
            }
            const auto look = [&](auto particle) {
                for (size_t c = 0; c < 3; c++) {
                    std::array<double, kChunk>& w = world[c];
                    if (c != axis) {
                        for (size_t q = 0; q < questions; q++) w[q] = anchor[c] + static_cast<double>(p[c][particle(q)]);
                    } else {
                        for (size_t q = 0; q < questions; q++) {
                            const size_t k = particle(q);
                            w[q] = anchor[c] + static_cast<double>(p[c][k] + by[k] + std::copysign(radius[k], by[k]));
                        }
                    }
                    for (size_t q = 0; q < questions; q++) cells[c][q] = floor_int(w[q]);
                }
            };
            if (all) look([](size_t q) { return q; });
            else look([&](size_t q) { return static_cast<size_t>(asked[q]); });
            collider_(collider_user_, cells[0].data(), cells[1].data(), cells[2].data(), static_cast<int32_t>(questions),
                      heights.data());
            int32_t solid = 0;
            for (size_t q = 0; q < questions; q++) solid += static_cast<int32_t>(!(heights[q] <= 0.F));
            if (all && solid == 0) {
                for (size_t k = 0; k < n; k++) p[axis][k] += by[k];
                continue;
            }
            for (size_t q = 0; q < questions; q++) {
                const size_t k = all ? q : static_cast<size_t>(asked[q]);
                const float h = heights[q];
                const int32_t cell_y = cells[1][q];
                if (h <= 0.F || (h < 1.F && world[1][q] - cell_y >= static_cast<double>(h))) {
                    p[axis][k] += by[k];
                    continue;
                }
                hit[axis][k] = 1;
                float& speed = v[axis][k];
                impact[k] = max_of(impact[k], std::fabs(speed));
                speed = -speed * e.source.bounce;
                if (axis != 1 || by[k] >= 0.F) continue;
                // Landed: onto the surface, a whole block's or a part's, not a sub-step above it.
                const double top = cell_y + static_cast<double>(min_of(h, 1.F));
                p[1][k] = min_of(p[1][k], static_cast<float>(top - anchor_.y) + radius[k] + 1e-4F);
                v[0][k] = slowed(v[0][k], e.source.friction);
                v[2][k] = slowed(v[2][k], e.source.friction);
                if (speed < 0.5F) speed = 0.F;  // it settles
            }
        }
    }

    for (size_t axis = 0; axis < 3; axis++) {
        for (size_t k = 0; k < n; k++) at_p[axis][ix[k]] = p[axis][k];
        for (size_t k = 0; k < n; k++) at_v[axis][ix[k]] = v[axis][k];
    }
    for (size_t k = 0; k < n; k++) {
        if (!(impact[k] > kImpactSpeed)) continue;
        const auto i = static_cast<size_t>(ix[k]);
        if (e.has[static_cast<size_t>(Trigger::collision)]) queue(e, Trigger::collision, ix[k], 2 * ix[k] + 1, 0.F);
        if (owner[i] != 0 && world_ != nullptr) {
            world_->collided(owner[i], {p[0][k], p[1][k], p[2][k]}, {v[0][k], v[1][k], v[2][k]});
        }
    }
}

}  // namespace mason::particles
