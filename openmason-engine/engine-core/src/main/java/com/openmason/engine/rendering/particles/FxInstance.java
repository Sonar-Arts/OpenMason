package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.List;
import java.util.Objects;

import static com.openmason.engine.rendering.particles.wire.ParticleApi.F32;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.F64;
import static com.openmason.engine.rendering.particles.wire.ParticleApi.I32;

/**
 * One playing {@link FxSystem}: a pooled handle from {@link FxWorld#play}. Move it, drive its exposed parameters,
 * raise custom events and stop it with a fade; it reports whether it is still alive (emitting, or particles of it
 * still flying). Nothing allocates.
 *
 * <h2>Lifetime</h2>
 * {@link FxWorld#play} hands out a <em>retained</em> instance: it stays valid (with {@link #isAlive()} false once
 * finished) until you {@link #release()} it. A released instance keeps playing to its natural end, then returns to
 * the pool and may be handed out again — do not touch it after releasing it. {@link FxWorld#fire} is play +
 * release. Simulation-thread only, like the {@link ParticleSystem}.
 */
public final class FxInstance {

    private static final int IN_USE = 1, ALIVE = 2, STOPPING = 4;

    private final FxWorld world;
    final int slot;
    /** What it plays; the world sets it. */
    FxSystem fx;
    /** mfx_instance */
    private final MemorySegment state = Arena.ofAuto().allocate(40, 8);

    FxInstance(FxWorld world, int slot) {
        this.world = world;
        this.slot = slot;
    }

    private MemorySegment state() {
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_GET.invokeExact(world.open(), slot, state));
            return state;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    private boolean is(int flag) {
        return !world.isClosed() && (state().get(I32, 36) & flag) != 0;
    }

    private void check() {
        if (!is(IN_USE)) {
            throw new IllegalStateException("FX instance was released and returned to the pool");
        }
    }

    public FxSystem system() {
        check();
        return fx;
    }

    /** True while it emits or any of its particles is alive. */
    public boolean isAlive() { return is(ALIVE); }
    /** True once {@link #stop} was called. */
    public boolean isStopping() { return is(STOPPING); }
    /** Seconds since it started (advances with {@link FxWorld#update}). */
    public double time() { return state().get(F64, 24); }
    /** Live particles spawned by it (including its particles' sub-emitter children). */
    public int liveParticles() { return state().get(I32, 32); }
    public double x() { return state().get(F64, 0); }
    public double y() { return state().get(F64, 8); }
    public double z() { return state().get(F64, 16); }

    /** Moves the instance; emitters follow, particles already spawned stay where they are. */
    public FxInstance move(double px, double py, double pz) {
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_MOVE.invokeExact(world.open(), slot, px, py, pz));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Index of parameter {@code name} for the fast setters, or -1. */
    public int paramIndex(String name) {
        List<FxParameter> parameters = fx.parameters();
        for (int p = 0, n = parameters.size(); p < n; p++) {
            if (parameters.get(p).name().equals(name)) {
                return p;
            }
        }
        return -1;
    }

    /** Sets a {@link FxParameter.Type#FLOAT} parameter. */
    public FxInstance setParam(String name, float value) {
        return setParam(index(name), value);
    }

    public FxInstance setParam(int index, float value) {
        return write(index, FxParameter.Type.FLOAT, value, 0f, 0f, 0f);
    }

    /** Sets a {@link FxParameter.Type#VECTOR} parameter. */
    public FxInstance setParam(String name, float vx, float vy, float vz) {
        return setParam(index(name), vx, vy, vz);
    }

    public FxInstance setParam(int index, float vx, float vy, float vz) {
        return write(index, FxParameter.Type.VECTOR, vx, vy, vz, 0f);
    }

    /** Sets a {@link FxParameter.Type#COLOR} parameter from {@code 0xRRGGBBAA}. */
    public FxInstance setParamColor(String name, int rgba) {
        return write(index(name), FxParameter.Type.COLOR, (rgba >>> 24) / 255f, ((rgba >>> 16) & 0xFF) / 255f,
                ((rgba >>> 8) & 0xFF) / 255f, (rgba & 0xFF) / 255f);
    }

    /** The first component of parameter {@code name} (the value of a float parameter). */
    public float param(String name) {
        int index = index(name);
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_VALUE.invokeExact(world.open(), slot, index, state));
            return state.get(F32, 0);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /**
     * Raises the custom event {@code name}: its {@link FxEventHandler}s run on the next {@link FxWorld#update}, at
     * the instance (plus the target emitter's offset). Returns false when no handler listens to it.
     */
    public boolean raise(String name) {
        check();
        List<FxEventHandler> handlers = fx.handlers();
        for (int h = 0, n = handlers.size(); h < n; h++) {
            FxEventHandler handler = handlers.get(h);
            if (handler.trigger() == FxEventHandler.Trigger.CUSTOM && handler.source().equals(name)) {
                try {
                    ParticleApi.check((int) ParticleApi.INSTANCE_RAISE.invokeExact(world.open(), slot, h));
                    return true;
                } catch (Throwable t) {
                    throw ParticleApi.rethrow(t);
                }
            }
        }
        return false;
    }

    /**
     * Stops emitting: no new cycles start, continuous emission and the light fade to zero over {@code fadeSeconds}
     * (0 = at once). Particles already alive finish their lives. Calling it again can only shorten the fade.
     */
    public void stop(float fadeSeconds) {
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_STOP.invokeExact(world.open(), slot, fadeSeconds));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /**
     * Switches this running instance to {@code next} (an editor changing the system live) without restarting it:
     * the clock, the position and every live particle stay. Emitters are matched by name - a kept emitter keeps
     * its timeline state (current cycle, accumulated emission) under its new settings, a new emitter joins as if it
     * had been there from the start (only the cycle due now fires, not every cycle it missed), and the particles
     * of a removed emitter finish their lives without firing its handlers. Parameters are matched by name and
     * type (values set on this instance are kept, others start at their defaults). Changed effects are the
     * particle system's business: replace them there ({@link ParticleSystem#replace}) before retargeting.
     */
    public FxInstance retarget(FxSystem next) {
        check();
        world.retarget(this, Objects.requireNonNull(next, "next"));
        return this;
    }

    /**
     * Gives the handle back: the instance plays on to its natural end, then returns to the pool. Stop it first if it
     * should end. Do not use this object afterwards.
     */
    public void release() {
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_RELEASE.invokeExact(world.open(), slot));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    private int index(String name) {
        check();
        int index = paramIndex(name);
        if (index < 0) {
            throw new IllegalArgumentException(fx.name() + " has no parameter '" + name + "'");
        }
        return index;
    }

    private FxInstance write(int index, FxParameter.Type type, float a, float b, float c, float d) {
        if (index >= 0 && index < fx.parameters().size() && fx.parameters().get(index).type() != type) {
            FxParameter p = fx.parameters().get(index);
            throw new IllegalArgumentException("parameter '" + p.name() + "' is " + p.type() + ", not " + type);
        }
        try {
            ParticleApi.check((int) ParticleApi.INSTANCE_SET.invokeExact(world.open(), slot, index, a, b, c, d));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }
}
