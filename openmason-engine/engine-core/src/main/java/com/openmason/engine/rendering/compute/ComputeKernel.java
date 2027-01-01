package com.openmason.engine.rendering.compute;

import com.openmason.engine.abi.ComputeAbi;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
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

    private static final int UINT = ComputeAbi.MCP_UINT, INT = ComputeAbi.MCP_INT, FLOAT = ComputeAbi.MCP_FLOAT,
        VEC3 = ComputeAbi.MCP_VEC3, VEC4 = ComputeAbi.MCP_VEC4;

    private static final NativeApi API = ComputeAbi.API;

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
        return ComputeAbi.mcp_supported() != 0;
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
            String text = NativeApi.text(ComputeAbi.mcp_signature(source));
            if (text == null) throw new IllegalArgumentException(lastError());
            return text;
        }
    }

    /** @throws IllegalStateException when the driver refuses the program (its log is the message) */
    public ComputeKernel(String name, String glsl) {
        API.require();
        CendaRender.requireGl();
        this.name = name;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name), source = scratch.allocateFrom(glsl);
            ptr = ComputeAbi.mcp_create(cName, source);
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
        check(ComputeAbi.mcp_begin(live()));
    }

    /** Binds the program again that {@link #begin} found. */
    public void end() {
        check(ComputeAbi.mcp_end(live()));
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
        check(ComputeAbi.mcp_bind(live(), at, glBuffer, offset, bytes));
    }

    public void uniform1u(String uniform, int value) {
        int slot = slot(uniform, UINT, 0);
        check(ComputeAbi.mcp_set_uint(live(), slot, value));
    }

    public void uniform1i(String uniform, int value) {
        int slot = slot(uniform, INT, 0);
        check(ComputeAbi.mcp_set_int(live(), slot, value));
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
        check(ComputeAbi.mcp_dispatch(live(), elements));
    }

    public void dispatchGroups(int groups) {
        check(ComputeAbi.mcp_dispatch_groups(live(), groups));
    }

    /**
     * Runs the workgroups the GPU counted itself: three uints at {@code offset} in {@code glBuffer}, made visible
     * with {@code GL_COMMAND_BARRIER_BIT}.
     */
    public void dispatchIndirect(int glBuffer, long offset) {
        check(ComputeAbi.mcp_dispatch_indirect(live(), glBuffer, offset));
    }

    /** Deletes the program (context current). Idempotent. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            ComputeAbi.mcp_destroy(ptr);
        } finally {
            ptr = null;
            arena.close();
        }
    }

    private void setFloats(int slot, int count) {
        check(ComputeAbi.mcp_set_floats(live(), slot, floats, count));
    }

    private int binding(String buffer) {
        Integer known = buffers.get(buffer);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(buffer);
            int at = ComputeAbi.mcp_buffer(live(), cName);
            buffers.put(buffer, at);
            return at;
        }
    }

    private int slot(String uniform, int type, int array) {
        Integer known = uniforms.get(uniform);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(uniform);
            int slot = check(ComputeAbi.mcp_uniform(live(), cName, type, array));
            uniforms.put(uniform, slot);
            return slot;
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
            return NativeApi.text(ComputeAbi.mcp_last_error());
        } catch (Throwable t) {
            return "unknown error";
        }
    }
}
