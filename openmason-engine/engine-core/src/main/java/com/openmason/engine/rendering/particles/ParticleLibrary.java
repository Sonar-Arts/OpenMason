package com.openmason.engine.rendering.particles;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.foreign.MemorySegment;
import java.util.Collection;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Optional;

/**
 * A named collection of {@link ParticleEffect}s: built-in presets plus whatever a game or tool loads from
 * JSON. Lookups are by name; registering a name again replaces the effect.
 *
 * <h2>JSON ({@value #FORMAT} v{@value #VERSION})</h2>
 * <pre>{@code
 * { "format": "openmason.particles", "version": 1,
 *   "effects": [ { "name": "fire", "lifetime": [0.5, 0.9], "rate": 60,
 *                  "shape": { "type": "disc", "radius": 0.25 },
 *                  "speed": [0.6, 1.2], "direction": [0, 1, 0], "spread": 12,
 *                  "gravity": [0, 1.2, 0], "drag": 1.5, "wind": 0.3,
 *                  "startSize": [0.35, 0.5], "endSize": [0.05, 0.1], "sizeKeys": [[0, 0.6], [0.2, 1], [1, 1]],
 *                  "colorStart": "#FFD060FF", "colorEnd": "#FF300000",
 *                  "colorKeys": [[0, "#FFF0C0FF"], [0.4, "#FF9020FF"], [1, "#60100060"]], "colorJitter": 0.15,
 *                  "fadeIn": 0.1, "fadeOut": 0.4, "additive": 1, "emissive": true, "softness": 0.3,
 *                  "orientation": "camera",          // camera | velocity | axis_y | flat
 *                  "stretch": 0.03,                  // velocity orientation: trail = speed × stretch
 *                  "rotation": [0, 360], "spin": [-90, 90],
 *                  "sprite": "soft_disc",            // soft_disc | square | texture
 *                  "textures": ["smoke_0", "smoke_1"], // texture sprite: names for the host's sprite loader
 *                  "animate": true,                  // flipbook over life (false = one texture per particle)
 *                  "collision": { "enabled": true, "bounce": 0.3, "friction": 0.7 },
 *                  "subEmitters": [ { "effect": "smoke", "trigger": "death", "count": 1, "inherit": 0.2 },
 *                                   { "effect": "embers", "trigger": "trail", "rate": 8 } ],
 *                  "maxLive": 500, "priority": "normal", "lodDistance": 64,
 *                  "simulation": "gpu",              // cpu (default, omitted on write) | gpu (OM #100)
 *                  "graph": { ... FX graph IR, see FxGraphJson; omitted = the default module stacks ... } } ] }
 * }</pre>
 * Every member but {@code name} is optional and defaults to the {@link ParticleEffect.Builder} value; a
 * scalar is accepted wherever a range is. Angles are degrees, colours {@code #RRGGBB} or {@code #RRGGBBAA}.
 * Sub-emitters name their effect: it may be defined anywhere in the same document or already be in the
 * library; reference cycles are rejected. {@link #write} emits every member (but a default {@code simulation}), so a write/read round trip
 * reproduces each effect exactly.
 *
 * <p>Sprites name their own textures (#97); there are no atlas frame numbers. A legacy {@code "frames"} block is
 * ignored on procedural sprites (older writers emitted one on every effect) and an {@code "atlas"} sprite is
 * rejected with a message saying to list textures instead.
 */
public final class ParticleLibrary {

    public static final String FORMAT = "openmason.particles";
    public static final int VERSION = 1;

    private static final ObjectMapper MAPPER = new ObjectMapper();

    private final Map<String, ParticleEffect> effects = new LinkedHashMap<>();

    /** An empty library. */
    public ParticleLibrary() {
    }

    /** A library pre-filled with {@link Presets}. */
    public static ParticleLibrary withBuiltIns() {
        ParticleLibrary lib = new ParticleLibrary();
        for (ParticleEffect e : Presets.ALL) {
            lib.register(e);
        }
        return lib;
    }

