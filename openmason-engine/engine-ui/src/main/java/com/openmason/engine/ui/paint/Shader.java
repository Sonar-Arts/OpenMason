package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/** Gives every pixel its own colour: a (repeating) image or an effect. */
public final class Shader extends NativeObject {

    Shader(MemorySegment address) {
        super(address);
    }

}
