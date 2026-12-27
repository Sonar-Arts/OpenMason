package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.io.SpriteSheetCodec;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.runtime.ContentMeasurer;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;
import java.util.function.Supplier;

/**
 * What the runtime measures and paints with: the house typeface, and the fonts and pictures a document names, from its
 * paint host.
 */
public final class MasonryContentMeasurer implements ContentMeasurer {

    private final Supplier<Typeface> typeface;
    private final UiPaintHost host;
    private Typeface shown;
    private int revision;

    /** {@code typeface}: for text without a {@code font} style; may answer null until a backend is up. */
    public MasonryContentMeasurer(Supplier<Typeface> typeface, UiPaintHost host) {
        this.typeface = typeface;
        this.host = host == null ? UiPaintHost.NONE : host;
    }

    @Override
    public boolean measuresItself() {
        return false;
    }

    @Override
    public void measure(UiElement element, float width, int widthMode, float height, int heightMode, float scale,
                        float[] out) {
        throw new UnsupportedOperationException("the runtime measures text and images");
    }

    @Override
    public void attach(UiDocumentInstance ui) {
        answer(ui, host);
        revision = host.revision();
    }

    static void answer(UiDocumentInstance ui, UiPaintHost host) {
        ui.answer("image", v -> image(host.image(component(v), Wire.text(Wire.item(v, 1)))));
        ui.answer("typeface", v -> {
            Typeface t = host.typeface(component(v), Wire.text(Wire.item(v, 1)));
            return t == null ? null : UiValue.of(t.nativeAddress());
        });
    }

    private static String component(UiValue v) {
        String id = Wire.text(Wire.item(v, 0));
        return id.isEmpty() ? null : id;
    }

    @Override
    public void refresh(UiDocumentInstance ui) {
        Typeface now = typeface == null ? null : typeface.get();
        if (!Objects.equals(now, shown)) {
            shown = now;
            ui.call("house_typeface", UiValue.of(now == null ? 0 : now.nativeAddress()));
        }
        if (revision != host.revision()) {
            revision = host.revision();
            ui.call("assets_changed");
        }
    }

    /** {@code {texture, regions}} as ui_sprite.hpp reads it. */
    private static UiValue image(UiImage image) {
        if (image == null || image.still() == null || image.still().texture().image() == null) {
            return null;
        }
        Map<String, UiValue> regions = new LinkedHashMap<>();
        if (image instanceof UiImage.Skinned skin) {
            skin.states().forEach((state, region) -> regions.put(state, region(region)));
        } else {
            regions.put("normal", region(image.still()));
        }
        return Wire.object("texture", UiValue.of(image.still().texture().image().nativeAddress()), "regions",
            new UiValue.Obj(regions));
    }

    private static UiValue region(UiImage.Region r) {
        Map<String, UiValue> fields = new LinkedHashMap<>(Wire.fields(SpriteSheetCodec.encode(r.sprite())));
        fields.put("sliceUsable", UiValue.of(r.sliceUsable()));
        return new UiValue.Obj(fields);
    }
}
