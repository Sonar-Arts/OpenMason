package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.ParticleApi;

/**
 * A continuous source of one effect's particles, owned by a {@link ParticleSystem} (create it with
 * {@link ParticleSystem#createEmitter}). It spawns {@code effect.rate × rateScale} particles per second with
 * a fractional accumulator, so low rates are exact over time and never round to zero. Move an emitter every frame
 * freely. Not thread-safe; use it on the simulation thread.
 */
public final class ParticleEmitter {

    private static final int GONE = 0, ACTIVE = 2;

    private final ParticleSystem system;
    private final int effect;
    private final int id;
    private double x, y, z;

    ParticleEmitter(ParticleSystem system, int effect, int id, double x, double y, double z) {
        this.system = system;
        this.effect = effect;
        this.id = id;
        this.x = x;
        this.y = y;
        this.z = z;
    }

    /** What it spawns: after {@link ParticleSystem#replace} the new effect. */
    public ParticleEffect effect() {
        return system.effect(effect);
    }

    public ParticleEmitter setPosition(double x, double y, double z) {
        this.x = x;
        this.y = y;
        this.z = z;
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_POSITION.invokeExact(system.handle, id, x, y, z));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public double x() { return x; }
    public double y() { return y; }
    public double z() { return z; }

    /** Overrides the effect's launch direction (need not be normalized). */
    public ParticleEmitter setDirection(float x, float y, float z) {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_DIRECTION.invokeExact(system.handle, id, x, y, z));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Back to the effect's own launch direction. */
    public ParticleEmitter clearDirection() {
        return setDirection(0f, 0f, 0f);
    }

    /** Multiplies the effect's rate (0 pauses emission without stopping). */
    public ParticleEmitter setRateScale(float scale) {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_RATE.invokeExact(system.handle, id, scale));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Multiplies every spawned particle's colours by {@code 0xRRGGBBAA} (e.g. debris tinted by its block). */
    public ParticleEmitter setTint(int rgba) {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_TINT.invokeExact(system.handle, id, rgba));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Stops emitting after {@code seconds}; {@code removeWhenDone} also detaches it from the system. */
    public ParticleEmitter setDuration(float seconds, boolean removeWhenDone) {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_DURATION.invokeExact(system.handle, id, seconds,
                    removeWhenDone ? 1 : 0));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Pauses or resumes emission. A {@link #remove() removed} emitter stays removed. */
    public ParticleEmitter setActive(boolean active) {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_ACTIVE.invokeExact(system.handle, id, active ? 1 : 0));
            return this;
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public boolean isActive() {
        return state() == ACTIVE;
    }

    /** Spawns {@code count} particles right now at the emitter (independent of the rate). */
    public int burst(int count) {
        try {
            return ParticleApi.check((int) ParticleApi.EMITTER_BURST.invokeExact(system.handle, id, count));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** Detaches the emitter; particles already alive keep living. */
    public void remove() {
        try {
            ParticleApi.check((int) ParticleApi.EMITTER_REMOVE.invokeExact(system.handle, id));
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    public boolean isRemoved() {
        return state() == GONE;
    }

    private int state() {
        try {
            return (int) ParticleApi.EMITTER_STATE.invokeExact(system.handle, id);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }
}
