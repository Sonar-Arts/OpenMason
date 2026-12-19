package com.openmason.engine.rendering.sky;

// Standard Library Imports
import java.io.IOException;
import java.io.InputStream;

// JOML Math Library
import org.joml.Matrix4f;
import org.joml.Vector3f;

// LWJGL OpenGL Static Imports
import static org.lwjgl.opengl.GL11.*;
import static org.lwjgl.opengl.GL13.*;
import static org.lwjgl.opengl.GL14.*;
import static org.lwjgl.opengl.GL15.*;
import static org.lwjgl.opengl.GL20.*;
import static org.lwjgl.opengl.GL30.*;

// Project Imports
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import com.openmason.engine.rendering.gl.PngTextureUploader;

/**
 * Renderer for procedural sky with sun and moon.
 * Renders a full-screen sky dome with atmospheric effects.
 *
 * <p>Sky color and sun direction are supplied per-frame by the caller (e.g. derived from a
 * game time-of-day system), keeping this renderer free of any game-world coupling.</p>
 */
public class SkyRenderer {

    /** Scratch for the render-space camera position uniform. */
    private final Vector3f scratchCameraPos = new Vector3f();

    // Sky dome geometry
    private int skyVAO;
    private int skyVBO;
    private int skyEBO;

    // Shader program for sky rendering
    private ShaderProgram skyShaderProgram;

    private static final String MOON_TEXTURE = "/textures/sky/moon.png";
    /** Texture unit the moon is bound on while the sky draws (restored afterwards). */
    private static final int MOON_TEXTURE_UNIT = 0;
    /**
     * First of the three units the atmosphere's tables are bound on while the sky draws (transmittance, sun and
     * moon sky views: 1, 2, 3; restored afterwards).
     */
    private static final int ATMOSPHERE_FIRST_UNIT = 1;
    private int moonTexture;
    /** The final pass's tone curve ({@code CX_TONEMAPPER_*}): the painted sky goes back through it. */
    private int toneMapper;

    /** The hand-painted sky's uniforms (sky.frag paintedSkyColor). */
    private static final String[] PAINTED_UNIFORMS = {"paintedSky", "horizonColor", "sunsetColor",
            "sunsetCoverage", "sunGlow", "sunColor", "earthShadowColor", "earthShadowHeight", "twilightBand",
            "aerosol", "aureole"};

    /** The physical sky's look-up tables (Earth's atmosphere), native: Cenda's cx_atmosphere. */
    private CendaRender.Atmosphere atmosphere;

    // Sky dome vertices (cube that will be expanded in vertex shader)
    private static final float[] SKY_VERTICES = {
        // Positions for a simple cube (will be expanded to sky dome in shader)
        -1.0f, -1.0f, -1.0f,
         1.0f, -1.0f, -1.0f,
         1.0f,  1.0f, -1.0f,
        -1.0f,  1.0f, -1.0f,
        -1.0f, -1.0f,  1.0f,
         1.0f, -1.0f,  1.0f,
         1.0f,  1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f
    };

    private static final int[] SKY_INDICES = {
        // Front face
        0, 1, 2, 2, 3, 0,
        // Back face
        4, 5, 6, 6, 7, 4,
        // Left face
        7, 3, 0, 0, 4, 7,
        // Right face
        1, 5, 6, 6, 2, 1,
        // Top face
        3, 2, 6, 6, 7, 3,
        // Bottom face
        0, 1, 5, 5, 4, 0
    };

    /**
     * Creates a new sky renderer and initializes OpenGL resources.
     */
    public SkyRenderer() {
        initializeOpenGLResources();
        initializeShaders();
        initializeMoonTexture();
        atmosphere = CendaRender.createAtmosphere();
    }

    /**
     * Initialize OpenGL buffers and vertex arrays for sky dome.
     */
    private void initializeOpenGLResources() {
        // Generate VAO
        skyVAO = glGenVertexArrays();
        glBindVertexArray(skyVAO);

        // Generate and bind VBO
        skyVBO = glGenBuffers();
        glBindBuffer(GL_ARRAY_BUFFER, skyVBO);
        glBufferData(GL_ARRAY_BUFFER, SKY_VERTICES, GL_STATIC_DRAW);

        // Generate and bind EBO
        skyEBO = glGenBuffers();
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, skyEBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, SKY_INDICES, GL_STATIC_DRAW);

        // Configure vertex attributes (position only)
        glVertexAttribPointer(0, 3, GL_FLOAT, false, 3 * Float.BYTES, 0);
        glEnableVertexAttribArray(0);

