package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.masonry.MStyle;
import com.openmason.engine.ui.masonry.MasonryEnvironment;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.Wire;
import com.openmason.engine.ui.theme.SurfacePainter;
import com.openmason.engine.ui.theme.SymbolPainter;
import com.openmason.engine.ui.theme.UiTheme;
import com.openmason.engine.ui.theme.UiThemeWidget;

import java.util.List;

/**
 * Paints a laid-out document. The painter is native; what the game draws itself (draw providers, theme surfaces,
 * symbols and widgets) is drawn from here, on the same canvas, when it asks.
 */
public final class UiPainter {

    private final UiPaintHost host;
    private UiDocumentInstance attached;
    private UiTheme theme;
    private MasonryUI masonry; // of the frame being painted
    private Canvas canvas;

    public UiPainter(UiPaintHost host) {
        this.host = host == null ? UiPaintHost.NONE : host;
    }

    /** Every provider that will paint does its GL work. After layout, before the frame's surface is begun. */
    public void prepare(UiDocumentInstance ui) {
        attach(ui);
        ui.prepare();
    }

    public void paint(UiDocumentInstance ui, MasonryUI into) {
        canvas = into.canvas();
        if (canvas == null) {
            return;
        }
        masonry = into;
        try {
            attach(ui);
            ui.paint(canvas, MasonryEnvironment.uiScale());
        } finally {
            masonry = null;
            canvas = null;
        }
    }

    private void attach(UiDocumentInstance ui) {
        if (attached != ui) {
            attached = ui;
            theme = null;
            if (ui.context().measurer().measuresItself()) { // else its measurer names the pictures
                MasonryContentMeasurer.answer(ui, host);
            }
            ui.answer("draw", v -> answer(Wire.items(v), false));
            ui.answer("prepare", v -> answer(Wire.items(v), true));
        }
        if (theme != host.theme()) {
            theme = host.theme();
            ui.call("provider_widgets", theme.widgets().stream().filter(UiThemeWidget::drawsProvider)
                .map(w -> UiValue.of(w.type())).toArray(UiValue[]::new));
        }
    }

    /** {@code [kind, name, element, rect, scale, colour, shadow]} -> null done, "unknown", or [what failed]. */
    private UiValue answer(List<UiValue> v, boolean prepare) {
        String name = Wire.text(v.get(1));
        UiElement el = attached.element(v.get(2));
        UiRect r = Wire.rect(v.get(3));
        float scale = Wire.real(v.get(4));
        try {
            return switch (Wire.text(v.get(0))) {
                case "provider" -> done(host.drawProvider(name), p -> {
                    if (prepare) {
                        p.prepare(el, r, scale);
                    } else {
                        p.draw(canvas, el, r, scale);
                    }
                });
                case "surface" -> done(theme.surface(name), (SurfacePainter p) -> p.paint(canvas, r, scale));
                case "symbol" -> done(theme.symbol(name), (SymbolPainter p) -> {
                    int color = (int) (long) Wire.number(v.get(5));
                    if (Wire.number(v.get(6)) == 0) {
                        p.draw(canvas, r.x(), r.y(), r.width(), r.height(), color);
                    } else {
                        p.drawWithShadow(canvas, r.x(), r.y(), r.width(), r.height(), color, MStyle.TEXT_SHADOW);
                    }
                });
                default -> done(theme.widget(name), (UiThemeWidget w) -> w.painter().paint(new UiThemeWidget.Paint(masonry,
                    canvas, el, r, scale, () -> attached.call("draw_provider", el.handle()))));
            };
        } catch (RuntimeException e) {
            return Wire.array(UiValue.of(e.toString()));
        }
    }

    private static <T> UiValue done(T painter, java.util.function.Consumer<T> use) {
        if (painter == null) {
            return UiValue.of("unknown");
        }
        use.accept(painter);
        return null;
    }
}