    /** Registers {@code effect} and, if not already present, the effects its sub-emitters spawn. */
    public ParticleLibrary register(ParticleEffect effect) {
        for (ParticleEffect.SubEmitter s : effect.subEmitters()) {
            if (!effects.containsKey(s.effect().name())) {
                register(s.effect());
            }
        }
        effects.put(effect.name(), effect);
        return this;
    }

    /**
     * Registers exactly {@code effect} under its name (replacing in place, keeping its position) without
     * pulling in its sub-emitter targets — for editors that manage the whole set themselves.
     */
    public ParticleLibrary put(ParticleEffect effect) {
        effects.put(effect.name(), effect);
        return this;
    }

    /** Removes the effect called {@code name}; returns whether it was present. */
    public boolean remove(String name) {
        return effects.remove(name) != null;
    }

    public Optional<ParticleEffect> find(String name) {
        return Optional.ofNullable(effects.get(name));
    }

    /** The effect called {@code name}; throws if absent. */
    public ParticleEffect get(String name) {
        ParticleEffect e = effects.get(name);
        if (e == null) {
            throw new IllegalArgumentException("no particle effect named '" + name + "'; have " + effects.keySet());
        }
        return e;
    }

    public boolean contains(String name) {
        return effects.containsKey(name);
    }

    public Collection<ParticleEffect> effects() {
        return Collections.unmodifiableCollection(effects.values());
    }

    public int size() {
        return effects.size();
    }

    // ------------------------------------------------------------------------------------------------
    // JSON
    // ------------------------------------------------------------------------------------------------

    /** Reads effects from a {@value #FORMAT} document and registers them. Returns how many were read. */
    public int load(InputStream in) throws IOException {
        byte[] json = in.readAllBytes();
        byte[] known = FxWire.encode(effects.keySet(), (w, names) -> w.list(names, FxWire.Writer::put));
        byte[] read = ParticleApi.read(arena -> {
            MemorySegment j = ParticleApi.segment(arena, json), k = ParticleApi.segment(arena, known);
            return (MemorySegment) ParticleApi.EFFECTS_READ.invokeExact(j, (long) json.length, k, (long) known.length);
        });
        Map<String, ParticleEffect> loaded = FxWire.effects(new FxWire.Reader(read), effects::get);
        effects.putAll(loaded);
        return loaded.size();
    }

    /** Writes every effect as a {@value #FORMAT} document. */
    public void write(OutputStream out) throws IOException {
        byte[] list = FxWire.encode(effects.values(), (w, all) -> w.list(all, FxWire::put));
        out.write(ParticleApi.take(arena -> {
            MemorySegment l = ParticleApi.segment(arena, list);
            return (MemorySegment) ParticleApi.EFFECTS_WRITE.invokeExact(l, (long) list.length);
        }));
    }

    /** One effect as JSON text (editor copy/paste). */
    public static String toJsonText(ParticleEffect e) {
        byte[] effect = FxWire.encode(e, FxWire::put);
        return ParticleApi.text(ParticleApi.take(arena -> {
            MemorySegment w = ParticleApi.segment(arena, effect);
            return (MemorySegment) ParticleApi.EFFECT_WRITE.invokeExact(w, (long) effect.length);
        }));
    }

    /** One effect as a JSON tree, every member written (sub-emitters by name, the graph inline). */
    public static ObjectNode toJsonNode(ParticleEffect e) {
        try {
            return (ObjectNode) MAPPER.readTree(toJsonText(e));
        } catch (IOException ex) {
            throw new IllegalStateException(ex);
        }
    }

    /** Parses {@code #RRGGBB} (opaque) or {@code #RRGGBBAA} into {@code 0xRRGGBBAA}. */
    public static int parseColor(String text) {
        String s = text.startsWith("#") ? text.substring(1) : text;
        if (s.length() != 6 && s.length() != 8) {
            throw new IllegalArgumentException("colour must be #RRGGBB or #RRGGBBAA: '" + text + "'");
        }
        try {
            long v = Long.parseLong(s, 16);
            return s.length() == 6 ? (int) ((v << 8) | 0xFF) : (int) v;
        } catch (NumberFormatException e) {
            throw new IllegalArgumentException("colour must be hex: '" + text + "'");
        }
    }

