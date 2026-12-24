package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiArchive.UiDependencies;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.sbui.SbuiArchive;
import com.openmason.engine.format.sbui.SbuiExporter;
import com.openmason.engine.ui.assets.AssetOrigin;
import com.openmason.engine.ui.assets.AssetResolver;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.ResolvedAsset;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import org.junit.jupiter.api.Test;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

import static com.openmason.engine.ui.runtime.UiDocs.box;
import static com.openmason.engine.ui.runtime.UiDocs.label;
import static com.openmason.engine.ui.runtime.UiDocs.screen;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNotSame;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertSame;

/** Hot reload of an open document: the assets it was opened with follow its new export. */
class ResolvedUiAssetsReplaceTest {

    private static final String SCRIPT = "t:ui/scripts/util";
    private static final String ADDED = "t:ui/scripts/added";
    private static final String CARD = "t:ui/components/card";

    /** The host's folder: what a save replaces. */
    private final Map<String, UiBytes> files = new HashMap<>();

    private final AssetSource folder = new AssetSource() {
        @Override
        public String name() {
            return "folder";
        }

        @Override
        public AssetOrigin origin() {
            return AssetOrigin.PACKAGED;
        }

        @Override
        public ResolvedAsset find(String id, UiDependency.Kind kind, String hint) {
            UiBytes bytes = files.get(id);
            return bytes == null ? null : new ResolvedAsset(id, kind, bytes, AssetOrigin.PACKAGED, "folder", id);
        }
    };

    private static UiBytes card(String text) throws Exception {
        return UiBytes.copyOf(OmuiWriter.write(screen(CARD, box("root").kids(label("text", text)))));
    }

    /** The screen as its editor saves it: one row for each file it uses. */
    private SbuiArchive export(String... ids) throws Exception {
        List<UiDependency> rows = new java.util.ArrayList<>();
        for (String id : ids) {
            UiDependency.Kind kind = CARD.equals(id) ? UiDependency.Kind.COMPONENT : UiDependency.Kind.SCRIPT;
            rows.add(UiDependency.shared(id, kind, files.get(id).sha256(), files.get(id).size(), id.substring(2)));
        }
        OmuiArchive doc = screen("t:ui/screen", box("root")).withDependencies(new UiDependencies(rows, Map.of()));
        return SbuiExporter.export(doc, SbuiExporter.Options.shared()).archive();
    }

    private ResolvedUiAssets open(SbuiArchive sbui) {
        return new ResolvedUiAssets(AssetResolver.forExport(sbui, List.of(folder)), List.of(folder),
            new MTextureCache()).withDerived(sbui);
    }

    @Test
    void theNewExportsFilesReplaceTheOldOnes() throws Exception {
        files.put(SCRIPT, UiBytes.utf8("return 1"));
        files.put(CARD, card("before"));
        ResolvedUiAssets assets = open(export(SCRIPT, CARD));
        OmuiArchive before = assets.component(CARD);
        assertNotNull(before);
        assertEquals("return 1", assets.script(SCRIPT));

        files.put(SCRIPT, UiBytes.utf8("return 2"));
        files.put(CARD, card("after"));
        assertSame(before, assets.component(CARD), "nothing moves until the document is replaced");
        assets.replace(export(SCRIPT, CARD));

        assertEquals("return 2", assets.script(SCRIPT));
        OmuiArchive after = assets.component(CARD);
        assertNotNull(after);
        assertNotSame(before, after);
        assertEquals(files.get(CARD), UiBytes.copyOf(OmuiWriter.write(after)), "the component that was saved");
    }

    @Test
    void dependenciesFollowTheNewTable() throws Exception {
        files.put(SCRIPT, UiBytes.utf8("return 1"));
        files.put(ADDED, UiBytes.utf8("return 3"));
        ResolvedUiAssets assets = open(export(SCRIPT));
        assertNull(assets.script(ADDED), "not a dependency yet");

        assets.replace(export(ADDED));
        assertEquals("return 3", assets.script(ADDED), "a remembered miss is forgotten");
        assertNull(assets.script(SCRIPT), "the row is gone");
    }
}
