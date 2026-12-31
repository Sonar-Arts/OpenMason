package com.openmason.engine.rendering.particles;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.abi.ParticlesAbi;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** FX written in a test: the JSON {@link FxSystem#read} takes, put together call by call. */
final class TestFx {

    private static final ObjectMapper JSON = new ObjectMapper();

    private TestFx() {
    }

    /** One effect. What is not set is the format's default. */
    static final class Effect {
        private final ObjectNode json;
        /** What its sub-emitters spawn. */
        private final List<Effect> spawned = new ArrayList<>();

        private Effect(ObjectNode json) { this.json = json; }

        Effect copy() {
            Effect e = new Effect(json.deepCopy());
            e.spawned.addAll(spawned);
            return e;
        }

        private Effect list(String key, float... values) {
            ArrayNode a = json.putArray(key);
            for (float v : values) a.add(v);
            return this;
        }

        private Effect put(String key, float v) { json.put(key, v); return this; }
        private Effect put(String key, String v) { json.put(key, v); return this; }

        float rate() { return json.path("rate").floatValue(); }
        String name() { return json.path("name").asText(); }
        Effect name(String v) { return put("name", v); }

        Effect lifetime(float min, float max) { return list("lifetime", min, max); }
        Effect rate(float v) { return put("rate", v); }
        Effect speed(float min, float max) { return list("speed", min, max); }
        Effect direction(float x, float y, float z) { return list("direction", x, y, z); }
        Effect spread(float degrees) { return put("spread", degrees); }
        Effect drag(float v) { return put("drag", v); }
        Effect gravity(float x, float y, float z) { return list("gravity", x, y, z); }
        Effect size(float start, float end) { return list("startSize", start, start).list("endSize", end, end); }
        Effect color(int rgba) { return colors(rgba, rgba); }
        Effect colors(int start, int end) { return put("colorStart", hex(start)).put("colorEnd", hex(end)); }
        Effect fade(float in, float out) { return put("fadeIn", in).put("fadeOut", out); }
        Effect additive(float v) { return put("additive", v); }
        Effect emissive(boolean v) { json.put("emissive", v); return this; }
        Effect softness(float blocks) { return put("softness", blocks); }
        Effect orientation(String v) { return put("orientation", v); }
        Effect stretched(float seconds) { return orientation("velocity").put("stretch", seconds); }
        Effect rotation(float min, float max) { return list("rotation", min, max); }
        Effect square() { return put("sprite", "square"); }
        Effect maxLive(int v) { json.put("maxLive", v); return this; }
        Effect critical() { return put("priority", "critical"); }
        Effect gpu() { return put("simulation", "gpu"); }
        Effect collides(float bounce, float friction) {
            json.putObject("collision").put("enabled", true).put("bounce", bounce).put("friction", friction);
            return this;
        }

        Effect sphere(float r) { json.putObject("shape").put("type", "sphere").put("radius", r); return this; }
        Effect box(float x, float y, float z) {
            json.putObject("shape").put("type", "box").putArray("half").add(x).add(y).add(z);
            return this;
        }

        Effect textures(List<String> names, boolean animate) {
            ArrayNode a = json.putArray("textures");
            names.forEach(a::add);
            json.put("animate", animate);
            return put("sprite", "texture");
        }

        Effect texture(String name) { return textures(List.of(name), false); }

        Effect spawns(String trigger, Effect child, int count, float rate) {
            ArrayNode subs = json.path("subEmitters") instanceof ArrayNode a ? a : json.putArray("subEmitters");
            subs.addObject().put("effect", child.name()).put("trigger", trigger).put("count", count).put("rate", rate);
            spawned.add(child);
            return this;
        }

        Effect graph(String graph) {
            json.set("graph", tree(graph));
            return this;
        }

        ParticleEffect build() {
            return playing(name(), this, 1).effect(name());
        }
    }

    static Effect effect(String name) {
        return new Effect(JSON.createObjectNode().put("name", name));
    }

    /** One of the engine's own, to change. */
    static Effect of(ParticleEffect e) {
        Effect out = null;
        List<Effect> all = new ArrayList<>();
        for (var json : tree(e.fx.text()).path("system").path("effects")) {
            Effect one = new Effect((ObjectNode) json);
            if (one.name().equals(e.name())) out = one; else all.add(one);
        }
        out.spawned.addAll(all);
        return out;
    }

    /** {@code effect} alone, for ever or {@code burst} once when it has no rate. */
    static FxSystem playing(String id, Effect effect, int burst) {
        return read(system(id, effect, burst, null));
    }

    /** {@link #playing}, whose particles tell the host {@code event} when they die. */
    static FxSystem telling(String id, Effect effect, int burst, String event) {
        return read(system(id, effect, burst, event));
    }

    private static ObjectNode system(String id, Effect effect, int burst, String event) {
        ObjectNode doc = JSON.createObjectNode().put("format", "openmason.fx").put("version", 2).put("id", id);
        ObjectNode system = doc.putObject("system");
        ArrayNode effects = system.putArray("effects");
        effects.add(effect.json);
        for (Effect child : effect.spawned) effects.add(child.json);
        ObjectNode emitter = system.putArray("emitters").addObject().put("name", "main").put("effect", effect.name());
        if (effect.rate() <= 0f) emitter.put("burst", burst).put("duration", 0);
        if (event != null) {
            system.putArray("events").addObject().put("trigger", "death").put("source", "main").put("forward", event);
        }
        return doc;
    }

    static FxSystem read(ObjectNode doc) {
        return read(doc.toString());
    }

    static FxSystem read(String json) {
        try {
            return FxSystem.read(json.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    static ObjectNode tree(String json) {
        try {
            return (ObjectNode) JSON.readTree(json);
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    private static String hex(int rgba) {
        return String.format(Locale.ROOT, "#%08X", rgba);
    }

    /** A picture: {@code 0xRRGGBBAA} with straight alpha, top row first. */
    record Picture(int width, int height, int[] rgba) {
    }

    /** Pictures that are in no file, by the names effects call them. */
    static ParticleTextureArray sprites(int cell, Map<String, Picture> pictures) {
        MemorySegment sprites = ParticleTextureArray.create(cell);
        try (Arena arena = Arena.ofConfined()) {
            pictures.forEach((name, p) -> ParticleApi.check(ParticlesAbi.mfx_sprites_add(sprites, arena.allocateFrom(name), p.width, p.height,
                    arena.allocateFrom(ValueLayout.JAVA_INT, p.rgba))));
        }
        return new ParticleTextureArray(sprites, cell);
    }
}
