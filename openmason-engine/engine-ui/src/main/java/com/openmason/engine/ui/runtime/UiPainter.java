package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.masonry.MStyle;
import com.openmason.engine.ui.masonry.MasonryEnvironment;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.theme.SurfacePainter;
import com.openmason.engine.ui.theme.SymbolPainter;
import com.openmason.engine.ui.theme.UiTheme;
import com.openmason.engine.ui.theme.UiThemeWidget;

import java.util.List;
import java.util.Map;
import java.util.function.Consumer;

/**
 * What a game draws of its documents itself (draw providers, its theme's surfaces, symbols and widgets), on the canvas
 * of the native painter, when that asks.
 */
final class UiPainter {

    private final UiDocumentInstance ui;
    private final Map<String, UiDrawProvider> providers;
    private final UiTheme theme;
    private MasonryUI masonry; // of the frame being painted
    private Canvas canvas;

    UiPainter(UiDocumentInstance ui, Map<String, UiDrawProvider> providers, UiTheme theme) {
        this.ui = ui;
        this.providers = Map.copyOf(providers);
        this.theme = theme;
        ui.answer("draw", v -> answer(Wire.items(v), false));
        ui.answer("prepare", v -> answer(Wire.items(v), true));
        ui.call("provider_widgets", theme.widgets().stream().filter(UiThemeWidget::drawsProvider)
            .map(w -> UiValue.of(w.type())).toArray(UiValue[]::new));
    }

    void paint(MasonryUI into) {
        canvas = into.canvas();
        if (canvas == null) {
            return;
        }
        masonry = into;
        try {
            ui.paint(canvas, MasonryEnvironment.uiScale());
        } finally {
            masonry = null;
            canvas = null;
        }
    }

    /** {@code [kind, name, element, rect, scale, colour, shadow]} -> null done, "unknown", or [what failed]. */
    private UiValue answer(List<UiValue> v, boolean prepare) {
        String name = Wire.text(v.get(1));
        UiElement el = ui.element(v.get(2));
        UiRect r = Wire.rect(v.get(3));
        float scale = Wire.real(v.get(4));
        try {
            return switch (Wire.text(v.get(0))) {
                case "provider" -> done(name == null ? null : providers.get(name), p -> {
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
                    canvas, el, r, scale, () -> ui.call("draw_provider", el.handle()))));
            };
        } catch (RuntimeException e) {
            return Wire.array(UiValue.of(e.toString()));
        }
    }

    private static <T> UiValue done(T painter, Consumer<T> use) {
        if (painter == null) {
            return UiValue.of("unknown");
        }
        use.accept(painter);
        return null;
    }
}
