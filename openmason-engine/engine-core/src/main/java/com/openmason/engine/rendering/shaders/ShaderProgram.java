package com.openmason.engine.rendering.shaders;

import org.joml.Matrix4f;
import org.joml.Vector2f;
import org.joml.Vector3f;
import org.joml.Vector4f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.HashMap;
import java.util.Map;

/**
 * A linked GL program: compile, link, bind, set uniforms by name. The native library does the work
 * ({@code mason/program.h}); this class keeps what a name's location is, so that a uniform costs one call.
 *
 * <p>There are two ways to set a uniform, which can be mixed on one program:
 * <ul>
 *   <li><b>Strict:</b> {@link #createUniform(String)} once, then the {@code setUniform(...)} overloads. They throw for a
 *       name that was never created, so a typing mistake shows at the call.</li>
 *   <li><b>Tolerant:</b> {@code setMat4/setVec3/setInt/...} look the name up on first use and do nothing for a uniform
 *       the driver reports as absent or optimised out.</li>
 * </ul>
 * Both set the program that is bound. GL thread only.
 *
 * <p>A compile error names the file and line of a source from {@link ShaderResourceLoader}, however it was put together.
 */
public class ShaderProgram {

    private static final Logger LOGGER = LoggerFactory.getLogger(ShaderProgram.class);

    /** Where a matrix goes to be set. */
    private static final MemorySegment MATRIX = Arena.global().allocate(16 * 4L, 16);

    private static final int ABSENT = -1;

    private final int programId;
    /** False for a program somebody else linked and deletes ({@link #adopt}). */
    private final boolean owned;
    /** What the driver said of each name asked for; a program never relinks, so {@link #ABSENT} is final. */
    private final Map<String, Integer> locations = new HashMap<>();

    private int vertexShaderId;
    private int fragmentShaderId;
    private boolean linked;
    private boolean deleted;

    public ShaderProgram() {
        this(MasonPrograms.create(), true);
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
        vertexShaderId = compile(shaderCode, MasonPrograms.VERTEX);
    }

    /** Compiles the fragment stage. */
    public void createFragmentShader(String shaderCode) {
        fragmentShaderId = compile(shaderCode, MasonPrograms.FRAGMENT);
    }

    private static int compile(String code, int kind) {
        int stage = MasonPrograms.stage(kind, code == null || code.isBlank() ? "" : code);
        if (stage == 0) throw failed(MasonPrograms.why());
        return stage;
    }

    private static RuntimeException failed(String message) {
        LOGGER.error(message);
        return new RuntimeException(message);
    }

    /** Links the stages that were compiled. Their shader objects are gone afterwards. */
    public void link() {
        if (linked) {
            LOGGER.warn("Shader program already linked (ID: {})", programId);
            return;
        }
        boolean ok = MasonPrograms.link(programId, vertexShaderId, fragmentShaderId);
        vertexShaderId = fragmentShaderId = 0;
        if (!ok) throw failed(MasonPrograms.why());
        String against = MasonPrograms.validate(programId);
        if (against != null) LOGGER.warn("Shader program validation warning (ID: {}): {}", programId, against);
        linked = true;
    }

    public void bind() {
        if (!linked) LOGGER.warn("Attempting to bind unlinked shader program (ID: {})", programId);
        MasonPrograms.use(programId);
    }

    public void unbind() {
        MasonPrograms.use(0);
    }

    public int getProgramId() {
        return programId;
    }

    // ------------------------------------------------------------------ uniforms, strict

    /** Looks {@code name} up, for {@code setUniform}. Warns when the program has no such uniform. */
    public void createUniform(String name) {
        if (name == null || name.isBlank()) {
            LOGGER.warn("Attempted to register null or empty uniform name");
            return;
        }
        int location = MasonPrograms.location(programId, name.trim());
        if (location < 0) LOGGER.warn("Could not find uniform: {}", name);
        locations.put(name.trim(), location < 0 ? ABSENT : location);
    }

    /** The location of a uniform that was created or set before, else -1. */
    public int getUniformLocation(String name) {
        return name == null ? ABSENT : locations.getOrDefault(name.trim(), ABSENT);
    }

    private int strict(String name) {
        int location = getUniformLocation(name);
        if (location < 0) throw failed("Failed to set uniform: '" + name + "' was not created (createUniform)");
        return location;
    }

    public void setUniform(String name, int value) {
        MasonPrograms.set(strict(name), value);
    }

    public void setUniform(String name, float value) {
        MasonPrograms.set(strict(name), value);
    }

    public void setUniform(String name, boolean value) {
        MasonPrograms.set(strict(name), value ? 1 : 0);
    }

    public void setUniform(String name, Vector2f value) {
        MasonPrograms.set(strict(name), value.x, value.y);
    }

    public void setUniform(String name, Vector3f value) {
        MasonPrograms.set(strict(name), value.x, value.y, value.z);
    }

    public void setUniform(String name, Vector4f value) {
        MasonPrograms.set(strict(name), value.x, value.y, value.z, value.w);
    }

    public void setUniform(String name, Matrix4f value) {
        set(strict(name), value);
    }

    private static void set(int location, Matrix4f value) {
        value.getToAddress(MATRIX.address());
        MasonPrograms.setMatrix(location, MATRIX);
    }

    // ------------------------------------------------------------------ uniforms, tolerant

    /** The uniform's location, or {@link #ABSENT}; asks the driver once. */
    private int tolerant(String name) {
        Integer location = locations.get(name.trim());
        if (location != null) return location;
        createUniform(name);
        return getUniformLocation(name);
    }

    public void setMat4(String name, Matrix4f matrix) {
        int location = tolerant(name);
        if (location >= 0) set(location, matrix);
    }

    public void setVec2(String name, Vector2f vector) {
        int location = tolerant(name);
        if (location >= 0) MasonPrograms.set(location, vector.x, vector.y);
    }

    public void setVec3(String name, Vector3f vector) {
        int location = tolerant(name);
        if (location >= 0) MasonPrograms.set(location, vector.x, vector.y, vector.z);
    }

    public void setVec4(String name, Vector4f vector) {
        int location = tolerant(name);
        if (location >= 0) MasonPrograms.set(location, vector.x, vector.y, vector.z, vector.w);
    }

    public void setInt(String name, int value) {
        int location = tolerant(name);
        if (location >= 0) MasonPrograms.set(location, value);
    }

    public void setBool(String name, boolean value) {
        setInt(name, value ? 1 : 0);
    }

    public void setFloat(String name, float value) {
        int location = tolerant(name);
        if (location >= 0) MasonPrograms.set(location, value);
    }

    /** Deletes the program and what is left of its stages. An adopted one is only unbound. */
    public void cleanup() {
        unbind();
        locations.clear();
        if (!owned || deleted) return;
        deleted = true;
        MasonPrograms.destroyStage(vertexShaderId);
        MasonPrograms.destroyStage(fragmentShaderId);
        vertexShaderId = fragmentShaderId = 0;
        MasonPrograms.destroy(programId);
    }
}
