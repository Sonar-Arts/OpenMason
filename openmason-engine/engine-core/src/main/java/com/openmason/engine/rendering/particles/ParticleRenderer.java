package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.abi.ParticlesAbi.mfx_frame;
import com.openmason.engine.abi.ParticlesAbi.mfx_renderer_info;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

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

    private final Arena arena = Arena.ofShared();
    private final MemorySegment nativeFrame = mfx_frame.allocate(arena);
    private final MemorySegment info = mfx_renderer_info.allocate(arena);
    private final MemorySegment handle;
    private final ShaderProgram shader;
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
            handle = ParticleApi.made(ParticlesAbi.mfx_renderer_create(v, f));
            shader = ShaderProgram.adopt(ParticlesAbi.mfx_renderer_program(handle));
        } catch (Throwable t) {
            arena.close();
            throw NativeApi.rethrow(t);
        }
    }

    /** Whether draws restore the GL state they touched (default true). */
    public void setRestoreState(boolean restore) {
        ParticleApi.check(ParticlesAbi.mfx_renderer_restores(open(), restore ? 1 : 0));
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
            system.setSprites(frame.sprites); // no-op unless the host swapped arrays
        }
        frame.write(nativeFrame);
        try {
            return ParticleApi.check(ParticlesAbi.mfx_renderer_prepare(open(), system.handle, nativeFrame));
        } finally {
            this.system = system;
            track(gpuBytes() + mfx_renderer_info.get_gpu_bytes(info));
        }
    }

    /** Draws every prepared particle. */
    public int drawAll() {
        return draw(ParticlesAbi.MFX_DRAW_ALL);
    }

    /** Draws the prepared particles across the split plane from the camera (all of them without a split). */
    public int drawBehind() {
        return draw(ParticlesAbi.MFX_DRAW_BEHIND);
    }

    /** Draws the prepared particles on the camera's side of the split plane (none without a split). */
    public int drawFront() {
        return draw(ParticlesAbi.MFX_DRAW_FRONT);
    }

    private int draw(int part) {
        int depth = frame == null ? 0 : frame.depthTexture;
        if (ParticleApi.check(ParticlesAbi.mfx_renderer_begin(open(), part, depth)) == 0) {
            return 0;
        }
        try {
            if (frame.uniforms != null) {
                frame.uniforms.accept(shader);
            }
        } catch (Throwable failed) {
            int drawn = ParticlesAbi.mfx_renderer_end(handle); // puts the GL state back
            throw failed;
        }
        return ParticleApi.check(ParticlesAbi.mfx_renderer_end(handle));
    }

    /**
     * The GPU backend simulating the prepared system's GPU effects (OM #100), created on
     * the first {@link #prepare} of a GPU-enabled system; null otherwise. Host collision data
     * ({@link ParticleGpuBackend#setHeightField}) goes here.
     */
    public ParticleGpuBackend gpu() {
        if (closed || mfx_renderer_info.get_gpu(info()) == 0) {
            return null;
        }
        if (gpu == null || gpu.system() != system) {
            gpu = new ParticleGpuBackend(this, system);
        }
        return gpu;
    }

    // ---- stats ----

    MemorySegment info() {
        ParticleApi.check(ParticlesAbi.mfx_renderer_get(open(), info));
        return info;
    }

    /** Particles drawn since the last {@link #prepare} (all draw calls). */
    public int lastDrawn() { return mfx_renderer_info.get_drawn(info()); }
    /** Draw calls issued since the last {@link #prepare}. */
    public int lastDrawCalls() { return mfx_renderer_info.get_draw_calls(info()); }
    /** Bytes written into the instance buffer since creation. */
    public long uploadedBytesTotal() { return mfx_renderer_info.get_uploaded_bytes(info()); }
    /** Frames that had to block on a ring-segment fence (GPU more than two frames behind). */
    public long fenceWaits() { return mfx_renderer_info.get_fence_waits(info()); }
    /** GPU bytes held by the instance ring. */
    public long gpuBytes() { return closed ? 0 : mfx_renderer_info.get_ring_bytes(info()); }
    /** Instances one ring segment holds. */
    public int segmentInstances() { return mfx_renderer_info.get_segment_instances(info()); }
    /** Times the ring was (re)allocated (growth or shrink). */
    public int reallocations() { return mfx_renderer_info.get_reallocations(info()); }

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
            ParticlesAbi.mfx_renderer_destroy(handle);
        } finally {
            track(0);
            system = null;
            gpu = null;
            arena.close();
        }
    }
}
