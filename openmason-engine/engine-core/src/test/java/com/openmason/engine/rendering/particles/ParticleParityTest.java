package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.frozen.FrozenFxInstance;
import com.openmason.engine.rendering.particles.frozen.FrozenFxWorld;
import com.openmason.engine.rendering.particles.frozen.FrozenParticleBatchBuilder;
import com.openmason.engine.rendering.particles.frozen.FrozenParticleSystem;
import com.openmason.engine.rendering.particles.graph.FxAttribute;
import com.openmason.engine.rendering.particles.graph.FxGraph;
import com.openmason.engine.rendering.particles.graph.FxModule;
import com.openmason.engine.rendering.particles.graph.FxModules;
import com.openmason.engine.rendering.particles.graph.FxNode;
import com.openmason.engine.rendering.particles.graph.FxOp;
import com.openmason.engine.rendering.particles.graph.FxStage;
import com.openmason.engine.rendering.particles.graph.FxStageKind;
import org.joml.Matrix4f;
import org.junit.jupiter.api.Test;
import org.lwjgl.system.MemoryUtil;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The native particle runtime against the Java one it replaced (OpenMason #200, {@code frozen/}): the same seed, calls and
 * steps give the same particles, bit for bit, the same events, lights and records for the GPU.
 */
class ParticleParityTest {

    private static final float DT = 1f / 60f;
    /** Floor, a wall at x ≥ 6 and half slabs at z ≤ −6: every way to collide. */
    private static final ParticleCollider WORLD = new ParticleCollider() {
        @Override
        public boolean isSolid(int x, int y, int z) {
            return y < 0 || x >= 6;
        }

        @Override
        public float solidHeight(int x, int y, int z) {
            return z <= -6 && y == 0 ? 0.5f : isSolid(x, y, z) ? 1f : 0f;
        }
    };

    private static final class Pair {
        final ParticleSystem now;
        final FrozenParticleSystem then;

        Pair(int capacity, long seed) {
            now = new ParticleSystem(capacity, seed);
            then = new FrozenParticleSystem(capacity, seed);
            now.setCollider(WORLD);
            then.setCollider(WORLD);
            now.setWind(1.2f, 0, -0.4f);
            then.setWind(1.2f, 0, -0.4f);
            now.setViewer(0, 3, 10);
            then.setViewer(0, 3, 10);
        }

        void burst(ParticleEffect e, double x, double y, double z, int count) {
            assertEquals(then.burst(e, x, y, z, count), now.burst(e, x, y, z, count), e.name() + " burst");
        }

        void update(float dt) {
            now.update(dt);
            then.update(dt);
        }

        void same(String when) {
            assertEquals(then.liveCount(), now.liveCount(), when + " live");
            assertEquals(then.spawnedTotal(), now.spawnedTotal(), when + " spawned");
            assertEquals(then.droppedTotal(), now.droppedTotal(), when + " dropped");
            assertEquals(then.lodSkippedTotal(), now.lodSkippedTotal(), when + " thinned");
            assertEquals(then.eventsDroppedTotal(), now.eventsDroppedTotal(), when + " events dropped");
            for (int i = 0; i < then.liveCount(); i++) {
                String w = when + " particle " + i + " (" + then.effectOf(i).name() + ") ";
                assertEquals(then.effectId[i], now.effectId(i), w + "effect");
                bits(then.px[i], now.px(i), w + "px");
                bits(then.py[i], now.py(i), w + "py");
                bits(then.pz[i], now.pz(i), w + "pz");
                bits(then.vx[i], now.vx(i), w + "vx");
                bits(then.vy[i], now.vy(i), w + "vy");
                bits(then.vz[i], now.vz(i), w + "vz");
                bits(then.age[i], now.age(i), w + "age");
                bits(then.rot[i], now.rot(i), w + "rot");
                bits(then.size0[i], now.size0(i), w + "size0");
                bits(then.size1[i], now.size1(i), w + "size1");
                assertEquals(then.tint[i], now.tint(i), w + "tint");
            }
        }

        private static void bits(float then, float now, String what) {
            if (Float.floatToRawIntBits(then) != Float.floatToRawIntBits(now)) {
                assertEquals(then, now, 0f, what); // the message has both values
                assertEquals(Float.floatToRawIntBits(then), Float.floatToRawIntBits(now), what + " bits");
            }
        }
    }

    @Test
    void everyPresetGivesTheSameParticles() {
        for (ParticleEffect effect : ParticleLibrary.Presets.ALL) {
            Pair p = new Pair(20_000, 77);
            if (effect.rate() > 0f) {
                p.now.createEmitter(effect, 0.25, 1.5, -0.5).setTint(0xFFE0C0FF);
                p.then.createEmitter(effect, 0.25, 1.5, -0.5).setTint(0xFFE0C0FF);
            }
            p.burst(effect, 0.25, 1.5, -0.5, 60);
            for (int f = 0; f < 200; f++) {
                p.update(f % 7 == 0 ? 0.041f : DT);
                if (f % 40 == 0) p.same(effect.name() + " frame " + f);
            }
            assertTrue(p.now.spawnedTotal() > 0, effect.name());
            p.same(effect.name());
        }
    }

    @Test
    void aSceneOfEverythingAtOnceStaysTheSame() {
        Pair p = new Pair(20_000, 4242);
        double x = -4;
        for (ParticleEffect e : ParticleLibrary.Presets.ALL) {
            if (e.rate() > 0f) {
                double y = e == ParticleLibrary.Presets.RAIN || e == ParticleLibrary.Presets.SNOW ? 6 : 0.5;
                p.now.createEmitter(e, x, y, 0).setDuration(3f, true);
                p.then.createEmitter(e, x, y, 0).setDuration(3f, true);
                x += 0.7;
            }
        }
        for (int f = 0; f < 240; f++) {
            if (f % 25 == 0) {
                p.then.burst(ParticleLibrary.Presets.SPARKS, 1, 2, 0, 0.3f, 1, 0, 80, 0xFF8040FF);
                p.now.burst(ParticleLibrary.Presets.SPARKS, 1, 2, 0, 0.3f, 1, 0, 80, 0xFF8040FF);
                p.burst(ParticleLibrary.Presets.DEBRIS, -1, 1, -6.5, 30);
                p.burst(ParticleLibrary.Presets.EXPLOSION, 3, 2, 2, 12);
                p.burst(ParticleLibrary.Presets.FIREWORK, 0, 0.5, 1, 1);
                p.burst(ParticleLibrary.Presets.SPLASH, 5, 0.5, 0, 25);
            }
            if (f == 100) {
                p.now.setAnchor(12.5, -3, 7.25);
                p.then.setAnchor(12.5, -3, 7.25);
            }
            p.update(DT);
            if (f % 60 == 59) p.same("frame " + f);
        }
        assertTrue(p.now.liveCount() > 1_500, "a busy scene: " + p.now.liveCount());
    }

    @Test
    void graphsRunTheSame() {
        FxModule every = FxModule.custom("every operator",
                FxNode.read("p", "position"), FxNode.read("v", "velocity"), FxNode.read("t", "normalizedAge"),
                FxNode.read("life", "lifetime"), FxNode.read("h", "heat"), FxNode.op("r", FxOp.RANDOM),
                FxNode.constant("c", 0.3f), FxNode.constant("k", 1f, -2f, 0.5f),
                FxNode.op("d", FxOp.DOT, "p", "k"), FxNode.op("x", FxOp.CROSS, "p", "k"), FxNode.op("n", FxOp.NORMALIZE, "x"),
                FxNode.op("l", FxOp.LENGTH, "v"), FxNode.op("ns", FxOp.NOISE, "p"), FxNode.op("cu", FxOp.CURL, "p"),
                FxNode.op("s", FxOp.SIN, "d"), FxNode.op("co", FxOp.COS, "l"), FxNode.op("ab", FxOp.ABS, "ns"),
                FxNode.op("sq", FxOp.SQRT, "ab"), FxNode.op("fl", FxOp.FLOOR, "d"), FxNode.op("ne", FxOp.NEG, "fl"),
                FxNode.op("mi", FxOp.MIN, "s", "co"), FxNode.op("ma", FxOp.MAX, "mi", "r"), FxNode.op("di", FxOp.DIV, "ma", "life"),
                FxNode.op("le", FxOp.LERP, "di", "sq", "c"), FxNode.op("ex", FxOp.EXP, "ne"), FxNode.op("cl", FxOp.CLAMP, "ex", "c", "l"),
                FxNode.curve("cv", "t", 0f, 0.2f, 0.4f, 1f, 1f, 0.1f), FxNode.op("a", FxOp.ADD, "le", "cv"),
                FxNode.op("y", FxOp.Y, "cu"), FxNode.op("ve", FxOp.VEC3, "a", "y", "h"), FxNode.op("m", FxOp.MUL, "n", "ve"),
                FxNode.op("dt", FxOp.DT), FxNode.op("mdt", FxOp.MUL, "m", "dt"), FxNode.op("v2", FxOp.ADD, "v", "mdt"),
                FxNode.write("wv", "velocity", "v2"), FxNode.op("h2", FxOp.SUB, "h", "cl"), FxNode.write("wh", "heat", "h2"),
                FxNode.write("ws", "startSize", "a"));
        FxGraph graph = FxGraph.of(List.of(FxAttribute.scalar("heat", 0.5f), FxAttribute.vector("unused", 1, 2, 3)),
                FxStage.of(FxStageKind.PARTICLE_SPAWN, FxModule.builtin("initialize"), FxModule.custom("seed",
                        FxNode.op("r", FxOp.RANDOM), FxNode.write("w", "heat", "r"))),
                new FxStage(FxStageKind.PARTICLE_UPDATE, List.of(FxModule.builtin("lifetime"),
                        FxModules.curlNoiseVelocity(3f, 0.5f, 0.2f), every, FxModules.attractor(0, 2, 0, 3f),
                        FxModule.builtin("forces"), FxModule.builtin("move"), FxModule.builtin("spin"))),
                FxGraph.withModule(FxStageKind.EMITTER_UPDATE, FxModules.pulsingRate(2f), null));
        for (boolean collides : new boolean[]{false, true}) {
            ParticleEffect e = ParticleEffect.builder("graph").rate(300).lifetime(0.5f, 1.5f).sphere(1).spread(120).spin(-90, 90)
                    .drag(0.4f).wind(0.5f).graph(graph).collides(0.4f, 0.6f).collides(collides).build();
            Pair p = new Pair(5_000, 9);
            p.now.createEmitter(e, 1, 1.5, 0);
            p.then.createEmitter(e, 1, 1.5, 0);
            for (int f = 0; f < 120; f++) {
                p.update(DT);
            }
            assertTrue(p.now.liveCount() > 100);
            p.same("graph, collides " + collides);
            for (int stage = 0; stage < 3; stage++) {
                assertEquals(p.then.program(e, stage).disassemble(), p.now.program(e, stage).text(), "program " + stage);
            }
        }
    }

    // ------------------------------------------------------------------------------------------------
    // FX systems
    // ------------------------------------------------------------------------------------------------

    /** Every timeline, binding and event there is. */
    private static FxSystem busy() {
        ParticleEffect brief = ParticleEffect.builder("brief").rate(80).lifetime(0.1f, 0.3f).speed(1, 3).spread(90)
                .gravity(0, -9, 0).collides(0.4f, 0.5f).build();
        return FxSystem.builder("busy")
                .emitter(FxEmitter.builder("stream", brief).delay(0.1f).duration(0.35f).interval(0.2f).loops(4).build())
                .emitter(FxEmitter.builder("ticks", ParticleLibrary.Presets.SPARKS).burst(5).duration(0).loops(0).interval(0.3f)
                        .offset(0, 1, 0).direction(1, 2, 0).tint(0x80FF40C0).build())
                .emitter(FxEmitter.builder("waits", ParticleLibrary.Presets.DUST).eventOnly().offset(0.5f, 0, 0).build())
                .parameter(FxParameter.scalar("power", 0.8f)).parameter(FxParameter.vector("aim", 0, 1, 0.3f))
                .parameter(FxParameter.color("tint", 0xFFC080F0)).parameter(FxParameter.vector("shift", 0.1f, 0, 0))
                .bind(FxBinding.of("power", FxBinding.Target.RATE)).bind(FxBinding.of("power", FxBinding.Target.BURST))
                .bind(FxBinding.mapped("power", FxBinding.Target.SIZE, "stream", 0.5f, 0.7f))
                .bind(FxBinding.of("power", FxBinding.Target.SPEED, "ticks")).bind(FxBinding.of("tint", FxBinding.Target.TINT))
                .bind(FxBinding.of("aim", FxBinding.Target.DIRECTION, "stream"))
                .bind(FxBinding.mapped("shift", FxBinding.Target.OFFSET, null, 2f, 0f))
                .bind(FxBinding.of("power", FxBinding.Target.LIGHT_INTENSITY)).bind(FxBinding.of("tint", FxBinding.Target.LIGHT_COLOR))
                .bind(FxBinding.of("power", FxBinding.Target.VOLUME))
                .on(FxEventHandler.spawn(FxEventHandler.Trigger.DEATH, "stream", "waits", 2).inheriting(0.3f).withChance(0.4f))
                .on(FxEventHandler.forward(FxEventHandler.Trigger.COLLISION, "ticks", "hit").withChance(0.6f).playing("tick"))
                .on(FxEventHandler.spawn(FxEventHandler.Trigger.CUSTOM, "boom", "waits", 9).forwarding("boomed"))
                .light(FxLight.steady(0xFF9A48FF, 1.4f, 9f).flickering(0.3f, 7f).offset(0, 0.4f, 0)
                        .withKeys(List.of(new FxLight.Key(0f, 0.2f), new FxLight.Key(0.4f, 1f), new FxLight.Key(1f, 0.5f)), true))
                .cue(FxSoundCue.onPlay("start")).cue(FxSoundCue.onEmitterStart("ticks", "tock").withVolume(0.5f))
                .cue(FxSoundCue.onStop("end")).build();
    }

    @Test
    void systemsPlayTheSame() {
        List<FxSystem> systems = new ArrayList<>(FxPresets.ALL);
        systems.add(busy());
        for (FxSystem fx : systems) {
            Pair p = new Pair(20_000, 31);
            FxWorld now = new FxWorld(p.now);
            FrozenFxWorld then = new FrozenFxWorld(p.then);
            now.register(fx);
            then.register(fx);
            List<String> heardNow = new ArrayList<>(), heardThen = new ArrayList<>();
            now.setHost(new FxHost() {
                @Override
                public void event(FxInstance i, String name, double x, double y, double z) {
                    heardNow.add(line("event:" + name, i.time(), x, y, z, 1f));
                }

                @Override
                public void sound(FxInstance i, String sound, double x, double y, double z, float volume) {
                    heardNow.add(line("sound:" + sound, i.time(), x, y, z, volume));
                }
            });
            then.setHost((i, what, x, y, z, volume) -> heardThen.add(line(what, i.time(), x, y, z, volume)));
            FxInstance a = now.play(fx, 0.5, 1, 0);
            FrozenFxInstance b = then.play(fx, 0.5, 1, 0);
            now.fire(fx, -2, 1.5, -6.5);
            then.fire(fx, -2, 1.5, -6.5);
            for (int f = 0; f < 200; f++) {
                if (f == 30 && a.paramIndex("power") >= 0) {
                    a.setParam("power", 1.3f).setParam("aim", 1, 0.5f, 0).setParamColor("tint", 0x40FFFFFF);
                    b.setParam("power", 1.3f).setParam("aim", 1, 0.5f, 0).setParamColor("tint", 0x40FFFFFF);
                }
                if (f == 45) {
                    for (String event : List.of("boom", "shockwave", "nothing")) assertEquals(b.raise(event), a.raise(event), event);
                }
                a.move(0.5 + f * 0.01, 1, 0);
                b.move(0.5 + f * 0.01, 1, 0);
                if (f == 120) {
                    a.stop(0.5f);
                    b.stop(0.5f);
                }
                now.update(DT);
                then.update(DT);
                List<String> lightsNow = new ArrayList<>(), lightsThen = new ArrayList<>();
                now.forEachLight((i, x, y, z, r, g, bl, intensity, radius) ->
                        lightsNow.add(line("light " + r + " " + g + " " + bl + " " + radius, 0, x, y, z, intensity)));
                then.forEachLight((i, x, y, z, r, g, bl, intensity, radius) ->
                        lightsThen.add(line("light " + r + " " + g + " " + bl + " " + radius, 0, x, y, z, intensity)));
                assertEquals(lightsThen, lightsNow, fx.name() + " lights at frame " + f);
                assertEquals(b.liveParticles(), a.liveParticles(), fx.name() + " instance count at frame " + f);
                assertEquals(b.isAlive(), a.isAlive(), fx.name() + " alive at frame " + f);
                assertEquals(then.instanceCount(), now.instanceCount(), fx.name() + " instances at frame " + f);
            }
            assertEquals(heardThen, heardNow, fx.name() + ": what the host heard");
            assertTrue(p.now.spawnedTotal() > 0, fx.name());
            p.same(fx.name());
        }
    }

    private static String line(String what, double time, double x, double y, double z, float volume) {
        return String.format(Locale.ROOT, "%s @%s %s %s %s x%s", what, time, x, y, z, volume);
    }

    // ------------------------------------------------------------------------------------------------
    // Records for the GPU
    // ------------------------------------------------------------------------------------------------

    @Test
    void theSameRecordsAreDrawnInTheSameOrder() {
        Pair p = new Pair(20_000, 5);
        double x = -3;
        for (ParticleEffect e : ParticleLibrary.Presets.ALL) {
            p.burst(e, x, 1.5, -5 + x * 0.3, 80);
            x += 0.4;
        }
        for (int f = 0; f < 20; f++) p.update(DT);
        Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(60), 1.5f, 0.1f, 200f);
        ParticleBatchBuilder now = new ParticleBatchBuilder();
        FrozenParticleBatchBuilder then = new FrozenParticleBatchBuilder();
        ByteBuffer a = MemoryUtil.memAlloc(20_000 * ParticleVertexFormat.STRIDE), b = MemoryUtil.memAlloc(a.capacity());
        try {
            for (int view = 0; view < 6; view++) {
                ParticleFrame frame = new ParticleFrame().origin(view, 0.5, -view);
                float ex = view - 3, ey = 2, ez = 4;
                frame.camera(new Matrix4f().lookAt(ex, ey, ez, 0, 1, -4, 0, 1, 0), projection, ex, ey, ez);
                frame.maxDistance = view % 2 == 0 ? Float.POSITIVE_INFINITY : 9f;
                if (view >= 3) frame.splitAtHeight(1f);
                int n = then.prepare(p.then, frame);
                assertEquals(n, now.prepare(p.now, frame), "visible, view " + view);
                assertTrue(n > 100, "a real view: " + n);
                assertEquals(then.behindCount(), now.behindCount());
                assertEquals(then.sortedLastBuild(), now.sortedLastBuild());
                then.pack(b);
                now.pack(a);
                for (int k = 0; k < n; k++) {
                    assertEquals(then.visibleSlot(k), now.visibleSlot(k), "order at " + k + ", view " + view);
                    for (int w = 0; w < ParticleVertexFormat.STRIDE; w += 4) {
                        int at = k * ParticleVertexFormat.STRIDE + w;
                        if (a.getInt(at) != b.getInt(at)) {
                            assertEquals(Integer.toHexString(b.getInt(at)), Integer.toHexString(a.getInt(at)),
                                    "record " + k + " byte " + w + " (" + p.now.effectOf(now.visibleSlot(k)).name() + ")");
                        }
                    }
                }
            }
        } finally {
            MemoryUtil.memFree(a);
            MemoryUtil.memFree(b);
        }
    }
}
