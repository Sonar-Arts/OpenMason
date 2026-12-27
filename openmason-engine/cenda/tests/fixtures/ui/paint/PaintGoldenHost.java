package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.UiAnimationClip.LoopMode;
import com.openmason.engine.format.omui.UiSpriteSheet;
import com.openmason.engine.format.omui.UiSpriteSheet.*;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.UiVocabulary;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.engine.format.omui.io.SpriteSheetCodec;
import com.openmason.engine.ui.masonry.MPainter;
import com.openmason.engine.ui.masonry.textures.MTexture;
import com.openmason.engine.ui.paint.*;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;
import com.openmason.engine.ui.theme.*;

import java.nio.file.Files;
import java.util.*;

/** Textures, sprites, fonts, providers and theme entries of the painting goldens. ui_paint_test.cpp draws the same ones. */
final class PaintGoldenHost implements UiPaintHost {

    static final WidgetDescriptor SLOT = WidgetDescriptor.of("t:Slot", 1, false, false, "slot",
        List.of(new PropertyDescriptor("provider", ValueType.STRING, UiValue.NULL, "provider id")));

    final Map<String, MTexture> textures = new LinkedHashMap<>();
    final Map<String, UiValue> textureValues = new LinkedHashMap<>();
    final Map<String, UiImage> images = new LinkedHashMap<>();
    final Map<String, UiValue> imageValues = new LinkedHashMap<>();
    final Map<String, String> fontFiles = new LinkedHashMap<>();
    final Map<String, Typeface> fonts = new HashMap<>();
    final List<String> prepared = new ArrayList<>();
    final UiTheme theme;