    public static String formatColor(int rgba) {
        return String.format(Locale.ROOT, "#%08X", rgba);
    }

    // ------------------------------------------------------------------------------------------------
    // Built-in presets
    // ------------------------------------------------------------------------------------------------

    /** Ready-made, game-agnostic effects. Sizes assume one world unit ≈ one block (1 m). */
    public static final class Presets {
        private Presets() {
        }

        /** Slow grey billows that swell, soften against geometry and fade. */
        public static final ParticleEffect SMOKE = NativePresets.EFFECTS.get("smoke");

        /** Rising additive flame tongues, white-hot core to deep red; pair with {@link #SMOKE} and {@link #EMBERS}. */
        public static final ParticleEffect FIRE = NativePresets.EFFECTS.get("fire");

        /** Small upright flame for torches and candles: never tilts when the camera looks down at it. */
        public static final ParticleEffect FLAME = NativePresets.EFFECTS.get("flame");

        /** Tiny glowing specks drifting up from a fire or torch. */
        public static final ParticleEffect EMBERS = NativePresets.EFFECTS.get("embers");

        /** Fast hot streaks that fall, bounce off blocks and die (anvils, impacts, short circuits). Burst it. */
        public static final ParticleEffect SPARKS = NativePresets.EFFECTS.get("sparks");

        /** Square debris that tumbles and settles on the blocks below — tint it per block. Burst it. */
        public static final ParticleEffect DEBRIS = NativePresets.EFFECTS.get("debris");

        /** Light dust puffs kicked up by footsteps or landings. Burst it. */
        public static final ParticleEffect DUST = NativePresets.EFFECTS.get("dust");

        /** Expanding ring lying flat on a surface (rain hits, footsteps in water). */
        public static final ParticleEffect RIPPLE = NativePresets.EFFECTS.get("ripple");

        /** Droplets thrown up where a raindrop lands. */
        public static final ParticleEffect RAIN_SPLASH = NativePresets.EFFECTS.get("rain-splash");

        /** Rain streaks over a box volume that splash and ripple where they land (attach above the camera). */
        public static final ParticleEffect RAIN = NativePresets.EFFECTS.get("rain");

        /** Water droplets thrown up by a splash; they streak, fall back and land. Burst it. */
        public static final ParticleEffect SPLASH = NativePresets.EFFECTS.get("splash");

        /**
         * Gentle snowfall over a box volume (attach the emitter ~6 above the camera). Flakes fall at ~0.5/s
         * terminal speed, so they live long enough to land and settle before melting away.
         */
        public static final ParticleEffect SNOW = NativePresets.EFFECTS.get("snow");

        /** Swirling additive motes for enchantments, portals and pickups. */
        public static final ParticleEffect MAGIC = NativePresets.EFFECTS.get("magic");

        /** Fireball flash for explosions: each fireball leaves a smoke puff as it burns out. Burst it. */
        public static final ParticleEffect EXPLOSION = NativePresets.EFFECTS.get("explosion");

        /** Glittering trail a firework rocket leaves behind. */
        public static final ParticleEffect FIREWORK_TRAIL = NativePresets.EFFECTS.get("firework-trail");

        /** The star burst at the top of a firework: coloured streaks that droop and fade. */
        public static final ParticleEffect FIREWORK_BURST = NativePresets.EFFECTS.get("firework-burst");

        /** A rocket that climbs with a glitter trail and bursts into stars when it burns out. Burst one. */
        public static final ParticleEffect FIREWORK = NativePresets.EFFECTS.get("firework");

        /** Every preset (sub-emitter targets before the effects that use them). */
        public static final List<ParticleEffect> ALL = List.copyOf(NativePresets.EFFECTS.values());
    }
}
