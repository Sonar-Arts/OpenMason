package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.abi.ParticlesAbi.mfx_instance;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;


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

    private static final int IN_USE = ParticlesAbi.MFX_INSTANCE_IN_USE, ALIVE = ParticlesAbi.MFX_INSTANCE_ALIVE,
        STOPPING = ParticlesAbi.MFX_INSTANCE_STOPPING;

    private final FxWorld world;
    final int slot;
    /** What it plays; the world sets it. */
    FxSystem fx;
    private final MemorySegment state = mfx_instance.allocate(Arena.ofAuto());

    FxInstance(FxWorld world, int slot) {
        this.world = world;
        this.slot = slot;
    }

    private MemorySegment state() {
        ParticleApi.check(ParticlesAbi.mfx_instance_get(world.open(), slot, state));
        return state;
    }

    private boolean is(int flag) {
        return !world.isClosed() && (mfx_instance.get_flags(state()) & flag) != 0;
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
    public double time() { return mfx_instance.get_time(state()); }
    /** Live particles spawned by it (including its particles' sub-emitter children). */
    public int liveParticles() { return mfx_instance.get_live(state()); }
    public double x() { return mfx_instance.get_x(state()); }
    public double y() { return mfx_instance.get_y(state()); }
    public double z() { return mfx_instance.get_z(state()); }

    /** Moves the instance; emitters follow, particles already spawned stay where they are. */
    public FxInstance move(double px, double py, double pz) {
        ParticleApi.check(ParticlesAbi.mfx_instance_move(world.open(), slot, px, py, pz));
        return this;
    }

    /** Index of parameter {@code name} for the fast setters, or -1. */
    public int paramIndex(String name) {
        return fx.parameterIndex(name);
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
        ParticleApi.check(ParticlesAbi.mfx_instance_value(world.open(), slot, index, state));
        return state.get(ValueLayout.JAVA_FLOAT, 0);
    }

    /**
     * Raises the custom event {@code name}: its handlers run on the next {@link FxWorld#update}, at
     * the instance (plus the target emitter's offset). Returns false when no handler listens to it.
     */
    public boolean raise(String name) {
        check();
        int handler = fx.customHandler(name);
        if (handler < 0) return false;
        ParticleApi.check(ParticlesAbi.mfx_instance_raise(world.open(), slot, handler));
        return true;
    }

    /**
     * Stops emitting: no new cycles start, continuous emission and the light fade to zero over {@code fadeSeconds}
     * (0 = at once). Particles already alive finish their lives. Calling it again can only shorten the fade.
     */
    public void stop(float fadeSeconds) {
        ParticleApi.check(ParticlesAbi.mfx_instance_stop(world.open(), slot, fadeSeconds));
    }

    /**
     * Gives the handle back: the instance plays on to its natural end, then returns to the pool. Stop it first if it
     * should end. Do not use this object afterwards.
     */
    public void release() {
        ParticleApi.check(ParticlesAbi.mfx_instance_release(world.open(), slot));
    }

    private int index(String name) {
        check();
        int index = paramIndex(name);
        if (index < 0) {
            throw new IllegalArgumentException(fx.id() + " has no parameter '" + name + "'");
        }
        return index;
    }

    private FxInstance write(int index, FxParameter.Type type, float a, float b, float c, float d) {
        if (index >= 0 && index < fx.parameters().size() && fx.parameters().get(index).type() != type) {
            FxParameter p = fx.parameters().get(index);
            throw new IllegalArgumentException("parameter '" + p.name() + "' is " + p.type() + ", not " + type);
        }
        ParticleApi.check(ParticlesAbi.mfx_instance_set(world.open(), slot, index, a, b, c, d));
        return this;
    }
}
