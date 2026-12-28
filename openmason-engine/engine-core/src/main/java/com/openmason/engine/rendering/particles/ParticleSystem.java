package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;
import org.lwjgl.system.MemoryUtil;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.util.ArrayList;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Objects;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I64;

/**
 * GL-free particle simulation over one fixed-budget pool: the binding of the native {@code mfx_system}
 * ({@code mason/particles.h}, OpenMason #200), which has the particles and everything that happens to them.
 *
 * <h2>Rationing</h2>
 * When spawns compete for the budget: an effect's {@link ParticleEffect#priority() priority} caps how much of
 * the budget it may fill (ambient weather can never take the last 40%), {@link ParticleEffect#maxLive()} caps
 * one effect, and {@link ParticleEffect#lodDistance()} thins spawning far from the {@link #setViewer viewer}.
 * Refused spawns are counted ({@link #droppedTotal()}, {@link #lodSkippedTotal()}), never queued. Storage follows the
 * load up to {@link #capacity()}.
 *
 * <h2>Determinism</h2>
 * The same seed, calls and steps give the same particles, float for float.
 *
 * <h2>Precision</h2>
 * Positions are stored as floats relative to an <em>anchor</em> (double precision world point). Keep the
 * anchor near the camera with {@link #setAnchor} and particles keep sub-millimetre precision at any world
 * coordinate.
 *
 * <h2>Threading</h2>
 * One thread at a time: spawn, update and build batches on one thread (the render thread in practice). Nothing to
 * close: the native memory goes with the object. After warm-up neither {@link #update} nor any spawn allocates.
 */
public final class ParticleSystem {

    /** Largest supported budget. */
    public static final int MAX_CAPACITY = 1 << 20;
    /** Largest dt one update integrates; longer hitches are clamped so particles don't tunnel. */
    public static final float MAX_STEP = 0.25f;
    /** Slots allocated up front; storage doubles from here as load demands. */
    public static final int INITIAL_SLOTS = 256;
    /** Sub-emitter events one step can queue; more are dropped and counted. */
    public static final int EVENT_CAPACITY = 8192;
    /** Updates without a renderer stepping this system before its GPU effects fall back to the CPU. */
    static final int GPU_IDLE_LIMIT = 300;

    private static final Logger logger = LoggerFactory.getLogger(ParticleSystem.class);

    // mfx_system_info
    private static final int SPAWNED = 0, DROPPED = 8, LOD_SKIPPED = 16, EVENTS_DROPPED = 24, MEMORY = 32,
            GPU_REQUESTS_DROPPED = 40, LIVE = 56, SLOTS = 60, EMITTERS = 64, GPU_HELD = 72;
    // mfx_particles
    private static final int POSITION = 0, VELOCITY = 24, AGE = 48, INV_LIFE = 56, ROTATION = 64, SIZE = 80, TINT = 96,
            EFFECT = 104;

    /** Lives as long as anything that points into this system. */
    final Arena arena = Arena.ofAuto();
    final MemorySegment handle;
    private final int capacity;
    private final IdentityHashMap<ParticleEffect, Integer> ids = new IdentityHashMap<>();
    /** By effect id. */
    private final List<ParticleEffect> effects = new ArrayList<>();
    private final MemorySegment info = arena.allocate(80, 8);
    private final MemorySegment columns = arena.allocate(128, 8);
    private ParticleCollider collider = ParticleCollider.NONE;
    private ParticleSpriteLayout sprites;
    private double anchorX, anchorY, anchorZ;
    /** Whether GPU effects run on the GPU has been settled (by the host, or at the first one). */
    private boolean gpuDecided;
    private boolean gpu;

    public ParticleSystem(int capacity) {
        this(capacity, 0x5EED_0F_FA57L);
    }

