package com.openmason.engine.ui.paint;

import com.openmason.engine.cenda.NativeLibraryLocator;
import org.junit.jupiter.api.Test;

import java.io.InputStream;

import static org.junit.jupiter.api.Assertions.assertNotNull;

/** A shipped host has no build folder: it can only load the library packaged in this module's jar. */
class MasonPaintPackagingTest {

    @Test
    void theOpenerFindsThePackagedLibrary() throws Exception {
        String resource = NativeLibraryLocator.packagedResourceName(Mp.LIBRARY.libraryName());
        try (InputStream in = Mp.LIBRARY.opener().open(resource)) {
            assertNotNull(in, resource + " is not on the module's class path");
        }
    }
}
