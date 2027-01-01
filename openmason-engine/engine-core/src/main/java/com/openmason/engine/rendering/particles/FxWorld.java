package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.abi.ParticlesAbi.mfx_light;
import com.openmason.engine.abi.ParticlesAbi.mfx_output;
import com.openmason.engine.abi.ParticlesAbi.mfx_world_info;
import org.lwjgl.system.MemoryUtil;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;


/**
 * Runs {@link FxSystem}s on one {@link ParticleSystem}: a pool of {@link FxInstance}s, their timelines, parameter
 * bindings, event routing, lights and sounds, all in the native {@code mfx_world}. All instances share the system's
 * particle pool, budget and (in the renderer) its single draw call; per-emitter budgets stay on the effects
 * ({@code maxLive}, {@code priority}, {@code lodDistance}).
 *
 * <pre>{@code
 * FxWorld fx = new FxWorld(particles);
 * fx.setHost(myHost);                                  // forwarded events + sounds
 * FxInstance fire = fx.play(campfire, x, y, z).setParam("intensity", 0.7f);
 * ...
 * fx.update(dt);                                       // instead of particles.update(dt)
 * fx.forEachLight(lights::add);
 * ...
 * fire.stop(1.5f); fire.release();
 * }</pre>
 *
 * <h2>Frame order</h2>
 * {@link #update} (1) starts the cycles due at the frame's start (bursts, {@code PLAY}/{@code EMITTER_START} cues),
 * (2) steps the particle system (which also runs its plain emitters) and handles the events that step produced and
 * the custom events raised since the last frame, (3) emits continuously over the frame, then retires finished
 * instances. The {@link FxHost} hears of each part when it is over. A single-emitter system therefore gives exactly the
 * particles a plain {@link ParticleEmitter} or {@link ParticleSystem#burst} followed by updates does.
 *
 * <p>Zero heap allocation per frame once warm, like the particle system itself. One FxWorld per particle system;
 * simulation thread only.
 */
public final class FxWorld implements AutoCloseable {

    /** Default instance budget. */
    public static final int DEFAULT_MAX_INSTANCES = 4096;
    /** Largest instance budget. */
    public static final int MAX_INSTANCES = 1 << 22;
    /** Events handled per frame; more are dropped and counted. */
    public static final int EVENT_CAPACITY = 4096;

    private static final int CUE = ParticlesAbi.MFX_CUE, EVENT = ParticlesAbi.MFX_EVENT;
    private static final long OUTPUT_BYTES = mfx_output.BYTES, LIGHT_BYTES = mfx_light.BYTES;

    private final ParticleSystem system;
    final MemorySegment handle;
    private final MemorySegment info = mfx_world_info.allocate(Arena.ofAuto());
    private final MemorySegment lights = Arena.ofAuto().allocate(ValueLayout.ADDRESS);
    private FxHost host = FxHost.NONE;
    /** By slot, made when the native pool makes one. */
    private final List<FxInstance> instances = new ArrayList<>();
    private boolean closed;

    public FxWorld(ParticleSystem system) {
        this(system, DEFAULT_MAX_INSTANCES);
    }

    public FxWorld(ParticleSystem system, int maxInstances) {
        this.system = Objects.requireNonNull(system, "system");
        // It lives inside the particle system: whoever calls it keeps that alive.
        handle = ParticleApi.made(ParticlesAbi.mfx_world_create(system.handle, maxInstances))
                .reinterpret(Long.MAX_VALUE, system.arena, null);
    }

    public ParticleSystem system() { return system; }

    public void setHost(FxHost host) {
        this.host = host == null ? FxHost.NONE : host;
    }

    private MemorySegment info() {
        ParticleApi.check(ParticlesAbi.mfx_world_get(open(), info));
        return info;
    }

    /** Instances in use (playing, finished-but-retained, or released and finishing). */
    public int instanceCount() { return closed ? 0 : mfx_world_info.get_instances(info()); }
    /** Pooled instances ever created (grows with peak concurrency, never shrinks). */
    int pooledInstances() { return mfx_world_info.get_pooled(info()); }
    /** Events dropped because a frame queued more than {@value #EVENT_CAPACITY}. */
    public long eventsDroppedTotal() { return mfx_world_info.get_events_dropped(info()); }
    /** Events handled since creation. */
    public long eventsHandledTotal() { return mfx_world_info.get_events_handled(info()); }
    /** {@link #play} calls refused by the instance budget. */
    public long playsRefusedTotal() { return mfx_world_info.get_plays_refused(info()); }

    /** Compiles {@code fx} for this world ahead of its first play (keeps the first play allocation-free). */
    public void register(FxSystem fx) {
        id(fx);
    }

