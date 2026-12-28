package com.openmason.engine.rendering.particles;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.particles.wire.ParticleApi;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I64;

/**
 * Draws a {@link ParticleSystem} ({@code mfx_renderer}): one upload per frame and <b>one instanced draw call</b> for
 * every mix of effects, blend styles (additive and alpha, via premultiplied alpha), orientations and sprites — or two
 * draws when the frame splits particles around a surface such as water.
 *
 * <h2>Frame protocol</h2>
 * <pre>{@code
 * renderer.render(system, frame);            // prepare + drawAll, the common case
 * // or, with frame.splitAtHeight(seaLevel):
 * renderer.prepare(system, frame);           // cull, sort, split, upload once
 * renderer.drawBehind();  drawWater();  renderer.drawFront();
 * }</pre>
 *
 * <h2>GPU resources</h2>
 * One instance buffer of {@value #SEGMENTS} fenced ring segments, <b>sized to the visible particle count</b>, not the
 * budget: it starts at {@value #MIN_SEGMENT_INSTANCES} records per segment, doubles when a frame needs more and halves
 * back after {@value #SHRINK_WINDOW_FRAMES} frames of using under a quarter. It and the GPU effects' pools are charged to
 * {@link GpuMemoryTracker.Category#PARTICLES} and released by {@link #close()}. Nothing is allocated on the Java heap
 * per frame.
 *
 * <h2>GL state</h2>
 * Each draw is depth-tested without depth writes, culling off, blend {@code (ONE, ONE_MINUS_SRC_ALPHA)}, the
 * sprite array ({@link ParticleFrame#sprites}) on texture unit {@value #SPRITE_UNIT} with no sampler object,
 * and scene depth (soft particles) on unit {@value #DEPTH_UNIT}.
 * Everything it changes is restored afterwards unless {@link #setRestoreState(boolean) setRestoreState(false)}.
 * The host's depth function is used as-is. Requires GL 3.3; render-thread only.
 */
public final class ParticleRenderer implements AutoCloseable {

    public static final String VERTEX_SHADER = "/shaders/particles/particle.vert";
    public static final String FRAGMENT_SHADER = "/shaders/particles/particle.frag";
    public static final int SEGMENTS = 3;
    public static final int SPRITE_UNIT = 0;
    public static final int DEPTH_UNIT = 1;
    /** Smallest ring segment, in instances. */
    public static final int MIN_SEGMENT_INSTANCES = 1024;
    /** Frames of low use before the ring shrinks. */
    public static final int SHRINK_WINDOW_FRAMES = 600;

    private static final int ALL = 0, BEHIND = 1, FRONT = 2;
    // mfx_renderer_info
    private static final int UPLOADED = 0, FENCE_WAITS = 8, RING_BYTES = 16, GPU_BYTES = 24, SEGMENT = 32, REALLOCATIONS = 36,
            DRAWN = 40, DRAW_CALLS = 44, GPU = 60;

    private final Arena arena = Arena.ofShared();
    private final MemorySegment nativeFrame = arena.allocate(ParticleFrame.BYTES, 8);
    private final MemorySegment info = arena.allocate(72, 8);
    private final MemorySegment handle;
    private final ShaderProgram shader;
    private final ParticleBatchBuilder builder;
    private ParticleGpuBackend gpu;
    /** The native renderer looks into the last prepared system. */
    private ParticleSystem system;
    private ParticleFrame frame;
    private long trackedBytes;
    private boolean closed;

    public ParticleRenderer() {
        this(ParticleShaderExtension.NONE);
    }

