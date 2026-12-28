package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.frozen.FrozenParticleSystem;
import com.openmason.engine.rendering.particles.graph.FxGraph;
import com.openmason.engine.rendering.particles.graph.FxModules;
import com.openmason.engine.rendering.particles.graph.FxStageKind;
import org.junit.jupiter.api.Test;

import java.util.List;
import java.util.Locale;
import java.util.function.ObjIntConsumer;

import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * CPU cost per particle and step at 50k particles: the native simulation against the Java one it replaced
 * ({@code frozen/}). Opt in with {@code -Dopenmason.particles.bench=true}.
 */
class FxVmBenchmarkTest {

    private static final int PARTICLES = 50_000;
    private static final int FRAMES = 300;
    private static final float DT = 1f / 240f;

    @Test
    void theNativeSimulationIsNotSlowerThanTheJavaOne() {
        assumeTrue(Boolean.getBoolean("openmason.particles.bench"), "opt in with -Dopenmason.particles.bench=true");
        ParticleEffect smoke = ParticleLibrary.Presets.SMOKE.toBuilder().name("bench-smoke").lifetime(1000, 1000)
                .lodDistance(0).build();
        ParticleEffect debris = ParticleLibrary.Presets.DEBRIS.toBuilder().name("bench-debris").lifetime(1000, 1000)
                .maxLive(0).build();
        ParticleEffect curl = smoke.toBuilder().name("bench-curl").graph(FxGraph.of(List.of(),
                FxGraph.withModule(FxStageKind.PARTICLE_UPDATE, FxModules.curlNoiseVelocity(2f, 0.4f, 0.2f), "forces")))
                .build();
        StringBuilder table = new StringBuilder(String.format(Locale.ROOT, "%n%-36s %9s %9s %7s%n",
                "per particle per step @ 50k", "Java", "native", "ratio"));
        boolean ok = row(table, "smoke (forces, move, spin)", smoke);
        ok &= row(table, "debris (+ collision)", debris);
        ok &= row(table, "smoke + curl noise (custom module)", curl);
        System.out.println(table);
        assertTrue(ok, "slower than Java:" + table);
    }

    private static boolean row(StringBuilder table, String what, ParticleEffect effect) {
        FrozenParticleSystem then = new FrozenParticleSystem(PARTICLES, 1);
        then.setCollider((x, y, z) -> y < -50);
        then.setWind(0.5f, 0, 0);
        then.burst(effect, 0, 0, 0, PARTICLES);
        ParticleSystem now = new ParticleSystem(PARTICLES, 1);
        now.setCollider((x, y, z) -> y < -50);
        now.setWind(0.5f, 0, 0);
        now.burst(effect, 0, 0, 0, PARTICLES);
        double java = nanos(then, (s, n) -> { for (int f = 0; f < n; f++) s.update(DT); }) / then.liveCount();
        double lib = nanos(now, (s, n) -> { for (int f = 0; f < n; f++) s.update(DT); }) / now.liveCount();
        table.append(String.format(Locale.ROOT, "%-36s %7.2fns %7.2fns %6.2fx%n", what, java, lib, lib / java));
        return lib <= java * 1.05;
    }

    private static <T> double nanos(T system, ObjIntConsumer<T> steps) {
        steps.accept(system, 200); // warm up
        long best = Long.MAX_VALUE;
        for (int round = 0; round < 3; round++) {
            long t0 = System.nanoTime();
            steps.accept(system, FRAMES);
            best = Math.min(best, System.nanoTime() - t0);
        }
        return best / (double) FRAMES;
    }
}
