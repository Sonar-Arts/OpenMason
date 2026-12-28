package com.openmason.engine.rendering.shaders;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.EnumMap;
import java.util.Map;

/**
 * Manages creation, compilation, and lifecycle of all viewport shaders.
 * Centralizes shader management following Single Responsibility Principle.
 *
 * <p>Each preset is built on the canonical {@link ShaderProgram} via its source-compilation
 * pipeline. Uniforms that callers read back as raw GL locations (via
 * {@link ShaderProgram#getUniformLocation(String)}) are explicitly registered with
 * {@link ShaderProgram#createUniform(String)}; uniforms set by name through the tolerant
 * {@code setMat4/setVec3/...} setters auto-register on first use and need no pre-declaration.
 */
public class ShaderManager {

    private static final Logger logger = LoggerFactory.getLogger(ShaderManager.class);

    private final Map<ShaderType, ShaderProgram> shaderPrograms = new EnumMap<>(ShaderType.class);
    private boolean initialized = false;

    /** The shared engine model renderer, created on first use (GL thread). */
    private com.openmason.engine.rendering.model.draw.ModelRenderer modelRenderer;

    /**
     * Initialize all shader programs.
     */
    public void initialize() {
        if (initialized) {
            logger.debug("Shader manager already initialized");
            return;
        }

        try {
            // Create all shader programs
            shaderPrograms.put(ShaderType.BASIC, createBasicShader());
            shaderPrograms.put(ShaderType.MATRIX, createMatrixShader());
            shaderPrograms.put(ShaderType.GIZMO, createGizmoShader());
            shaderPrograms.put(ShaderType.FACE, createFaceShader());
            shaderPrograms.put(ShaderType.VERTEX, createVertexShader());
            shaderPrograms.put(ShaderType.INFINITE_GRID, createInfiniteGridShader());

            initialized = true;
            logger.info("Shader manager initialized successfully - {} shader programs created", shaderPrograms.size());

        } catch (Exception e) {
            logger.error("Failed to initialize shader manager", e);
            cleanup();
            throw new RuntimeException("Shader manager initialization failed", e);
        }
    }

    /**
     * Get shader program by type.
     */
    public ShaderProgram getShaderProgram(ShaderType type) {
        if (!initialized) {
            throw new IllegalStateException("Shader manager not initialized");
        }
        ShaderProgram program = shaderPrograms.get(type);
        if (program == null) {
            throw new IllegalArgumentException("No shader program found for type: " + type);
        }
        return program;
    }

    /**
     * Build a canonical {@link ShaderProgram} from vertex + fragment source.
     */
    private ShaderProgram buildProgram(String vertexSource, String fragmentSource) {
        ShaderProgram program = new ShaderProgram();
        program.createVertexShader(vertexSource);
        program.createFragmentShader(fragmentSource);
        program.link();
        return program;
    }