    PaintGoldenHost(java.nio.file.Path fontFolder) throws Exception {
        UiVocabulary.register(() -> Map.of("GoldenSlot", "t:Slot"));
        texture("checker", 4, 4, (x, y) -> (x + y) % 2 == 0 ? 0xFFFFFFFF : 0x000000FF);
        texture("frame", 12, 12, (x, y) -> {
            int edge = Math.min(Math.min(x, y), Math.min(11 - x, 11 - y));
            return edge == 0 ? 0x201008FF : edge < 3 ? 0xC08040FF + (x * 7 << 24) / 2 * 0 + ((y * 9) << 8) : ((x ^ y) & 1) == 0 ? 0x40609080 : 0x80A0D0C0;
        });
        Random r = new Random(5);
        int[] noise = new int[32 * 32];
        for (int i = 0; i < noise.length; i++) {
            noise[i] = r.nextInt() & 0xFFFFFF00 | (i % 32 < 16 ? 0xFF : r.nextInt(256));
        }
        texture("atlas", 32, 32, (x, y) -> noise[y * 32 + x]);
        whole("checker");
        whole("frame");
        whole("atlas");
        Slice s = new Slice(3, 3, 4, 2);
        sprite("frame", Sprite.of("nine", 0, 0, 12, 12).withSlice(s, Fill.STRETCH, Fill.STRETCH), true);
        sprite("frame", Sprite.of("nine-tile", 0, 0, 12, 12).withSlice(s, Fill.TILE, Fill.TILE), true);
        sprite("frame", Sprite.of("nine-hollow", 0, 0, 12, 12).withSlice(s, Fill.TILE, Fill.HIDDEN).withLogicalSize(18, 15), true);
        sprite("frame", Sprite.of("nine-linear", 0, 0, 12, 12).withSlice(s, Fill.TILE, Fill.STRETCH).withLook(null, Sampling.LINEAR, "#80FF80C0", 0.7), true);
        sprite("frame", Sprite.of("nine-bad", 0, 0, 12, 12).withSlice(new Slice(9, 3, 9, 3), Fill.STRETCH, Fill.STRETCH), false);
        sprite("atlas", Sprite.of("region", 5, 7, 9, 6), true);
        sprite("atlas", Sprite.of("tile", 16, 0, 8, 8).withLook(ScaleMode.TILE, null, null, 1), true);
        sprite("atlas", Sprite.of("tile-linear", 0, 16, 7, 5).withLook(ScaleMode.TILE, Sampling.LINEAR, "#FFC0FF", 1).withLogicalSize(10, 9), true);
        sprite("atlas", Sprite.of("whole-pixels", 2, 2, 10, 8).withLook(ScaleMode.INTEGER, Sampling.NEAREST, null, 0.5).withPivot(0.25, 1), true);
        List<Frame> f = List.of(new Frame(0, 0, 0.1), new Frame(8, 0, 0.2), new Frame(0, 8, 0.15), new Frame(8, 8, 0.05));
        sprite("atlas", Sprite.of("loop", 0, 0, 8, 8).withFrames(f, LoopMode.LOOP), true);
        sprite("atlas", Sprite.of("ping", 0, 0, 8, 8).withFrames(f, LoopMode.PING_PONG), true);
        sprite("atlas", Sprite.of("once", 0, 0, 8, 8).withFrames(f, LoopMode.ONCE), true);
        sprite("atlas", Sprite.of("once-more", 1, 1, 8, 8).withFrames(f.reversed(), LoopMode.ONCE), true);
        skin("skin", new Skin("skin", "nine", "nine-tile", "nine-linear", "region", null, Map.of()));
        // one name, two pictures: a component's own table wins inside it
        images.put("t:part|t:shared", images.get("|t:atlas#region"));
        imageValues.put("t:part|t:shared", imageValues.get("|t:atlas#region"));
        images.put("|t:shared", images.get("|t:checker"));
        imageValues.put("|t:shared", imageValues.get("|t:checker"));

        for (String[] font : new String[][]{{"t:mono", "JetBrainsMono-Regular.ttf"}}) {
            fontFiles.put(font[0], font[1]);
            fonts.put(font[0], Typeface.makeFromData(Files.readAllBytes(fontFolder.resolve(font[1]))));
        }
        theme = UiThemes.compose(UiThemes.neutral(), List.of(t -> t
            .surface("t:stripes", (c, b, scale) -> {
                for (float y = 0; y + 2 * scale < b.height(); y += 5 * scale) {
                    MPainter.fillRect(c, b.x(), b.y() + y, b.width(), 2 * scale, 0x9030A0E0);
                }
            })
            .surfaceAlias("stripes", "t:stripes")
            .symbol("t:dot", (c, x, y, w, h, color) -> MPainter.fillCircle(c, x + w / 2, y + h / 2, Math.min(w, h) / 3, color))
            .widget(new UiThemeWidget(SLOT, p -> {
                UiRect b = p.rect();
                MPainter.fillRoundedRect(p.canvas(), b.x(), b.y(), b.width(), b.height(), 4 * p.scale(), 0xC0202838);
                p.provider().run();
                MPainter.strokeRect(p.canvas(), b.x() + 1, b.y() + 1, b.width() - 2, b.height() - 2, 0xFFE0C060, 2);
            }, "cell", true))));
    }

    interface Texel {
        int rgba(int x, int y);
    }

    private void texture(String id, int w, int h, Texel t) {
        byte[] px = new byte[w * h * 4];
        StringBuilder hex = new StringBuilder();
        for (int i = 0; i < w * h; i++) {
            int v = t.rgba(i % w, i / w);
            for (int k = 0; k < 4; k++) {
                px[i * 4 + k] = (byte) (v >>> 24 - 8 * k);
            }
            hex.append(String.format("%08x", v));
        }
        textures.put(id, MTexture.fromImage(id, MTexture.rgbaImage(w, h, px)));
        textureValues.put(id, obj("w", w, "h", h, "rgba", hex.toString()));
    }

    private void whole(String texture) {
        images.put("|t:" + texture, UiImage.whole(textures.get(texture)));
        imageValues.put("|t:" + texture, obj("texture", texture));
    }

