package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.compute.ComputeKernel;
import com.openmason.engine.rendering.particles.graph.FxAttribute;
import com.openmason.engine.rendering.particles.graph.FxGraph;
import com.openmason.engine.rendering.particles.graph.FxModule;
import com.openmason.engine.rendering.particles.graph.FxModules;
import com.openmason.engine.rendering.particles.graph.FxNode;
import com.openmason.engine.rendering.particles.graph.FxOp;
import com.openmason.engine.rendering.particles.graph.FxStage;
import com.openmason.engine.rendering.particles.graph.FxStageKind;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.*;

/**
 * The GPU backend's code side (OM #100), GL-free: what the native generator emits for every effect the GPU can run is
 * pinned ({@code particle-kernels.sha256}), effects the GPU cannot run are refused, and {@code simulation} travels
 * through the effect JSON. (The driver's view of the GLSL and the pixels are {@code ParticleGpuGlTest}.)
 */
class ParticleGpuCodegenTest {

    private static final List<String> POOL = List.of("reset", "prep_sim", "simulate", "spawn", "prep_sub", "subspawn",
            "prep_pack", "pack", "prep_draw");
    private static final List<String> MERGED = List.of("merged_begin", "cpu_keys", "sort_pad", "sort_local",
            "sort_global", "gather", "merged_draw");

    private static ParticleSystem gpuSystem() {
        ParticleSystem s = new ParticleSystem(1024);
        s.enableGpu();
        return s;
    }

    private static ParticleEffect gpu(ParticleEffect e) {
        return e.toBuilder().simulation(ParticleEffect.Simulation.GPU).build();
    }

    @Test
    void everyPresetRunsOnTheGpuSubEmittersIncluded() {
        ParticleSystem s = gpuSystem();
        for (ParticleEffect p : ParticleLibrary.Presets.ALL) {
            CompiledEffect c = s.compile(gpu(p));
            assertTrue(c.gpu, p.name());
            for (CompiledEffect t : c.subTarget) {
                assertTrue(t.gpu, p.name() + ": its sub-emitter target runs on the GPU too");
            }
            for (String kernel : POOL) {
                assertTrue(ComputeKernel.signature(ParticleGpuCodegen.source(c, kernel)).startsWith("local "),
                        p.name() + "." + kernel);
            }
            if (!c.source.subEmitters().isEmpty()) {
                assertTrue((ParticleGpuCodegen.source(c, "simulate") + ParticleGpuCodegen.source(c, "spawn"))
                        .contains("sub0[si"), p.name() + " appends GPU children");
            }
        }
    }

    /**
     * The generated GLSL, by hash. These kernels were proved equal to the retired CEARL generator's (3130 kernels, as
     * SPIR-V, 2026-12-24); an intended change re-freezes them with {@code -Dopenmason.particles.refreeze=true} after
     * {@code ParticleGpuGlTest} has passed on a GPU.
     */
    @Test
    void theGeneratedKernelsAreTheFrozenOnes() throws Exception {
        StringBuilder now = new StringBuilder();
        ParticleSystem s = gpuSystem();
        List<ParticleEffect> effects = new java.util.ArrayList<>(ParticleLibrary.Presets.ALL);
        effects.add(hot());
        effects.add(curl());
        for (ParticleEffect p : effects) {
            CompiledEffect c = s.compile(gpu(p));
            for (String kernel : POOL) hash(now, p.name() + "." + kernel, ParticleGpuCodegen.source(c, kernel));
        }
        for (String kernel : MERGED) hash(now, "merged." + kernel, ParticleGpuCodegen.mergedSource(kernel));
        String file = "particle-kernels.sha256";
        if (Boolean.getBoolean("openmason.particles.refreeze")) {
            java.nio.file.Files.writeString(java.nio.file.Path.of(
                    "src/test/resources/com/openmason/engine/rendering/particles", file), now);
        }
        try (var in = ParticleGpuCodegenTest.class.getResourceAsStream(file)) {
            assertEquals(new String(in.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8).replace("\r", ""),
                    now.toString());
        }
    }

