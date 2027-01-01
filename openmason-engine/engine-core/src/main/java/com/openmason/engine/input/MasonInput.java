package com.openmason.engine.input;

import com.openmason.engine.abi.InputAbi;
import com.openmason.engine.cenda.NativeApi;
import java.util.function.Consumer;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;

/** The {@code mip_*} functions of {@code mason/input.h}. */
final class MasonInput {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = InputAbi.API;

    private static final Cleaner CLEANER = Cleaner.create();

    private MasonInput() {
    }

    /** Frees a native object with its Java one. */
    static MemorySegment owned(Object owner, MemorySegment object, Consumer<MemorySegment> destroy) {
        if (object.equals(MemorySegment.NULL)) throw new IllegalArgumentException("the native input library refused it");
        CLEANER.register(owner, () -> destroy.accept(object));
        return object;
    }
}
