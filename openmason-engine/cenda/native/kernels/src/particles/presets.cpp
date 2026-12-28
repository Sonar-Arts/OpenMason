#include "presets.hpp"

#include <algorithm>

namespace mason::particles {

using namespace omfx;

namespace {

Effect make(const char* name) {
    Effect e;
    e.name = name;
    return e;
}

SubEmitter on(Trigger trigger, const char* effect, int32_t count, float inherit = 0.F) {
    return {effect, trigger, count, 0.F, inherit};
}

SubEmitter trail(const char* effect, float per_second) { return {effect, Trigger::trail, 1, per_second, 0.F}; }

void stretched(Effect& e, float seconds) {
    e.orientation = Orientation::velocity;
    e.stretch = seconds;
}

void size(Effect& e, float start, float end) {
    e.start_size = {start, start};
    e.end_size = {end, end};
}

void glows(Effect& e) {
    e.additive = 1.F;
    e.emissive = true;
}

// Slow grey billows that swell, soften against what they touch and fade.
Effect smoke() {
    Effect e = make("smoke");
    e.lifetime = {2.2F, 3.6F};
    e.shape = Shape::disc;
    e.radius = 0.2F;
    e.speed = {0.25F, 0.6F};
    e.spread = 18.F;
    e.gravity = {0.F, 0.5F, 0.F};
    e.drag = 0.6F;
    e.wind = 1.F;
    e.start_size = {0.4F, 0.55F};
    e.end_size = {1.3F, 1.8F};
    e.size_keys = {{0.F, 0.5F}, {0.25F, 1.F}, {1.F, 1.F}};
    e.color_start = 0x505050C0;
    e.color_end = 0x9A9A9A70;
    e.color_jitter = 0.2F;
    e.fade_in = 0.15F;
    e.fade_out = 0.5F;
    e.softness = 0.6F;
    e.rotation = {0.F, 360.F};
    e.spin = {-25.F, 25.F};
    e.lod_distance = 96.F;
    return e;
}

// Flame tongues from white to deep red; goes with smoke and embers.
Effect fire() {
    Effect e = make("fire");
    e.lifetime = {0.45F, 0.9F};
    e.rate = 55.F;
    e.shape = Shape::disc;
    e.radius = 0.22F;
    e.speed = {0.5F, 1.1F};
    e.spread = 12.F;
    e.gravity = {0.F, 1.F, 0.F};
    e.drag = 1.6F;
    e.wind = 0.25F;
    e.start_size = {0.32F, 0.48F};
    e.end_size = {0.04F, 0.1F};
    e.size_keys = {{0.F, 0.6F}, {0.15F, 1.F}, {1.F, 1.F}};
    e.color_keys = {{0.F, 0xFFF4D0FF}, {0.25F, 0xFFC040FF}, {0.6F, 0xF05010E0}, {1.F, 0x80180060}};
    e.color_jitter = 0.15F;
    e.fade_in = 0.1F;
    e.fade_out = 0.4F;
    glows(e);
    e.softness = 0.25F;
    e.rotation = {0.F, 360.F};
    e.spin = {-90.F, 90.F};
    e.lod_distance = 64.F;
    return e;
}

// A torch's or a candle's flame: upright however the camera looks at it.
Effect flame() {
    Effect e = make("flame");
    e.lifetime = {0.3F, 0.5F};
    e.rate = 45.F;
    e.shape = Shape::disc;
    e.radius = 0.03F;
    e.speed = {0.5F, 0.8F};
    e.spread = 6.F;
    e.gravity = {0.F, 1.5F, 0.F};
    e.drag = 1.5F;
    size(e, 0.11F, 0.02F);
    e.orientation = Orientation::axis_y;
    e.color_keys = {{0.F, 0xFFF8E0FF}, {0.4F, 0xFFB030FF}, {1.F, 0xC0300040}};
    e.fade_in = 0.1F;
    e.fade_out = 0.3F;
    glows(e);
    e.lod_distance = 48.F;
    return e;
}

Effect embers() {
    Effect e = make("embers");
    e.lifetime = {0.8F, 1.8F};
    e.rate = 6.F;
    e.shape = Shape::disc;
    e.radius = 0.15F;
    e.speed = {0.4F, 1.F};
    e.spread = 30.F;
    e.gravity = {0.F, 0.6F, 0.F};
    e.drag = 0.5F;
    e.wind = 0.8F;
    size(e, 0.06F, 0.03F);
    e.color_start = 0xFFB040FF;
    e.color_end = 0xFF4020FF;
    e.fade_out = 0.3F;
    glows(e);
    e.priority = Priority::ambient;
    e.lod_distance = 32.F;
    return e;
}

// Hot streaks that fall, bounce and die. A burst.
Effect sparks() {
    Effect e = make("sparks");
    e.lifetime = {0.6F, 1.3F};
    e.rate = 0.F;
    e.speed = {3.F, 6.5F};
    e.spread = 70.F;
    e.gravity = {0.F, -14.F, 0.F};
    e.drag = 0.6F;
    size(e, 0.045F, 0.02F);
    stretched(e, 0.03F);
    e.color_start = 0xFFF0A0FF;
    e.color_end = 0xFF6010FF;
    e.fade_out = 0.3F;
    glows(e);
    e.sprite = Sprite::square;
    e.collides = true;
    e.bounce = 0.45F;
    e.friction = 0.6F;
    return e;
}

// Bits that tumble and settle; tint them like what broke. A burst.
Effect debris() {
    Effect e = make("debris");
    e.lifetime = {0.8F, 1.4F};
    e.rate = 0.F;
    e.shape = Shape::box;
    e.half = {0.3F, 0.3F, 0.3F};
    e.speed = {1.2F, 3.F};
    e.spread = 55.F;
    e.gravity = {0.F, -20.F, 0.F};
    e.drag = 0.2F;
    size(e, 0.11F, 0.08F);
    e.color_jitter = 0.25F;
    e.fade_out = 0.15F;
    e.sprite = Sprite::square;
    e.rotation = {0.F, 360.F};
    e.collides = true;
    e.bounce = 0.15F;
    e.friction = 0.55F;
    e.max_live = 4000;
    return e;
}

// Puffs of footsteps and landings. A burst.
Effect dust() {
    Effect e = make("dust");
    e.lifetime = {0.6F, 1.1F};
    e.rate = 0.F;
    e.shape = Shape::disc;
    e.radius = 0.3F;
    e.speed = {0.3F, 0.9F};
    e.spread = 80.F;
    e.gravity = {0.F, -0.4F, 0.F};
    e.drag = 2.5F;
    e.wind = 0.6F;
    e.start_size = {0.15F, 0.25F};
    e.end_size = {0.35F, 0.5F};
    e.color_start = 0xB8A88A90;
    e.color_end = 0xB8A88A50;
    e.color_jitter = 0.1F;
    e.fade_in = 0.05F;
    e.fade_out = 0.6F;
    e.softness = 0.25F;
    e.lod_distance = 48.F;
    return e;
}

// A widening ring that lies on a surface.
Effect ripple() {
    Effect e = make("ripple");
    e.lifetime = {0.5F, 0.7F};
    e.rate = 0.F;
    e.speed = {};
    e.spread = 0.F;
    size(e, 0.05F, 0.45F);
    e.orientation = Orientation::flat;
    e.color_start = 0xDDEEFF90;
    e.color_end = 0xDDEEFF30;
    e.fade_out = 0.6F;
    e.priority = Priority::ambient;
    return e;
}

Effect rain_splash() {
    Effect e = make("rain-splash");
    e.lifetime = {0.15F, 0.3F};
    e.rate = 0.F;
    e.speed = {0.8F, 1.6F};
    e.spread = 60.F;
    e.gravity = {0.F, -12.F, 0.F};
    size(e, 0.03F, 0.02F);
    stretched(e, 0.04F);
    e.color_start = 0xC8DCFFC0;
    e.color_end = 0xC8DCFF80;
    e.fade_out = 0.4F;
    e.priority = Priority::ambient;
    return e;
}

// Streaks over a box, splashing where they land; goes above the camera.
Effect rain() {
    Effect e = make("rain");
    e.lifetime = {1.5F, 1.5F};
    e.rate = 900.F;
    e.shape = Shape::box;
    e.half = {8.F, 0.5F, 8.F};
    e.speed = {9.F, 11.F};
    e.direction = {0.F, -1.F, 0.F};
    e.spread = 4.F;
    e.wind = 0.6F;
    size(e, 0.03F, 0.03F);
    stretched(e, 0.05F);
    e.color_start = e.color_end = 0xC0D4FFB0;
    e.fade_out = 0.F;
    e.collides = true;
    e.bounce = e.friction = 0.F;
    e.sub_emitters = {on(Trigger::collision, "rain-splash", 3), on(Trigger::collision, "ripple", 1)};
    e.priority = Priority::ambient;
    return e;
}

// Droplets thrown up by something that fell in. A burst.
Effect splash() {
    Effect e = make("splash");
    e.lifetime = {0.5F, 0.9F};
    e.rate = 0.F;
    e.shape = Shape::disc;
    e.radius = 0.35F;
    e.speed = {2.F, 4.2F};
    e.spread = 35.F;
    e.gravity = {0.F, -16.F, 0.F};
    e.drag = 0.4F;
    size(e, 0.07F, 0.05F);
    stretched(e, 0.03F);
    e.color_start = 0xC8E4FFD0;
    e.color_end = 0xA0C8FF90;
    e.additive = 0.3F;
    e.collides = true;
    e.bounce = 0.F;
    e.friction = 0.3F;
    return e;
}

// Snow over a box, some 6 above the camera: flakes live long enough to land and settle.
Effect snow() {
    Effect e = make("snow");
    e.lifetime = {14.F, 18.F};
    e.rate = 120.F;
    e.shape = Shape::box;
    e.half = {12.F, 0.5F, 12.F};
    e.speed = {0.1F, 0.3F};
    e.direction = {0.F, -1.F, 0.F};
    e.spread = 40.F;
    e.gravity = {0.F, -0.6F, 0.F};
    e.drag = 1.2F;
    e.wind = 1.F;
    size(e, 0.07F, 0.06F);
    e.color_start = e.color_end = 0xFFFFFFE6;
    e.fade_in = e.fade_out = 0.1F;
    e.collides = true;
    e.bounce = e.friction = 0.F;
    e.priority = Priority::ambient;
    return e;
}

// Motes around enchantments, portals and pickups.
Effect magic() {
    Effect e = make("magic");
    e.lifetime = {0.8F, 1.6F};
    e.rate = 30.F;
    e.shape = Shape::sphere;
    e.radius = 0.6F;
    e.speed = {0.2F, 0.6F};
    e.spread = 180.F;
    e.gravity = {0.F, 0.5F, 0.F};
    e.drag = 1.2F;
    e.start_size = {0.12F, 0.2F};
    e.end_size = {0.02F, 0.05F};
    e.color_start = 0xB070FFFF;
    e.color_end = 0x40D0FFFF;
    e.color_jitter = 0.3F;
    e.fade_in = 0.2F;
    e.fade_out = 0.4F;
    glows(e);
    e.spin = {-180.F, 180.F};
    e.lod_distance = 48.F;
    return e;
}

// Fireballs, each leaving a puff of smoke. A burst.
Effect explosion() {
    Effect e = make("explosion");
    e.lifetime = {0.35F, 0.7F};
    e.rate = 0.F;
    e.shape = Shape::sphere;
    e.radius = 0.8F;
    e.speed = {2.F, 5.F};
    e.spread = 180.F;
    e.drag = 3.5F;
    e.start_size = {0.8F, 1.3F};
    e.end_size = {1.8F, 2.6F};
    e.color_keys = {{0.F, 0xFFFFF0FF}, {0.3F, 0xFFD070FF}, {0.7F, 0xE05010C0}, {1.F, 0x60200040}};
    e.fade_out = 0.4F;
    glows(e);
    e.additive = 0.85F;
    e.softness = 0.8F;
    e.rotation = {0.F, 360.F};
    e.spin = {-60.F, 60.F};
    e.sub_emitters = {on(Trigger::death, "smoke", 1, 0.3F)};
    e.priority = Priority::critical;
    return e;
}

Effect firework_trail() {
    Effect e = make("firework-trail");
    e.lifetime = {0.3F, 0.6F};
    e.rate = 0.F;
    e.speed = {0.1F, 0.4F};
    e.spread = 180.F;
    e.gravity = {0.F, -2.F, 0.F};
    size(e, 0.05F, 0.01F);
    e.color_start = 0xFFE0A0FF;
    e.color_end = 0xFF804080;
    e.fade_out = 0.5F;
    glows(e);
    return e;
}

Effect firework_burst() {
    Effect e = make("firework-burst");
    e.lifetime = {0.9F, 1.4F};
    e.rate = 0.F;
    e.speed = {5.F, 8.F};
    e.spread = 180.F;
    e.gravity = {0.F, -3.F, 0.F};
    e.drag = 1.4F;
    size(e, 0.12F, 0.05F);
    stretched(e, 0.06F);
    e.color_keys = {{0.F, 0xFFFFFFFF}, {0.15F, 0xFF60D0FF}, {1.F, 0x6040FF80}};
    e.color_jitter = 0.3F;
    e.fade_out = 0.4F;
    glows(e);
    return e;
}

// A rocket that climbs and bursts into stars where it burns out. Burst one.
Effect firework() {
    Effect e = make("firework");
    e.lifetime = {1.1F, 1.1F};
    e.rate = 0.F;
    e.speed = {11.F, 11.F};
    e.spread = 4.F;
    e.gravity = {0.F, -6.F, 0.F};
    size(e, 0.08F, 0.08F);
    stretched(e, 0.02F);
    e.color_start = e.color_end = 0xFFF0C0FF;
    e.fade_out = 0.F;
    glows(e);
    e.sub_emitters = {trail("firework-trail", 90.F), on(Trigger::death, "firework-burst", 120, 0.3F)};
    e.priority = Priority::critical;
    return e;
}

const Effect& preset(const std::string& name) {
    const std::vector<Effect>& all = effect_presets();
    return *std::find_if(all.begin(), all.end(), [&](const Effect& e) { return e.name == name; });
}

// ---- systems -------------------------------------------------------------------------------------

struct SystemMaker {
    Document out;