    public ParticleSystem(int capacity, long seed) {
        ParticleApi.require();
        this.capacity = capacity;
        try {
            handle = ParticleApi.owned((MemorySegment) ParticleApi.SYSTEM_CREATE.invokeExact(capacity, seed), arena,
                    ParticleApi.SYSTEM_DESTROY);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Configuration and stats
    // ------------------------------------------------------------------------------------------------

    private MemorySegment info() {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_GET.invokeExact(handle, info));
            return info;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** The budget: most particles this system will ever hold. */
    public int capacity() { return capacity; }
    /** Slots currently allocated (≤ capacity; grows with peak load). */
    public int allocatedSlots() { return info().get(I32, SLOTS); }
    public int liveCount() { return info().get(I32, LIVE); }
    public int emitterCount() { return info().get(I32, EMITTERS); }
    /** Particles ever spawned. */
    public long spawnedTotal() { return info().get(I64, SPAWNED); }
    /** Spawns refused by the budget (system capacity, priority share or an effect's maxLive). */
    public long droppedTotal() { return info().get(I64, DROPPED); }
    /** Spawns skipped by distance thinning ({@link ParticleEffect#lodDistance()}). */
    public long lodSkippedTotal() { return info().get(I64, LOD_SKIPPED); }
    /** Sub-emitter events that did not fit the per-step queue. */
    public long eventsDroppedTotal() { return info().get(I64, EVENTS_DROPPED); }
    /** Bytes held by particle state (diagnostics). */
    public long memoryBytes() { return info().get(I64, MEMORY); }
    /** Owned GPU particles that may still be alive (an upper bound; 0 without GPU). Diagnostics. */
    public int gpuHeldParticles() { return info().get(I32, GPU_HELD); }
    /** GPU spawn requests dropped because a frame's request table was full. */
    public long gpuRequestsDroppedTotal() { return info().get(I64, GPU_REQUESTS_DROPPED); }

    /** Live particles of {@code effect} in this system. */
    public int liveCount(ParticleEffect effect) {
        Integer id = ids.get(effect);
        if (id == null) {
            return 0;
        }
        try {
            return (int) ParticleApi.SYSTEM_EFFECT_LIVE.invokeExact(handle, (int) id);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public double anchorX() { return anchorX; }
    public double anchorY() { return anchorY; }
    public double anchorZ() { return anchorZ; }

    /** Moves the precision anchor; live particles keep their world positions. O(live). */
    public void setAnchor(double x, double y, double z) {
        anchorX = x;
        anchorY = y;
        anchorZ = z;
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_ANCHOR.invokeExact(handle, x, y, z));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Where distance thinning ({@link ParticleEffect#lodDistance()}) is measured from — usually the camera. */
    public void setViewer(double x, double y, double z) {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_VIEWER.invokeExact(handle, x, y, z));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Turns distance thinning off. */
    public void clearViewer() {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_NO_VIEWER.invokeExact(handle));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Wind acceleration (blocks/s²) applied to each effect scaled by its {@code windInfluence}. */
    public void setWind(float x, float y, float z) {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_WIND.invokeExact(handle, x, y, z));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public void setCollider(ParticleCollider collider) {
        this.collider = collider == null ? ParticleCollider.NONE : collider;
        MemorySegment function = this.collider == ParticleCollider.NONE ? MemorySegment.NULL : Probe.FUNCTION;
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_COLLIDER.invokeExact(handle, function, MemorySegment.NULL));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Reseeds the spawn randomness (deterministic replays and tests). */
    public void setSeed(long seed) {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_SEED.invokeExact(handle, seed));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // The GPU
    // ------------------------------------------------------------------------------------------------

    /**
     * Forces {@link ParticleEffect.Simulation#GPU} effects onto the GPU (OM #100). Not needed normally: a system
     * decides by itself when its first GPU effect compiles — on the GPU when the compiling thread has an OpenGL 4.3
     * context ({@link ParticleGpuBackend#isSupported()}), else on the CPU — and falls back to the CPU when no
     * {@link ParticleRenderer} steps its GPU effects or the renderer's context lacks compute. Effects compiled before
     * this call switch too (their particles in flight finish on the CPU).
     */
    public void enableGpu() {
        runGpu(true);
    }

    /** Forces every GPU effect onto the CPU (spawns not yet simulated are replayed there). */
    public void disableGpu() {
        runGpu(false);
    }

    private void runGpu(boolean on) {
        gpuDecided = true;
        gpu = on;
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_GPU.invokeExact(handle, on ? 1 : 0));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** True while GPU effects simulate on the GPU. */
    public boolean gpuEnabled() {
        if (gpu) {
            try {
                gpu = (int) ParticleApi.SYSTEM_GPU_ON.invokeExact(handle) != 0;
            } catch (Throwable t) {
                throw ParticleApi.rethrow(t);
            }
        }
        return gpu;
    }

    // ------------------------------------------------------------------------------------------------
    // Effects and emitters
    // ------------------------------------------------------------------------------------------------

    /** Compiles the effect (and its sub-emitter effects) for this system; spawning does it on first use. */
    public void register(ParticleEffect effect) {
        id(effect);
    }

    /** The effect's number in this system, compiled on first use. */
    int id(ParticleEffect effect) {
        Integer known = ids.get(Objects.requireNonNull(effect, "effect"));
        if (known != null) {
            return known;
        }
        int[] targets = targets(effect, null); // what it spawns first
        if (effect.simulation() == ParticleEffect.Simulation.GPU && !gpuDecided) {
            runGpu(ParticleGpuBackend.isSupported());
        }
        byte[] wire = FxWire.encode(effect, FxWire::put);
        int id;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment e = ParticleApi.segment(arena, wire), t = arena.allocateFrom(I32, targets);
            id = ParticleApi.check((int) ParticleApi.SYSTEM_COMPILE.invokeExact(handle, e, (long) wire.length, t,
                    targets.length));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        effects.add(effect);
        ids.put(effect, id);
        return id;
    }

    private int[] targets(ParticleEffect effect, ParticleEffect itself) {
        int[] targets = new int[effect.subEmitters().size()];
        for (int i = 0; i < targets.length; i++) {
            ParticleEffect child = effect.subEmitters().get(i).effect();
            targets[i] = child == itself ? -1 : id(child);
        }
        return targets;
    }

    /**
     * Hot-swaps {@code old} for {@code updated} (an editor changing an effect live): live particles of the old
     * effect keep flying under the new parameters, emitters, FX systems and other effects' sub-emitters that spawned
     * the old one spawn the new one, and nothing restarts. Per-particle values rolled at birth (lifetime, sizes,
     * rotation, tint) keep their rolls. Returns false when {@code old} was never used by this system (then
     * nothing changes; the new effect compiles on first use as usual).
     */
    public boolean replace(ParticleEffect old, ParticleEffect updated) {
        Objects.requireNonNull(updated, "updated");
        Integer id = ids.get(old);
        if (id == null || old == updated) {
            return false;
        }
        int[] targets = targets(updated, old); // the old one's place is the new one's: an effect spawning itself
        if (updated.simulation() == ParticleEffect.Simulation.GPU && !gpuDecided) {
            runGpu(ParticleGpuBackend.isSupported());
        }
        byte[] wire = FxWire.encode(updated, FxWire::put);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment e = ParticleApi.segment(arena, wire), t = arena.allocateFrom(I32, targets);
            ParticleApi.check((int) ParticleApi.SYSTEM_REPLACE.invokeExact(handle, (int) id, e, (long) wire.length, t,
                    targets.length));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        ids.remove(old);
        ids.put(updated, id);
        effects.set(id, updated);
        return true;
    }

    ParticleEffect effect(int id) {
        return effects.get(id);
    }

    /**
     * Where textured effects find their sprites (null = nowhere: they show the missing-texture checker). The renderer
     * does this from {@link ParticleFrame#sprites} when set, so a host using a {@link ParticleTextureArray} never has to.
     */
    public void setSprites(ParticleSpriteLayout layout) {
        if (layout == sprites) {
            return;
        }
        sprites = layout;
        MemorySegment shown = layout == null ? MemorySegment.NULL : layout.handle;
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_SPRITES.invokeExact(handle, shown));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public ParticleEmitter createEmitter(ParticleEffect effect, double x, double y, double z) {
        int id = id(effect);
        try {
            return new ParticleEmitter(this, id,
                    ParticleApi.check((int) ParticleApi.EMITTER_CREATE.invokeExact(handle, id, x, y, z)), x, y, z);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Particles
    // ------------------------------------------------------------------------------------------------

    /** One-shot burst of {@code count} particles at a world position. Returns how many were spawned. */
    public int burst(ParticleEffect effect, double x, double y, double z, int count) {
        int id = id(effect);
        try {
            return ParticleApi.check((int) ParticleApi.SYSTEM_BURST.invokeExact(handle, id, x, y, z, count));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Burst with a launch direction and a colour tint ({@code 0xRRGGBBAA}). */
    public int burst(ParticleEffect effect, double x, double y, double z,
                     float dirX, float dirY, float dirZ, int count, int tint) {
        int id = id(effect);
        try {
            return ParticleApi.check((int) ParticleApi.SYSTEM_BURST_TINTED.invokeExact(handle, id, x, y, z, dirX, dirY, dirZ,
                    count, tint));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Advances emitters and particles by {@code dt} seconds (clamped to {@link #MAX_STEP}). */
    public void update(float dt) {
        Probe probe = beginStep();
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_UPDATE.invokeExact(handle, dt));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        } finally {
            endStep(probe);
        }
    }

    /** Lets the native step, which must run between this and {@link #endStep}, ask this system's collider. */
    Probe beginStep() {
        Probe probe = Probe.CURRENT.get();
        probe.collider = collider;
        return probe;
    }

    void endStep(Probe probe) {
        probe.collider = null;
        if (gpu && !gpuEnabled()) {
            logger.warn("No renderer steps this particle system's GPU effects; they run on the CPU from now on");
        }
        RuntimeException failed = probe.failed;
        if (failed != null) {
            probe.failed = null;
            throw failed;
        }
    }

    /** Kills every particle (emitters stay; no death sub-emitters fire). */
    public void clearParticles() {
        clear(false);
    }

    /** Kills every particle and detaches every emitter. */
    public void clear() {
        clear(true);
    }

    private void clear(boolean emittersToo) {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_CLEAR.invokeExact(handle, emittersToo ? 1 : 0));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // The collider's side of a step
    // ------------------------------------------------------------------------------------------------

    /** Answers the native step's questions for the system this thread is stepping. */
    static final class Probe {
        static final ThreadLocal<Probe> CURRENT = ThreadLocal.withInitial(Probe::new);
        static final MemorySegment FUNCTION = function();

        private ParticleCollider collider;
        private RuntimeException failed;

        private static MemorySegment function() {
            try {
                // Pointers as plain numbers: a segment per call would be garbage every step.
                return Linker.nativeLinker().upcallStub(
                        MethodHandles.lookup().findStatic(Probe.class, "heights",
                                MethodType.methodType(void.class, long.class, long.class, long.class, long.class,
                                        int.class, long.class)),
                        FunctionDescriptor.ofVoid(I64, I64, I64, I64, I32, I64), Arena.global());
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException(e);
            }
        }

        /** {@code mfx_collider}: nothing may be thrown through the native step, so it is kept for its end. */
        private static void heights(long user, long x, long y, long z, int count, long heights) {
            Probe probe = CURRENT.get();
            ParticleCollider collider = probe.failed == null && probe.collider != null ? probe.collider : ParticleCollider.NONE;
            for (long at = 0, end = count * 4L; at < end; at += 4) {
                float h = 0f;
                try {
                    h = collider.solidHeight(MemoryUtil.memGetInt(x + at), MemoryUtil.memGetInt(y + at),
                            MemoryUtil.memGetInt(z + at));
                } catch (RuntimeException e) {
                    probe.failed = e;
                    collider = ParticleCollider.NONE;
                }
                MemoryUtil.memPutFloat(heights + at, h);
            }
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Read access (tools, debug overlays, tests)
    // ------------------------------------------------------------------------------------------------

    /** The address of one 4-byte value of live particle {@code i}; {@code column} is an mfx_particles member. */
    private long at(int column, int i) {
        try {
            ParticleApi.check((int) ParticleApi.SYSTEM_PARTICLES.invokeExact(handle, columns));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        Objects.checkIndex(i, columns.get(I32, 120));
        return columns.get(I64, column) + i * 4L;
    }

    /** World X of live particle {@code i} ({@code 0 <= i < liveCount()}). */
    public double worldX(int i) { return anchorX + px(i); }
    public double worldY(int i) { return anchorY + py(i); }
    public double worldZ(int i) { return anchorZ + pz(i); }
    /** Life fraction 0..1 of live particle {@code i}. */
    public float lifeFraction(int i) { return age(i) * MemoryUtil.memGetFloat(at(INV_LIFE, i)); }
    public ParticleEffect effectOf(int i) { return effects.get(effectId(i)); }

    float px(int i) { return MemoryUtil.memGetFloat(at(POSITION, i)); }
    float py(int i) { return MemoryUtil.memGetFloat(at(POSITION + 8, i)); }
    float pz(int i) { return MemoryUtil.memGetFloat(at(POSITION + 16, i)); }
    float vx(int i) { return MemoryUtil.memGetFloat(at(VELOCITY, i)); }
    float vy(int i) { return MemoryUtil.memGetFloat(at(VELOCITY + 8, i)); }
    float vz(int i) { return MemoryUtil.memGetFloat(at(VELOCITY + 16, i)); }
    float age(int i) { return MemoryUtil.memGetFloat(at(AGE, i)); }
    float rot(int i) { return MemoryUtil.memGetFloat(at(ROTATION, i)); }
    float size0(int i) { return MemoryUtil.memGetFloat(at(SIZE, i)); }
    float size1(int i) { return MemoryUtil.memGetFloat(at(SIZE + 8, i)); }
    int tint(int i) { return MemoryUtil.memGetInt(at(TINT, i)); }
    int effectId(int i) { return MemoryUtil.memGetInt(at(EFFECT, i)); }
    /** Test seams: a particle at a given age or angle. */
    void setAge(int i, float seconds) { MemoryUtil.memPutFloat(at(AGE, i), seconds); }
    void setRot(int i, float radians) { MemoryUtil.memPutFloat(at(ROTATION, i), radians); }

    /** Value of custom attribute component {@code name} ("heat", "swirl.x") of live particle {@code i}. */
    public float customAttribute(int i, String name) {
        at(AGE, i);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment n = arena.allocateFrom(name);
            MemorySegment column = (MemorySegment) ParticleApi.SYSTEM_ATTRIBUTE.invokeExact(handle, n);
            if (column.address() == 0) {
                throw new IllegalArgumentException("no custom attribute '" + name + "'");
            }
            return MemoryUtil.memGetFloat(column.address() + i * 4L);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** One compiled stage of an effect: its instructions as text (equal programs have equal text). */
    record Program(String text, int laneInstructions, int laneRegisters) {
    }

    /** The compiled {@code PARTICLE_SPAWN} (0), {@code PARTICLE_UPDATE} (1) or {@code EMITTER_UPDATE} (2) stage. */
    Program program(ParticleEffect effect, int stage) {
        int id = id(effect);
        int[] counts = new int[2];
        String text = ParticleApi.text(ParticleApi.take(arena -> {
            MemorySegment n = arena.allocate(I32, 2);
            MemorySegment made = (MemorySegment) ParticleApi.SYSTEM_PROGRAM.invokeExact(handle, id, stage, n, n.asSlice(4));
            counts[0] = n.get(I32, 0);
            counts[1] = n.get(I32, 4);
            return made;
        }));
        return new Program(text, counts[0], counts[1]);
    }

    /** The GLSL of one kernel of {@code effect}'s GPU pool, or with a null effect of the sort all pools share. */
    String kernel(ParticleEffect effect, String kernel) {
        int id = effect == null ? -1 : id(effect);
        return ParticleApi.text(ParticleApi.take(arena -> {
            MemorySegment name = arena.allocateFrom(kernel);
            return (MemorySegment) ParticleApi.SYSTEM_KERNEL.invokeExact(handle, id, name);
        }));
    }
}
