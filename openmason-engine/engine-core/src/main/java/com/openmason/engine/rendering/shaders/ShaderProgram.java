package com.openmason.engine.rendering.shaders;

import org.joml.Matrix4f;
import org.joml.Vector2f;
import org.joml.Vector3f;
import org.joml.Vector4f;
import org.lwjgl.system.MemoryStack;

import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.logging.Level;
import java.util.logging.Logger;

import static org.lwjgl.opengl.GL20.*;

/**
 * A linked GL program: compile, link, bind, set uniforms by name.
 *
 * <p>There are two ways to set a uniform, which can be mixed on one program:
 * <ul>
 *   <li><b>Strict:</b> {@link #createUniform(String)} once, then the {@code setUniform(...)} overloads. They throw for a
 *       name that was never created, so a typing mistake shows at the call.</li>
 *   <li><b>Tolerant:</b> {@code setMat4/setVec3/setInt/...} look the name up on first use and do nothing for a uniform
 *       the driver reports as absent or optimised out.</li>
 * </ul>
 */
public class ShaderProgram {

    private static final Logger LOGGER = Logger.getLogger(ShaderProgram.class.getName());

    private final int programId;
    /** False for a program somebody else linked and deletes ({@link #adopt}). */
    private final boolean owned;
    private final Map<String, Integer> uniforms = new ConcurrentHashMap<>();
    /** Names the driver reported absent; a program never relinks, so a miss is final. */
    private final Set<String> missingUniforms = ConcurrentHashMap.newKeySet();

    private int vertexShaderId;
    private int fragmentShaderId;
    private boolean linked;
    private boolean deleted;

    public ShaderProgram() {
        this(glCreateProgram(), true);
        if (programId == 0) {
            throw new RuntimeException("Could not create shader program");
        }
    }

    private ShaderProgram(int programId, boolean owned) {
        this.programId = programId;
        this.owned = owned;
        this.linked = !owned;
    }

    /**
     * Wraps a program another owner linked (a native pass's: {@code CendaRender.Volume#marchProgram}), so a host
     * can set its uniforms through this class. {@link #cleanup()} leaves the GL program alone: its owner deletes it.
     */
    public static ShaderProgram adopt(int programId) {
        if (programId == 0) throw new IllegalArgumentException("no program to adopt");
        return new ShaderProgram(programId, false);
    }

    /** Compiles the vertex stage. */
    public void createVertexShader(String shaderCode) {
        vertexShaderId = compile(shaderCode, GL_VERTEX_SHADER, "vertex");
    }

    /** Compiles the fragment stage. */
    public void createFragmentShader(String shaderCode) {
        fragmentShaderId = compile(shaderCode, GL_FRAGMENT_SHADER, "fragment");
    }

    private static int compile(String code, int type, String stage) {
        if (code == null || code.isBlank()) {
            throw failed("Failed to create " + stage + " shader: its source is empty");
        }
        int id = glCreateShader(type);
        if (id == 0) {
            throw failed("Failed to create " + stage + " shader: no shader object");
        }
        glShaderSource(id, code);
        glCompileShader(id);
        if (glGetShaderi(id, GL_COMPILE_STATUS) == 0) {
            String log = glGetShaderInfoLog(id, 1024);
            glDeleteShader(id);
            throw failed("Failed to create " + stage + " shader: compilation failed: " + log);
        }
        return id;
    }

    private static RuntimeException failed(String message) {
        LOGGER.severe(message);
        return new RuntimeException(message);
    }

    /** Links the stages that were compiled. Their shader objects are gone afterwards. */
    public void link() {
        if (linked) {
            LOGGER.log(Level.WARNING, "Shader program already linked (ID: {0})", programId);
            return;
        }
        int[] stages = {vertexShaderId, fragmentShaderId};
        for (int id : stages) if (id != 0) glAttachShader(programId, id);
        glLinkProgram(programId);
        if (glGetProgrami(programId, GL_LINK_STATUS) == 0) {
            throw failed("Failed to link shader program: " + glGetProgramInfoLog(programId, 1024));
        }
        for (int id : stages) {
            if (id == 0) continue;
            glDetachShader(programId, id);
            glDeleteShader(id);
        }
        vertexShaderId = fragmentShaderId = 0;

        glValidateProgram(programId);
        if (glGetProgrami(programId, GL_VALIDATE_STATUS) == 0) {
            LOGGER.log(Level.WARNING, "Shader program validation warning (ID: {0}): {1}",
                    new Object[]{programId, glGetProgramInfoLog(programId, 1024)});
        }
        linked = true;
    }

