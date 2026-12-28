package com.openmason.engine.rendering.lighting;

import com.openmason.engine.rendering.model.draw.ModelShaderExtension;
import com.openmason.engine.rendering.model.draw.ModelShaderSource;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The engine's point-light GLSL ({@code /shaders/lighting/}, OpenMason #131) compiles under glslangValidator, the
 * reference front end, as hosts take it: point_lights.glsl then far_lights.glsl in a fragment stage calling every
 * entry point, everything included twice, and the model renderer's lit fragment (which now lights models with the
 * engine's point lights). And the {@code MasonLights} block declares exactly what the native packer writes: its
 * members in order, {@link MasonLights#MAX_NEAR} near and {@link MasonLights#MAX_FAR} far rows,
 * {@link MasonLights#BLOCK_VEC4S} vec4 in all. The compile checks are skipped when the validator is not on the PATH.
 */
class PointLightGlslCompileTest {

    private static final String BLOCK = ShaderResourceLoader.load("/shaders/lighting/light_block.glsl");

    private static final String USE = """
        in vec3 vPos;
        in vec3 vNormal;
        out vec4 fragColor;
        void main() {
            vec3 n = normalize(vNormal);
            float w = pointLightWeight(0.4, 0.7, 0.5);
            vec3 torch = pointLightContribution(vPos, n, w) + farLightContribution(vPos, n, w);
            fragColor = vec4(applyPointLight(vec3(0.2), vec3(0.6), torch), 1.0);
        }
        """;

    @Test
    void theIncludesCompileAsAHostTakesThem() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        String near = ShaderResourceLoader.load(PointLightGlsl.PATH);
        String far = ShaderResourceLoader.load(PointLightGlsl.FAR_PATH);
        assertEquals(near, PointLightGlsl.SOURCE);
        assertEquals(far, PointLightGlsl.FAR_SOURCE);
        assertEquals("", validate("#version 330 core\n" + near + far + USE, "frag"), "fragment stage");
        // A host splicing the files into a stage that already has them: the guards keep one copy of each.
        assertEquals("", validate("#version 330 core\n" + BLOCK + BLOCK + near + far + near + far + USE, "frag"),
            "included twice");
        // The block alone (a host reading only the counts).
        assertEquals("", validate("#version 330 core\n" + BLOCK + """
            out vec4 fragColor;
            void main() {
                fragColor = vec4(float(u_pointLightCount + u_farLightCount + u_pointShadowsEnabled
                    + u_pointIndirectEnabled), u_pointLightPos[MAX_POINT_LIGHTS - 1].w,
                    u_farLightColor[MAX_FAR_POINT_LIGHTS - 1].r, u_pointLightLook.x);
            }
            """, "frag"), "block alone");
    }

    @Test
    void theModelRenderersLitFragmentCompiles() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        String fragment = ModelShaderSource.litFragment(ModelShaderExtension.NONE);
        assertTrue(fragment.contains("pointLightContribution("), "the default extension lights with the point lights");
        assertEquals("", validate(fragment, "frag"), "model lit fragment");
    }

    @Test
    void theBlockIsWhatTheNativePackerWrites() {
        assertEquals(MasonLights.MAX_NEAR, define(BLOCK, "MAX_POINT_LIGHTS"));
        assertEquals(MasonLights.MAX_FAR, define(BLOCK, "MAX_FAR_POINT_LIGHTS"));
        assertEquals(MasonLights.MAX_NEAR, PointLightGlsl.MAX_LIGHTS);
        assertEquals(MasonLights.FAR_GRID_X, define(BLOCK, "FAR_LIGHT_GRID_X"));
        assertEquals(MasonLights.FAR_GRID_Y, define(BLOCK, "FAR_LIGHT_GRID_Y"));
        assertEquals(MasonLights.FAR_GRID_Z, define(BLOCK, "FAR_LIGHT_GRID_Z"));

        int at = BLOCK.indexOf("layout(std140) uniform MasonLights {");
        assertTrue(at >= 0, "light_block.glsl declares the std140 MasonLights block");
        String body = BLOCK.substring(at, BLOCK.indexOf("};", at)).replaceAll("//[^\n]*", "");
        Matcher member = Pattern.compile("(\\w+)\\s+(\\w+)\\s*(?:\\[(\\w+)\\])?\\s*;").matcher(body);
        List<String> members = new ArrayList<>();
        int rows = 0;
        while (member.find()) {
            String type = member.group(1);
            assertTrue(type.equals("vec4") || type.equals("ivec4") || type.equals("uvec4"), "every member is one vec4 row per entry: " + type);
            int length = member.group(3) == null ? 1 : define(BLOCK, member.group(3));
            members.add(type + " " + member.group(2) + "[" + length + "]");
            rows += length;
        }
        // The rows of mlt_lights_pack (lights.h): header, look, near pos, near color, far pos, far color, grid cells, grid index.
        assertEquals(List.of("ivec4 u_pointLightHeader[1]", "vec4 u_pointLightLook[1]",
            "vec4 u_pointLightPos[" + MasonLights.MAX_NEAR + "]", "vec4 u_pointLightColor[" + MasonLights.MAX_NEAR + "]",
            "vec4 u_farLightPos[" + MasonLights.MAX_FAR + "]", "vec4 u_farLightColor[" + MasonLights.MAX_FAR + "]",
            "uvec4 u_farLightCells[" + MasonLights.FAR_GRID_CELLS / 4 + "]",
            "uvec4 u_farLightIndex[" + MasonLights.MAX_FAR / 4 + "]"), members);
        assertEquals(MasonLights.BLOCK_VEC4S, rows);
        assertEquals(MasonLights.BLOCK_FLOATS, rows * 4);
    }

    @Test
    void theNearAndFarFilesShareOneBlockAndGuardThemselves() {
        for (String path : new String[]{"/shaders/lighting/light_block.glsl", PointLightGlsl.PATH, PointLightGlsl.FAR_PATH,
                "/shaders/shadow/point_shadow.glsl", "/shaders/shadow/indirect_light.glsl"}) {
            String raw = rawResource(path);
            assertTrue(raw.contains("#ifndef MASON_") && raw.contains("#endif"), path + " has an include guard");
        }
        assertTrue(rawResource(PointLightGlsl.FAR_PATH).contains("#include \"/shaders/lighting/light_block.glsl\""));
        assertTrue(rawResource(PointLightGlsl.PATH).contains("#include \"/shaders/lighting/light_block.glsl\""));
    }

    private static String rawResource(String path) {
        try (var in = PointLightGlslCompileTest.class.getResourceAsStream(path)) {
            assertTrue(in != null, path + " on the classpath");
            return new String(in.readAllBytes(), StandardCharsets.UTF_8);
        } catch (IOException e) {
            throw new java.io.UncheckedIOException(e);
        }
    }

    private static int define(String glsl, String name) {
        Matcher m = Pattern.compile("(?m)^\\s*#define\\s+" + name + "\\s+(\\d+)\\s*$").matcher(glsl);
        assertTrue(m.find(), "#define " + name);
        return Integer.parseInt(m.group(1));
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

    /** "" when {@code source} compiles as that stage, else the validator's output. */
    private static String validate(String source, String stage) throws IOException, InterruptedException {
        Path file = Files.createTempFile("openmason-lights-", "." + stage);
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
