package com.openmason.engine.rendering.particles.wire;

import com.openmason.engine.cenda.NativeApi;

import java.io.IOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;

/**
 * The functions of the native particle runtime ({@code mason/particles.h}, {@code mfx_*}, OpenMason #200) that the
 * classes of {@code rendering.particles} bind. Not exported: hosts use those classes.
 */
public final class ParticleApi {

    /** Must equal {@code MFX_ABI_VERSION} in particles.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    public static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    public static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    public static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    public static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    public static final AddressLayout ADDR = ValueLayout.ADDRESS;

    public static final int ERR_INVALID = -2, ERR_FORMAT = -3, ERR_STATE = -4, ERR_FULL = -7;

    private static final NativeApi API = NativeApi.open("Mason particles", "mfx_abi_version", EXPECTED_ABI);

    private static final MethodHandle LAST_ERROR = returning(ADDR, "mfx_last_error");
    private static final MethodHandle LAST_CODE = returning(I32, "mfx_last_code");
    private static final MethodHandle BYTES_DATA = returning(ADDR, "mfx_bytes_data", ADDR);
    private static final MethodHandle BYTES_SIZE = returning(I64, "mfx_bytes_size", ADDR);
    private static final MethodHandle BYTES_FREE = API.function("mfx_bytes_free", FunctionDescriptor.ofVoid(ADDR));

    // ---- documents ----
    public static final MethodHandle CHECK = status("mfx_check", I32, ADDR, I64);
    public static final MethodHandle DOCUMENT_READ = bytes("mfx_document_read", ADDR, I64);
    public static final MethodHandle DOCUMENT_WRITE = bytes("mfx_document_write", ADDR, I64);
    public static final MethodHandle DOCUMENT_JSON = bytes("mfx_document_json", ADDR, I64);
    public static final MethodHandle DOCUMENT_WITH_JSON = bytes("mfx_document_with_json", ADDR, I64, ADDR, I64);
    public static final MethodHandle EFFECTS_READ = bytes("mfx_effects_read", ADDR, I64, ADDR, I64);
    public static final MethodHandle EFFECTS_WRITE = bytes("mfx_effects_write", ADDR, I64);
    public static final MethodHandle EFFECT_WRITE = bytes("mfx_effect_write", ADDR, I64);
    public static final MethodHandle GRAPH_READ = bytes("mfx_graph_read", ADDR, I64);
    public static final MethodHandle GRAPH_WRITE = bytes("mfx_graph_write", ADDR, I64);
    public static final MethodHandle MIGRATE = bytes("mfx_migrate", ADDR, I64, ADDR, ADDR, I64, ADDR, I64, ADDR, I32);
    public static final MethodHandle SPRITE_DECODE = bytes("mfx_sprite_decode", ADDR, I64, ADDR, ADDR);
    public static final MethodHandle PRESETS = bytes("mfx_presets");

    // ---- sprites ----
    public static final MethodHandle SPRITES_CREATE = returning(ADDR, "mfx_sprites_create", I32);
    public static final MethodHandle SPRITES_DESTROY = nothing("mfx_sprites_destroy", ADDR);
    public static final MethodHandle SPRITES_ADD = status("mfx_sprites_add", ADDR, ADDR, I32, I32, ADDR);
    public static final MethodHandle SPRITES_PIXELS = returning(ADDR, "mfx_sprites_pixels", ADDR);
    public static final MethodHandle SPRITES_UPLOAD = status("mfx_sprites_upload", ADDR, ADDR);

    // ---- the particle system ----
    public static final MethodHandle SYSTEM_CREATE = returning(ADDR, "mfx_system_create", I32, I64);
    public static final MethodHandle SYSTEM_DESTROY = nothing("mfx_system_destroy", ADDR);
    public static final MethodHandle SYSTEM_COMPILE = status("mfx_system_compile", ADDR, ADDR, I64, ADDR, I32);
    public static final MethodHandle SYSTEM_REPLACE = status("mfx_system_replace", ADDR, I32, ADDR, I64, ADDR, I32);
    public static final MethodHandle SYSTEM_EFFECT_LIVE = status("mfx_system_effect_live", ADDR, I32);
    public static final MethodHandle SYSTEM_SPRITES = status("mfx_system_sprites", ADDR, ADDR);
    public static final MethodHandle SYSTEM_BURST = status("mfx_system_burst", ADDR, I32, F64, F64, F64, I32);
    public static final MethodHandle SYSTEM_BURST_TINTED =
            status("mfx_system_burst_tinted", ADDR, I32, F64, F64, F64, F32, F32, F32, I32, I32);
    public static final MethodHandle SYSTEM_UPDATE = status("mfx_system_update", ADDR, F32);
    public static final MethodHandle SYSTEM_CLEAR = status("mfx_system_clear", ADDR, I32);
    public static final MethodHandle SYSTEM_ANCHOR = status("mfx_system_anchor", ADDR, F64, F64, F64);
    public static final MethodHandle SYSTEM_VIEWER = status("mfx_system_viewer", ADDR, F64, F64, F64);
    public static final MethodHandle SYSTEM_NO_VIEWER = status("mfx_system_no_viewer", ADDR);
    public static final MethodHandle SYSTEM_WIND = status("mfx_system_wind", ADDR, F32, F32, F32);
    public static final MethodHandle SYSTEM_SEED = status("mfx_system_seed", ADDR, I64);
    public static final MethodHandle SYSTEM_COLLIDER = status("mfx_system_collider", ADDR, ADDR, ADDR);
    public static final MethodHandle SYSTEM_GPU = status("mfx_system_gpu", ADDR, I32);
    public static final MethodHandle SYSTEM_GPU_ON = status("mfx_system_gpu_on", ADDR);
    public static final MethodHandle SYSTEM_GET = status("mfx_system_get", ADDR, ADDR);
    public static final MethodHandle SYSTEM_PARTICLES = status("mfx_system_particles", ADDR, ADDR);
    public static final MethodHandle SYSTEM_ATTRIBUTE = returning(ADDR, "mfx_system_attribute", ADDR, ADDR);
    public static final MethodHandle SYSTEM_PROGRAM = bytes("mfx_system_program", ADDR, I32, I32, ADDR, ADDR);
    public static final MethodHandle SYSTEM_KERNEL = bytes("mfx_system_kernel", ADDR, I32, ADDR);

    // ---- emitters ----
    public static final MethodHandle EMITTER_CREATE = status("mfx_emitter_create", ADDR, I32, F64, F64, F64);
    public static final MethodHandle EMITTER_REMOVE = status("mfx_emitter_remove", ADDR, I32);
    public static final MethodHandle EMITTER_POSITION = status("mfx_emitter_position", ADDR, I32, F64, F64, F64);
    public static final MethodHandle EMITTER_DIRECTION = status("mfx_emitter_direction", ADDR, I32, F32, F32, F32);
    public static final MethodHandle EMITTER_RATE = status("mfx_emitter_rate", ADDR, I32, F32);
    public static final MethodHandle EMITTER_TINT = status("mfx_emitter_tint", ADDR, I32, I32);
    public static final MethodHandle EMITTER_DURATION = status("mfx_emitter_duration", ADDR, I32, F32, I32);
    public static final MethodHandle EMITTER_ACTIVE = status("mfx_emitter_active", ADDR, I32, I32);
    public static final MethodHandle EMITTER_BURST = status("mfx_emitter_burst", ADDR, I32, I32);
    public static final MethodHandle EMITTER_STATE = status("mfx_emitter_state", ADDR, I32);

    // ---- the FX world ----
    public static final MethodHandle WORLD_CREATE = returning(ADDR, "mfx_world_create", ADDR, I32);
    public static final MethodHandle WORLD_DESTROY = nothing("mfx_world_destroy", ADDR);
    public static final MethodHandle WORLD_COMPILE = status("mfx_world_compile", ADDR, ADDR, I64, ADDR, I32);
    public static final MethodHandle WORLD_PLAY = status("mfx_world_play", ADDR, I32, F64, F64, F64);
    public static final MethodHandle WORLD_STOP_ALL = status("mfx_world_stop_all", ADDR, F32);
    public static final MethodHandle WORLD_PHASE = status("mfx_world_phase", ADDR, I32, F32);
    public static final MethodHandle WORLD_OUTPUTS = returning(ADDR, "mfx_world_outputs", ADDR);
    public static final MethodHandle WORLD_LIGHTS = status("mfx_world_lights", ADDR, ADDR);
    public static final MethodHandle WORLD_GET = status("mfx_world_get", ADDR, ADDR);
    public static final MethodHandle INSTANCE_GET = status("mfx_instance_get", ADDR, I32, ADDR);
    public static final MethodHandle INSTANCE_MOVE = status("mfx_instance_move", ADDR, I32, F64, F64, F64);
    public static final MethodHandle INSTANCE_SET = status("mfx_instance_set", ADDR, I32, I32, F32, F32, F32, F32);
    public static final MethodHandle INSTANCE_VALUE = status("mfx_instance_value", ADDR, I32, I32, ADDR);
    public static final MethodHandle INSTANCE_RAISE = status("mfx_instance_raise", ADDR, I32, I32);
    public static final MethodHandle INSTANCE_STOP = status("mfx_instance_stop", ADDR, I32, F32);
    public static final MethodHandle INSTANCE_RELEASE = status("mfx_instance_release", ADDR, I32);
    public static final MethodHandle INSTANCE_RETARGET = status("mfx_instance_retarget", ADDR, I32, I32);

    // ---- drawing ----
    public static final MethodHandle BATCH_CREATE = returning(ADDR, "mfx_batch_create");
    public static final MethodHandle BATCH_DESTROY = nothing("mfx_batch_destroy", ADDR);
    public static final MethodHandle BATCH_PREPARE = status("mfx_batch_prepare", ADDR, ADDR, ADDR);
    public static final MethodHandle BATCH_PACK = status("mfx_batch_pack", ADDR, I64);
    public static final MethodHandle BATCH_GET = status("mfx_batch_get", ADDR, ADDR);
    public static final MethodHandle VERTEX_SOURCE = bytes("mfx_vertex_source", ADDR, ADDR, I32);
    public static final MethodHandle RENDERER_CREATE = returning(ADDR, "mfx_renderer_create", ADDR, ADDR);
    public static final MethodHandle RENDERER_DESTROY = nothing("mfx_renderer_destroy", ADDR);
    public static final MethodHandle RENDERER_PROGRAM = status("mfx_renderer_program", ADDR);
    public static final MethodHandle RENDERER_RESTORES = status("mfx_renderer_restores", ADDR, I32);
    public static final MethodHandle RENDERER_PREPARE = status("mfx_renderer_prepare", ADDR, ADDR, ADDR);
    public static final MethodHandle RENDERER_BEGIN = status("mfx_renderer_begin", ADDR, I32, I32);
    public static final MethodHandle RENDERER_END = status("mfx_renderer_end", ADDR);
    public static final MethodHandle RENDERER_GET = status("mfx_renderer_get", ADDR, ADDR);
    public static final MethodHandle RENDERER_BATCH = returning(ADDR, "mfx_renderer_batch", ADDR);
    public static final MethodHandle RENDERER_VOLUME = status("mfx_renderer_volume", ADDR, I32, I32, I32, I32, I32, I32, ADDR);
    public static final MethodHandle RENDERER_GROUND = status("mfx_renderer_ground", ADDR, F64, F64, F32, I32, I32, ADDR);
    public static final MethodHandle RENDERER_EVENTS = status("mfx_renderer_event_capacity", ADDR, I32);

    private ParticleApi() {
    }

    private static MethodHandle returning(MemoryLayout result, String name, MemoryLayout... arguments) {
        return API.function(name, FunctionDescriptor.of(result, arguments));
    }

    private static MethodHandle status(String name, MemoryLayout... arguments) {
        return returning(I32, name, arguments);
    }

    private static MethodHandle bytes(String name, MemoryLayout... arguments) {
        return returning(ADDR, name, arguments);
    }

    private static MethodHandle nothing(String name, MemoryLayout... arguments) {
        return API.function(name, FunctionDescriptor.ofVoid(arguments));
    }

    // ---- calling ----

    /** @throws IllegalStateException when the native library is missing or another version */
    public static void require() {
        API.require();
    }

