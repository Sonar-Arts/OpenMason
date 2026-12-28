package com.openmason.engine.rendering.particles.wire;

import com.openmason.engine.format.ext.FormatExtensions;
import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.format.sound.SoundDef;
import com.openmason.engine.rendering.particles.FxBinding;
import com.openmason.engine.rendering.particles.FxEmitter;
import com.openmason.engine.rendering.particles.FxEventHandler;
import com.openmason.engine.rendering.particles.FxLight;
import com.openmason.engine.rendering.particles.FxParameter;
import com.openmason.engine.rendering.particles.FxSoundCue;
import com.openmason.engine.rendering.particles.FxSystem;
import com.openmason.engine.rendering.particles.ParticleEffect;
import com.openmason.engine.rendering.particles.graph.FxAttribute;
import com.openmason.engine.rendering.particles.graph.FxGraph;
import com.openmason.engine.rendering.particles.graph.FxModule;
import com.openmason.engine.rendering.particles.graph.FxNode;
import com.openmason.engine.rendering.particles.graph.FxOp;
import com.openmason.engine.rendering.particles.graph.FxStage;
import com.openmason.engine.rendering.particles.graph.FxStageKind;
import com.openmason.engine.rendering.particles.graph.FxType;
import com.openmason.engine.rendering.particles.omfx.OmfxDocument;
import com.openmason.engine.rendering.particles.omfx.OmfxSprite;

import java.io.ByteArrayOutputStream;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collection;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.function.BiConsumer;
import java.util.function.Function;

/**
 * The FX records as the bytes the native runtime takes and gives ({@code omformat/omfx_wire.hpp} says how they are laid
 * out: field after field in that header's order). Marshalling only: every rule about the values is the library's
 * ({@link #check}).
 */
public final class FxWire {

    /** The kinds of value {@code mfx_check} knows, in its order. */
    public enum Kind {
        RANGE, SIZE_KEY, COLOR_KEY, SUB_EMITTER, ATTRIBUTE, NODE, MODULE, GRAPH, EFFECT, EMITTER, PARAMETER, BINDING,
        HANDLER, LIGHT_KEY, LIGHT, CUE, SYSTEM, SPRITE, DOCUMENT
    }

    private static final FxOp[] OPS = FxOp.values();

    private FxWire() {
    }

