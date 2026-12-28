package com.openmason.engine.rendering.particles;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * GPU effects without a GPU (OM #100): which spawns are kept for it, how FX instances count and outlive them, and the way
 * back to the CPU. (The requests, the ledger and the inbox themselves: ctest {@code particles}.)
 */
class ParticleGpuQueueTest {

    private static final float DT = 1f / 60f;
    private static final int REQUESTS = 4096;
    private static final double READBACK_LATENCY = 0.25;

    private static ParticleEffect gpu(String name, float life) {
        return ParticleEffect.builder(name).rate(0).lifetime(life, life).simulation(ParticleEffect.Simulation.GPU)
                .build();
    }

    @Test
    void withoutEnableGpuAGpuEffectRunsOnTheCpu() {
        ParticleSystem s = new ParticleSystem(1024);
        assertEquals(10, s.burst(gpu("g", 1f), 0, 0, 0, 10));
        assertEquals(10, s.liveCount(), "no GL context here: the particles are in the CPU pool");
        assertFalse(s.gpuEnabled());
    }

    @Test
    void enableGpuLaterSwitchesGpuEffectsAlreadyCompiled() {
        ParticleSystem s = new ParticleSystem(1024);
        ParticleEffect g = gpu("g", 1f), c = ParticleEffect.builder("cpu").rate(0).build();
        s.register(g);
        s.register(c);
        s.enableGpu();
        assertTrue(s.gpuEnabled());
        assertEquals(10, s.burst(g, 0, 0, 0, 10));
        assertEquals(5, s.burst(c, 0, 0, 0, 5));
        assertEquals(5, s.liveCount(), "only the CPU effect's particles are CPU particles");
        assertEquals(15, s.spawnedTotal());
    }

    @Test
    void fallingBackReplaysPendingSpawnsOnTheCpuAndCountsThemOnce() {
        ParticleSystem s = new ParticleSystem(1024);
        s.enableGpu();
        s.setAnchor(100, 0, 0);
        FxWorld fx = new FxWorld(s);
        FxInstance inst = fx.play(FxSystem.of(gpu("g", 2f), 7), 105, 2, -3);
        fx.update(DT);
        assertEquals(7, inst.liveParticles());
        assertEquals(0, s.liveCount());
        s.setAnchor(90, 0, 0);
        s.disableGpu();
        assertFalse(s.gpuEnabled());
        assertEquals(7, s.liveCount(), "the queued spawn now lives on the CPU");
        assertEquals(105, s.worldX(0), 1e-4, "where it was asked for, whatever the anchor did since");
        assertEquals(7, inst.liveParticles(), "counted once");
        inst.release();
        fx.close();
    }

    @Test
    void aSystemNoRendererStepsFallsBackToTheCpu() {
        ParticleSystem s = new ParticleSystem(1024);
        s.enableGpu();
        s.burst(gpu("g", 10f), 0, 0, 0, 4);
        for (int k = 0; k <= ParticleSystem.GPU_IDLE_LIMIT; k++) {
            s.update(DT);
        }
        assertFalse(s.gpuEnabled(), "nobody simulated the GPU effects");
        assertEquals(4, s.liveCount(), "the spawns that were waiting run on the CPU");
    }

    @Test
    void fxInstancesCountGpuParticlesAndRetireThemAfterTheirLifetime() {
        ParticleSystem s = new ParticleSystem(1024);
        s.enableGpu();
        FxWorld fx = new FxWorld(s);
        FxInstance inst = fx.play(FxSystem.of(gpu("g", 0.5f), 12), 0, 0, 0);
        fx.update(DT);
        assertEquals(12, inst.liveParticles());
        assertEquals(12, s.gpuHeldParticles());
        assertTrue(inst.isAlive());
        float waited = DT;
        while (inst.isAlive() && waited < 5f) {
            fx.update(DT);
            waited += DT;
        }
        assertFalse(inst.isAlive());
        assertEquals(0.5 + READBACK_LATENCY, waited, 0.1,
                "retired once the longest lifetime plus the readback latency passed");
        assertEquals(0, s.gpuHeldParticles());
        inst.release();
        fx.close();
    }

    @Test
    void aFullRequestTableDropsSpawns() {
        ParticleSystem s = new ParticleSystem(1024);
        s.enableGpu();
        ParticleEffect e = gpu("g", 1f);
        for (int k = 0; k < REQUESTS; k++) {
            s.burst(e, 0, 0, 0, 1);
        }
        assertEquals(0, s.burst(e, 0, 0, 0, 1));
        assertEquals(1, s.gpuRequestsDroppedTotal());
        s.clearParticles();
        assertEquals(1, s.burst(e, 0, 0, 0, 1), "a cleared system starts over");
    }
}