    /**
     * A renderer with host GLSL hooks: {@code particleLight} (non-emissive lighting) and/or {@code particleColor}
     * (final colour of every particle, e.g. weather fog); see {@link ParticleShaderExtension}.
     */
    public ParticleRenderer(ParticleShaderExtension extension) {
        String vertex = extension.source(ShaderResourceLoader.load(VERTEX_SHADER, ParticleRenderer.class::getResourceAsStream));
        String fragment = ShaderResourceLoader.load(FRAGMENT_SHADER, ParticleRenderer.class::getResourceAsStream);
        CendaRender.requireGl();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment v = once.allocateFrom(vertex), f = once.allocateFrom(fragment);
            handle = ParticleApi.made((MemorySegment) ParticleApi.RENDERER_CREATE.invokeExact(v, f));
            shader = ShaderProgram.adopt((int) ParticleApi.RENDERER_PROGRAM.invokeExact(handle));
            builder = new ParticleBatchBuilder((MemorySegment) ParticleApi.RENDERER_BATCH.invokeExact(handle), this);
        } catch (Throwable t) {
            arena.close();
            throw ParticleApi.rethrow(t);
        }
    }

    /** Whether draws restore the GL state they touched (default true). */
    public void setRestoreState(boolean restore) {
        try {
            ParticleApi.check((int) ParticleApi.RENDERER_RESTORES.invokeExact(open(), restore ? 1 : 0));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Prepares and draws everything: {@link #prepare} then {@link #drawAll()}. Returns particles drawn. */
    public int render(ParticleSystem system, ParticleFrame frame) {
        prepare(system, frame);
        return drawAll();
    }

    /**
     * Culls, sorts, splits (if {@code frame.split}) and uploads {@code system} for {@code frame}, and steps its GPU
     * effects; the draw calls that follow use this upload. Returns the number of particles prepared (CPU ones).
     */
    public int prepare(ParticleSystem system, ParticleFrame frame) {
        this.frame = frame;
        if (frame.sprites != null) {
            system.setSprites(frame.sprites.layout()); // no-op unless the host swapped arrays
        }
        frame.write(nativeFrame);
        try {
            return ParticleApi.check((int) ParticleApi.RENDERER_PREPARE.invokeExact(open(), system.handle, nativeFrame));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        } finally {
            this.system = system;
            track(gpuBytes() + info.get(I64, GPU_BYTES));
        }
    }

    /** Draws every prepared particle. */
    public int drawAll() {
        return draw(ALL);
    }

    /** Draws the prepared particles across the split plane from the camera (all of them without a split). */
    public int drawBehind() {
        return draw(BEHIND);
    }

    /** Draws the prepared particles on the camera's side of the split plane (none without a split). */
    public int drawFront() {
        return draw(FRONT);
    }

    private int draw(int part) {
        try {
            int depth = frame == null ? 0 : frame.depthTexture;
            if (ParticleApi.check((int) ParticleApi.RENDERER_BEGIN.invokeExact(open(), part, depth)) == 0) {
                return 0;
            }
            try {
                if (frame.uniforms != null) {
                    frame.uniforms.accept(shader);
                }
            } catch (Throwable failed) {
                int drawn = (int) ParticleApi.RENDERER_END.invokeExact(handle); // puts the GL state back
                throw failed;
            }
            return ParticleApi.check((int) ParticleApi.RENDERER_END.invokeExact(handle));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /**
     * The GPU backend simulating the prepared system's {@link ParticleEffect.Simulation#GPU} effects (OM #100), created on
     * the first {@link #prepare} of a GPU-enabled system; null otherwise. Host collision data
     * ({@link ParticleGpuBackend#setHeightField}) goes here.
     */
    public ParticleGpuBackend gpu() {
        if (closed || info().get(I32, GPU) == 0) {
            return null;
        }
        if (gpu == null || gpu.system() != system) {
            gpu = new ParticleGpuBackend(this, system);
        }
        return gpu;
    }

    // ---- stats ----

    MemorySegment info() {
        try {
            ParticleApi.check((int) ParticleApi.RENDERER_GET.invokeExact(open(), info));
            return info;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Particles drawn since the last {@link #prepare} (all draw calls). */
    public int lastDrawn() { return info().get(I32, DRAWN); }
    /** Draw calls issued since the last {@link #prepare}. */
    public int lastDrawCalls() { return info().get(I32, DRAW_CALLS); }
    /** Bytes written into the instance buffer since creation. */
    public long uploadedBytesTotal() { return info().get(I64, UPLOADED); }
    /** Frames that had to block on a ring-segment fence (GPU more than two frames behind). */
    public long fenceWaits() { return info().get(I64, FENCE_WAITS); }
    /** GPU bytes held by the instance ring. */
    public long gpuBytes() { return closed ? 0 : info().get(I64, RING_BYTES); }
    /** Instances one ring segment holds. */
    public int segmentInstances() { return info().get(I32, SEGMENT); }
    /** Times the ring was (re)allocated (growth or shrink). */
    public int reallocations() { return info().get(I32, REALLOCATIONS); }
    /** The batch of the last frame (debug views). */
    public ParticleBatchBuilder builder() { return builder; }

    MemorySegment open() {
        if (closed) {
            throw new IllegalStateException("particle renderer is closed");
        }
        return handle;
    }

    private void track(long bytes) {
        long delta = bytes - trackedBytes;
        if (delta > 0) {
            GpuMemoryTracker.getInstance().track(GpuMemoryTracker.Category.PARTICLES, delta);
        } else if (delta < 0) {
            GpuMemoryTracker.getInstance().untrack(GpuMemoryTracker.Category.PARTICLES, -delta);
        }
        trackedBytes = bytes;
    }

    @Override
    public void close() {
        if (closed) {
            return;
        }
        closed = true;
        try {
            ParticleApi.RENDERER_DESTROY.invokeExact(handle);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        } finally {
            track(0);
            system = null;
            gpu = null;
            arena.close();
        }
    }
}