    explicit SystemMaker(const char* name) { out.system.name = name; }

    void add(const Effect& e) {
        if (std::any_of(out.effects.begin(), out.effects.end(), [&](const Effect& x) { return x.name == e.name; })) return;
        for (const SubEmitter& s : e.sub_emitters) add(preset(s.effect));
        out.effects.push_back(e);
    }
    Emitter& emitter(const char* name, const Effect& e) {
        add(e);
        Emitter m;
        m.name = name;
        m.effect = e.name;
        return out.system.emitters.emplace_back(std::move(m));
    }
    void burst(const char* name, const Effect& e, int32_t count) {
        Emitter& m = emitter(name, e);
        m.burst = count;
        m.duration = 0.F;
    }
    // Only events spawn into it.
    void waits(const char* name, const Effect& e) {
        Emitter& m = emitter(name, e);
        m.rate_scale = 0.F;
        m.duration = 0.F;
    }
    void scalar(const char* name, float value) { out.system.parameters.push_back({name, ParameterType::scalar, {value, 0.F, 0.F, 0.F}}); }
    void color(const char* name) { out.system.parameters.push_back({name, ParameterType::color, {1.F, 1.F, 1.F, 1.F}}); }
    void bind(const char* parameter, Target target, std::optional<std::string> emitter = {}) {
        out.system.bindings.push_back({parameter, target, std::move(emitter), 1.F, 0.F});
    }
    void cue(CueTrigger trigger, const char* sound) { out.system.cues.push_back({trigger, std::nullopt, sound, 1.F}); }
};

// Fire, embers and smoke that comes once the fire has caught, with a warm flickering light. `intensity` scales what it
// emits and the light, `tint` colours the flames.
Document campfire() {
    SystemMaker s("campfire");
    s.emitter("fire", preset("fire"));
    s.emitter("embers", preset("embers")).offset = {0.F, 0.15F, 0.F};
    Emitter& smoke = s.emitter("smoke", preset("smoke"));
    smoke.offset = {0.F, 0.6F, 0.F};
    smoke.delay = 0.8F;
    s.scalar("intensity", 1.F);
    s.color("tint");
    s.bind("intensity", Target::rate);
    s.bind("intensity", Target::light_intensity);
    s.bind("tint", Target::tint, "fire");
    s.out.system.light = Light{0xFF9A48FF, 1.4F, 9.F, {}, false, 0.3F, 7.F, {0.F, 0.4F, 0.F}};
    s.cue(CueTrigger::play, "fire-ignite");
    s.cue(CueTrigger::stop, "fire-out");
    return s.out;
}

// Fireballs, sparks and debris at once, a flash that is over in 0.6 s. Debris that lands kicks up dust and at times tells
// the host. `scale` scales size, speed and flash, `debrisTint` colours the debris; raise `shockwave` for a ring of dust.
Document explosion_system() {
    SystemMaker s("explosion");
    s.burst("fireball", preset("explosion"), 24);
    s.burst("sparks", preset("sparks"), 70);
    s.burst("debris", preset("debris"), 40);
    s.waits("dust", preset("dust"));
    s.scalar("scale", 1.F);
    s.color("debrisTint");
    s.bind("scale", Target::size);
    s.bind("scale", Target::speed);
    s.bind("scale", Target::light_intensity);
    s.bind("debrisTint", Target::tint, "debris");
    s.out.system.handlers = {
        {EventTrigger::collision, "debris", "dust", 2, 0.1F, 1.F, std::nullopt, std::nullopt},
        {EventTrigger::collision, "debris", std::nullopt, 0, 0.F, 0.25F, "debris-land", "debris-hit"},
        {EventTrigger::custom, "shockwave", "dust", 40, 0.F, 1.F, std::nullopt, std::nullopt},
    };
    s.out.system.light = Light{0xFFD890FF, 6.F, 16.F, {{0.F, 1.F}, {0.12F, 0.7F}, {0.6F, 0.F}}, false, 0.F, 0.F, {}};
    s.cue(CueTrigger::play, "explosion");
    return s.out;
}

// A rocket that bursts into stars where it burns out, by an event the host hears of too: the effect `firework` does it
// with a sub-emitter, which nobody hears. `color` tints the stars.
Document firework_system() {
    SystemMaker s("firework");
    Effect rocket = preset("firework");
    rocket.name = "firework-rocket";
    rocket.sub_emitters = {trail("firework-trail", 90.F)};
    s.burst("rocket", rocket, 1);
    s.waits("stars", preset("firework-burst"));
    s.color("color");
    s.bind("color", Target::tint, "stars");
    s.out.system.handlers = {{EventTrigger::death, "rocket", "stars", 120, 0.3F, 1.F, "boom", "firework-boom"}};
    s.cue(CueTrigger::play, "firework-launch");
    return s.out;
}

}  // namespace

const std::vector<Effect>& effect_presets() {
    static const std::vector<Effect> all = {smoke(),  fire(), flame(), embers(), sparks(), debris(),       dust(),           ripple(),  rain_splash(),
                                            rain(), splash(), snow(),   magic(),  explosion(), firework_trail(), firework_burst(), firework()};
    return all;
}

const std::vector<Document>& system_presets() {
    static const std::vector<Document> all = {campfire(), explosion_system(), firework_system()};
    return all;
}

}  // namespace mason::particles
