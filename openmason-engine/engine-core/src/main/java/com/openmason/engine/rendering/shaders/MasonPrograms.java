package com.openmason.engine.rendering.shaders;

import com.openmason.engine.abi.ProgramAbi;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;

/**
 * FFM binding of {@code mason/program.h} ({@code mpr_*}): the {@code #include} splice, GL programs and uniforms. Hosts use
 * {@link ShaderResourceLoader} and {@link ShaderProgram}.
 */
final class MasonPrograms {

    static final int VERTEX = ProgramAbi.MPR_VERTEX;
    static final int FRAGMENT = ProgramAbi.MPR_FRAGMENT;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = ProgramAbi.API;

    private MasonPrograms() {
    }

    private static String lastError() {
        return NativeApi.text(ProgramAbi.mpr_last_error());
    }

    /** The bytes of {@code path}, which has to exist. */
    interface Reader {
        byte[] read(String path);
    }

    /** {@code path} with its includes spliced in. */
    static String splice(String path, Reader files) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment source = ProgramAbi.mpr_source_create(arena.allocateFrom(path));
            if (source.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
            try {
                String wanted;
                while ((wanted = NativeApi.text(ProgramAbi.mpr_source_wants(source))) != null) {
                    byte[] text = files.read(wanted);
                    ProgramAbi.mpr_source_give(source, arena.allocateFrom(wanted),
                        arena.allocateFrom(ValueLayout.JAVA_BYTE, text), (long) text.length);
                }
                MemorySegment size = arena.allocate(I64), why = arena.allocate(I32);
                MemorySegment text = ProgramAbi.mpr_source_text(source, size, why);
                if (text.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
                return new String(text.reinterpret(size.get(I64, 0)).toArray(ValueLayout.JAVA_BYTE), StandardCharsets.UTF_8);
            } finally {
                ProgramAbi.mpr_source_destroy(source);
            }
        }
    }

    /** A new GL program. */
    static int create() {
        API.require();
        CendaRender.requireGl();
        int program = ProgramAbi.mpr_program_create();
        if (program == 0) throw new RuntimeException("Could not create shader program: " + lastError());
        return program;
    }

    /** Compiles a stage; 0 when it has none, and {@link #why()} says what is wrong. */
    static int stage(int kind, String text) {
        try (Arena arena = Arena.ofConfined()) {
            byte[] utf8 = text.getBytes(StandardCharsets.UTF_8);
            return ProgramAbi.mpr_stage(kind, arena.allocateFrom(ValueLayout.JAVA_BYTE, utf8), (long) utf8.length);
        }
    }

    static String why() {
        return lastError();
    }

    static void destroyStage(int stage) {
        ProgramAbi.mpr_stage_destroy(stage);
    }

    /** Links and deletes the stages. False when the driver refuses. */
    static boolean link(int program, int... stages) {
        try (Arena arena = Arena.ofConfined()) {
            return ProgramAbi.mpr_program_link(program, arena.allocateFrom(I32, stages), stages.length) == 0;
        }
    }

    /** What the driver has against drawing with the program now, or null. */
    static String validate(int program) {
        return NativeApi.text(ProgramAbi.mpr_program_validate(program));
    }

    static void use(int program) {
        ProgramAbi.mpr_program_use(program);
    }

    static void destroy(int program) {
        ProgramAbi.mpr_program_destroy(program);
    }

    /** -1 when the program has no such uniform. */
    static int location(int program, String name) {
        try (Arena arena = Arena.ofConfined()) {
            return ProgramAbi.mpr_uniform_location(program, arena.allocateFrom(name));
        }
    }

    static void set(int location, int v) {
        ProgramAbi.mpr_uniform_int(location, v);
    }

    static void set(int location, float v) {
        ProgramAbi.mpr_uniform_float(location, v);
    }

    static void set(int location, float x, float y) {
        ProgramAbi.mpr_uniform_vec2(location, x, y);
    }

    static void set(int location, float x, float y, float z) {
        ProgramAbi.mpr_uniform_vec3(location, x, y, z);
    }

    static void set(int location, float x, float y, float z, float w) {
        ProgramAbi.mpr_uniform_vec4(location, x, y, z, w);
    }

    /** {@code m}: 16 floats, column-major. */
    static void setMatrix(int location, MemorySegment m) {
        ProgramAbi.mpr_uniform_mat4(location, m);
    }
}
