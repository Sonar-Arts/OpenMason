package com.openmason.engine.rendering.particles.frozen;

// The Java simulation as it was when the native one replaced it (OpenMason #200). The reference of ParticleParityTest: never edit.

import com.openmason.engine.rendering.particles.ParticleEffect;

public final class FrozenParticleEmitter {

    final FrozenParticleSystem system;
        FrozenCompiledEffect effect;

    double x, y, z;
        float dirX = Float.NaN, dirY, dirZ;
    float rateScale = 1f;
    int tint = 0xFFFFFFFF;
    boolean active = true;
    boolean removed;
        float remaining;
    boolean removeWhenStopped;
    float accumulator;
        float age;

    FrozenParticleEmitter(FrozenParticleSystem system, FrozenCompiledEffect effect, double x, double y, double z) {
        this.system = system;
        this.effect = effect;
        this.x = x;
        this.y = y;
        this.z = z;
    }

    public ParticleEffect effect() {
        return effect.source;
    }

    public FrozenParticleEmitter setPosition(double x, double y, double z) {
        this.x = x;
        this.y = y;
        this.z = z;
        return this;
    }

    public double x() { return x; }
    public double y() { return y; }
    public double z() { return z; }

        public FrozenParticleEmitter setDirection(float x, float y, float z) {
        float len = (float) Math.sqrt(x * x + y * y + z * z);
        if (len < 1e-6f) {
            dirX = Float.NaN;
        } else {
            dirX = x / len;
            dirY = y / len;
            dirZ = z / len;
        }
        return this;
    }

        public FrozenParticleEmitter clearDirection() {
        dirX = Float.NaN;
        return this;
    }

        public FrozenParticleEmitter setRateScale(float scale) {
        if (!(scale >= 0f) || !Float.isFinite(scale)) {
            throw new IllegalArgumentException("rate scale must be finite and >= 0: " + scale);
        }
        this.rateScale = scale;
        return this;
    }

        public FrozenParticleEmitter setTint(int rgba) {
        this.tint = rgba;
        return this;
    }

        public FrozenParticleEmitter setDuration(float seconds, boolean removeWhenDone) {
        this.remaining = seconds;
        this.removeWhenStopped = removeWhenDone;
        return this;
    }

        public FrozenParticleEmitter setActive(boolean active) {
        this.active = active;
        return this;
    }

    public boolean isActive() {
        return active && !removed;
    }

        public int burst(int count) {
        return system.emitBurst(this, count);
    }

        public void remove() {
        system.removeEmitter(this);
    }

    public boolean isRemoved() {
        return removed;
    }

    float launchX() { return Float.isNaN(dirX) ? effect.dirX : dirX; }
    float launchY() { return Float.isNaN(dirX) ? effect.dirY : dirY; }
    float launchZ() { return Float.isNaN(dirX) ? effect.dirZ : dirZ; }
}
