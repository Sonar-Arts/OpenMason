package com.openmason.engine.rendering.postfx;

import com.openmason.engine.abi.PostAbi;
import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.MemorySegment;

/**
 * The FFM functions of {@code mason/post.h} ({@code mpo_*}), for {@link PostProcessingPipeline}, {@link RenderTarget},
 * {@link FullscreenQuad} and {@link Projections}.
 */
final class MasonPost {

    static final NativeApi API = PostAbi.API;

    private MasonPost() {
    }

    /** {@code result} unless it is an error. */
    static int checked(int result) {
        if (result < 0) throw failure();
        return result;
    }

    /** A new native object. */
    static MemorySegment made(MemorySegment created) {
        if (created.equals(MemorySegment.NULL)) throw failure();
        return created;
    }

    private static IllegalStateException failure() {
        return new IllegalStateException(NativeApi.text(PostAbi.mpo_last_error()));
    }
}
