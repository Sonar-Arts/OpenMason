package com.openmason.engine.rendering.model.draw;

import org.joml.Matrix4f;

/**
 * The matrix of every part a draw issued, in part order: what a pass that replays it ({@link ModelRenderer.DrawCapture})
 * sets as {@code model}.
 */
@FunctionalInterface
public interface PartMatrices {

    /** Receives one part's matrix. The matrix may be reused after the call returns. */
    @FunctionalInterface
    interface Consumer {
        void accept(int partIndex, Matrix4f partMatrix);
    }

    void forEachPart(Consumer consumer);
}