    /** @throws IllegalArgumentException when the value breaks a rule, saying which */
    public static <T> void check(Kind kind, T value, BiConsumer<Writer, T> put) {
        ParticleApi.require();
        byte[] bytes = encode(value, put);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment wire = ParticleApi.segment(arena, bytes);
            ParticleApi.check((int) ParticleApi.CHECK.invokeExact(kind.ordinal(), wire, (long) bytes.length));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public static <T> byte[] encode(T value, BiConsumer<Writer, T> put) {
        Writer w = new Writer();
        put.accept(w, value);
        return w.toBytes();
    }

    // ------------------------------------------------------------------------------------------------
    // Records to bytes
    // ------------------------------------------------------------------------------------------------

    /** Appends values. */
    public static final class Writer {
        private final ByteArrayOutputStream out = new ByteArrayOutputStream(256);

        public Writer put(int v) {
            out.write(v);
            out.write(v >>> 8);
            out.write(v >>> 16);
            out.write(v >>> 24);
            return this;
        }

        public Writer put(float v) {
            return put(Float.floatToRawIntBits(v));
        }

        public Writer put(boolean v) {
            return put(v ? 1 : 0);
        }

        public Writer put(Enum<?> v) {
            return put(v.ordinal());
        }

        public Writer put(byte[] v) {
            put(v.length);
            out.writeBytes(v);
            return this;
        }

        public Writer put(String v) {
            return put(v.getBytes(StandardCharsets.UTF_8));
        }

        /** A text that may be missing. */
        public Writer maybe(String v) {
            return v == null ? put(0) : put(1).put(v);
        }

        public <T> Writer maybe(T v, BiConsumer<Writer, T> put) {
            put(v == null ? 0 : 1);
            if (v != null) put.accept(this, v);
            return this;
        }

        public <T> Writer list(Collection<T> values, BiConsumer<Writer, T> put) {
            put(values.size());
            for (T v : values) put.accept(this, v);
            return this;
        }

        public Writer files(Map<String, byte[]> files) {
            return list(files.entrySet(), (w, e) -> w.put(e.getKey()).put(e.getValue()));
        }

        byte[] toBytes() {
            return out.toByteArray();
        }
    }

    public static void put(Writer w, ParticleEffect.Range v) {
        w.put(v.min()).put(v.max());
    }

    public static void put(Writer w, ParticleEffect.SizeKey v) {
        w.put(v.t()).put(v.scale());
    }

    public static void put(Writer w, ParticleEffect.ColorKey v) {
        w.put(v.t()).put(v.rgba());
    }

    public static void put(Writer w, ParticleEffect.SubEmitter v) {
        w.put(v.effect().name()).put(v.trigger()).put(v.count()).put(v.rate()).put(v.inheritVelocity());
    }

    public static void put(Writer w, FxAttribute v) {
        w.put(v.name()).put(v.type()).list(v.defaults(), Writer::put);
    }

    public static void put(Writer w, FxNode v) {
        w.put(v.id()).put(v.op()).list(v.inputs(), Writer::put).list(v.values(), Writer::put).maybe(v.attribute());
    }

    public static void put(Writer w, FxModule v) {
        w.put(v.name()).maybe(v.builtin()).list(v.nodes(), FxWire::put);
    }

    public static void put(Writer w, FxGraph v) {
        w.put(v.version()).list(v.attributes(), FxWire::put)
                .list(v.stages(), (x, s) -> x.put(s.kind()).list(s.modules(), FxWire::put));
    }

    public static void put(Writer w, ParticleEffect v) {
        w.put(v.name());
        put(w, v.lifetime());
        w.put(v.rate()).put(v.shape()).put(v.radius()).put(v.halfX()).put(v.halfY()).put(v.halfZ());
        put(w, v.speed());
        w.put(v.dirX()).put(v.dirY()).put(v.dirZ()).put(v.spread());
        w.put(v.gravityX()).put(v.gravityY()).put(v.gravityZ()).put(v.drag()).put(v.windInfluence());
        put(w, v.startSize());
        put(w, v.endSize());
        w.list(v.sizeKeys(), FxWire::put).put(v.colorStart()).put(v.colorEnd()).list(v.colorKeys(), FxWire::put);
        w.put(v.colorJitter()).put(v.fadeIn()).put(v.fadeOut()).put(v.additive()).put(v.emissive()).put(v.softness());
        w.put(v.orientation()).put(v.stretch());
        put(w, v.rotation());
        put(w, v.spin());
        w.put(v.sprite()).list(v.textures(), Writer::put).put(v.animateFrames());
        w.put(v.collides()).put(v.bounce()).put(v.friction()).list(v.subEmitters(), FxWire::put);
        w.put(v.maxLive()).put(v.priority()).put(v.lodDistance()).maybe(v.graph(), FxWire::put).put(v.simulation());
    }

    public static void put(Writer w, FxEmitter v) {
        w.put(v.name()).put(v.effect().name()).put(v.offsetX()).put(v.offsetY()).put(v.offsetZ());
        w.put(v.delay()).put(v.duration()).put(v.loops()).put(v.interval()).put(v.burst());
        w.put(v.rateScale()).put(v.sizeScale()).put(v.speedScale()).put(v.tint());
        w.maybe(v.hasDirection() ? v : null, (x, e) -> x.put(e.dirX()).put(e.dirY()).put(e.dirZ()));
    }

    public static void put(Writer w, FxParameter v) {
        w.put(v.name()).put(v.type()).put(v.x()).put(v.y()).put(v.z()).put(v.w());
    }

    public static void put(Writer w, FxBinding v) {
        w.put(v.parameter()).put(v.target()).maybe(v.emitter()).put(v.scale()).put(v.bias());
    }

    public static void put(Writer w, FxEventHandler v) {
        w.put(v.trigger()).put(v.source()).maybe(v.spawnInto()).put(v.count()).put(v.inheritVelocity()).put(v.chance())
                .maybe(v.forward()).maybe(v.sound());
    }

    public static void put(Writer w, FxLight.Key v) {
        w.put(v.time()).put(v.value());
    }

    public static void put(Writer w, FxLight v) {
        w.put(v.color()).put(v.intensity()).put(v.radius()).list(v.keys(), FxWire::put).put(v.loopKeys())
                .put(v.flicker()).put(v.flickerHz()).put(v.offsetX()).put(v.offsetY()).put(v.offsetZ());
    }

    public static void put(Writer w, SoundDef v) {
        w.put(v.event()).maybe(v.filename()).maybe(v.checksum()).maybe(v.resourcePath()).put(v.volume())
                .put(v.pitchMin()).put(v.pitchMax()).put(v.variation());
    }

    public static void put(Writer w, FxSoundCue v) {
        w.put(v.trigger()).maybe(v.emitter()).put(v.sound()).put(v.volume());
    }

    public static void put(Writer w, FxSystem v) {
        w.put(v.name()).list(v.emitters(), FxWire::put).list(v.parameters(), FxWire::put).list(v.bindings(), FxWire::put)
                .list(v.handlers(), FxWire::put).maybe(v.light(), FxWire::put).list(v.sounds().sounds(), FxWire::put)
                .list(v.cues(), FxWire::put);
    }

    public static void put(Writer w, OmfxSprite v) {
        w.put(v.name()).put(v.bytes());
    }

    /** @throws IllegalArgumentException when two different effects share a name */
    public static void put(Writer w, OmfxDocument v) {
        w.put(v.author());
        put(w, v.system());
        w.list(v.effects(), FxWire::put).list(v.sprites(), FxWire::put).files(v.soundFiles());
        FormatExtensions ext = v.extensions();
        w.list(ext.rawExtensions().entrySet(), (x, e) -> x.put(e.getKey()).put(e.getValue()));
        w.list(ext.rawLegacyFields().entrySet(), (x, e) -> x.put(e.getKey()).put(e.getValue()));
        w.files(v.extraFiles());
    }

    /** A document's file names without its effects or any contents: what {@link Kind#DOCUMENT} is checked by. */
    public static void putNames(Writer w, OmfxDocument v) {
        w.put("");
        put(w, v.system());
        byte[] none = new byte[0];
        w.put(0).list(v.sprites(), (x, s) -> x.put(s.name()).put(none));
        w.list(v.soundFiles().keySet(), (x, path) -> x.put(path).put(none)).put(0).put(0);
        w.list(v.extraFiles().keySet(), (x, path) -> x.put(path).put(none));
    }

    // ------------------------------------------------------------------------------------------------
    // Bytes to records
    // ------------------------------------------------------------------------------------------------

    /** Reads values in the order they were written. */
    public static final class Reader {
        private final ByteBuffer in;

        public Reader(byte[] bytes) {
            in = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        }

        public int i32() {
            return in.getInt();
        }

        public float f32() {
            return in.getFloat();
        }

        public boolean flag() {
            return in.getInt() != 0;
        }

        public byte[] bytes() {
            byte[] out = new byte[in.getInt()];
            in.get(out);
            return out;
        }

        public String text() {
            return new String(bytes(), StandardCharsets.UTF_8);
        }

        public String maybeText() {
            return flag() ? text() : null;
        }

        public <T> T maybe(Function<Reader, T> read) {
            return flag() ? read.apply(this) : null;
        }

        public <T> List<T> list(Function<Reader, T> read) {
            int n = i32();
            List<T> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) out.add(read.apply(this));
            return out;
        }

        public Map<String, byte[]> files() {
            Map<String, byte[]> out = new TreeMap<>();
            for (int n = i32(); n > 0; n--) out.put(text(), bytes());
            return out;
        }

        Map<String, String> texts() {
            Map<String, String> out = new LinkedHashMap<>();
            for (int n = i32(); n > 0; n--) out.put(text(), text());
            return out;
        }

        ParticleEffect.Range range() {
            return new ParticleEffect.Range(f32(), f32());
        }
    }

