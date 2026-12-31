package com.openmason.engine.cenda;

import java.util.List;

/**
 * Where the engine library is: {@code -Dcenda.kernels.path}, {@code CENDA_KERNELS_PATH}, the build folders, then the copy in
 * this module's jar. A class of its own, because every generated binding needs it before {@link CendaKernels} is there.
 */
final class EngineLibrary {

    static final NativeLibraryLocator.Spec SPEC = new NativeLibraryLocator.Spec(
        "cenda_kernels", "cenda.kernels.path", "CENDA_KERNELS_PATH",
        List.of(
            "openmason-engine/cenda/build/release/native/kernels/",
            "openmason-engine/cenda/build/debug/native/kernels/",
            "openmason-engine/cenda/build/native/kernels/",
            "../openmason-engine/cenda/build/release/native/kernels/",
            "../openmason-engine/cenda/build/debug/native/kernels/",
            "../openmason-engine/cenda/build/native/kernels/",
            "cenda/build/release/native/kernels/",
            "cenda/build/native/kernels/",
            // an engine module's own directory (openmason-engine/engine-*, #387)
            "../cenda/build/release/native/kernels/",
            "../cenda/build/debug/native/kernels/",
            // openmason-engine/samples/*
            "../../cenda/build/release/native/kernels/"),
        NativeLibraryExtractor::openResource);

    private EngineLibrary() {
    }
}
