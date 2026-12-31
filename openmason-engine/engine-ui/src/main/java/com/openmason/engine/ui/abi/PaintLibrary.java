package com.openmason.engine.ui.abi;

import com.openmason.engine.cenda.NativeLibraryLocator;

import java.util.List;

/** Where {@code libmason_paint} is: {@code -Dmason.paint.path}, {@code MASON_PAINT_PATH}, the build folders, then the copy in this module's jar. */
public final class PaintLibrary {

    public static final NativeLibraryLocator.Spec SPEC = new NativeLibraryLocator.Spec(
        "mason_paint", "mason.paint.path", "MASON_PAINT_PATH",
        List.of(
            "openmason-engine/cenda/build/release/native/paint/",
            "openmason-engine/cenda/build/debug/native/paint/",
            "../openmason-engine/cenda/build/release/native/paint/",
            "../openmason-engine/cenda/build/debug/native/paint/",
            "cenda/build/release/native/paint/",
            // an engine module's own directory (openmason-engine/engine-*)
            "../cenda/build/release/native/paint/",
            "../cenda/build/debug/native/paint/",
            // openmason-engine/samples/*
            "../../cenda/build/release/native/paint/"),
        resource -> PaintLibrary.class.getResourceAsStream("/" + resource));

    private PaintLibrary() {
    }
}