    /**
     * Create basic shader for simple geometry (vertices, grid, test cube).
     * Uses intensity multiplier for hover highlighting (same pattern as gizmo shader).
     */
    private ShaderProgram createBasicShader() {
        logger.debug("Creating BASIC shader program");

        String vertexShaderSource = """
            #version 330 core
            layout (location = 0) in vec3 aPos;
            layout (location = 1) in vec3 aColor;

            uniform mat4 uMVPMatrix;
            uniform float uIntensity;

            out vec3 vertexColor;

            void main() {
                gl_Position = uMVPMatrix * vec4(aPos, 1.0);
                vertexColor = aColor * uIntensity;
            }
            """;

        String fragmentShaderSource = """
            #version 330 core
            in vec3 vertexColor;
            out vec4 FragColor;

            void main() {
                FragColor = vec4(vertexColor, 1.0);
            }
            """;

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);
        logger.debug("BASIC shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Create matrix shader with per-part transformation and texture support.
     */
    private ShaderProgram createMatrixShader() {
        logger.debug("Creating MATRIX shader program");

        String vertexShaderSource = """
            #version 330 core
            layout (location = 0) in vec3 aPos;
            layout (location = 1) in vec2 aTexCoord;

            uniform mat4 uMVPMatrix;     // View-Projection matrix (viewportCamera)
            uniform mat4 uModelMatrix;   // Model transformation matrix (per-part positioning)
            uniform mat4 uViewMatrix;    // View matrix for camera-relative shading
            uniform vec3 uColor;
            uniform bool uUseTexture;    // Whether to use texture or solid color

            out vec3 vertexColor;
            out vec2 TexCoord;
            out vec3 fragPosView;        // View-space position for flat shading

            void main() {
                vec4 worldPos = uModelMatrix * vec4(aPos, 1.0);
                gl_Position = uMVPMatrix * worldPos;
                vertexColor = uColor;
                TexCoord = aTexCoord;
                fragPosView = (uViewMatrix * worldPos).xyz;
            }
            """;

        String fragmentShaderSource = """
            #version 330 core
            in vec3 vertexColor;
            in vec2 TexCoord;
            in vec3 fragPosView;
            out vec4 FragColor;

            uniform sampler2D uTexture;
            uniform bool uUseTexture;

            void main() {
                // Compute flat face normal from view-space position derivatives
                vec3 normal = normalize(cross(dFdx(fragPosView), dFdy(fragPosView)));

                // Camera-relative directional light (slightly above-right in view space)
                vec3 lightDir = normalize(vec3(0.3, 0.5, 0.8));
                float diffuse = max(dot(normal, lightDir), 0.0);

                // Ambient + diffuse shading (Blender-style solid mode feel)
                float lighting = 0.45 + 0.55 * diffuse;

                if (uUseTexture) {
                    vec4 texColor = texture(uTexture, TexCoord);
                    // Discard fully transparent pixels so the back face
                    // (or background) shows through erased regions.
                    if (texColor.a < 0.01) {
                        discard;
                    }
                    FragColor = vec4(texColor.rgb * lighting, texColor.a);
                } else {
                    FragColor = vec4(vertexColor * lighting, 1.0);
                }
            }
            """;

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);

        // Register the uniforms that callers read back as raw GL locations
        // (ViewportRenderPipeline passes these locations into the block/item/SBT renderers).
        program.createUniform("uMVPMatrix");
        program.createUniform("uModelMatrix");
        program.createUniform("uTexture");
        program.createUniform("uUseTexture");

        logger.debug("MATRIX shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Create gizmo shader (isolated from model pipeline).
     */
    private ShaderProgram createGizmoShader() {
        logger.debug("Creating GIZMO shader program");

        String vertexShaderSource = """
            #version 330 core
            layout (location = 0) in vec3 aPos;

            uniform mat4 uMVPMatrix;
            uniform vec3 uColor;

            out vec3 vertexColor;

            void main() {
                gl_Position = uMVPMatrix * vec4(aPos, 1.0);
                vertexColor = uColor;
            }
            """;

        String fragmentShaderSource = """
            #version 330 core
            in vec3 vertexColor;
            out vec4 FragColor;

            void main() {
                FragColor = vec4(vertexColor, 1.0);
            }
            """;

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);
        logger.debug("GIZMO shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Create face selection shader with alpha transparency support.
     * Used for rendering face overlays with hover and selection highlighting.
     */
    private ShaderProgram createFaceShader() {
        logger.debug("Creating FACE shader program");

        String vertexShaderSource = """
            #version 330 core
            layout (location = 0) in vec3 aPos;

            uniform mat4 uMVPMatrix;
            uniform vec3 uColor;

            out vec3 vertexColor;

            void main() {
                gl_Position = uMVPMatrix * vec4(aPos, 1.0);
                vertexColor = uColor;
            }
            """;

        String fragmentShaderSource = """
            #version 330 core
            in vec3 vertexColor;
            out vec4 FragColor;

            uniform float uAlpha;  // Alpha transparency for face overlays

            void main() {
                FragColor = vec4(vertexColor, uAlpha);
            }
            """;

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);
        logger.debug("FACE shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Create vertex point shader that renders circles with outlines via gl_PointCoord.
     * Replaces square GL_POINTS with smooth anti-aliased circles for a modern look.
     */
    private ShaderProgram createVertexShader() {
        logger.debug("Creating VERTEX shader program");

        String vertexShaderSource = """
            #version 330 core
            layout (location = 0) in vec3 aPos;
            layout (location = 1) in vec3 aColor;

            uniform mat4 uMVPMatrix;
            uniform float uIntensity;
            uniform float uPointSize;

            out vec3 vertexColor;
            out float vIntensity;

            void main() {
                gl_Position = uMVPMatrix * vec4(aPos, 1.0);
                gl_PointSize = uPointSize;
                vertexColor = aColor;
                vIntensity = uIntensity;
            }
            """;

        String fragmentShaderSource = """
            #version 330 core
            in vec3 vertexColor;
            in float vIntensity;
            out vec4 FragColor;

            void main() {
                // gl_PointCoord: (0,0) top-left to (1,1) bottom-right of the point sprite
                vec2 coord = gl_PointCoord * 2.0 - 1.0; // remap to [-1, 1]
                float dist = length(coord);

                // Discard outside the circle
                if (dist > 1.0) {
                    discard;
                }

                // Crisp anti-aliased disc (Blender-style flat vertex dot, no glow)
                float alpha = 1.0 - smoothstep(0.8, 1.0, dist);

                // uIntensity acts as a mild brightener for transient states (hover)
                vec3 fillColor = clamp(vertexColor * vIntensity, 0.0, 1.0);

                // Thin contrast rim so dark dots stay readable on dark surfaces and
                // light dots stay readable on light surfaces
                float lum = dot(fillColor, vec3(0.299, 0.587, 0.114));
                vec3 rimColor = (lum < 0.5) ? vec3(0.7) : fillColor * 0.3;
                float rim = smoothstep(0.6, 0.85, dist);

                vec3 finalColor = mix(fillColor, rimColor, rim * 0.85);

                FragColor = vec4(finalColor, alpha);
            }
            """;

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);
        logger.debug("VERTEX shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Create infinite grid shader for procedurally generated infinite grid.
     * Renders a Blender-style infinite grid that fades with distance.
     */
    private ShaderProgram createInfiniteGridShader() {
        logger.debug("Creating INFINITE_GRID shader program");
        // Files, not strings: the C++ editor (cenda/apps/editor) draws the same grid from them.
        String vertexShaderSource = ShaderResourceLoader.load("/shaders/viewer/grid.vert");
        String fragmentShaderSource = ShaderResourceLoader.load("/shaders/viewer/grid.frag");

        ShaderProgram program = buildProgram(vertexShaderSource, fragmentShaderSource);
        logger.debug("INFINITE_GRID shader created - program: {}", program.getProgramId());
        return program;
    }

    /**
     * Clean up all shader resources.
     */
    /**
     * The engine model renderer shared by every model this manager's viewers draw
     * (the same draw path games use for entities). Compiled on first call, which
     * must be on the GL thread; released by {@link #cleanup()}.
     */
    public com.openmason.engine.rendering.model.draw.ModelRenderer modelRenderer() {
        if (modelRenderer == null) {
            modelRenderer = new com.openmason.engine.rendering.model.draw.ModelRenderer();
        }
        modelRenderer.initialize();
        return modelRenderer;
    }

    public void cleanup() {
        logger.debug("Cleaning up shader manager");
        if (modelRenderer != null) {
            modelRenderer.cleanup();
            modelRenderer = null;
        }
        for (ShaderProgram program : shaderPrograms.values()) {
            if (program != null) {
                program.cleanup();
            }
        }
        shaderPrograms.clear();
        initialized = false;
        logger.info("Shader manager cleanup complete");
    }

    /**
     * Check if shader manager is initialized.
     */
    public boolean isInitialized() {
        return initialized;
    }
}
