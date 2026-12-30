package com.openmason.engine.input;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;

/** The {@code mip_*} functions of {@code mason/input.h}. */
final class MasonInput {

    /** Must equal {@code MIP_ABI_VERSION} in input.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason input", "mip_abi_version", EXPECTED_ABI);

    static final MethodHandle MAP_CREATE = of("mip_map_create", ADDR, ADDR, I32);
    static final MethodHandle MAP_COPY = of("mip_map_copy", ADDR, ADDR);
    static final MethodHandle MAP_DESTROY = nothing("mip_map_destroy", ADDR);
    static final MethodHandle MAP_SET_KEYS = of("mip_map_set_keys", I32, ADDR, I32, ADDR, I32);
    static final MethodHandle MAP_SET_BUTTONS = of("mip_map_set_buttons", I32, ADDR, I32, ADDR, I32);
    static final MethodHandle MAP_KEYS = of("mip_map_keys", I32, ADDR, I32, ADDR, I32);
    static final MethodHandle MAP_BUTTONS = of("mip_map_buttons", I32, ADDR, I32, ADDR, I32);
    static final MethodHandle MAP_FOR_KEY = of("mip_map_for_key", I32, ADDR, I32, I32);
    static final MethodHandle MAP_FOR_BUTTON = of("mip_map_for_button", I32, ADDR, I32);
    static final MethodHandle MAP_TEXT = of("mip_map_text", ADDR, ADDR, I32);
    static final MethodHandle MAP_READ = of("mip_map_read", I32, ADDR, ADDR, ADDR);
    static final MethodHandle MAP_EQUAL = of("mip_map_equal", I32, ADDR, ADDR);

    static final MethodHandle KEYS_CREATE = of("mip_keys_create", ADDR, ADDR, ADDR, ADDR);
    static final MethodHandle KEY_PRESSED = of("mip_key_pressed", I32, ADDR, I32);
    static final MethodHandle KEY_DOWN = of("mip_key_down", I32, ADDR, I32);
    static final MethodHandle ACTION_PRESSED = of("mip_action_pressed", I32, ADDR, ADDR, I32);
    static final MethodHandle ACTION_DOWN = of("mip_action_down", I32, ADDR, ADDR, I32);
    static final MethodHandle ACTION_FORGET = nothing("mip_action_forget", ADDR, ADDR, I32);

    static final MethodHandle BUTTONS_EVENT = nothing("mip_buttons_event", ADDR, I32, I32);
    static final MethodHandle BUTTONS_CLEAR = nothing("mip_buttons_clear", ADDR);

    private static final Cleaner CLEANER = Cleaner.create();

    private MasonInput() {
    }

    private static MethodHandle of(String name, MemoryLayout result, MemoryLayout... args) {
        return API.function(name, FunctionDescriptor.of(result, args));
    }

    private static MethodHandle nothing(String name, MemoryLayout... args) {
        return API.function(name, FunctionDescriptor.ofVoid(args));
    }

    /** Frees a native object with its Java one. */
    static MemorySegment owned(Object owner, MemorySegment object, MethodHandle destroy) {
        if (object.equals(MemorySegment.NULL)) throw new IllegalArgumentException("the native input library refused it");
        CLEANER.register(owner, () -> {
            try {
                destroy.invokeExact(object);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        });
        return object;
    }
}
