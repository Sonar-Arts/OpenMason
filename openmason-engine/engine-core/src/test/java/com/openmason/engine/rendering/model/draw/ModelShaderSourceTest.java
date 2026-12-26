package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.rendering.lighting.PointLightGlsl;
import com.openmason.engine.rendering.shadow.ShadowGlsl;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** Lit-shader assembly and the preview lighting rig, without a GL context. */
class ModelShaderSourceTest {

    @Test
    void theLitShaderIsWholeWithoutAHost() {
        String fragment = ModelShaderSource.litFragment(ModelShaderExtension.NONE);
        assertTrue(fragment.startsWith("#version 330 core\n"));
        assertFalse(fragment.contains("@HOST"), "the markers are spliced");
        assertFalse(fragment.contains("#include"), "and the includes resolved");
        for (String shared : new String[]{ShadowGlsl.FUNCTIONS, PointLightGlsl.SOURCE, "vec3 masonApplyFog("}) {
            assertTrue(fragment.contains(shared), "the engine's shadows, point lights and fog");
            assertTrue(fragment.indexOf(shared) < fragment.indexOf("void main()"));
        }
        assertEquals(1, count(fragment, "vec4 modelFinish(vec3 lit, vec4 albedo, vec3 worldPos) {"));
        assertFalse(fragment.contains("#define MODEL_HOST_FINISH"));
    }

    @Test
    void aHostsModuleComesAfterWhatItMayCallAndBeforeMain() {
        String glsl = "uniform float u_hostHaze;\nvec4 modelFinish(vec3 lit, vec4 albedo, vec3 worldPos) { return vec4(lit, 1); }\n";
        String fragment = ModelShaderSource.litFragment(new ModelShaderExtension("#define MODEL_HOST_FINISH\n", glsl, 5));
        assertTrue(fragment.startsWith("#version 330 core\n#define MODEL_HOST_FINISH\n"), "before the engine's files read it");
        int host = fragment.indexOf("u_hostHaze;");
        assertTrue(fragment.indexOf("vec3 modelFog(") < host && host < fragment.indexOf("#ifndef MODEL_HOST_FINISH"));
        assertTrue(host < fragment.indexOf("void main()"));
    }

    @Test
    void extensionMustKeepTheShadowSamplerOffUnitZero() {
        assertThrows(IllegalArgumentException.class, () -> new ModelShaderExtension("", "", 0));
        assertEquals("", new ModelShaderExtension(null, null, 6).glsl());
    }

    @Test
    void previewKeyLightIsCameraRelative() {
        Vector3f atIdentity = ModelLighting.previewKeyLight(new Matrix4f(), new Matrix4f(), new Vector3f());
        assertTrue(atIdentity.equals(new Vector3f(ModelLighting.PREVIEW_KEY_LIGHT_VIEW), 1e-6f));

        // Orbit the camera 90° about Y: the world-space light turns with it.
        Matrix4f view = new Matrix4f().rotateY((float) Math.toRadians(90));
        Vector3f turned = ModelLighting.previewKeyLight(view, new Matrix4f(), new Vector3f());
        Vector3f expected = new Matrix4f(view).invert()
                .transformDirection(new Vector3f(ModelLighting.PREVIEW_KEY_LIGHT_VIEW)).normalize();
        assertTrue(turned.equals(expected, 1e-6f));
        assertEquals(1f, turned.length(), 1e-6f);

        assertTrue(ModelLighting.previewKeyLight(null, new Matrix4f(), new Vector3f())
                .equals(new Vector3f(ModelLighting.PREVIEW_KEY_LIGHT_VIEW), 0f));
    }

    @Test
    void previewRigIsFullyLitWithNoFogOrGlow() {
        ModelLighting preview = ModelLighting.preview(new Matrix4f());
        assertEquals(ModelLighting.PREVIEW_AMBIENT, preview.ambient());
        assertEquals(1f, preview.skyLight());
        assertFalse(preview.fog());
        assertEquals(0f, preview.selfGlow());
        assertEquals(0.25f, preview.withSelfGlow(0.25f).selfGlow());
        assertEquals(0f, preview.withSelfGlow(-1f).selfGlow(), "glow is clamped at zero");
    }

    private static int count(String haystack, String needle) {
        int n = 0;
        for (int i = haystack.indexOf(needle); i >= 0; i = haystack.indexOf(needle, i + 1)) n++;
        return n;
    }
}
