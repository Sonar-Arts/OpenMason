package com.openmason.engine.rendering.particles.frozen;

// The Java simulation as it was when the native one replaced it (OpenMason #200). The reference of ParticleParityTest: never edit.

public final class FrozenParticleRandom {

    private long state;

    FrozenParticleRandom(long seed) {
        setSeed(seed);
    }

    void setSeed(long seed) {
        // SplitMix64 scramble so nearby seeds diverge and the state is never zero.
        long z = seed + 0x9E3779B97F4A7C15L;
        z = (z ^ (z >>> 30)) * 0xBF58476D1CE4E5B9L;
        z = (z ^ (z >>> 27)) * 0x94D049BB133111EBL;
        z ^= z >>> 31;
        state = z == 0 ? 0x2545F4914F6CDD1DL : z;
    }

    long nextLong() {
        long x = state;
        x ^= x << 13;
        x ^= x >>> 7;
        x ^= x << 17;
        state = x;
        return x;
    }

        float nextFloat() {
        return (nextLong() >>> 40) * 0x1.0p-24f;
    }

        float range(float min, float span) {
        return span == 0f ? min : min + nextFloat() * span;
    }

    int nextInt(int bound) {
        return (int) (((nextLong() >>> 33) * bound) >>> 31);
    }
}
