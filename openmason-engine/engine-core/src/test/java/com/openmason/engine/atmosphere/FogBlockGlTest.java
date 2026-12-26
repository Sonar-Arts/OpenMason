package com.openmason.engine.atmosphere;

import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.postfx.FullscreenQuad;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The fog on a real context, without any game ({@code matm_fog}, {@code /shaders/atmosphere/fog.glsl}; OpenMason
 * #125): the shader, reading the uniform block the native side uploads, gives the colour the native closed form
 * ({@code matm_fog_eval}) gives, for the height layers, the medium, the far dissolve and the painted horizon;
 * one buffer serves two programs with no fog uniform set on either; an unchanged frame uploads nothing; a
 * surface the fog does not reach comes back untouched; the uniform-buffer binding is left as it was; and the
 * ground fog on its streamed map is {@code matm_fog_ground_eval}'s, wherever the window has moved (#187).
 * Needs a display: opt in with {@code -Dopenmason.atmosphere.gl=true}.
 */
class FogBlockGlTest {

    private static final String PROBE = """
        uniform vec3 uTo;
        uniform vec3 uSurface;
        uniform bool uApply;
        uniform bool uGround;
        out vec4 fragColor;
        void main() {
            if (uGround) {
                fragColor = masonFogGroundTo(uTo);
                return;
            }
            fragColor = vec4(uApply ? masonApplyFog(uSurface, uTo) : masonFogMix(uSurface, uTo), 1.0);
        }
        """;

    private long window;
    private NativePassCheck nativePasses;
    private int fbo, texture;
    private ShaderProgram probe, second;
    private FullscreenQuad quad;
    private MasonAtmosphere.Fog fog;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.atmosphere.gl"), "opt in with -Dopenmason.atmosphere.gl=true");
        assumeTrue(MasonAtmosphere.isAvailable(), () -> "Mason atmosphere unavailable: " + MasonAtmosphere.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Fog block test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();

        texture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 4, 4, 0, GL_RGBA, GL_FLOAT, (ByteBuffer) null);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glViewport(0, 0, 4, 4);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);

        quad = new FullscreenQuad();
        probe = program();
        second = program();
        fog = MasonAtmosphere.createFog(3);
        fog.attach(probe.getProgramId());
        fog.attach(second.getProgramId());
    }

    private static ShaderProgram program() {
        ShaderProgram p = new ShaderProgram();
        p.createVertexShader(ShaderResourceLoader.load("/shaders/postfx/fullscreen.vert"));
        p.createFragmentShader("#version 330 core\n" + ShaderResourceLoader.load("/shaders/atmosphere/fog.glsl") + PROBE);
        p.link();
        return p;
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        if (fog != null) fog.close();
        if (probe != null) probe.cleanup();
        if (second != null) second.cleanup();
        if (quad != null) quad.cleanup();
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertClean();
    }

    private float[] shade(ShaderProgram program, Vector3f to, Vector3f surface, boolean apply) {
        program.bind();
        program.setVec3("uTo", to);
        program.setVec3("uSurface", surface);
        program.setBool("uApply", apply);
        quad.draw();
        program.unbind();
        float[] pixel = new float[4];
        glReadPixels(1, 1, 1, 1, GL_RGBA, GL_FLOAT, pixel);
        return pixel;
    }

    private static FogSettings haze() {
        FogSettings s = MasonAtmosphere.fogDefaults();
        s.layers[0].density = 0.004f;
        s.layers[0].baseHeight = 64f;
        s.layers[0].falloffAbove = 1f / 40f;
        s.layers[0].falloffBelow = 1f / 10f;
        s.layers[1].density = 0.0008f;
        s.layers[1].baseHeight = 64f;
        s.layers[1].falloffAbove = 1f / 300f;
        s.layers[1].falloffBelow = 1f / 10f;
        s.layers[1].maxOpacity = 0.8f;
        s.hazeTint[2] = 0.9f;
        s.startDistance = 32f;
        return s;
    }

    /** An evening with rain about and the far dissolve on, mixing in scene space (no tone curve between). */
    private static FogFrame evening() {
        FogFrame f = new FogFrame();
        f.eyeHeight = 90f;
        f.flags = FogFrame.SCENE_MIX;
        f.distanceStart = 600f;
        f.distanceEnd = 1400f;
        f.exposure = 0.82f;
        f.color[0] = 0.55f;
        f.color[1] = 0.65f;
        f.color[2] = 0.8f;
        new Vector3f(0.9f, 0.05f, 0.3f).normalize().get(f.sunDirection);
        f.sunsetCoverage = 0.5f;
        f.sunsetGold[0] = 0.9f;
        f.sunsetGold[1] = 0.38f;
        f.sunsetGold[2] = 0.16f;
        f.twilightBand = 0.6f;
        f.earthShadow[0] = 0.3f;
        f.earthShadow[1] = 0.3f;
        f.earthShadow[2] = 0.42f;
        f.earthShadowHeight = 0.1f;
        f.aureole[0] = 0.3f;
        f.aureole[1] = 0.2f;
        f.aureole[2] = 0.1f;
        f.aureoleWidth = 0.3f;
        f.mediumColor[0] = 0.4f;
        f.mediumColor[1] = 0.42f;
        f.mediumColor[2] = 0.45f;
        f.mediumDensity = 0.002f;
        f.mediumDepth = 250f;
        return f;
    }

    @Test
    void theShaderGivesTheNativeClosedForm() {
        FogSettings settings = haze();
        fog.settings(settings);
        assertEquals(0.004f, fog.settings().layers[0].density);
        FogFrame frame = evening();
        fog.update(frame);
        Vector3f surface = new Vector3f(0.2f, 0.5f, 0.3f);
        Vector3f[] rays = {
            new Vector3f(10f, 2f, 5f),         // inside the start distance
            new Vector3f(300f, 0f, 0f),        // level, toward the sun
            new Vector3f(-300f, 0.004f, 40f),  // all but level, away from it
            new Vector3f(200f, 180f, -150f),   // climbing out of the haze
            new Vector3f(90f, -70f, 60f),      // down through the base
            new Vector3f(-900f, 30f, 200f),    // into the far dissolve, under the Earth's shadow
            new Vector3f(2500f, 400f, 900f),   // past it
        };
        for (ShaderProgram program : new ShaderProgram[] {probe, second}) {
            for (Vector3f to : rays) {
                float[] expected = MasonAtmosphere.fogEval(settings, frame, to.x, to.y, to.z);
                float[] got = shade(program, to, surface, false);
                for (int c = 0; c < 3; c++) {
                    float want = surface.get(c) * expected[0] + expected[1 + c];
                    assertEquals(want, got[c], 2e-4f, "ray " + to + " channel " + c);
                }
            }
        }
        // masonApplyFog in scene space is the same mix, and inside the start distance (no medium, no
        // dissolve) the surface comes back bit for bit.
        float[] applied = shade(probe, rays[3], surface, true);
        float[] mixed = shade(probe, rays[3], surface, false);
        for (int c = 0; c < 3; c++) assertEquals(mixed[c], applied[c], 1e-6f);
        frame.mediumDensity = 0f;
        frame.flags = 0; // on screen now: an untouched surface must not take the tone curve's round trip
        fog.update(frame);
        Vector3f bright = new Vector3f(3.5f, 0.01f, 1.25f);
        float[] near = shade(probe, rays[0], bright, true);
        for (int c = 0; c < 3; c++) assertEquals(bright.get(c), near[c]);
        // On screen, a fully dissolved surface is the horizon as the tone map will show it: finite, positive.
        float[] far = shade(probe, rays[6], surface, true);
        for (int c = 0; c < 3; c++) assertTrue(far[c] > 0f && far[c] < 50f, "far channel " + c + " = " + far[c]);
    }

    @Test
    void oneUploadAFrameAndTheBindingIsRestored() {
        int other = glGenBuffers();
        glBindBuffer(GL_UNIFORM_BUFFER, other);
        fog.settings(haze());
        FogFrame frame = evening();
        long before = fog.uploads();
        fog.update(frame);
        assertEquals(before + 1, fog.uploads());
        fog.update(frame); // the same frame again: nothing to send
        assertEquals(before + 1, fog.uploads());
        frame.hazeScale = 0.5f;
        fog.update(frame);
        assertEquals(before + 2, fog.uploads());
        assertEquals(other, glGetInteger(GL_UNIFORM_BUFFER_BINDING));
        assertEquals(fog.buffer(), glGetIntegeri(GL_UNIFORM_BUFFER_BINDING, 3));
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        glDeleteBuffers(other);
        // Before any update the block holds "no fog".
        try (MasonAtmosphere.Fog fresh = MasonAtmosphere.createFog(5)) {
            ShaderProgram p = program();
            fresh.attach(p.getProgramId());
            Vector3f surface = new Vector3f(0.2f, 0.5f, 0.3f);
            float[] got = shade(p, new Vector3f(5000f, 10f, 0f), surface, true);
            for (int c = 0; c < 3; c++) assertEquals(surface.get(c), got[c]);
            p.cleanup();
        }
    }

    @Test
    void theGroundFogFollowsItsMap() {
        FogSettings settings = FogModelTest.groundFog();
        fog.settings(settings);
        // Something else on the map's unit and on unit 0: the update takes the one and leaves the other.
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        try (FogMap map = new FogMap(64, 8f)) {
            double[][] eyes = {{10.5, 73, -20.25}, {30, 74, -44}, {-70, 95, 10}, {-125, 66, 60}, {20, 71, -20}};
            for (double[] eye : eyes) {
                map.move((long) Math.floor(eye[0] / 8) - 32, (long) Math.floor(eye[2] / 8) - 32, FogModelTest::wood);
                FogFrame frame = FogModelTest.night(eye[0], (float) eye[1], eye[2]);
                fog.update(frame, map);
                assertEquals(GL_TEXTURE0, glGetInteger(GL_ACTIVE_TEXTURE));
                assertEquals(texture, glGetInteger(GL_TEXTURE_BINDING_2D));
                for (int i = 0; i < 48; i++) {
                    double yaw = Math.toRadians(i * 45 + 7), pitch = Math.toRadians(new double[] {-60, -20, -6, -1, 0, 15}[i / 8]);
                    float dist = new float[] {5f, 25f, 90f, 400f, 1e6f}[i % 5];
                    Vector3f dir = new Vector3f((float) (Math.cos(yaw) * Math.cos(pitch)), (float) Math.sin(pitch),
                        (float) (Math.sin(yaw) * Math.cos(pitch)));
                    float[] want = MasonAtmosphere.fogGroundEval(settings, frame, map, dir.x, dir.y, dir.z, dist);
                    probe.bind();
                    probe.setBool("uGround", true);
                    float[] got = shade(probe, new Vector3f(dir).mul(dist), new Vector3f(), true);
                    // The texture filters with 8 bits of fraction, the native side with all of them.
                    assertEquals(want[0], got[3], 0.012f, "eye " + eye[0] + " ray " + i);
                    for (int c = 0; c < 3; c++) assertEquals(want[1 + c], got[c], 0.002f, "eye " + eye[0] + " ray " + i);
                }
            }
            // The whole call: the surface behind the ground fog.
            FogFrame frame = FogModelTest.night(20, 71f, -20);
            frame.flags = FogFrame.SCENE_MIX;
            fog.update(frame, map);
            Vector3f surface = new Vector3f(0.2f, 0.5f, 0.3f);
            probe.bind();
            probe.setBool("uGround", false);
            float[] ground = MasonAtmosphere.fogGroundEval(settings, frame, map, 0f, 0f, 1f, 30f);
            float[] shown = shade(probe, new Vector3f(0f, 0f, 30f), surface, true);
            for (int c = 0; c < 3; c++) assertEquals(surface.get(c) * ground[0] + ground[1 + c], shown[c], 0.01f);
            // By day there is none, and the surface comes back bit for bit.
            frame.groundStrength = 0f;
            fog.update(frame, map);
            shown = shade(probe, new Vector3f(0f, 0f, 30f), surface, true);
            for (int c = 0; c < 3; c++) assertEquals(surface.get(c), shown[c]);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }
}
