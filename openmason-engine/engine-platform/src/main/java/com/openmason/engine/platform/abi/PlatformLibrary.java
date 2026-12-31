package com.openmason.engine.platform.abi;

import com.openmason.engine.cenda.NativeLibraryLocator;

import java.util.List;

/** Where {@code libmason_platform} is: {@code -Dmason.platform.path}, {@code MASON_PLATFORM_PATH}, the build folders, then the copy in this module's jar. */
public final class PlatformLibrary {

    public static final NativeLibraryLocator.Spec SPEC = new NativeLibraryLocator.Spec(
        "mason_platform", "mason.platform.path", "MASON_PLATFORM_PATH",
        List.of(
            "openmason-engine/cenda/build/release/native/platform/",
            "openmason-engine/cenda/build/debug/native/platform/",
            // an engine module's own directory (openmason-engine/engine-*)
            "../cenda/build/release/native/platform/",
            "../cenda/build/debug/native/platform/"),
        resource -> PlatformLibrary.class.getResourceAsStream("/" + resource));

    private PlatformLibrary() {
    }
}
