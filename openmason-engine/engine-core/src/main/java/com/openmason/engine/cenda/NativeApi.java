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
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.nio.file.Path;

/**
 * One native API of the engine's library: finds the library, checks the API's ABI version and resolves its functions. The
 * classes generated from the C headers ({@code openmason-engine/bindgen}) each hold one; what uses them calls
 * {@link #require} before the first call. Without the library a call throws what {@code require} would.
 */
public final class NativeApi {

    private static final Logger LOGGER = LoggerFactory.getLogger(NativeApi.class);

    /** For short calls that take no lock and call nothing back: the thread stays a Java thread for the garbage collector. */
    public static final Linker.Option CRITICAL = Linker.Option.critical(false);
    /** The same, and Java arrays may be passed as they are. */
    public static final Linker.Option HEAP = Linker.Option.critical(true);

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
        return open(what, abiSymbol, expected, EngineLibrary.SPEC, " with openmason-engine/cenda/build-kernels.sh");
    }

    /** The same for an API in another library than the engine's core one. */
    public static NativeApi open(String what, String abiSymbol, int expected, NativeLibraryLocator.Spec library) {
        return open(what, abiSymbol, expected, library, "");
    }

    private static NativeApi open(String what, String abiSymbol, int expected, NativeLibraryLocator.Spec library, String how) {
        String failure;
        try {
            Path lib = NativeLibraryLocator.locate(library);
            if (lib == null) {
                failure = what + ": " + library.libraryName() + " not found; build it" + how;
            } else {
                SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                MemorySegment version = lookup.find(abiSymbol).orElseThrow(
                    () -> new IllegalStateException("the library has no " + abiSymbol));
                int have = (int) Linker.nativeLinker().downcallHandle(version,
                    FunctionDescriptor.of(ValueLayout.JAVA_INT)).invokeExact();
                if (have == expected) return new NativeApi(what, lookup, null);
                failure = what + " at " + lib + " has ABI " + have + " (expected " + expected
                    + "); rebuild it" + how;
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

    /**
     * Whether the library has {@code name}: for a function added without a new version, which a library built before it lacks.
     */
    public boolean has(String name) {
        return failure == null && lookup.find(name).isPresent();
    }

    /**
     * Where the function {@code name} is, for a C++ library in this process that needs the engine too: it takes the engine's
     * functions from the image this address lies in. By a name or a path it could load a second copy.
     *
     * @throws IllegalStateException when the API is unavailable or has no such function
     */
    public MemorySegment address(String name) {
        require();
        return lookup.find(name).orElseThrow(() -> new IllegalStateException(what + " has no " + name));
    }

    /** The function {@code name}; one that throws {@link #failure} when the API is unavailable. */
    public MethodHandle function(String name, FunctionDescriptor descriptor, Linker.Option... options) {
        if (failure != null) return unavailable(descriptor.toMethodType());
        return Linker.nativeLinker().downcallHandle(address(name), descriptor, options);
    }

    private MethodHandle unavailable(MethodType type) {
        try {
            MethodHandle why = MethodHandles.lookup().findStatic(NativeApi.class, "unavailable",
                MethodType.methodType(IllegalStateException.class, String.class)).bindTo(failure);
            MethodHandle thrower = MethodHandles.throwException(type.returnType(), IllegalStateException.class);
            return MethodHandles.dropArguments(MethodHandles.collectArguments(thrower, 0, why), 0, type.parameterList());
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
        }
    }

    private static IllegalStateException unavailable(String failure) {
        return new IllegalStateException(failure);
    }

    /**
     * A function pointer to {@code function}, good while {@code arena} is.
     *
     * @param caller the generated class's own lookup
     * @param type   its functional interface, whose method is {@code call}
     */
    public static <T> MemorySegment callback(MethodHandles.Lookup caller, Class<T> type, T function, FunctionDescriptor descriptor,
                                             Arena arena) {
        try {
            MethodHandle call = caller.findVirtual(type, "call", descriptor.toMethodType()).bindTo(function);
            return Linker.nativeLinker().upcallStub(call, descriptor, arena);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
        }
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