    public static FxGraph graph(Reader r) {
        int version = r.i32();
        List<FxAttribute> attributes = r.list(x -> new FxAttribute(x.text(), FxType.values()[x.i32()], x.list(Reader::f32)));
        return new FxGraph(version, attributes, r.list(x -> new FxStage(FxStageKind.values()[x.i32()],
                x.list(m -> new FxModule(m.text(), m.maybeText(), m.list(n -> new FxNode(n.text(), OPS[n.i32()],
                        n.list(Reader::text), n.list(Reader::f32), n.maybeText())))))));
    }

    /** An effect whose sub-emitters still name their effects. */
    private record Unlinked(ParticleEffect.Builder effect, List<Sub> subs) {
        record Sub(String effect, ParticleEffect.Trigger trigger, int count, float rate, float inherit) {
        }
    }

    private static Unlinked effect(Reader r, String name) {
        ParticleEffect.Builder b = ParticleEffect.builder(name);
        ParticleEffect.Range range = r.range();
        b.lifetime(range.min(), range.max()).rate(r.f32());
        b.shape(ParticleEffect.EmitterShape.values()[r.i32()], r.f32(), r.f32(), r.f32(), r.f32());
        range = r.range();
        b.speed(range.min(), range.max()).direction(r.f32(), r.f32(), r.f32()).spread(r.f32());
        b.gravity(r.f32(), r.f32(), r.f32()).drag(r.f32()).wind(r.f32());
        range = r.range();
        b.startSize(range.min(), range.max());
        range = r.range();
        b.endSize(range.min(), range.max());
        b.sizeKeys(r.list(x -> new ParticleEffect.SizeKey(x.f32(), x.f32()))).colors(r.i32(), r.i32());
        b.colorKeys(r.list(x -> new ParticleEffect.ColorKey(x.f32(), x.i32()))).colorJitter(r.f32());
        b.fade(r.f32(), r.f32()).additive(r.f32()).emissive(r.flag()).softness(r.f32());
        b.orientation(ParticleEffect.Orientation.values()[r.i32()]).stretch(r.f32());
        range = r.range();
        b.rotation(range.min(), range.max());
        range = r.range();
        b.spin(range.min(), range.max());
        b.sprite(ParticleEffect.Sprite.values()[r.i32()]).textureNames(r.list(Reader::text)).animateFrames(r.flag());
        boolean collides = r.flag();
        b.collides(r.f32(), r.f32()).collides(collides);
        List<Unlinked.Sub> subs = r.list(x -> new Unlinked.Sub(x.text(), ParticleEffect.Trigger.values()[x.i32()], x.i32(),
                x.f32(), x.f32()));
        b.maxLive(r.i32()).priority(ParticleEffect.Priority.values()[r.i32()]).lodDistance(r.f32());
        b.graph(r.maybe(FxWire::graph)).simulation(ParticleEffect.Simulation.values()[r.i32()]);
        return new Unlinked(b, subs);
    }

