package com.openmason.engine.rendering.shaders;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;

/**
 * FFM binding of {@code mason/program.h} ({@code mpr_*}): the {@code #include} splice, GL programs and uniforms. Hosts use
 * {@link ShaderResourceLoader} and {@link ShaderProgram}.
 */
final class MasonPrograms {

    /** Must equal {@code MPR_ABI_VERSION} in program.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final int VERTEX = 0;
    static final int FRAGMENT = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason shader programs", "mpr_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mpr_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle SOURCE_CREATE = API.function("mpr_source_create", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle SOURCE_DESTROY = API.function("mpr_source_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle SOURCE_WANTS = API.function("mpr_source_wants", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle SOURCE_GIVE = API.function("mpr_source_give",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I64));
    private static final MethodHandle SOURCE_TEXT = API.function("mpr_source_text",
        FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle STAGE = API.function("mpr_stage", FunctionDescriptor.of(I32, I32, ADDR, I64));
    private static final MethodHandle STAGE_DESTROY = API.function("mpr_stage_destroy", FunctionDescriptor.ofVoid(I32));
    private static final MethodHandle CREATE = API.function("mpr_program_create", FunctionDescriptor.of(I32));
    private static final MethodHandle DESTROY = API.function("mpr_program_destroy", FunctionDescriptor.ofVoid(I32));
    private static final MethodHandle LINK = API.function("mpr_program_link", FunctionDescriptor.of(I32, I32, ADDR, I32));
    private static final MethodHandle VALIDATE = API.function("mpr_program_validate", FunctionDescriptor.of(ADDR, I32));
    private static final MethodHandle USE = API.function("mpr_program_use", FunctionDescriptor.ofVoid(I32));
    private static final MethodHandle LOCATION = API.function("mpr_uniform_location", FunctionDescriptor.of(I32, I32, ADDR));
    private static final MethodHandle SET_INT = API.function("mpr_uniform_int", FunctionDescriptor.ofVoid(I32, I32));
    private static final MethodHandle SET_FLOAT = API.function("mpr_uniform_float", FunctionDescriptor.ofVoid(I32, F32));
    private static final MethodHandle SET_VEC2 = API.function("mpr_uniform_vec2", FunctionDescriptor.ofVoid(I32, F32, F32));
    private static final MethodHandle SET_VEC3 = API.function("mpr_uniform_vec3",
        FunctionDescriptor.ofVoid(I32, F32, F32, F32));
    private static final MethodHandle SET_VEC4 = API.function("mpr_uniform_vec4",
        FunctionDescriptor.ofVoid(I32, F32, F32, F32, F32));
    private static final MethodHandle SET_MAT4 = API.function("mpr_uniform_mat4", FunctionDescriptor.ofVoid(I32, ADDR));

    private MasonPrograms() {
    }

    private static String lastError() throws Throwable {
        return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
    }

    /** The bytes of {@code path}, which has to exist. */
    interface Reader {
        byte[] read(String path);
    }

    /** {@code path} with its includes spliced in. */
    static String splice(String path, Reader files) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment source = (MemorySegment) SOURCE_CREATE.invokeExact(arena.allocateFrom(path));
            if (source.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
            try {
                String wanted;
                while ((wanted = NativeApi.text((MemorySegment) SOURCE_WANTS.invokeExact(source))) != null) {
                    byte[] text = files.read(wanted);
                    int ignored = (int) SOURCE_GIVE.invokeExact(source, arena.allocateFrom(wanted),
                        arena.allocateFrom(ValueLayout.JAVA_BYTE, text), (long) text.length);
                }
                MemorySegment size = arena.allocate(I64), why = arena.allocate(I32);
                MemorySegment text = (MemorySegment) SOURCE_TEXT.invokeExact(source, size, why);
                if (text.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
                return new String(text.reinterpret(size.get(I64, 0)).toArray(ValueLayout.JAVA_BYTE), StandardCharsets.UTF_8);
            } finally {
                SOURCE_DESTROY.invokeExact(source);
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A new GL program. */
    static int create() {
        API.require();
        CendaRender.requireGl();
        try {
            int program = (int) CREATE.invokeExact();
            if (program == 0) throw new RuntimeException("Could not create shader program: " + lastError());
            return program;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Compiles a stage; 0 when it has none, and {@link #why()} says what is wrong. */
    static int stage(int kind, String text) {
        try (Arena arena = Arena.ofConfined()) {
            byte[] utf8 = text.getBytes(StandardCharsets.UTF_8);
            return (int) STAGE.invokeExact(kind, arena.allocateFrom(ValueLayout.JAVA_BYTE, utf8), (long) utf8.length);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static String why() {
        try {
            return lastError();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void destroyStage(int stage) {
        try {
            STAGE_DESTROY.invokeExact(stage);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Links and deletes the stages. False when the driver refuses. */
    static boolean link(int program, int... stages) {
        try (Arena arena = Arena.ofConfined()) {
            return (int) LINK.invokeExact(program, arena.allocateFrom(I32, stages), stages.length) == 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** What the driver has against drawing with the program now, or null. */
    static String validate(int program) {
        try {
            return NativeApi.text((MemorySegment) VALIDATE.invokeExact(program));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void use(int program) {
        try {
            USE.invokeExact(program);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void destroy(int program) {
        try {
            DESTROY.invokeExact(program);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** -1 when the program has no such uniform. */
    static int location(int program, String name) {
        try (Arena arena = Arena.ofConfined()) {
            return (int) LOCATION.invokeExact(program, arena.allocateFrom(name));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void set(int location, int v) {
        try {
            SET_INT.invokeExact(location, v);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void set(int location, float v) {
        try {
            SET_FLOAT.invokeExact(location, v);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void set(int location, float x, float y) {
        try {
            SET_VEC2.invokeExact(location, x, y);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void set(int location, float x, float y, float z) {
        try {
            SET_VEC3.invokeExact(location, x, y, z);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static void set(int location, float x, float y, float z, float w) {
        try {
            SET_VEC4.invokeExact(location, x, y, z, w);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@code m}: 16 floats, column-major. */
    static void setMatrix(int location, MemorySegment m) {
        try {
            SET_MAT4.invokeExact(location, m);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