    public void bind() {
        if (!linked) {
            LOGGER.log(Level.WARNING, "Attempting to bind unlinked shader program (ID: {0})", programId);
        }
        glUseProgram(programId);
    }

    public void unbind() {
        glUseProgram(0);
    }

    public int getProgramId() {
        return programId;
    }

    // ------------------------------------------------------------------ uniforms, strict

    /** Looks {@code name} up, for {@code setUniform}. Warns when the program has no such uniform. */
    public void createUniform(String name) {
        if (name == null || name.isBlank()) {
            LOGGER.warning("Attempted to register null or empty uniform name");
            return;
        }
        int location = glGetUniformLocation(programId, name.trim());
        if (location < 0) {
            LOGGER.log(Level.WARNING, "Could not find uniform: {0}", name);
            return;
        }
        uniforms.put(name.trim(), location);
    }

    /** The location of a uniform that was created or set before, else -1. */
    public int getUniformLocation(String name) {
        return name == null ? -1 : uniforms.getOrDefault(name.trim(), -1);
    }

    private int location(String name) {
        Integer location = name == null ? null : uniforms.get(name.trim());
        if (location == null) {
            throw failed("Failed to set uniform: '" + name + "' was not created (createUniform)");
        }
        return location;
    }

    public void setUniform(String name, int value) {
        glUniform1i(location(name), value);
    }

    public void setUniform(String name, float value) {
        glUniform1f(location(name), value);
    }

    public void setUniform(String name, boolean value) {
        glUniform1i(location(name), value ? 1 : 0);
    }

    public void setUniform(String name, Vector2f value) {
        glUniform2f(location(name), value.x, value.y);
    }

    public void setUniform(String name, Vector3f value) {
        glUniform3f(location(name), value.x, value.y, value.z);
    }

    public void setUniform(String name, Vector4f value) {
        glUniform4f(location(name), value.x, value.y, value.z, value.w);
    }

    public void setUniform(String name, Matrix4f value) {
        try (MemoryStack stack = MemoryStack.stackPush()) {
            glUniformMatrix4fv(location(name), false, value.get(stack.mallocFloat(16)));
        }
    }

    // ------------------------------------------------------------------ uniforms, tolerant

    /** Whether the program has {@code name}; asks the driver once. */
    private boolean known(String name) {
        if (uniforms.containsKey(name.trim())) return true;
        if (missingUniforms.contains(name)) return false;
        createUniform(name);
        if (uniforms.containsKey(name.trim())) return true;
        missingUniforms.add(name);
        return false;
    }

    public void setMat4(String name, Matrix4f matrix) {
        if (known(name)) setUniform(name, matrix);
    }

    public void setVec2(String name, Vector2f vector) {
        if (known(name)) setUniform(name, vector);
    }

    public void setVec3(String name, Vector3f vector) {
        if (known(name)) setUniform(name, vector);
    }

    public void setVec4(String name, Vector4f vector) {
        if (known(name)) setUniform(name, vector);
    }

    public void setInt(String name, int value) {
        if (known(name)) setUniform(name, value);
    }

    public void setBool(String name, boolean value) {
        if (known(name)) setUniform(name, value);
    }

    public void setFloat(String name, float value) {
        if (known(name)) setUniform(name, value);
    }

    /** Deletes the program and what is left of its stages. An adopted one is only unbound. */
    public void cleanup() {
        unbind();
        uniforms.clear();
        if (!owned || deleted) return;
        deleted = true;
        if (vertexShaderId != 0) glDeleteShader(vertexShaderId);
        if (fragmentShaderId != 0) glDeleteShader(fragmentShaderId);
        vertexShaderId = fragmentShaderId = 0;
        glDeleteProgram(programId);
    }
}