    /**
     * A list of effects by name, in its order. A sub-emitter's effect is one of the list, or else {@code known} has it.
     */
    public static Map<String, ParticleEffect> effects(Reader r, Function<String, ParticleEffect> known) {
        Map<String, Unlinked> read = new LinkedHashMap<>();
        for (int n = r.i32(); n > 0; n--) {
            String name = r.text();
            read.put(name, effect(r, name));
        }
        Map<String, ParticleEffect> built = new LinkedHashMap<>();
        for (String name : read.keySet()) link(name, read, known, built);
        Map<String, ParticleEffect> out = new LinkedHashMap<>();
        for (String name : read.keySet()) out.put(name, built.get(name));
        return out;
    }

    private static ParticleEffect link(String name, Map<String, Unlinked> read, Function<String, ParticleEffect> known,
                                       Map<String, ParticleEffect> built) {
        ParticleEffect done = built.get(name);
        if (done != null) return done;
        Unlinked e = read.get(name);
        if (e == null) return known.apply(name);
        List<ParticleEffect.SubEmitter> subs = new ArrayList<>();
        for (Unlinked.Sub s : e.subs) {
            subs.add(new ParticleEffect.SubEmitter(link(s.effect, read, known, built), s.trigger, s.count, s.rate, s.inherit));
        }
        done = e.effect.subEmitters(subs).build();
        built.put(name, done);
        return done;
    }