    private UiValue wire(Sprite s, boolean usable) {
        UiSpriteSheet sheet = new UiSpriteSheet("t", 32, 32, List.of(s), List.of(), Map.of());
        UiValue.Obj o = (UiValue.Obj) ((UiValue.Arr) ((UiValue.Obj) com.openmason.engine.format.omui.io.CanonicalJson.parse(SpriteSheetCodec.write(sheet), "t", new com.openmason.engine.format.omui.UiDiagnostics())).get("sprites")).items().getFirst();
        Map<String, UiValue> fields = new LinkedHashMap<>(o.fields());
        if (!usable) {
            fields.put("sliceUsable", UiValue.FALSE);
        }
        return new UiValue.Obj(fields);
    }

    private void sprite(String texture, Sprite s, boolean usable) {
        String ref = "|t:" + texture + "#" + s.name();
        images.put(ref, new UiImage.Region(textures.get(texture), s, usable));
        imageValues.put(ref, obj("texture", texture, "regions", obj("normal", wire(s, usable))));
    }

    private void skin(String name, Skin skin) {
        Map<String, UiImage.Region> states = new HashMap<>();
        Map<String, UiValue> wire = new LinkedHashMap<>();
        for (String state : Skin.STATES) {
            if (skin.region(state) != null) {
                String part = skin.region(state);
                UiImage.Region region = (UiImage.Region) images.get("|t:frame#" + part);
                if (region == null) { // a skin's regions share one sheet: re-read this one from the frame
                    region = new UiImage.Region(textures.get("frame"), Sprite.of(part, 1, 2, 7, 5), true);
                }
                states.put(state, region);
                wire.put(state, wire(region.sprite(), region.sliceUsable()));
            }
        }
        images.put("|t:" + name, new UiImage.Skinned(skin, states));
        imageValues.put("|t:" + name, obj("texture", "frame", "regions", new UiValue.Obj(wire)));
    }

    static UiValue obj(Object... kv) {
        Map<String, UiValue> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) {
            m.put((String) kv[i], com.openmason.engine.ui.runtime.UiDocs.value(kv[i + 1]));
        }
        return new UiValue.Obj(m);
    }

    @Override
    public MTexture texture(String ref) {
        throw new AssertionError();
    }

    @Override
    public UiImage image(String ref) {
        return images.get("|" + ref);
    }

    @Override
    public UiImage image(UiElement e, String ref) {
        UiImage own = e == null || e.componentId() == null ? null : images.get(e.componentId() + "|" + ref);
        return own != null ? own : images.get("|" + ref);
    }

    @Override
    public Typeface typeface(UiElement e, String ref) {
        return fonts.get(ref);
    }

    @Override
    public UiTheme theme() {
        return theme;
    }

    @Override
    public UiDrawProvider drawProvider(String id) {
        return switch (id) {
            case "t:box" -> new UiDrawProvider() {
                @Override
                public void prepare(UiElement e, UiRect r, float scale) {
                    prepared.add(e.key());
                }

                @Override
                public void draw(Canvas c, UiElement e, UiRect r, float scale) {
                    c.save();
                    c.clipRect(Rect.makeXYWH(r.x(), r.y(), r.width() * 0.75f, r.height())); // left on: the painter restores
                    c.translate(r.x(), r.y());
                    MPainter.fillRect(c, 0, 0, r.width(), r.height(), 0x90FF8000);
                    MPainter.fillCircle(c, r.width() / 2, r.height() / 2, 6 * scale, 0xFF104020);
                }
            };
            case "t:fail" -> new UiDrawProvider() {
                @Override
                public void prepare(UiElement e, UiRect r, float scale) {
                    prepared.add(e.key());
                    throw new IllegalStateException("no context");
                }

                @Override
                public void draw(Canvas c, UiElement e, UiRect r, float scale) {
                    c.translate(5, 5);
                    MPainter.fillRect(c, r.x(), r.y(), r.width(), r.height(), 0xFF00FFFF);
                    throw new IllegalStateException("boom");
                }
            };
            default -> null;
        };
    }
}