    /** Its number in this world; compiled when it has none yet. */
    private int id(FxSystem fx) {
        system.decideGpu(fx);
        return ParticleApi.check(ParticlesAbi.mfx_world_compile_document(open(), fx.handle));
    }

    /**
     * Starts {@code fx} at world {@code (x, y, z)} and returns its retained handle (set parameters before the next
     * {@link #update}; nothing spawns until then). Null when the instance budget is full.
     */
    public FxInstance play(FxSystem fx, double x, double y, double z) {
        int id = id(fx);
        int slot = ParticlesAbi.mfx_world_play(open(), id, x, y, z);
        if (slot == ParticlesAbi.MFX_ERR_FULL) {
            return null;
        }
        ParticleApi.check(slot);
        while (instances.size() <= slot) {
            instances.add(new FxInstance(this, instances.size()));
        }
        FxInstance inst = instances.get(slot);
        inst.fx = fx;
        return inst;
    }

    /** Fire and forget: play, then release (it returns to the pool when finished). False when refused. */
    public boolean fire(FxSystem fx, double x, double y, double z) {
        FxInstance inst = play(fx, x, y, z);
        if (inst == null) {
            return false;
        }
        inst.release();
        return true;
    }

    /** Stops every instance (see {@link FxInstance#stop}). */
    public void stopAll(float fadeSeconds) {
        ParticleApi.check(ParticlesAbi.mfx_world_stop_all(open(), fadeSeconds));
    }

    /** Advances every instance and the particle system by {@code dt} seconds (clamped like the system's step). */
    public void update(float dt) {
        open();
        for (int phase = ParticlesAbi.MFX_PHASE_START; phase <= ParticlesAbi.MFX_PHASE_RETIRE; phase++) {
            ParticleSystem.Probe probe = system.beginStep();
            int outputs;
            try {
                outputs = ParticleApi.check(ParticlesAbi.mfx_world_phase(handle, phase, dt));
            } finally {
                system.endStep(probe);
            }
            if (outputs > 0 && !closed) {
                tell(outputs);
                if (closed) {
                    return; // the host closed it
                }
            }
        }
    }

    private void tell(int outputs) {
        long at = ParticlesAbi.mfx_world_outputs(handle).address();
        for (int i = 0; i < outputs && !closed; i++, at += OUTPUT_BYTES) {
            double x = MemoryUtil.memGetDouble(at + mfx_output.x), y = MemoryUtil.memGetDouble(at + mfx_output.y),
                    z = MemoryUtil.memGetDouble(at + mfx_output.z);
            FxInstance inst = instances.get(MemoryUtil.memGetInt(at + mfx_output.slot));
            int kind = MemoryUtil.memGetInt(at + mfx_output.kind), index = MemoryUtil.memGetInt(at + mfx_output.index);
            float volume = MemoryUtil.memGetFloat(at + mfx_output.volume);
            if (kind == CUE) {
                host.sound(inst, inst.fx.cueSound(index), x, y, z, volume);
            } else if (kind == EVENT) {
                host.event(inst, inst.fx.handlerForward(index), x, y, z);
            } else {
                host.sound(inst, inst.fx.handlerSound(index), x, y, z, volume);
            }
        }
    }

    /** Hands every lit instance's light to {@code sink} (skips lights at zero intensity). Allocation-free. */
    public void forEachLight(FxLightSink sink) {
        int n = ParticleApi.check(ParticlesAbi.mfx_world_lights(open(), lights));
        long at = lights.get(ValueLayout.JAVA_LONG, 0); // the address: as a segment it would be an object
        for (int i = 0; i < n; i++, at += LIGHT_BYTES) {
            sink.light(instances.get(MemoryUtil.memGetInt(at + mfx_light.slot)), MemoryUtil.memGetDouble(at + mfx_light.x),
                    MemoryUtil.memGetDouble(at + mfx_light.y), MemoryUtil.memGetDouble(at + mfx_light.z),
                    MemoryUtil.memGetFloat(at + mfx_light.r), MemoryUtil.memGetFloat(at + mfx_light.g),
                    MemoryUtil.memGetFloat(at + mfx_light.b), MemoryUtil.memGetFloat(at + mfx_light.intensity),
                    MemoryUtil.memGetFloat(at + mfx_light.radius));
        }
    }

    MemorySegment open() {
        if (closed) {
            throw new IllegalStateException("FX world is closed");
        }
        return handle;
    }

    boolean isClosed() {
        return closed;
    }

    /** Detaches from the particle system (its particles keep living, untracked). */
    @Override
    public void close() {
        if (closed) {
            return;
        }
        closed = true;
        ParticlesAbi.mfx_world_destroy(handle);
    }
}
