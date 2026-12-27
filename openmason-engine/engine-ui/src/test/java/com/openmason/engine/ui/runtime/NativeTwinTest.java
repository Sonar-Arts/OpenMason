package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiReader;
import com.openmason.engine.ui.fidelity.NativeTwin;
import com.openmason.engine.ui.runtime.paint.MasonryContentMeasurer;
import com.openmason.engine.ui.runtime.paint.UiPaintHost;
import com.openmason.engine.ui.paint.Typeface;
import org.junit.jupiter.api.DynamicTest;
import org.junit.jupiter.api.TestFactory;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.stream.Stream;

import static org.junit.jupiter.api.Assertions.assertEquals;

/** The native UI core against the Java one on this module's own documents (OpenMason #5). */
class NativeTwinTest {

    private static final Path DOCUMENTS = Path.of("src/test/resources/ui");

    @TestFactory
    Stream<DynamicTest> bothRuntimesAgree() throws IOException {
        try (Stream<Path> files = Files.walk(DOCUMENTS)) {
            return files.filter(p -> p.toString().endsWith(".omui") && Files.isRegularFile(p))
                .filter(p -> !p.endsWith("pause_draft_v0_1.omui")) // the upgrader's fixture: too old to open
                .sorted().toList().stream()
                .map(p -> DynamicTest.dynamicTest(DOCUMENTS.relativize(p).toString(), () -> compare(p)));
        }
    }

    private static void compare(Path file) throws Exception {
        OmuiArchive doc = OmuiReader.read(file).archive();
        try (InputStream in = NativeTwinTest.class.getResourceAsStream("/fonts/Minecraft.ttf")) {
            Typeface face = Typeface.makeFromData(in.readAllBytes());
            OmuiArchive button = OmuiReader.read(DOCUMENTS.resolve("omui/stone_button.omui")).archive();
            UiRuntimeContext context = UiRuntimeContext.basic()
                .withSource(UiDocumentSource.of(Map.of(button.manifest().documentId(), button), Map.of()))
                .withMeasurer(new MasonryContentMeasurer(() -> face, UiPaintHost.NONE));
            for (UiMetrics m : List.of(UiMetrics.of(1280, 720, 1), UiMetrics.of(1921, 1081, 1.25f))) {
                for (float grid : new float[]{1, 0}) {
                    try (NativeTwin twin = new NativeTwin(doc, context.withPixelGrid(grid))) {
                        assertEquals(List.of(), twin.run(m, 60, 7));
                    }
                }
            }
        }
    }
}
