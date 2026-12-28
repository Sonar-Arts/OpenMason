package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;
import org.lwjgl.system.MemoryUtil;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.ArrayList;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Objects;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I64;

/**
 * Runs {@link FxSystem}s on one {@link ParticleSystem}: a pool of {@link FxInstance}s, their timelines, parameter
 * bindings, event routing, lights and sounds, all in the native {@code mfx_world}. All instances share the system's
 * particle pool, budget and (in the renderer) its single draw call; per-emitter budgets stay on the effects
 * ({@code maxLive}, {@code priority}, {@code lodDistance}).
 *
 * <pre>{@code
 * FxWorld fx = new FxWorld(particles);
 * fx.setHost(myHost);                                  // forwarded events + sounds
 * FxInstance fire = fx.play(FxPresets.CAMPFIRE, x, y, z).setParam("intensity", 0.7f);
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
 * particles a plain {@link ParticleEmitter} or {@link ParticleSystem#burst} followed by updates does
 * ({@link FxSystem#of}).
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

    private static final int PHASES = 4;
    private static final int CUE = 0, EVENT = 1;
    // mfx_output, mfx_light
    private static final int OUTPUT_BYTES = 40, LIGHT_BYTES = 48;

    private final ParticleSystem system;
    final MemorySegment handle;
    private final MemorySegment scratch = Arena.ofAuto().allocate(32, 8);
    private FxHost host = FxHost.NONE;
    private final IdentityHashMap<FxSystem, Integer> ids = new IdentityHashMap<>();
    /** By slot, made when the native pool makes one. */
    private final List<FxInstance> instances = new ArrayList<>();
    private boolean closed;

    public FxWorld(ParticleSystem system) {
        this(system, DEFAULT_MAX_INSTANCES);
    }

    public FxWorld(ParticleSystem system, int maxInstances) {
        this.system = Objects.requireNonNull(system, "system");
        try {
            // It lives inside the particle system: whoever calls it keeps that alive.
            handle = ParticleApi.made((MemorySegment) ParticleApi.WORLD_CREATE.invokeExact(system.handle, maxInstances))
                    .reinterpret(Long.MAX_VALUE, system.arena, null);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public ParticleSystem system() { return system; }

    public void setHost(FxHost host) {
        this.host = host == null ? FxHost.NONE : host;
    }

    private MemorySegment info() {
        try {
            ParticleApi.check((int) ParticleApi.WORLD_GET.invokeExact(open(), scratch));
            return scratch;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Instances in use (playing, finished-but-retained, or released and finishing). */
    public int instanceCount() { return closed ? 0 : info().get(I32, 24); }
    /** Pooled instances ever created (grows with peak concurrency, never shrinks). */
    int pooledInstances() { return info().get(I32, 28); }
    /** Events dropped because a frame queued more than {@value #EVENT_CAPACITY}. */
    public long eventsDroppedTotal() { return info().get(I64, 0); }
    /** Events handled since creation. */
    public long eventsHandledTotal() { return info().get(I64, 8); }
    /** {@link #play} calls refused by the instance budget. */
    public long playsRefusedTotal() { return info().get(I64, 16); }

    /** Compiles {@code fx} for this world ahead of its first play (keeps the first play allocation-free). */
    public void register(FxSystem fx) {
        id(fx);
    }

    private int id(FxSystem fx) {
        Integer known = ids.get(Objects.requireNonNull(fx, "fx"));
        if (known != null) {
            return known;
        }
        int[] effects = new int[fx.emitters().size()];
        for (int e = 0; e < effects.length; e++) {
            effects[e] = system.id(fx.emitters().get(e).effect());
        }
        byte[] wire = FxWire.encode(fx, FxWire::put);
        int id;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment w = ParticleApi.segment(arena, wire), e = arena.allocateFrom(I32, effects);
            id = ParticleApi.check((int) ParticleApi.WORLD_COMPILE.invokeExact(open(), w, (long) wire.length, e,
                    effects.length));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        ids.put(fx, id);
        return id;
    }

    /**
     * Starts {@code fx} at world {@code (x, y, z)} and returns its retained handle (set parameters before the next
     * {@link #update}; nothing spawns until then). Null when the instance budget is full.
     */
    public FxInstance play(FxSystem fx, double x, double y, double z) {
        int id = id(fx);
        int slot;
        try {
            slot = (int) ParticleApi.WORLD_PLAY.invokeExact(open(), id, x, y, z);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        if (slot == ParticleApi.ERR_FULL) {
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

    /** {@link FxInstance#retarget}: switch {@code inst} to {@code next}, keeping its clock and live particles. */
    void retarget(FxInstance inst, FxSystem next) {
        FxSystem old = inst.fx;
        if (old == next) {
            return;
        }
        int id = id(next);
        try {
            if (ParticleApi.check((int) ParticleApi.INSTANCE_RETARGET.invokeExact(open(), inst.slot, id)) == 1) {
                ids.remove(old); // nothing plays it any more: an editor makes a new one with every edit
            }
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        inst.fx = next;
    }

    /** Stops every instance (see {@link FxInstance#stop}). */
    public void stopAll(float fadeSeconds) {
        try {
            ParticleApi.check((int) ParticleApi.WORLD_STOP_ALL.invokeExact(open(), fadeSeconds));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Advances every instance and the particle system by {@code dt} seconds (clamped like the system's step). */
    public void update(float dt) {
        open();
        for (int phase = 0; phase < PHASES; phase++) {
            ParticleSystem.Probe probe = system.beginStep();
            int outputs;
            try {
                outputs = ParticleApi.check((int) ParticleApi.WORLD_PHASE.invokeExact(handle, phase, dt));
            } catch (Throwable t) {
                throw ParticleApi.rethrow(t);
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
        long at;
        try {
            at = ((MemorySegment) ParticleApi.WORLD_OUTPUTS.invokeExact(handle)).address();
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        for (int i = 0; i < outputs && !closed; i++, at += OUTPUT_BYTES) {
            double x = MemoryUtil.memGetDouble(at), y = MemoryUtil.memGetDouble(at + 8), z = MemoryUtil.memGetDouble(at + 16);
            FxInstance inst = instances.get(MemoryUtil.memGetInt(at + 24));
            int kind = MemoryUtil.memGetInt(at + 28), index = MemoryUtil.memGetInt(at + 32);
            float volume = MemoryUtil.memGetFloat(at + 36);
            if (kind == CUE) {
                host.sound(inst, inst.fx.cues().get(index).sound(), x, y, z, volume);
            } else if (kind == EVENT) {
                host.event(inst, inst.fx.handlers().get(index).forward(), x, y, z);
            } else {
                host.sound(inst, inst.fx.handlers().get(index).sound(), x, y, z, volume);
            }
        }
    }

    /** Hands every lit instance's light to {@code sink} (skips lights at zero intensity). Allocation-free. */
    public void forEachLight(FxLightSink sink) {
        int n;
        try {
            n = ParticleApi.check((int) ParticleApi.WORLD_LIGHTS.invokeExact(open(), scratch));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        long at = scratch.get(I64, 0);
        for (int i = 0; i < n; i++, at += LIGHT_BYTES) {
            sink.light(instances.get(MemoryUtil.memGetInt(at + 24)), MemoryUtil.memGetDouble(at), MemoryUtil.memGetDouble(at + 8),
                    MemoryUtil.memGetDouble(at + 16), MemoryUtil.memGetFloat(at + 28), MemoryUtil.memGetFloat(at + 32),
                    MemoryUtil.memGetFloat(at + 36), MemoryUtil.memGetFloat(at + 40), MemoryUtil.memGetFloat(at + 44));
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
        try {
            ParticleApi.WORLD_DESTROY.invokeExact(handle);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }
}
