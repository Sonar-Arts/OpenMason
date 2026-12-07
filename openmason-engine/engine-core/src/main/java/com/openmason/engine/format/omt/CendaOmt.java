package com.openmason.engine.format.omt;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.format.omo.CendaOmo;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * FFM symbols of the native {@code .omt} texture document ({@code co_omt_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/model.h}; the codec is {@code libomformat}'s {@code omo::omt}). The
 * functions belong to the model module, so the handshake is {@link CendaOmo}'s; only the method handles live here.
 * {@link OmtDocument} is the API; {@link OMTReader}, {@link OmtCompositor} and the editor's OMT serializer sit on it
 * (OpenMason #3).
 *
 * <p>No Java fallback: without the library {@link #isAvailable()} is false and reading or writing an OMT fails.
 */
final class CendaOmt {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final int ERR_ARG = -1;
    static final int ERR_RANGE = -2;

    // Struct sizes (model.h; static_asserts in model_abi.cpp).
    static final long INFO_BYTES = 16;
    static final long LAYER_BYTES = 40;
    static final long MAPPING_BYTES = 32;
    static final long MATERIAL_BYTES = 32;

    private static final String FAILURE;
    static final MethodHandle LAST_ERROR;
    static final MethodHandle BYTES_DATA;
    static final MethodHandle BYTES_SIZE;
    static final MethodHandle BYTES_DESTROY;
    static final MethodHandle CREATE;
    static final MethodHandle READ;
    static final MethodHandle DESTROY;
    static final MethodHandle WRITE;
    static final MethodHandle VERSION;
    static final MethodHandle SET_VERSION;
    static final MethodHandle INFO_GET;
    static final MethodHandle INFO_SET;
    static final MethodHandle LAYERS_GET;
    static final MethodHandle LAYERS_SET;
    static final MethodHandle MAPPINGS_GET;
    static final MethodHandle MAPPINGS_SET;
    static final MethodHandle MATERIALS_GET;
    static final MethodHandle MATERIALS_SET;
    static final MethodHandle ENTRY_COUNT;
    static final MethodHandle ENTRY_GET;
    static final MethodHandle ENTRY_SET;
    static final MethodHandle COMPOSITE;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            if (!CendaOmo.isAvailable()) {
                failure = CendaOmo.unavailableReason();
            } else {
                lookup = SymbolLookup.libraryLookup(CendaKernels.libraryPath().orElseThrow(), Arena.global());
            }
        } catch (Throwable t) {
            failure = "Cenda model module failed to load: " + t;
            lookup = null;
        }
        MethodHandle[] h = new MethodHandle[23];
        if (lookup != null) {
            try {
                h[0] = handle(lookup, "co_last_error", FunctionDescriptor.of(ADDR));
                h[1] = handle(lookup, "co_bytes_data", FunctionDescriptor.of(ADDR, ADDR));
                h[2] = handle(lookup, "co_bytes_size", FunctionDescriptor.of(I64, ADDR));
                h[3] = handle(lookup, "co_bytes_destroy", FunctionDescriptor.ofVoid(ADDR));
                h[4] = handle(lookup, "co_omt_create", FunctionDescriptor.of(ADDR));
                h[5] = handle(lookup, "co_omt_read", FunctionDescriptor.of(ADDR, ADDR, I64, ADDR));
                h[6] = handle(lookup, "co_omt_destroy", FunctionDescriptor.ofVoid(ADDR));
                h[7] = handle(lookup, "co_omt_write", FunctionDescriptor.of(ADDR, ADDR));
                h[8] = handle(lookup, "co_omt_version", FunctionDescriptor.of(ADDR, ADDR));
                h[9] = handle(lookup, "co_omt_set_version", FunctionDescriptor.of(I32, ADDR, ADDR));
                h[10] = handle(lookup, "co_omt_info_get", FunctionDescriptor.of(I32, ADDR, ADDR));
                h[11] = handle(lookup, "co_omt_info_set", FunctionDescriptor.of(I32, ADDR, ADDR));
                h[12] = handle(lookup, "co_omt_layers_get", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[13] = handle(lookup, "co_omt_layers_set", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[14] = handle(lookup, "co_omt_mappings_get", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[15] = handle(lookup, "co_omt_mappings_set", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[16] = handle(lookup, "co_omt_materials_get", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[17] = handle(lookup, "co_omt_materials_set", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
                h[18] = handle(lookup, "co_omt_entry_count", FunctionDescriptor.of(I32, ADDR));
                h[19] = handle(lookup, "co_omt_entry_get", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR, ADDR));
                h[20] = handle(lookup, "co_omt_entry_set", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I64));
                h[21] = handle(lookup, "co_omt_composite", FunctionDescriptor.of(I32, ADDR, ADDR, I32, I64, ADDR));
            } catch (Throwable t) {
                failure = "Cenda model module is too old for .omt (" + t.getMessage()
                    + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                h = new MethodHandle[23];
            }
        }
        FAILURE = failure;
        LAST_ERROR = h[0];
        BYTES_DATA = h[1];
        BYTES_SIZE = h[2];
        BYTES_DESTROY = h[3];
        CREATE = h[4];
        READ = h[5];
        DESTROY = h[6];
        WRITE = h[7];
        VERSION = h[8];
        SET_VERSION = h[9];
        INFO_GET = h[10];
        INFO_SET = h[11];
        LAYERS_GET = h[12];
        LAYERS_SET = h[13];
        MAPPINGS_GET = h[14];
        MAPPINGS_SET = h[15];
        MATERIALS_GET = h[16];
        MATERIALS_SET = h[17];
        ENTRY_COUNT = h[18];
        ENTRY_GET = h[19];
        ENTRY_SET = h[20];
        COMPOSITE = h[21];
    }

    private CendaOmt() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        return lookup.find(name)
            .map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("symbol missing: " + name));
    }

    static boolean isAvailable() {
        return FAILURE == null;
    }

    static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            return string((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    /** A native NUL-terminated string (owned by the library) as a Java string; NULL gives null. */
    static String string(MemorySegment cString) {
        if (cString == null || cString.equals(MemorySegment.NULL)) return null;
        return cString.reinterpret(Long.MAX_VALUE).getString(0);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
