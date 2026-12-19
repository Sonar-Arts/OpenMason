package com.openmason.engine.rendering.postfx;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Every program the post stack (#127) links, and the two includes a host takes from it (the selectable tone curve
 * and the ambient capture output), compile under glslangValidator, the reference front end. Skipped when the
 * validator is not on the PATH.
 */
class PostStagesCompileTest {

    private static final String[] STAGES = {
        "/shaders/postfx/tonemap.frag", "/shaders/postfx/bloom_down.frag", "/shaders/postfx/bloom_up.frag",
        "/shaders/postfx/ao.frag", "/shaders/postfx/ao_blur.frag", "/shaders/postfx/ao_apply.frag",
        "/shaders/postfx/fxaa.frag", "/shaders/postfx/taa.frag",
    };

    /** SMAA's stages: cx_post links each at every preset, inserted after the version line. */
    private static final String[] SMAA_STAGES = {
        "/shaders/postfx/smaa_edge.vert", "/shaders/postfx/smaa_edge.frag", "/shaders/postfx/smaa_weight.vert",
        "/shaders/postfx/smaa_weight.frag", "/shaders/postfx/smaa_blend.vert", "/shaders/postfx/smaa_blend.frag",
    };
    private static final String[] SMAA_PRESETS = {"SMAA_PRESET_LOW", "SMAA_PRESET_MEDIUM", "SMAA_PRESET_HIGH"};

    @Test
    void theStagesCompile() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        for (String stage : STAGES) {
            assertEquals("", validate(ShaderResourceLoader.load(stage)), stage);
        }
    }

    @Test
    void theSmaaStagesCompileAtEveryPreset() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        for (String stage : SMAA_STAGES) {
            String source = ShaderResourceLoader.load(stage);
            int eol = source.indexOf('\n');
            for (String preset : SMAA_PRESETS) {
                String withPreset = source.substring(0, eol + 1) + "#define " + preset + "\n" + source.substring(eol + 1);
                assertEquals("", validate(withPreset, stage.substring(stage.lastIndexOf('.'))), stage + " " + preset);
            }
        }
    }

    @Test
    void aHostCompilesWithTheIncludes() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        String host = "#version 330 core\n"
            + "layout(location = 0) out vec4 fragColor;\n"
            + ShaderResourceLoader.load("/shaders/postfx/tone_curve.glsl") + "\n"
            + ShaderResourceLoader.load("/shaders/postfx/ambient_out.glsl") + "\n"
            + "uniform int mapper;\n"
            + "void main() {\n"
            + "    vec3 shown = sceneToDisplay(vec3(0.5), 1.0, mapper);\n"
            + "    fragColor = vec4(displayToScene(shown, 1.0, mapper) + sceneToDisplay(vec3(0.5), 1.0), 1.0);\n"
            + "    masonWriteAmbient(vec3(0.1));\n"
            + "}\n";
        assertEquals("", validate(host), "tone_curve.glsl + ambient_out.glsl");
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
        return validate(source, ".frag");
    }

    /** "" when {@code source} compiles as the stage {@code extension} names (.vert / .frag). */
    private static String validate(String source, String extension) throws IOException, InterruptedException {
        Path file = Files.createTempFile("openmason-postfx-", extension);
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
