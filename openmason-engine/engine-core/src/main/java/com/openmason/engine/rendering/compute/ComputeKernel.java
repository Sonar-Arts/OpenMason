package com.openmason.engine.rendering.compute;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import org.lwjgl.opengl.GL;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.util.HashMap;
import java.util.Map;

/**
 * A GL 4.3 compute program that knows its own inputs: the FFM binding of the engine's compute kernels
 * ({@code mason/compute.h}, {@code mcp_*}). Its GLSL declares buffers and uniforms one per line (the header shows the
 * form); they are bound and set here by those names, and a wrong name, type or array length throws
 * {@link IllegalArgumentException} instead of doing nothing.
 *
 * <p>One pass on the GL thread: {@link #begin}, any number of bind / set / dispatch, {@link #end} (restores the bound
 * program). Memory barriers stay with the caller: only it knows who reads the results.
 */
public final class ComputeKernel implements AutoCloseable {

    /** Must equal {@code MCP_ABI_VERSION} in compute.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final int UINT = 1, INT = 2, FLOAT = 3, VEC3 = 4, VEC4 = 5;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason compute kernels", "mcp_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mcp_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle SUPPORTED = API.function("mcp_supported", FunctionDescriptor.of(I32));
    private static final MethodHandle SIGNATURE = API.function("mcp_signature", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle CREATE = API.function("mcp_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
    private static final MethodHandle DESTROY = API.function("mcp_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle BUFFER = API.function("mcp_buffer", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle UNIFORM = API.function("mcp_uniform", FunctionDescriptor.of(I32, ADDR, ADDR, I32, I32));
    private static final MethodHandle BEGIN = API.function("mcp_begin", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle END = API.function("mcp_end", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle BIND = API.function("mcp_bind", FunctionDescriptor.of(I32, ADDR, I32, I32, I64, I64));
    private static final MethodHandle SET_UINT = API.function("mcp_set_uint", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle SET_INT = API.function("mcp_set_int", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle SET_FLOATS = API.function("mcp_set_floats",
        FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
    private static final MethodHandle DISPATCH = API.function("mcp_dispatch", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle DISPATCH_GROUPS = API.function("mcp_dispatch_groups",
        FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle DISPATCH_INDIRECT = API.function("mcp_dispatch_indirect",
        FunctionDescriptor.of(I32, ADDR, I32, I64));

    private final String name;
    private final Arena arena = Arena.ofConfined();
    private final Map<String, Integer> buffers = new HashMap<>();
    private final Map<String, Integer> uniforms = new HashMap<>();
    private MemorySegment floats = arena.allocate(ValueLayout.JAVA_FLOAT, 32);
    private MemorySegment ptr;

    /** Whether the current context can run compute kernels; false without a context. */
    public static boolean isSupported() {
        try {
            if (!API.available() || !GL.getCapabilities().OpenGL43) return false;
        } catch (IllegalStateException noContext) {
            return false;
        }
        CendaRender.requireGl();
        try {
            return (int) SUPPORTED.invokeExact() != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * What a kernel takes, read from its GLSL without a context, one per line: {@code local 64},
     * {@code buffer 0 meshes}, {@code uniform vec4 6 planes} (6 = array length, 0 = none).
     *
     * @throws IllegalArgumentException when its declarations cannot be read
     */
    public static String signature(String glsl) {
        API.require();
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment source = scratch.allocateFrom(glsl);
            String text = NativeApi.text((MemorySegment) SIGNATURE.invokeExact(source));
            if (text == null) throw new IllegalArgumentException(lastError());
            return text;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** @throws IllegalStateException when the driver refuses the program (its log is the message) */
    public ComputeKernel(String name, String glsl) {
        API.require();
        CendaRender.requireGl();
        this.name = name;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name), source = scratch.allocateFrom(glsl);
            ptr = (MemorySegment) CREATE.invokeExact(cName, source);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (ptr.equals(MemorySegment.NULL)) {
            arena.close();
            throw new IllegalStateException(lastError());
        }
    }

    public String name() {
        return name;
    }

    /** Saves the bound program and binds this one. */
    public void begin() {
        try {
            check((int) BEGIN.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Binds the program again that {@link #begin} found. */
    public void end() {
        try {
            check((int) END.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Whether the kernel takes a buffer of that name. */
    public boolean hasBuffer(String buffer) {
        return binding(buffer) >= 0;
    }

    public void bindBuffer(String buffer, int glBuffer) {
        bindBufferRange(buffer, glBuffer, 0L, 0L);
    }

    /** Binds {@code bytes} of a buffer from {@code offset} (aligned as the driver asks); 0 bytes = all of it. */
    public void bindBufferRange(String buffer, int glBuffer, long offset, long bytes) {
        int at = binding(buffer);
        if (at < 0) throw new IllegalArgumentException("kernel '" + name + "' has no buffer '" + buffer + "'");
        try {
            check((int) BIND.invokeExact(live(), at, glBuffer, offset, bytes));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void uniform1u(String uniform, int value) {
        int slot = slot(uniform, UINT, 0);
        try {
            check((int) SET_UINT.invokeExact(live(), slot, value));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void uniform1i(String uniform, int value) {
        int slot = slot(uniform, INT, 0);
        try {
            check((int) SET_INT.invokeExact(live(), slot, value));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void uniform1f(String uniform, float value) {
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 0, value);
        setFloats(slot(uniform, FLOAT, 0), 1);
    }

    public void uniform3f(String uniform, float x, float y, float z) {
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 0, x);
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 1, y);
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 2, z);
        setFloats(slot(uniform, VEC3, 0), 3);
    }

    public void uniform4f(String uniform, float x, float y, float z, float w) {
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 0, x);
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 1, y);
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 2, z);
        floats.setAtIndex(ValueLayout.JAVA_FLOAT, 3, w);
        setFloats(slot(uniform, VEC4, 0), 4);
    }

    /** Sets a whole {@code vec4} array: 4 floats per element. */
    public void uniform4fv(String uniform, float[] values) {
        int slot = slot(uniform, VEC4, values.length / 4);
        if (floats.byteSize() < values.length * 4L) floats = arena.allocate(ValueLayout.JAVA_FLOAT, values.length);
        MemorySegment.copy(values, 0, floats, ValueLayout.JAVA_FLOAT, 0, values.length);
        setFloats(slot, values.length);
    }

    /** Runs enough workgroups for {@code elements} threads. */
    public void dispatch(int elements) {
        try {
            check((int) DISPATCH.invokeExact(live(), elements));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void dispatchGroups(int groups) {
        try {
            check((int) DISPATCH_GROUPS.invokeExact(live(), groups));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Runs the workgroups the GPU counted itself: three uints at {@code offset} in {@code glBuffer}, made visible
     * with {@code GL_COMMAND_BARRIER_BIT}.
     */
    public void dispatchIndirect(int glBuffer, long offset) {
        try {
            check((int) DISPATCH_INDIRECT.invokeExact(live(), glBuffer, offset));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Deletes the program (context current). Idempotent. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            arena.close();
        }
    }

    private void setFloats(int slot, int count) {
        try {
            check((int) SET_FLOATS.invokeExact(live(), slot, floats, count));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private int binding(String buffer) {
        Integer known = buffers.get(buffer);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(buffer);
            int at = (int) BUFFER.invokeExact(live(), cName);
            buffers.put(buffer, at);
            return at;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private int slot(String uniform, int type, int array) {
        Integer known = uniforms.get(uniform);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(uniform);
            int slot = check((int) UNIFORM.invokeExact(live(), cName, type, array));
            uniforms.put(uniform, slot);
            return slot;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("kernel '" + name + "' is closed");
        return ptr;
    }

    private static int check(int result) {
        if (result < 0) throw new IllegalArgumentException(lastError());
        return result;
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            return "unknown error";
        }
    }
}
