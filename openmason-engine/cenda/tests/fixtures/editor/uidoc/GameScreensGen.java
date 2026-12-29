// Writes game_screens.txt: what the Java UI host makes of every screen in test-fixtures/stonebreak, as it opens, and after a second of running on
// the game's fixture. A line each: name, SHA-256 of the pixels (0xAARRGGBB, little endian), SHA-256 of what it says about itself (elements with their
// rects, scripts, calls, findings). The test (editor_uidoc_game_test.cpp) paints the same looks for the game's own things.
//
//   java -cp <this, engine-ui, engine-core, their dependencies> GameScreensGen <repo>/test-fixtures/stonebreak/resources/ui game_screens.txt [folder for all of it]

import com.openmason.engine.format.omui.*;
import com.openmason.engine.format.sbui.*;
import com.openmason.engine.format.spi.*;
import com.openmason.engine.ui.assets.*;
import com.openmason.engine.ui.data.*;
import com.openmason.engine.ui.diag.UiBudgets;
import com.openmason.engine.ui.hosting.UiDocuments;
import com.openmason.engine.ui.masonry.*;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import com.openmason.engine.ui.paint.Paint;
import com.openmason.engine.ui.paint.Rect;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.rendering.*;
import com.openmason.engine.ui.runtime.*;
import com.openmason.engine.ui.runtime.paint.*;
import com.openmason.engine.ui.runtime.widget.*;
import com.openmason.engine.ui.script.*;
import com.openmason.engine.ui.theme.*;
import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.*;

public class GameScreensGen {
    static final int W = 1280, H = 720;
    static final float SCALE = 1.25f;

    public static void main(String[] a) throws Exception {
        Path ui = Path.of(a[0]);
        Formats.register(new Sbt());
        UiThemes.register(new Look());
        Typeface face = Typeface.makeFromData(Files.readAllBytes(ui.resolve("../fonts/Minecraft.ttf")));
        AssetSource shared = MountedAssetSource.packaged("", p -> {
            Path f = ui.resolve("shared").resolve(p);
            return Files.isRegularFile(f) ? UiBytes.copyOf(Files.readAllBytes(f)) : null;
        });
        byte[] fixture = Files.readAllBytes(ui.resolve("fixtures/game-host.fixture.json"));
        List<Path> screens;
        try (var files = Files.list(ui.resolve("documents"))) {
            screens = files.filter(f -> f.toString().endsWith(".sbui")).sorted().toList();
        }
        StringBuilder lines = new StringBuilder();
        for (Path f : screens) {
            for (boolean run : new boolean[]{false, true}) {
                String name = f.getFileName().toString().replace(".sbui", "") + (run ? ".run" : "");
                StringBuilder text = new StringBuilder();
                SbuiArchive sbui = SbuiReader.read(f, SbuiReader.Options.RUNTIME).archive();
                UiDocumentView view = UiDocuments.open(sbui, List.of(shared), new MTextureCache(), () -> face, Map.of());
                if (run) {
                    run(view, sbui, fixture, text);
                }
                byte[] pixels = paint(view, face);
                describe(view, text);
                view.close();
                byte[] said = text.toString().getBytes(StandardCharsets.UTF_8);
                lines.append(name).append(' ').append(sha(pixels)).append(' ').append(sha(said)).append('\n');
                if (a.length > 2) {
                    Files.write(Path.of(a[2], name + ".argb"), pixels);
                    Files.write(Path.of(a[2], name + ".txt"), said);
                }
            }
        }
        Files.writeString(Path.of(a[1]), lines);
    }

    static void run(UiDocumentView view, SbuiArchive sbui, byte[] fixture, StringBuilder text) throws Exception {
        FixtureHost host = FixtureHost.parse(fixture, "game", sbui.source().manifest());
        for (UiDiagnostic d : UiDocuments.activationGate(view, host.host())) {
            text.append("activation " + d.code() + " " + d.entry() + " " + d.pointer() + " " + d.message() + "\n");
        }
        UiScriptOptions o = UiBudgets.forDocument(sbui.source()).scriptOptions();
        UiScriptRuntime scripts = UiDocuments.scripts(view, host.host(), null, new UiScriptServices() { },
            new UiScriptOptions(o.memoryLimitBytes(), 5000, 0, false, false, false));
        for (int i = 0; i < 20; i++) {
            host.host().drain();
            view.input().tick(0.05);
            view.frame(0.05);
            view.layout(W, H, SCALE, 1f);
        }
        scripts.diagnostics().forEach(d -> text.append("script " + d + "\n"));
        scripts.console().entries().forEach(e -> text.append("console " + e.source() + " " + e.message() + "\n"));
        host.calls().forEach(c -> text.append("call " + c.actionId() + " " + c.site().elementKey() + "\n"));
    }