    public static boolean available() {
        return API.available();
    }

    /** {@code result}, or what a negative one means as an exception. */
    public static int check(int result) {
        if (result < 0) throw failure(result);
        return result;
    }

    /** {@code made}, or why it is NULL as an exception. */
    public static MemorySegment made(MemorySegment made) {
        if (made.address() == 0) throw failure(lastCode());
        return made;
    }

    /** What to throw for {@code code}: the library's message. */
    public static RuntimeException failure(int code) {
        String why = lastError();
        return code == ERR_INVALID || code == -1 ? new IllegalArgumentException(why) : new IllegalStateException(why);
    }

    public static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static int lastCode() {
        try {
            return (int) LAST_CODE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public static RuntimeException rethrow(Throwable t) {
        return NativeApi.rethrow(t);
    }

    // ---- bytes ----

    /** A call that returns {@code mfx_bytes}. */
    @FunctionalInterface
    public interface BytesCall {
        MemorySegment run(Arena arena) throws Throwable;
    }

    /** What the call made. A refusal is an {@link IllegalArgumentException} (or {@link IllegalStateException}). */
    public static byte[] take(BytesCall call) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            return copy(made(call.run(arena)));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** {@link #take} for files and texts: whatever is wrong with them is an {@link IOException}. */
    public static byte[] read(BytesCall call) throws IOException {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment made = call.run(arena);
            if (made.address() == 0) throw new IOException(lastError());
            return copy(made);
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    public static String text(byte[] utf8) {
        return new String(utf8, StandardCharsets.UTF_8);
    }

    public static MemorySegment segment(Arena arena, byte[] bytes) {
        // Never NULL, so that an empty file is one that is there.
        MemorySegment out = arena.allocate(Math.max(1, bytes.length));
        MemorySegment.copy(bytes, 0, out, ValueLayout.JAVA_BYTE, 0, bytes.length);
        return out;
    }

    private static byte[] copy(MemorySegment bytes) throws Throwable {
        try {
            long size = (long) BYTES_SIZE.invokeExact(bytes);
            MemorySegment data = (MemorySegment) BYTES_DATA.invokeExact(bytes);
            return size == 0 ? new byte[0] : data.reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
        } finally {
            BYTES_FREE.invokeExact(bytes);
        }
    }

    /**
     * {@code made} as a segment that {@code destroy} frees with {@code arena}: an automatic one, so once nothing refers to
     * it any more. For what holds no GL objects: it may run on any thread.
     */
    public static MemorySegment owned(MemorySegment made, Arena arena, MethodHandle destroy) {
        return made(made).reinterpret(Long.MAX_VALUE, arena, s -> {
            try {
                destroy.invokeExact(s);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        });
    }
}
