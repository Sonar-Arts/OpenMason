package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.abi.ParticlesAbi.mfx_particles;
import com.openmason.engine.abi.ParticlesAbi.mfx_system_info;
import org.lwjgl.system.MemoryUtil;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Objects;

/**
 * GL-free particle simulation over one fixed-budget pool: the binding of the native {@code mfx_system}
 * ({@code mason/particles.h}, OpenMason #200), which has the particles and everything that happens to them.
 *
 * <h2>Rationing</h2>
 * When spawns compete for the budget: an effect's {@code priority} caps how much of the budget it may fill
 * (ambient weather can never take the last 40%), {@code maxLive} caps one effect, and {@code lodDistance} thins
 * spawning far from the {@link #setViewer viewer}.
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
    private static final Logger logger = LoggerFactory.getLogger(ParticleSystem.class);

    /** Lives as long as anything that points into this system. */
    final Arena arena = Arena.ofAuto();
    final MemorySegment handle;
    private final int capacity;
    private final MemorySegment info = mfx_system_info.allocate(arena);
    private final MemorySegment columns = mfx_particles.allocate(arena);
    private ParticleCollider collider = ParticleCollider.NONE;
    private ParticleTextureArray sprites;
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
        handle = ParticleApi.owned(ParticlesAbi.mfx_system_create(capacity, seed), arena,
                ParticlesAbi::mfx_system_destroy);
    }

    // ------------------------------------------------------------------------------------------------
    // Configuration and stats
    // ------------------------------------------------------------------------------------------------

    private MemorySegment info() {
        ParticleApi.check(ParticlesAbi.mfx_system_get(handle, info));
        return info;
    }

    /** The budget: most particles this system will ever hold. */
    public int capacity() { return capacity; }
    /** Slots currently allocated (≤ capacity; grows with peak load). */
    public int allocatedSlots() { return mfx_system_info.get_slots(info()); }
    public int liveCount() { return mfx_system_info.get_live(info()); }
    public int emitterCount() { return mfx_system_info.get_emitters(info()); }
    /** Particles ever spawned. */
    public long spawnedTotal() { return mfx_system_info.get_spawned(info()); }
    /** Spawns refused by the budget (system capacity, priority share or an effect's maxLive). */
    public long droppedTotal() { return mfx_system_info.get_dropped(info()); }
    /** Spawns skipped by distance thinning (their {@code lodDistance}). */
    public long lodSkippedTotal() { return mfx_system_info.get_lod_skipped(info()); }
    /** Sub-emitter events that did not fit the per-step queue. */
    public long eventsDroppedTotal() { return mfx_system_info.get_events_dropped(info()); }
    /** Bytes held by particle state (diagnostics). */
    public long memoryBytes() { return mfx_system_info.get_memory_bytes(info()); }
    /** Owned GPU particles that may still be alive (an upper bound; 0 without GPU). Diagnostics. */
    public int gpuHeldParticles() { return mfx_system_info.get_gpu_held(info()); }
    /** GPU spawn requests dropped because a frame's request table was full. */
    public long gpuRequestsDroppedTotal() { return mfx_system_info.get_gpu_requests_dropped(info()); }

    /** Live particles of {@code effect} in this system. */
    public int liveCount(ParticleEffect effect) {
        return ParticlesAbi.mfx_system_effect_live(handle, id(effect));
    }

    public double anchorX() { return anchorX; }
    public double anchorY() { return anchorY; }
    public double anchorZ() { return anchorZ; }

    /** Moves the precision anchor; live particles keep their world positions. O(live). */
    public void setAnchor(double x, double y, double z) {
        anchorX = x;
        anchorY = y;
        anchorZ = z;
        ParticleApi.check(ParticlesAbi.mfx_system_anchor(handle, x, y, z));
    }

    /** Where distance thinning (their {@code lodDistance}) is measured from — usually the camera. */
    public void setViewer(double x, double y, double z) {
        ParticleApi.check(ParticlesAbi.mfx_system_viewer(handle, x, y, z));
    }

    /** Turns distance thinning off. */
    public void clearViewer() {
        ParticleApi.check(ParticlesAbi.mfx_system_no_viewer(handle));
    }

    /** Wind acceleration (blocks/s²) applied to each effect scaled by its {@code windInfluence}. */
    public void setWind(float x, float y, float z) {
        ParticleApi.check(ParticlesAbi.mfx_system_wind(handle, x, y, z));
    }

    public void setCollider(ParticleCollider collider) {
        this.collider = collider == null ? ParticleCollider.NONE : collider;
        MemorySegment function = this.collider == ParticleCollider.NONE ? MemorySegment.NULL : Probe.FUNCTION;
        ParticleApi.check(ParticlesAbi.mfx_system_collider(handle, function, MemorySegment.NULL));
    }

    /** Reseeds the spawn randomness (deterministic replays and tests). */
    public void setSeed(long seed) {
        ParticleApi.check(ParticlesAbi.mfx_system_seed(handle, seed));
    }

    // ------------------------------------------------------------------------------------------------
    // The GPU
    // ------------------------------------------------------------------------------------------------

    /**
     * Forces effects made for the GPU onto the GPU (OM #100). Not needed normally: a system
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
        ParticleApi.check(ParticlesAbi.mfx_system_gpu(handle, on ? 1 : 0));
    }

    /** True while GPU effects simulate on the GPU. */
    public boolean gpuEnabled() {
        if (gpu) {
            gpu = ParticlesAbi.mfx_system_gpu_on(handle) != 0;
        }
        return gpu;
    }

    // ------------------------------------------------------------------------------------------------
    // Effects and emitters
    // ------------------------------------------------------------------------------------------------

    /** Compiles everything {@code fx} spawns for this system; spawning and playing do it on first use. */
    public void register(FxSystem fx) {
        first(fx);
    }

    /** The number of its first effect in this system; the others follow. Compiled on first use. */
    private int first(FxSystem fx) {
        decideGpu(fx);
        return ParticleApi.check(ParticlesAbi.mfx_system_compile_document(handle, fx.handle));
    }

    int id(ParticleEffect effect) {
        return first(effect.fx) + effect.index;
    }

    /** Before the first system with GPU effects is compiled. */
    void decideGpu(FxSystem fx) {
        if (fx.gpu && !gpuDecided) {
            runGpu(ParticleGpuBackend.isSupported());
        }
    }

    /**
     * Where textured effects find their sprites (null = nowhere: they show the missing-texture checker). The renderer
     * does this from {@link ParticleFrame#sprites} when set, so a host using a {@link ParticleTextureArray} never has to.
     */
    public void setSprites(ParticleTextureArray array) {
        if (array == sprites) {
            return;
        }
        sprites = array;
        MemorySegment shown = array == null ? MemorySegment.NULL : array.sprites;
        ParticleApi.check(ParticlesAbi.mfx_system_sprites(handle, shown));
    }

    public ParticleEmitter createEmitter(ParticleEffect effect, double x, double y, double z) {
        int id = id(effect);
        return new ParticleEmitter(this,
                ParticleApi.check(ParticlesAbi.mfx_emitter_create(handle, id, x, y, z)), x, y, z);
    }

    // ------------------------------------------------------------------------------------------------
    // Particles
    // ------------------------------------------------------------------------------------------------

    /** One-shot burst of {@code count} particles at a world position. Returns how many were spawned. */
    public int burst(ParticleEffect effect, double x, double y, double z, int count) {
        int id = id(effect);
        return ParticleApi.check(ParticlesAbi.mfx_system_burst(handle, id, x, y, z, count));
    }

    /** Burst with a launch direction and a colour tint ({@code 0xRRGGBBAA}). */
    public int burst(ParticleEffect effect, double x, double y, double z,
                     float dirX, float dirY, float dirZ, int count, int tint) {
        int id = id(effect);
        return ParticleApi.check(ParticlesAbi.mfx_system_burst_tinted(handle, id, x, y, z, dirX, dirY, dirZ,
                count, tint));
    }

    /** Advances emitters and particles by {@code dt} seconds (clamped to {@link #MAX_STEP}). */
    public void update(float dt) {
        Probe probe = beginStep();
        try {
            ParticleApi.check(ParticlesAbi.mfx_system_update(handle, dt));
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
        ParticleApi.check(ParticlesAbi.mfx_system_clear(handle, emittersToo ? 1 : 0));
    }

    // ------------------------------------------------------------------------------------------------
    // The collider's side of a step
    // ------------------------------------------------------------------------------------------------

    /** Answers the native step's questions for the system this thread is stepping. */
    static final class Probe {
        static final ThreadLocal<Probe> CURRENT = ThreadLocal.withInitial(Probe::new);
        static final MemorySegment FUNCTION = ParticlesAbi.mfx_collider.pointer(Probe::heights, Arena.global());

        private ParticleCollider collider;
        private RuntimeException failed;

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

    /** The address of a column of the live particles, whose number is checked against {@code i}. */
    private long at(int column, int i) {
        ParticleApi.check(ParticlesAbi.mfx_system_particles(handle, columns));
        Objects.checkIndex(i, mfx_particles.get_live(columns));
        return mfx_particles.get_position(columns, column).address() + i * 4L;
    }

    /** World X of live particle {@code i} ({@code 0 <= i < liveCount()}). */
    public double worldX(int i) { return anchorX + MemoryUtil.memGetFloat(at(0, i)); }
    public double worldY(int i) { return anchorY + MemoryUtil.memGetFloat(at(1, i)); }
    public double worldZ(int i) { return anchorZ + MemoryUtil.memGetFloat(at(2, i)); }
}
