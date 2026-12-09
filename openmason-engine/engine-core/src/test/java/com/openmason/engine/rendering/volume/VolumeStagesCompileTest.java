package com.openmason.engine.rendering.volume;

import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Every program the volumetrics pass links from the engine's own sources (the four stages with the sample module
 * spliced in) compiles under glslangValidator, the reference front end: a driver that is lenient about the
 * language (one accepted a reserved word as a variable name) is no proof for the others. Skipped when the
 * validator is not on the PATH. The splice is the native side's rule: a marker's whole line is replaced.
 */
class VolumeStagesCompileTest {

    private static String splice(String stage, String marker, String text) {
        int at = stage.indexOf(marker);
        assertTrue(at >= 0, "the stage has a line '" + marker + "'");
        int line = stage.lastIndexOf('\n', at) + 1;
        int end = stage.indexOf('\n', at);
        end = end < 0 ? stage.length() : end + 1;
        return stage.substring(0, line) + text + (text.isEmpty() || text.endsWith("\n") ? "" : "\n") + stage.substring(end);
    }

    @Test
    void theStagesCompileWithTheSampleModule() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        VolumeSources sample = VolumeSources.sample();
        for (String stage : new String[] {VolumeSources.MARCH, VolumeSources.LIGHT_BAKE}) {
            String source = splice(VolumeSources.stage(stage), "// @volume-defines", "");
            assertEquals("", validate(splice(source, "// @volume-module", sample.module())), stage);
        }
        for (String stage : new String[] {VolumeSources.TEMPORAL, VolumeSources.COMPOSITE}) {
            assertEquals("", validate(splice(VolumeSources.stage(stage), "// @volume-entry", sample.entryModule())),
                stage);
        }
        // The light volume's include on its own, as a host shader takes it.
        assertEquals("", validate("#version 330 core\n" + VolumeSources.stage("/shaders/volume/volume_light.glsl")
            + "\nout vec4 fragColor;\nvoid main() { fragColor = vec4(volLightDepth(vec3(0.0)),"
            + " volLightTransmittance(vec3(0.0), 1.0)); }\n"), "volume_light.glsl");
    }

    private static boolean validatorAvailable() {
        try {
            Process p = new ProcessBuilder("glslangValidator", "--version").redirectErrorStream(true).start();
            p.getInputStream().readAllBytes();
            return p.waitFor(10, TimeUnit.SECONDS) && p.exitValue() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
    }

    /** "" when {@code source} compiles as a fragment stage, else the validator's output. */
    private static String validate(String source) throws IOException, InterruptedException {
        Path file = Files.createTempFile("openmason-volume-", ".frag");
        try {
            Files.writeString(file, source, StandardCharsets.UTF_8);
            Process p = new ProcessBuilder("glslangValidator", file.toString()).redirectErrorStream(true).start();
            String out = new String(p.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
            p.waitFor(60, TimeUnit.SECONDS);
            return p.exitValue() == 0 ? "" : out;
        } finally {
            Files.deleteIfExists(file);
        }
    }
}
