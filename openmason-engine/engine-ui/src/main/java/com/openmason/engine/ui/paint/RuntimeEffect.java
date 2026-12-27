package com.openmason.engine.ui.paint;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.charset.StandardCharsets;

/** A compiled SkSL shader program. */
public final class RuntimeEffect extends NativeObject {

    private RuntimeEffect(String sksl) {
        super(Mp.withBytes32(sksl.getBytes(StandardCharsets.UTF_8), Mp.EFFECT_CREATE));
    }

    /** @throws IllegalArgumentException with the compiler's message when the source does not compile */
    public static RuntimeEffect makeForShader(String sksl) {
        return new RuntimeEffect(sksl);
    }

    public int getUniformSize() {
        return Mp.integer(() -> (int) Mp.EFFECT_UNIFORM_SIZE.invokeExact(address()));
    }

    /** @param child the program's one {@code uniform shader}, or null when it declares none */
    public Shader makeShader(byte[] uniforms, Shader child) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment u = Mp.copy(arena, uniforms);
            return new Shader(Mp.object(() -> (MemorySegment) Mp.SHADER_EFFECT.invokeExact(address(), u,
                uniforms.length, addressOf(child))));
        }
    }
}
