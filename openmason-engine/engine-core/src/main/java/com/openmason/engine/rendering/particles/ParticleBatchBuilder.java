package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.ParticleApi;
import org.lwjgl.system.MemoryUtil;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;
import java.util.Objects;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I64;

/**
 * GL-free stage between the simulation and the GPU ({@code mfx_batch}): frustum/distance culls the live particles,
 * orders them back to front (not when every visible one is purely additive), optionally partitions them at a split
 * plane, and packs the survivors into {@link ParticleVertexFormat} records. Culled particles are never sorted, packed or
 * uploaded. Building a batch allocates nothing after the largest system seen. Single-threaded.
 */
public final class ParticleBatchBuilder {

    private final MemorySegment handle;
    private final MemorySegment frame = Arena.ofAuto().allocate(ParticleFrame.BYTES, 8);
    /** mfx_batch_info */
    private final MemorySegment info = Arena.ofAuto().allocate(32, 8);
    /** A renderer's own batch goes with the renderer. */
    private final Object owner;

    public ParticleBatchBuilder() {
        ParticleApi.require();
        owner = null;
        try {
            handle = ParticleApi.owned((MemorySegment) ParticleApi.BATCH_CREATE.invokeExact(), Arena.ofAuto(),
                    ParticleApi.BATCH_DESTROY);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    ParticleBatchBuilder(MemorySegment handle, ParticleRenderer owner) {
        this.handle = handle;
        this.owner = owner;
    }

    /**
     * Culls, sorts and (if the frame asks) splits {@code system}'s live particles for {@code frame}. Returns
     * how many records {@link #pack} will write. The system must not change between this call and {@code pack}.
     */
    public int prepare(ParticleSystem system, ParticleFrame frame) {
        if (owner != null) {
            throw new IllegalStateException("this batch is a renderer's");
        }
        if (frame.sprites != null) {
            system.setSprites(frame.sprites.layout()); // no-op unless the host swapped arrays
        }
        frame.write(this.frame);
        try {
            return ParticleApi.check((int) ParticleApi.BATCH_PREPARE.invokeExact(handle, system.handle, this.frame));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Writes the prepared records ({@code count × 32} bytes) starting at {@code address}. */
    public void pack(long address) {
        try {
            ParticleApi.check((int) ParticleApi.BATCH_PACK.invokeExact(handle, address));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** {@link #pack(long)} into a direct buffer from its position (which is not moved). */
    public void pack(ByteBuffer direct) {
        if (!direct.isDirect()) {
            throw new IllegalArgumentException("buffer must be direct");
        }
        if (direct.remaining() < (long) count() * ParticleVertexFormat.STRIDE) {
            throw new IllegalArgumentException("buffer too small: " + direct.remaining() + " < "
                    + (long) count() * ParticleVertexFormat.STRIDE);
        }
        pack(MemoryUtil.memAddress(direct));
    }

    private MemorySegment info() {
        try {
            ParticleApi.check((int) ParticleApi.BATCH_GET.invokeExact(handle, info));
            return info;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Records the last {@link #prepare} produced. */
    public int count() {
        return info().get(I32, 8);
    }

    /** Leading records on the far side of the split plane (0 when the frame did not split). */
    public int behindCount() {
        return info().get(I32, 12);
    }

    /** Whether the last {@link #prepare} had to sort (some visible particle is not purely additive). */
    public boolean sortedLastBuild() {
        return info().get(I32, 16) != 0;
    }

    /** Pool slot of the {@code k}-th record (draw order) of the last {@link #prepare}. */
    public int visibleSlot(int k) {
        Objects.checkIndex(k, count());
        return MemoryUtil.memGetInt(info.get(I64, 24) + k * 4L);
    }

    /** Scratch bytes held (diagnostics). */
    public long scratchBytes() {
        return info().get(I64, 0);
    }
}
