package com.openmason.engine.rendering.water;

import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The water surface's fragment stage as text (GL-free): the host splice, the default hooks, and the contract
 * between the stage and the native pass that sets its uniforms ({@code cenda/.../render/water.cpp}).
 */
class WaterShaderSourceTest {

    private static final String[] HOOKS = {
        "WATER_HOST_SKY", "WATER_HOST_SUN_VISIBILITY", "WATER_HOST_LOCAL_LIGHT", "WATER_HOST_FOG"};

    @Test
    void theDefaultStageHasEveryHookAndNoMarker() {
        String source = WaterShaderSource.fragment();
        assertTrue(source.startsWith("#version 330 core"));
        assertFalse(source.contains(WaterShaderSource.HOOK_MARKER), "the marker is replaced");
        assertFalse(source.contains("#include"), "includes are resolved");
        for (String hook : HOOKS) {
            assertTrue(source.contains("#ifndef " + hook), hook + " has a default");
        }
        for (String function : new String[] {"vec3 waterSky(vec3 dir)", "float waterSunVisibility(vec3 pos)",
            "vec3 waterLocalLight(vec3 color, vec3 albedo, vec3 pos, vec3 normal)",
            "vec3 waterFog(vec3 color, vec3 pos)"}) {
            assertTrue(source.contains(function), function);
        }
    }

    @Test
    void aHostsGlslLandsBeforeTheDefaultsAndAfterTheUniforms() {
        String host = "#define WATER_HOST_SKY\nuniform vec3 uHostSky;\nvec3 waterSky(vec3 dir) { return uHostSky; }\n";
        String source = WaterShaderSource.fragment(new WaterShaderExtension(host));
        int at = source.indexOf(host);
        assertTrue(at > 0, "the host GLSL is spliced in verbatim");
        assertTrue(at > source.indexOf("uniform vec3 uCameraPos;"), "after the stage's uniforms, which hooks may read");
        assertTrue(at < source.indexOf("#ifndef WATER_HOST_SKY"), "before the defaults it replaces");
        assertTrue(at < source.indexOf("void main()"));
    }

    @Test
    void aHostsGlslCannotCarryAVersionLine() {
        assertThrows(IllegalArgumentException.class, () -> new WaterShaderExtension("#version 330 core\n"));
        assertThrows(IllegalArgumentException.class, () -> new WaterShaderExtension(null));
    }

    /** Every uniform the native pass sets by name is declared by the fragment stage or is a vertex-stage one. */
    @Test
    void everyUniformTheNativePassSetsIsDeclared() throws IOException {
        Path pass = Path.of("../cenda/native/kernels/src/render/water.cpp");
        assumeTrue(Files.exists(pass), "the Cenda sources are not next to this module");
        String cpp = Files.readString(pass);
        Matcher table = Pattern.compile("kUniformNames\\[U_COUNT\\]\\s*=\\s*\\{([^}]*)}").matcher(cpp);
        assertTrue(table.find(), "water.cpp's uniform table not found");
        List<String> names = new ArrayList<>();
        Matcher quoted = Pattern.compile("\"(\\w+)\"").matcher(table.group(1));
        while (quoted.find()) names.add(quoted.group(1));
        assertTrue(names.size() >= 40, "the table lists the pass's uniforms: " + names.size());
        String fragment = WaterShaderSource.fragment();
        for (String name : names) {
            assertTrue(Pattern.compile("uniform\\s+\\w+\\s+" + name + "(\\[\\d+])?\\s*;").matcher(fragment).find(),
                "water_surface.frag does not declare uniform " + name);
        }
    }

    /** The stage compiles as GLSL 3.30 with and without host hooks (needs glslangValidator on the PATH). */
    @Test
    void theStageValidates() throws Exception {
        assumeTrue(GlslValidator.available(), "glslangValidator is not installed");
        assertEquals("", GlslValidator.validate(WaterShaderSource.fragment(), "frag"));
        String host = """
            #define WATER_HOST_SKY
            #define WATER_HOST_SUN_VISIBILITY
            #define WATER_HOST_LOCAL_LIGHT
            #define WATER_HOST_FOG
            uniform vec3 uHostTint;
            vec3 waterSky(vec3 dir) { return uHostTint * max(dir.y, 0.0); }
            float waterSunVisibility(vec3 pos) { return 0.5; }
            vec3 waterLocalLight(vec3 color, vec3 albedo, vec3 pos, vec3 normal) { return color + albedo * 0.1; }
            vec3 waterFog(vec3 color, vec3 pos) { return mix(color, uFogColor, 0.5) * uAmbientLight; }
            """;
        assertEquals("", GlslValidator.validate(WaterShaderSource.fragment(new WaterShaderExtension(host)), "frag"));
    }

    private static String underwaterFragment() {
        return com.openmason.engine.rendering.shaders.ShaderResourceLoader.load("/shaders/water/underwater.frag");
    }

    /** Every uniform the native underwater pass sets by name is declared by its fragment stage. */
    @Test
    void everyUniformTheUnderwaterPassSetsIsDeclared() throws IOException {
        Path pass = Path.of("../cenda/native/kernels/src/render/underwater.cpp");
        assumeTrue(Files.exists(pass), "the Cenda sources are not next to this module");
        String cpp = Files.readString(pass);
        List<String> names = new ArrayList<>();
        Matcher set = Pattern.compile("(?:uniform1f|uniform1i|uniform3f|matrix)\\(\\s*(?:p,\\s*)?\"(\\w+)\"").matcher(cpp);
        while (set.find()) names.add(set.group(1));
        assertTrue(names.size() >= 18, "underwater.cpp sets the pass's uniforms: " + names);
        String fragment = underwaterFragment();
        for (String name : names) {
            assertTrue(Pattern.compile("uniform\\s+\\w+\\s+" + name + "\\s*;").matcher(fragment).find(),
                "underwater.frag does not declare uniform " + name);
        }
    }

    /** The underwater stage shares the surface's noise and caustics, included once, and compiles. */
    @Test
    void theUnderwaterStageValidates() throws Exception {
        String fragment = underwaterFragment();
        assertFalse(fragment.contains("#include"));
        assertEquals(1, fragment.split("float caustics\\(vec2 p, float scale, float t\\)", -1).length - 1);
        assertTrue(WaterShaderSource.fragment().contains("float caustics(vec2 p, float scale, float t)"),
            "the surface uses the same caustic network");
        assumeTrue(GlslValidator.available(), "glslangValidator is not installed");
        assertEquals("", GlslValidator.validate(fragment, "frag"));
    }

    @org.junit.jupiter.api.Test
    void theUnderwaterStageTakesAHostHookTheSameWay() {
        String plain = UnderwaterShaderSource.fragment();
        org.junit.jupiter.api.Assertions.assertFalse(plain.contains(UnderwaterShaderSource.HOOK_MARKER));
        org.junit.jupiter.api.Assertions.assertTrue(plain.contains("float underwaterSunVisibility(vec3 pos)"));
        String hook = "#define UNDERWATER_HOST_SUN_VISIBILITY\nfloat underwaterSunVisibility(vec3 pos) { return 0.5; }\n";
        String hosted = UnderwaterShaderSource.fragment(new WaterShaderExtension(hook));
        org.junit.jupiter.api.Assertions.assertTrue(
            hosted.indexOf(hook) < hosted.indexOf("#ifndef UNDERWATER_HOST_SUN_VISIBILITY"),
            "the host's definition comes before the default it replaces");
        org.junit.jupiter.api.Assertions.assertTrue(UnderwaterShaderSource.vertex().contains("vUv"));
    }
}
