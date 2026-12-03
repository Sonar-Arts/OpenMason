package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.OmuiArchive.UiDependencies;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.ui.assets.AssetOrigin;
import com.openmason.engine.ui.assets.AssetResolver;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.ResolvedAsset;
import com.openmason.engine.ui.cenda.CendaFlex;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import com.openmason.engine.ui.runtime.UiRuntimeContext;
import io.github.humbleui.skija.Font;
import io.github.humbleui.skija.FontEdging;
import io.github.humbleui.skija.FontHinting;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import static com.openmason.engine.ui.runtime.UiDocs.box;
import static com.openmason.engine.ui.runtime.UiDocs.label;
import static com.openmason.engine.ui.runtime.UiDocs.screen;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Document fonts: the inherited {@code font} style names a {@code font} dependency, the host resolves
 * it through the document's table to a shared typeface, and labels measure and paint with it
 * (outline rendering: subpixel, anti-aliased, slight hinting). An unresolvable reference, or none,
 * keeps the backend's house font exactly as before.
 */
class DocumentFontTest {

    private static final String MONO = "t:fonts/mono";
    private static final String MISSING = "t:fonts/missing";

    private static UiBytes monoBytes() throws IOException {
        try (InputStream in = DocumentFontTest.class.getResourceAsStream("/fonts/JetBrainsMono-Regular.ttf")) {
            assertNotNull(in, "test font");
            return UiBytes.copyOf(in.readAllBytes());
        }
    }

    private static AssetSource fonts(UiBytes mono) {
        return new AssetSource() {
            @Override
            public String name() {
                return "fonts";
            }

            @Override
            public AssetOrigin origin() {
                return AssetOrigin.PACKAGED;
            }

            @Override
            public ResolvedAsset find(String id, UiDependency.Kind kind, String hint) {
                return MONO.equals(id) && kind == UiDependency.Kind.FONT
                    ? new ResolvedAsset(id, kind, mono, AssetOrigin.PACKAGED, "fonts", "fonts/mono.ttf") : null;
            }
        };
    }

    private static OmuiArchive doc(UiBytes mono) {
        OmuiArchive doc = screen("t:ui/fonts", box("root").style("width", "100%").style("height", "100%")
            .style("flex-direction", "column").kids(
                box("mono").style("font", MONO).kids(label("narrow", "iiii").style("font-size", 14),
                    label("wide", "WWWW").style("font-size", 14)),
                label("house", "iiii").style("font-size", 14),
                label("fallback", "iiii").style("font-size", 14).style("font", MISSING)));
        List<UiDependency> rows = new ArrayList<>();
        rows.add(UiDependency.shared(MONO, UiDependency.Kind.FONT, mono.sha256(), mono.size(), "fonts/mono.ttf"));
        rows.add(UiDependency.shared(MISSING, UiDependency.Kind.FONT, mono.sha256(), mono.size(), "fonts/x.ttf"));
        return doc.withDependencies(new UiDependencies(rows, Map.of()));
    }

    @Test
    void labelsUseTheirInheritedDocumentFontAndFallBackToTheHouseFont() throws IOException {
        assumeTrue(CendaFlex.isAvailable(), "Cenda library with the retained flex ABI not built");
        UiBytes mono = monoBytes();
        OmuiArchive doc = doc(mono);
        AssetSource source = fonts(mono);
        ResolvedUiAssets assets = new ResolvedUiAssets(AssetResolver.forDocument(doc, List.of(source)),
            List.of(source), new MTextureCache());
        try (RasterDocHost host = new RasterDocHost(doc, UiRuntimeContext.basic().withSource(assets),
                assets.paintHost(Map.of()), 200, 120).render(1.5f)) {
            var narrow = host.ui().find("narrow");
            var wide = host.ui().find("wide");
            Font font = host.text.font(narrow, 1.5f);
            assertNotEquals(RasterDocHost.TYPEFACE, font.getTypeface(), "the inherited font style");
            assertEquals(font.getTypeface(), assets.typeface(null, MONO), "the resolved face");
            assertSame(assets.typeface(null, MONO), assets.typeface(null, MONO), "resolved once per reference");
            assertEquals(21f, font.getSize(), 1e-4f, "14 px at 1.5");
            assertTrue(font.isSubpixel(), "outline text: subpixel positioning");
            assertEquals(FontEdging.ANTI_ALIAS, font.getEdging());
            assertEquals(FontHinting.SLIGHT, font.getHinting());
            assertEquals(narrow.rect().width(), wide.rect().width(), 0.5f, "monospaced advances");

            Font house = host.text.font(host.ui().find("house"), 1.5f);
            assertEquals(RasterDocHost.TYPEFACE, house.getTypeface(), "no font style: the backend's face");
            assertEquals(FontHinting.NORMAL, house.getHinting(), "the house font is built as before");
            assertEquals(RasterDocHost.TYPEFACE,
                host.text.font(host.ui().find("fallback"), 1.5f).getTypeface(), "unresolvable: the house font");

            Font bold = host.text.font(narrow, 1.5f, true, false);
            assertEquals(font.getTypeface(), bold.getTypeface(), "rich bold keeps the document face");
            assertTrue(bold.isEmboldened());
        }
    }

    @Test
    void equalBytesShareOneTypefaceAcrossDocuments() throws IOException {
        UiBytes mono = monoBytes();
        assertSame(UiTypefaces.get(mono.sha256(), mono), UiTypefaces.get(mono.sha256(), mono));
    }
}
