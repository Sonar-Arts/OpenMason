package com.openmason.engine.ui.data;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.ui.abi.UiAuthorAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.List;

/**
 * What an editor does with documents, hosts and scripts: checks, packing, conversions ({@code mua_call},
 * {@code mason/ui_author.h}; the operations are in {@code native/ui_author/src/*_ops.cpp}). A running game needs none of it.
 */
public final class UiAuthoring {

    private UiAuthoring() {
    }

    /** @throws IllegalArgumentException when the operation refuses its arguments */
    public static UiValue ask(String operation, UiValue... args) {
        UiAuthorAbi.API.require();
        try (Arena arena = Arena.ofConfined()) {
            ValueCodec in = new ValueCodec(arena).encode(new UiValue.Arr(List.of(args)));
            MemorySegment out = arena.allocate(ValueLayout.ADDRESS);
            long length = UiAuthorAbi.mua_call(arena.allocateFrom(operation), in.segment(), in.length(),
                MemorySegment.NULL, MemorySegment.NULL, out);
            if (length < 0) throw new IllegalArgumentException(operation + ": " + NativeApi.text(UiAuthorAbi.mua_last_error()));
            return ValueCodec.decode(out.get(ValueLayout.ADDRESS, 0), length);
        }
    }
}