    private static void hash(StringBuilder out, String name, String glsl) throws Exception {
        byte[] digest = java.security.MessageDigest.getInstance("SHA-256")
                .digest(glsl.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        out.append(java.util.HexFormat.of().formatHex(digest)).append("  ").append(name).append('\n');
    }

    /** The generator reads the very instructions {@link FxVm} interprets. */
    @Test
    void theGeneratorKnowsEveryInstruction() {
        for (int op = 0; op < FxVm.LENGTH.length; op++) {
            assertEquals(FxVm.LENGTH[op], ParticleGpuCodegen.nativeOpLength(op), "opcode " + op);
        }
        assertEquals(0, ParticleGpuCodegen.nativeOpLength(FxVm.LENGTH.length));
    }

    @Test
    void whatTheGpuCannotRunIsRefusedByName() {
        CompiledEffect c = gpuSystem().compile(gpu(ParticleEffect.builder("odd").build()));
        assertTrue(assertThrows(IllegalArgumentException.class, () -> ParticleGpuCodegen.source(c, "nope"))
                .getMessage().contains("odd: no kernel 'nope'"));
        assertThrows(IllegalArgumentException.class, () -> ParticleGpuCodegen.mergedSource("nope"));
    }

    @Test
    void theLivenessLedgerWaitsForTheWholeSubEmitterChain() {
        ParticleSystem s = gpuSystem();
        CompiledEffect firework = s.compile(gpu(ParticleLibrary.Presets.FIREWORK));
        float own = ParticleLibrary.Presets.FIREWORK.lifetime().max();
        assertTrue(firework.gpuChainLife > own, "rocket + the longest child: " + firework.gpuChainLife);
    }

    private static ParticleEffect hot() {
        FxModule init = FxModule.custom("init heat",
                FxNode.op("r", FxOp.RANDOM),
                FxNode.constant("half", 0.5f),
                FxNode.op("hr", FxOp.MUL, "r", "half"),
                FxNode.op("h", FxOp.ADD, "hr", "half"),
                FxNode.write("w", "heat", "h"));
        FxModule cool = FxModule.custom("cool",
                FxNode.read("h", "heat"),
                FxNode.op("dt", FxOp.DT),
                FxNode.constant("rate", 0.5f),
                FxNode.op("drop", FxOp.MUL, "rate", "dt"),
                FxNode.op("h2", FxOp.SUB, "h", "drop"),
                FxNode.write("w", "heat", "h2"),
                FxNode.write("size", "startSize", "h2"));
        FxGraph graph = FxGraph.of(List.of(FxAttribute.scalar("heat", 0f)),
                FxStage.of(FxStageKind.PARTICLE_SPAWN, FxModule.builtin("initialize"), init),
                FxGraph.withModule(FxStageKind.PARTICLE_UPDATE, cool, null));
        return gpu(ParticleEffect.builder("hot").rate(0).graph(graph).build());
    }

    private static ParticleEffect curl() {
        FxGraph swirl = FxGraph.of(List.of(),
                FxGraph.withModule(FxStageKind.PARTICLE_UPDATE, FxModules.curlNoiseVelocity(6f, 0.7f, 0.3f), "forces"),
                FxGraph.withModule(FxStageKind.EMITTER_UPDATE, FxModules.pulsingRate(2f), null));
        return gpu(ParticleEffect.builder("curl").rate(50).graph(swirl).collides(0.3f, 0.6f).build());
    }

    @Test
    void customGraphModulesTranslate() {
        ParticleSystem s = gpuSystem();
        CompiledEffect hot = s.compile(hot()), curl = s.compile(curl());
        assertTrue(ParticleGpuCodegen.source(hot, "simulate").contains("float c0;"),
                "the custom attribute is a particle field");
        assertTrue(ParticleGpuCodegen.source(hot, "spawn").contains("u01(prng)"),
                "the spawn program runs on the GPU and RANDOM draws from the particle's stream");
        String update = ParticleGpuCodegen.source(curl, "simulate");
        assertTrue(update.contains("curl3(vec3("), "curl noise is ported");
        assertTrue(update.contains("volume["), "a colliding effect collides with the voxel volume");
        assertTrue(update.contains("heights["), "or lands on the height field");
        assertNotNull(curl.emitterProgram, "the emitter stage stays on the CPU (spawn rate)");
    }

    @Test
    void gpuPoolsAreSizedFromMaxLive() {
        ParticleSystem s = gpuSystem();
        assertEquals(CompiledEffect.DEFAULT_GPU_CAPACITY, s.compile(gpu(ParticleEffect.builder("a").build())).gpuCapacity);
        assertEquals(1 << 20, s.compile(gpu(ParticleEffect.builder("b").maxLive(1_000_000).build())).gpuCapacity);
        assertEquals(64, s.compile(gpu(ParticleEffect.builder("c").maxLive(3).build())).gpuCapacity);
    }

    @Test
    void simulationTravelsThroughEffectJson() throws java.io.IOException {
        ParticleEffect e = gpu(ParticleEffect.builder("dense").rate(1000).maxLive(200_000).build());
        String json = ParticleLibrary.toJsonText(e);
        assertTrue(json.contains("\"simulation\" : \"gpu\""), json);
        ParticleLibrary lib = new ParticleLibrary();
        lib.load(new java.io.ByteArrayInputStream(("{\"format\":\"openmason.particles\",\"version\":1,\"effects\":["
                + json + "]}").getBytes(java.nio.charset.StandardCharsets.UTF_8)));
        assertEquals(ParticleEffect.Simulation.GPU, lib.get("dense").simulation());
        assertFalse(ParticleLibrary.toJsonText(ParticleEffect.builder("plain").build()).contains("simulation"),
                "cpu is the default and is not written (existing files stay byte-identical)");
    }
}
