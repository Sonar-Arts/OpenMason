package com.openmason.engine.toolcatalog;

import com.openmason.engine.cenda.CendaKernels;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;

/**
 * FFM symbols of the Cenda tool catalog ({@code ct_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/tool_catalog.h}; OpenMason #176). Only the handshake and the method
 * handles live here; {@link ToolCatalog} is the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code ct_abi_version} handshake,
 * {@link #isAvailable()} is false and creating a catalog throws.
 */
public final class CendaToolCatalog {

    private static final Logger LOGGER = LoggerFactory.getLogger(CendaToolCatalog.class);

    /** Must equal {@code CT_ABI_VERSION} in tool_catalog.h (build-kernels.sh checks both sides). */
    static final int EXPECTED_ABI = 1;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final int OK = 0;
    static final int ERR_ARG = -1;
    static final int ERR_STATE = -2;
    static final int ERR_FORMAT = -3;
    static final int ERR_UNKNOWN = -4;
    static final int ERR_INVALID = -5;

    static final int GROUP_CORE = 1;
    static final int CALL_LIST_CHANGED = 1;

    private static final String FAILURE;
    static final MethodHandle LAST_ERROR;
    static final MethodHandle TEXT_DATA;
    static final MethodHandle TEXT_SIZE;
    static final MethodHandle TEXT_DESTROY;
    static final MethodHandle CREATE;
    static final MethodHandle DESTROY;
    static final MethodHandle ADD_GROUP;
    static final MethodHandle ADD_TOOL;
    static final MethodHandle ADD_PROFILE;
    static final MethodHandle SEAL;
    static final MethodHandle GROUP_COUNT;
    static final MethodHandle TOOL_COUNT;
    static final MethodHandle GROUP_BYTES;
    static final MethodHandle DEFAULT_TOOL_COUNT;
    static final MethodHandle DEFAULT_BYTES;
    static final MethodHandle IS_META;
    static final MethodHandle TOOL_GROUP;
    static final MethodHandle SESSION_OPEN;
    static final MethodHandle SESSION_CLOSE;
    static final MethodHandle SESSION_COUNT;
    static final MethodHandle TOOLS_LIST;
    static final MethodHandle META_CALL;
    static final MethodHandle RESOLVE_CALL;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Cenda library not found; build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MethodHandle abi = Linker.nativeLinker().downcallHandle(
                    lookup.find("ct_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no tool catalog (ct_abi_version missing)")),
                    FunctionDescriptor.of(I32));
                int have = (int) abi.invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Cenda tool catalog at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                } else {
                    LOGGER.info("Cenda tool catalog (ABI {}) loaded from {}", have, lib);
                }
            }
        } catch (Throwable t) {
            failure = "Cenda tool catalog failed to load: " + t;
            lookup = null;
        }
        if (failure != null) LOGGER.warn("Tool catalog unavailable: {}", failure);
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "ct_last_error", FunctionDescriptor.of(ADDR));
        TEXT_DATA = handle(lookup, "ct_text_data", FunctionDescriptor.of(ADDR, ADDR));
        TEXT_SIZE = handle(lookup, "ct_text_size", FunctionDescriptor.of(I64, ADDR));
        TEXT_DESTROY = handle(lookup, "ct_text_destroy", FunctionDescriptor.ofVoid(ADDR));
        CREATE = handle(lookup, "ct_catalog_create", FunctionDescriptor.of(ADDR));
        DESTROY = handle(lookup, "ct_catalog_destroy", FunctionDescriptor.ofVoid(ADDR));
        ADD_GROUP = handle(lookup, "ct_catalog_add_group", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32));
        ADD_TOOL = handle(lookup, "ct_catalog_add_tool", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, ADDR, I64));
        ADD_PROFILE = handle(lookup, "ct_catalog_add_profile", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
        SEAL = handle(lookup, "ct_catalog_seal", FunctionDescriptor.of(I32, ADDR));
        GROUP_COUNT = handle(lookup, "ct_catalog_group_count", FunctionDescriptor.of(I32, ADDR));
        TOOL_COUNT = handle(lookup, "ct_catalog_tool_count", FunctionDescriptor.of(I32, ADDR));
        GROUP_BYTES = handle(lookup, "ct_catalog_group_bytes", FunctionDescriptor.of(I64, ADDR, ADDR));
        DEFAULT_TOOL_COUNT = handle(lookup, "ct_catalog_default_tool_count", FunctionDescriptor.of(I32, ADDR));
        DEFAULT_BYTES = handle(lookup, "ct_catalog_default_bytes", FunctionDescriptor.of(I64, ADDR));
        IS_META = handle(lookup, "ct_catalog_is_meta", FunctionDescriptor.of(I32, ADDR, ADDR));
        TOOL_GROUP = handle(lookup, "ct_catalog_tool_group", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        SESSION_OPEN = handle(lookup, "ct_session_open", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
        SESSION_CLOSE = handle(lookup, "ct_session_close", FunctionDescriptor.of(I32, ADDR, ADDR));
        SESSION_COUNT = handle(lookup, "ct_session_count", FunctionDescriptor.of(I32, ADDR));
        TOOLS_LIST = handle(lookup, "ct_tools_list", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        META_CALL = handle(lookup, "ct_meta_call", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR, ADDR, I64, ADDR, ADDR));
        RESOLVE_CALL = handle(lookup, "ct_resolve_call", FunctionDescriptor.of(ADDR, ADDR, ADDR, I64, ADDR));
    }

    private CendaToolCatalog() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name)
            .map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("Cenda tool catalog symbol missing: " + name));
    }

    /** True when the native catalog loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native catalog is unavailable, or null. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (FAILURE != null) throw new IllegalStateException("Cenda tool catalog unavailable: " + FAILURE);
    }

    /** The calling thread's last error (read right after the failing call, on the same thread). */
    static String lastError() {
        try {
            return ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(1 << 20).getString(0, StandardCharsets.UTF_8);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    /** Copies a {@code ct_text} out and destroys it; null for a NULL handle. */
    static String takeText(MemorySegment text) throws Throwable {
        if (text == null || text.equals(MemorySegment.NULL)) return null;
        try {
            long size = (long) TEXT_SIZE.invokeExact(text);
            MemorySegment data = ((MemorySegment) TEXT_DATA.invokeExact(text)).reinterpret(size);
            return new String(data.toArray(ValueLayout.JAVA_BYTE), StandardCharsets.UTF_8);
        } finally {
            TEXT_DESTROY.invokeExact(text);
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
