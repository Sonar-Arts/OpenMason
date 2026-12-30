package com.openmason.engine.cenda;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;
import java.util.function.Supplier;

/**
 * One native API of the engine's library, opened by its binding: finds the library, checks the API's ABI version and
 * resolves its functions. A binding keeps one in a static field, takes its handles from {@link #function} into static
 * finals and calls {@link #require} before it uses them.
 */
public final class NativeApi {

    private static final Logger LOGGER = LoggerFactory.getLogger(NativeApi.class);

    private final String what;
    private final SymbolLookup lookup;
    private final String failure;

    private NativeApi(String what, SymbolLookup lookup, String failure) {
        this.what = what;
        this.lookup = lookup;
        this.failure = failure;
    }

    /**
     * @param what       the API's name in messages ("Mason culling")
     * @param abiSymbol  its {@code *_abi_version} function
     * @param expected   the version the binding was written for
     */
    public static NativeApi open(String what, String abiSymbol, int expected) {
        return open(what, abiSymbol, expected, () -> CendaKernels.libraryPath().orElse(null));
    }

    /** The same for an API in another library than the engine's core one. */
    public static NativeApi open(String what, String abiSymbol, int expected, NativeLibraryLocator.Spec library) {
        return open(what, abiSymbol, expected, () -> NativeLibraryLocator.locate(library));
    }

    private static NativeApi open(String what, String abiSymbol, int expected, Supplier<Path> library) {
        String failure;
        try {
            Path lib = library.get();
            if (lib == null) {
                failure = what + ": Open Mason native library not found; build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MemorySegment version = lookup.find(abiSymbol).orElseThrow(
                    () -> new IllegalStateException("the library has no " + abiSymbol));
                int have = (int) Linker.nativeLinker().downcallHandle(version,
                    FunctionDescriptor.of(ValueLayout.JAVA_INT)).invokeExact();
                if (have == expected) return new NativeApi(what, lookup, null);
                failure = what + " at " + lib + " has ABI " + have + " (expected " + expected
                    + "); rebuild with openmason-engine/cenda/build-kernels.sh";
            }
        } catch (Throwable t) {
            failure = what + " failed to load: " + t;
        }
        LOGGER.error(failure);
        return new NativeApi(what, null, failure);
    }

    public boolean available() {
        return failure == null;
    }

    /** Why the API is unavailable, or null. */
    public String failure() {
        return failure;
    }

    /** @throws IllegalStateException when the API is unavailable */
    public void require() {
        if (failure != null) throw new IllegalStateException(failure);
    }

    /** The function {@code name}, or null when the API is unavailable. */
    public MethodHandle function(String name, FunctionDescriptor descriptor) {
        if (failure != null) return null;
        MemorySegment symbol = lookup.find(name).orElseThrow(() -> new IllegalStateException(what + " has no " + name));
        return Linker.nativeLinker().downcallHandle(symbol, descriptor);
    }

    /** What a caught downcall failure is thrown on as. */
    public static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    /** A zero-terminated string the library returned, or null. */
    public static String text(MemorySegment address) {
        return address.equals(MemorySegment.NULL) ? null : address.reinterpret(Long.MAX_VALUE).getString(0);
    }
}
