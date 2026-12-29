package com.openmason.engine.format.omsc;

import com.openmason.engine.cenda.NativeApi;

import java.io.IOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.util.ArrayList;
import java.util.List;

/**
 * The FFM binding of the native {@code .omsc} codec ({@code mason/scene_file.h}, {@code msn_*}; the format's rules are in
 * {@code libomformat}). There is no Java fallback. The manifest crosses as JSON, the models as their bytes.
 *
 * <p>Used by one thread at a time. Close it.
 */
final class NativeScene implements AutoCloseable {

    /** Must equal {@code MSN_ABI_VERSION} in scene_file.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final NativeApi API = NativeApi.open("Mason scene files", "msn_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("msn_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle READ = API.function("msn_read", FunctionDescriptor.of(ADDR, ADDR, I64));
    private static final MethodHandle CREATE = API.function("msn_create", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle DESTROY = API.function("msn_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle MANIFEST = API.function("msn_manifest", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle MODEL = API.function("msn_model", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle WARNING = API.function("msn_warning", FunctionDescriptor.of(ADDR, ADDR, I32));
    private static final MethodHandle SET_MODEL = API.function("msn_set_model", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I64));
    private static final MethodHandle WRITE = API.function("msn_write", FunctionDescriptor.of(ADDR, ADDR, ADDR));

    private final MemorySegment scene;

    private NativeScene(MemorySegment scene) throws IOException {
        if (scene.equals(MemorySegment.NULL)) throw new IOException(lastError());
        this.scene = scene;
    }

    /** @throws IOException when it is no scene, or the native library is unavailable */
    static NativeScene read(byte[] archive) throws IOException {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            return new NativeScene((MemorySegment) READ.invokeExact(copy(arena, archive), (long) archive.length));
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** One to be written; its models' ids may be anything. */
    static NativeScene of(String manifest) throws IOException {
        requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            return new NativeScene((MemorySegment) CREATE.invokeExact(arena.allocateFrom(manifest)));
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** With every member filled in and its references checked. */
    String manifest() throws IOException {
        try {
            String text = NativeApi.text((MemorySegment) MANIFEST.invokeExact(scene));
            if (text == null) throw new IOException(lastError());
            return text;
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The bytes the archive has of a model, or null. */
    byte[] model(String id) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(I64);
            MemorySegment data = (MemorySegment) MODEL.invokeExact(scene, arena.allocateFrom(id), size);
            return data.equals(MemorySegment.NULL) ? null : data.reinterpret(size.get(I64, 0)).toArray(ValueLayout.JAVA_BYTE);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** What was wrong with the file and is no reason not to open it. */
    List<String> warnings() {
        List<String> out = new ArrayList<>();
        try {
            for (int i = 0; ; i++) {
                String text = NativeApi.text((MemorySegment) WARNING.invokeExact(scene, i));
                if (text == null) return out;
                out.add(text);
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    void setModel(String id, byte[] omo) throws IOException {
        int done;
        try (Arena arena = Arena.ofConfined()) {
            done = (int) SET_MODEL.invokeExact(scene, arena.allocateFrom(id), copy(arena, omo), (long) omo.length);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (done != 0) throw new IOException(lastError());
    }

    byte[] write() throws IOException {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(I64);
            MemorySegment data = (MemorySegment) WRITE.invokeExact(scene, size);
            if (data.equals(MemorySegment.NULL)) throw new IOException(lastError());
            return data.reinterpret(size.get(I64, 0)).toArray(ValueLayout.JAVA_BYTE);
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    @Override
    public void close() {
        try {
            DESTROY.invokeExact(scene);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static void requireAvailable() throws IOException {
        if (!API.available()) throw new IOException(API.failure());
    }

    private static MemorySegment copy(Arena arena, byte[] bytes) {
        MemorySegment out = arena.allocate(Math.max(1, bytes.length));
        MemorySegment.copy(bytes, 0, out, ValueLayout.JAVA_BYTE, 0, bytes.length);
        return out;
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
