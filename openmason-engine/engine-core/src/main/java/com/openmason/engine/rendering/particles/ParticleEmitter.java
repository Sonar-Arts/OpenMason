package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;

/**
 * A continuous source of one effect's particles, owned by a {@link ParticleSystem} (create it with
 * {@link ParticleSystem#createEmitter}). It spawns {@code effect.rate × rateScale} particles per second with
 * a fractional accumulator, so low rates are exact over time and never round to zero. Move an emitter every frame
 * freely. Not thread-safe; use it on the simulation thread.
 */
public final class ParticleEmitter {

    private final ParticleSystem system;
    private final int id;
    private double x, y, z;

    ParticleEmitter(ParticleSystem system, int id, double x, double y, double z) {
        this.system = system;
        this.id = id;
        this.x = x;
        this.y = y;
        this.z = z;
    }

    public ParticleEmitter setPosition(double x, double y, double z) {
        this.x = x;
        this.y = y;
        this.z = z;
        ParticleApi.check(ParticlesAbi.mfx_emitter_position(system.handle, id, x, y, z));
        return this;
    }

    public double x() { return x; }
    public double y() { return y; }
    public double z() { return z; }

    /** Overrides the effect's launch direction (need not be normalized). */
    public ParticleEmitter setDirection(float x, float y, float z) {
        ParticleApi.check(ParticlesAbi.mfx_emitter_direction(system.handle, id, x, y, z));
        return this;
    }

    /** Back to the effect's own launch direction. */
    public ParticleEmitter clearDirection() {
        return setDirection(0f, 0f, 0f);
    }

    /** Multiplies the effect's rate (0 pauses emission without stopping). */
    public ParticleEmitter setRateScale(float scale) {
        ParticleApi.check(ParticlesAbi.mfx_emitter_rate(system.handle, id, scale));
        return this;
    }

    /** Multiplies every spawned particle's colours by {@code 0xRRGGBBAA} (e.g. debris tinted by its block). */
    public ParticleEmitter setTint(int rgba) {
        ParticleApi.check(ParticlesAbi.mfx_emitter_tint(system.handle, id, rgba));
        return this;
    }

    /** Stops emitting after {@code seconds}; {@code removeWhenDone} also detaches it from the system. */
    public ParticleEmitter setDuration(float seconds, boolean removeWhenDone) {
        ParticleApi.check(ParticlesAbi.mfx_emitter_duration(system.handle, id, seconds,
                removeWhenDone ? 1 : 0));
        return this;
    }

    /** Pauses or resumes emission. A {@link #remove() removed} emitter stays removed. */
    public ParticleEmitter setActive(boolean active) {
        ParticleApi.check(ParticlesAbi.mfx_emitter_active(system.handle, id, active ? 1 : 0));
        return this;
    }

    public boolean isActive() {
        return state() == ParticlesAbi.MFX_EMITTER_ACTIVE;
    }

    /** Spawns {@code count} particles right now at the emitter (independent of the rate). */
    public int burst(int count) {
        return ParticleApi.check(ParticlesAbi.mfx_emitter_burst(system.handle, id, count));
    }

    /** Detaches the emitter; particles already alive keep living. */
    public void remove() {
        ParticleApi.check(ParticlesAbi.mfx_emitter_remove(system.handle, id));
    }

    public boolean isRemoved() {
        return state() == ParticlesAbi.MFX_EMITTER_GONE;
    }

    private int state() {
        return ParticlesAbi.mfx_emitter_state(system.handle, id);
    }
}