    /**
     * A document; {@code shared} may give the object to use for an effect the document has, when it is equal to it.
     */
    public static OmfxDocument document(Reader r, Function<ParticleEffect, ParticleEffect> shared) {
        String author = r.text();
        FxSystem.Builder system = FxSystem.builder(r.text());
        // Emitters come before the effects they play.
        List<Function<Map<String, ParticleEffect>, FxEmitter>> emitters = r.list(FxWire::emitter);
        for (FxParameter p : r.list(x -> new FxParameter(x.text(), FxParameter.Type.values()[x.i32()], x.f32(), x.f32(),
                x.f32(), x.f32()))) system.parameter(p);
        for (FxBinding b : r.list(x -> new FxBinding(x.text(), FxBinding.Target.values()[x.i32()], x.maybeText(), x.f32(),
                x.f32()))) system.bind(b);
        for (FxEventHandler h : r.list(x -> new FxEventHandler(FxEventHandler.Trigger.values()[x.i32()], x.text(),
                x.maybeText(), x.i32(), x.f32(), x.f32(), x.maybeText(), x.maybeText()))) system.on(h);
        system.light(r.maybe(x -> new FxLight(x.i32(), x.f32(), x.f32(), x.list(k -> new FxLight.Key(k.f32(), k.f32())),
                x.flag(), x.f32(), x.f32(), x.f32(), x.f32(), x.f32())));
        system.sounds(new SoundData(r.list(x -> new SoundDef(x.text(), x.maybeText(), x.maybeText(), x.maybeText(), x.f32(),
                x.f32(), x.f32(), x.flag()))));
        for (FxSoundCue c : r.list(x -> new FxSoundCue(FxSoundCue.Trigger.values()[x.i32()], x.maybeText(), x.text(),
                x.f32()))) system.cue(c);
        Map<String, ParticleEffect> effects = effects(r, name -> null);
        effects.replaceAll((name, e) -> shared.apply(e));
        for (var emitter : emitters) system.emitter(emitter.apply(effects));
        List<OmfxSprite> sprites = r.list(x -> new OmfxSprite(x.text(), x.bytes()));
        Map<String, byte[]> sounds = r.files();
        FormatExtensions extensions = FormatExtensions.ofRaw(r.texts(), r.texts());
        return new OmfxDocument(author, system.build(), sprites, sounds, extensions, r.files());
    }

    private static Function<Map<String, ParticleEffect>, FxEmitter> emitter(Reader r) {
        String name = r.text(), effect = r.text();
        float ox = r.f32(), oy = r.f32(), oz = r.f32(), delay = r.f32(), duration = r.f32();
        int loops = r.i32();
        float interval = r.f32();
        int burst = r.i32();
        float rate = r.f32(), size = r.f32(), speed = r.f32();
        int tint = r.i32();
        float[] d = r.maybe(x -> new float[]{x.f32(), x.f32(), x.f32()});
        float dx = d == null ? Float.NaN : d[0], dy = d == null ? 0f : d[1], dz = d == null ? 0f : d[2];
        return effects -> new FxEmitter(name, effects.get(effect), ox, oy, oz, delay, duration, loops, interval, burst, rate,
                size, speed, tint, dx, dy, dz);
    }
}