        // Unbind VAO
        glBindVertexArray(0);
    }

    /** The 64x64 pixel-art moon (alpha = disc), sampled texel by texel. */
    private void initializeMoonTexture() {
        try (InputStream in = getClass().getResourceAsStream(MOON_TEXTURE)) {
            if (in == null) {
                throw new IOException("Moon texture not found: " + MOON_TEXTURE);
            }
            moonTexture = new PngTextureUploader().upload(in.readAllBytes());
        } catch (IOException e) {
            throw new RuntimeException("Failed to load the moon texture", e);
        }
        if (moonTexture == 0) {
            throw new RuntimeException("Failed to decode the moon texture " + MOON_TEXTURE);
        }
    }

    /**
     * The tone curve the final pass draws with ({@link com.openmason.engine.rendering.postfx.PostFxSettings#TONEMAPPER_ACES}
     * or {@code TONEMAPPER_AGX}): the hand-painted sky, the stars and the moon are painted as screen colour and go
     * back through its inverse, so the sky shows the colours painted whichever curve is on. Default ACES.
     */
    public void setToneMapper(int toneMapper) {
        this.toneMapper = toneMapper == 1 ? 1 : 0;
    }

    /**
     * Initialize sky shaders using the ShaderProgram class.
     */
    private void initializeShaders() {
        skyShaderProgram = new ShaderProgram();

        try {
            // Load vertex shader
            String vertexShaderSource = loadShaderSource("/shaders/sky/sky.vert");
            skyShaderProgram.createVertexShader(vertexShaderSource);

            // Load fragment shader
            String fragmentShaderSource = loadShaderSource("/shaders/sky/sky.frag");
            skyShaderProgram.createFragmentShader(fragmentShaderSource);

            // Link shader program
            skyShaderProgram.link();

            // Create uniforms
            skyShaderProgram.createUniform("projectionMatrix");
            skyShaderProgram.createUniform("viewMatrix");
            skyShaderProgram.createUniform("cameraPosition");
            skyShaderProgram.createUniform("sunDirection");
            skyShaderProgram.createUniform("moonDirection");
            skyShaderProgram.createUniform("moonLight");
            skyShaderProgram.createUniform("zenithColor");
            skyShaderProgram.createUniform("daylight");
            skyShaderProgram.createUniform("seaHorizon");
            skyShaderProgram.createUniform("celestialPole");
            skyShaderProgram.createUniform("skyAngle");
            skyShaderProgram.createUniform("time");
            skyShaderProgram.createUniform("exposure");
            skyShaderProgram.createUniform("toneMapper");
            for (String painted : PAINTED_UNIFORMS) {
                skyShaderProgram.createUniform(painted);
            }
            // transmittanceLut, sunSkyView, moonSkyView, viewHeight and atmosphere.glsl's uniforms are set by
            // the native atmosphere (CendaRender.Atmosphere.bind).
            skyShaderProgram.createUniform("moonTexture");

        } catch (Exception e) {
            throw new RuntimeException("Failed to initialize sky shaders", e);
        }
    }

    /**
     * Load shader source code from resources.
     */
    private String loadShaderSource(String resourcePath) {
        // Resolves #include, which sky.frag uses for the shared tone curve.
        return ShaderResourceLoader.load(resourcePath);
    }

    /**
     * Render the sky dome, the sun and the moon with dynamic time-of-day lighting.
     * Should be called first in the rendering pipeline, before world geometry.
     *
     * @param projectionMatrix The projection matrix
     * @param viewMatrix       The view matrix
     * @param cameraPosition   The camera position
     * @param sky              This frame's sky colours, sun and moon
     */
    public void renderSky(Matrix4f projectionMatrix, Matrix4f viewMatrix, Vector3f cameraPosition,
                          SkyParams sky) {
        atmosphere.update(sky.sunDirection().y, sky.moonDirection().y, sky.viewAltitude());

        // Save current OpenGL state
        boolean depthTestEnabled = glIsEnabled(GL_DEPTH_TEST);
        boolean cullFaceEnabled = glIsEnabled(GL_CULL_FACE);
        boolean blendEnabled = glIsEnabled(GL_BLEND);
        boolean depthMaskEnabled = glGetBoolean(GL_DEPTH_WRITEMASK);
        int currentDepthFunc = glGetInteger(GL_DEPTH_FUNC);
        int currentBlendSrc = glGetInteger(GL_BLEND_SRC);
        int currentBlendDst = glGetInteger(GL_BLEND_DST);

        // Configure OpenGL state for sky rendering
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL); // Sky should be rendered at maximum depth
        glDisable(GL_CULL_FACE); // Render both sides of sky dome
        glDisable(GL_BLEND); // Sky doesn't need blending
        // No depth writes: the cleared 1.0 already says "sky". The xyww trick
        // rounds some dome pixels to just under 1.0, and passes that read scene
        // depth (clouds) took those for a surface at the far plane, cutting
        // distant clouds into a comb that crawled as the camera moved.
        glDepthMask(false);

        // Use sky shader
        skyShaderProgram.bind();

        // Set uniforms
        skyShaderProgram.setUniform("projectionMatrix", projectionMatrix);
        skyShaderProgram.setUniform("viewMatrix", viewMatrix);
        // Render space: the sky dome is built as cameraPosition + aPos * 1000 in
        // the vertex stage, and is drawn through the render-space view matrix.
        skyShaderProgram.setUniform("cameraPosition",
                RenderOrigin.toRender(cameraPosition, scratchCameraPos));
        skyShaderProgram.setUniform("sunDirection", sky.sunDirection());
        skyShaderProgram.setUniform("moonDirection", sky.moonDirection());
        skyShaderProgram.setUniform("moonLight", sky.moonLight());
        skyShaderProgram.setUniform("zenithColor", sky.zenithColor());
        skyShaderProgram.setUniform("daylight", sky.daylight());
        skyShaderProgram.setUniform("seaHorizon", sky.seaHorizon());
        skyShaderProgram.setUniform("celestialPole", sky.celestialPole());
        skyShaderProgram.setUniform("skyAngle", sky.skyAngle());
        skyShaderProgram.setUniform("time", sky.time());
        skyShaderProgram.setUniform("exposure", sky.exposure());
        skyShaderProgram.setUniform("toneMapper", toneMapper);
        skyShaderProgram.setUniform("paintedSky", sky.paintedSky());
        skyShaderProgram.setUniform("horizonColor", sky.horizonColor());
        skyShaderProgram.setUniform("sunsetColor", sky.sunsetColor());
        skyShaderProgram.setUniform("sunsetCoverage", sky.sunsetCoverage());
        skyShaderProgram.setUniform("sunGlow", sky.sunGlow());
        skyShaderProgram.setUniform("sunColor", sky.sunColor());
        skyShaderProgram.setUniform("earthShadowColor", sky.earthShadowColor());
        skyShaderProgram.setUniform("earthShadowHeight", sky.earthShadowHeight());
        skyShaderProgram.setUniform("twilightBand", sky.twilightBand());
        skyShaderProgram.setUniform("aerosol", sky.aerosol());
        skyShaderProgram.setUniform("aureole", sky.aureole());
        skyShaderProgram.setUniform("moonTexture", MOON_TEXTURE_UNIT);

        int previousUnit = glGetInteger(GL_ACTIVE_TEXTURE);
        glActiveTexture(GL_TEXTURE0 + MOON_TEXTURE_UNIT);
        int previousMoonUnitTexture = glGetInteger(GL_TEXTURE_BINDING_2D);
        glBindTexture(GL_TEXTURE_2D, moonTexture);
        // The atmosphere's uniforms and its tables on units 1-3 (their bindings kept for unbind).
        atmosphere.bind(skyShaderProgram.getProgramId(), ATMOSPHERE_FIRST_UNIT);

        // Bind sky VAO and render
        glBindVertexArray(skyVAO);
        glDrawElements(GL_TRIANGLES, SKY_INDICES.length, GL_UNSIGNED_INT, 0);
        glBindVertexArray(0);

        atmosphere.unbind();
        glActiveTexture(GL_TEXTURE0 + MOON_TEXTURE_UNIT);
        glBindTexture(GL_TEXTURE_2D, previousMoonUnitTexture);
        glActiveTexture(previousUnit);

        // Unbind shader
        skyShaderProgram.unbind();

        // Restore previous OpenGL state
        if (depthTestEnabled) {
            glEnable(GL_DEPTH_TEST);
        } else {
            glDisable(GL_DEPTH_TEST);
        }

        if (cullFaceEnabled) {
            glEnable(GL_CULL_FACE);
        } else {
            glDisable(GL_CULL_FACE);
        }

        if (blendEnabled) {
            glEnable(GL_BLEND);
            glBlendFunc(currentBlendSrc, currentBlendDst);
        } else {
            glDisable(GL_BLEND);
        }

        glDepthMask(depthMaskEnabled);
        glDepthFunc(currentDepthFunc);
    }

    /**
     * Clean up OpenGL resources.
     */
    public void cleanup() {
        if (skyShaderProgram != null) {
            skyShaderProgram.cleanup();
        }
        if (moonTexture != 0) {
            glDeleteTextures(moonTexture);
        }
        if (atmosphere != null) {
            atmosphere.close();
            atmosphere = null;
        }

        if (skyVAO != 0) {
            glDeleteVertexArrays(skyVAO);
        }
        if (skyVBO != 0) {
            glDeleteBuffers(skyVBO);
        }
        if (skyEBO != 0) {
            glDeleteBuffers(skyEBO);
        }
    }
}