    static byte[] paint(UiDocumentView view, Typeface face) {
        RasterMasonryBackend raster = new RasterMasonryBackend(W, H, face, false);
        MasonryUI masonry = new MasonryUI(raster);
        masonry.beginFrame(W, H, 1f);
        masonry.canvas().clear(0xFF1B1D21);
        view.render(masonry, W, H, SCALE, 1f);
        masonry.endFrame();
        ByteBuffer out = ByteBuffer.allocate(W * H * 4).order(ByteOrder.LITTLE_ENDIAN);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                out.putInt(raster.colorAt(x, y));
            }
        }
        masonry.dispose();
        raster.dispose();
        return out.array();
    }

    static void describe(UiDocumentView view, StringBuilder text) {
        for (UiElement e : view.instance().elements()) {
            UiRect r = e.rect();
            text.append(e.key() + " " + e.type() + " " + (int) (r.x() * 100) + " " + (int) (r.y() * 100) + " " + (int) (r.width() * 100) + " " + (int) (r.height() * 100) + "\n");
        }
        view.instance().diagnostics().forEach(d -> text.append("diagnostic " + d.severity() + " " + d.code() + " " + d.element() + " " + d.message() + "\n"));
        ((ResolvedUiAssets) view.instance().context().source()).diagnostics().forEach(d -> text.append("asset " + d.code() + " " + d.message() + "\n"));
    }

    static String sha(byte[] b) throws Exception {
        return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(b));
    }

    /** The game's texture files: a ZIP with an OMT in it. */
    static final class Sbt implements TextureDecoder {
        public String id() {
            return "sbt";
        }

        public List<String> extensions() {
            return List.of(".sbt");
        }

        public byte[] unwrapOmt(byte[] data) throws IOException {
            try (ZipInputStream in = new ZipInputStream(new ByteArrayInputStream(data))) {
                for (ZipEntry e; (e = in.getNextEntry()) != null; ) {
                    if (e.getName().equals("texture.omt")) {
                        return in.readAllBytes();
                    }
                }
            }
            return null;
        }
    }

    /** Plain boxes in place of the game's own surfaces, symbols and item slots. */
    static final class Look implements UiThemeProvider, UiVocabularyProvider {
        static final String[] SURFACES = {"container", "hud", "folder-tab", "folder-tab-active", "input-well", "search-field", "search-field-active", "hotbar", "panel-deep",
            "tab", "tab-hover", "tab-active", "tab-dim", "tab-disabled", "mini-button", "mini-button-hover", "mini-button-disabled", "dirt", "tip-strip", "filter-bar", "slot"};
        static final String[] SYMBOLS = {"crafting-arrow", "smiley", "heart", "nav-left", "nav-right"};

        public Map<String, String> widgetAliases() {
            return Map.of("ItemSlot", "stonebreak:ItemSlot");
        }

        static void box(com.openmason.engine.ui.paint.Canvas c, float x, float y, float w, float h, int color) {
            c.drawRect(Rect.makeXYWH(x, y, w, h), new Paint().setColor(color).setAntiAlias(true));
        }

        public void contribute(UiTheme.Builder t) {
            for (int i = 0; i < SURFACES.length; i++) {
                int color = 0xC0203040 + 0x050907 * i;
                t.surface("stonebreak:" + SURFACES[i], (c, r, s) -> box(c, r.x(), r.y(), r.width(), r.height(), color))
                    .surfaceAlias(SURFACES[i], "stonebreak:" + SURFACES[i]);
            }
            for (String s : SYMBOLS) {
                t.symbol("stonebreak:" + s, (c, x, y, w, h, color) -> box(c, x, y, w, h / 2, color)).symbolAlias(s, "stonebreak:" + s);
            }
            List<PropertyDescriptor> properties = List.of(property("provider", ValueType.STRING), property("slot", ValueType.INT), property("item", ValueType.STRING), property("count", ValueType.INT),
                property("state", ValueType.STRING), property("durability", ValueType.NUMBER), property("stack", ValueType.OBJECT), property("params", ValueType.OBJECT));
            t.widget(new UiThemeWidget(WidgetDescriptor.of("stonebreak:ItemSlot", 1, false, false, "", properties), p -> {
                box(p.canvas(), p.rect().x(), p.rect().y(), p.rect().width(), p.rect().height(), 0xFF305070);
                p.provider().run();
            }, "cell", true));
        }

        static PropertyDescriptor property(String name, ValueType type) {
            return new PropertyDescriptor(name, type, UiValue.NULL, "");
        }
    }
}
