package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.runtime.input.UiInputRouter;
import com.openmason.engine.ui.script.UiScriptRuntime;

/**
 * One document on screen: the runtime instance, what the host paints of it and its {@link UiInputRouter}
 * ({@link UiDocuments#open}).
 *
 * <p>Hosts send raw input to {@link #input()} in viewport device pixels and fall through to gameplay only when it
 * reports the input unconsumed. The pointer shortcuts below are the primary-button subset tests and the dev overlay use.
 */
public final class UiDocumentView implements AutoCloseable {

    private final UiDocumentInstance ui;
    private final UiPainter painter;
    private final UiInputRouter router;
    private UiScriptRuntime scripts;

    UiDocumentView(UiDocumentInstance ui, UiPainter painter) {
        this.ui = ui;
        this.painter = painter;
        this.router = new UiInputRouter(ui);
    }

    public UiDocumentInstance instance() {
        return ui;
    }

    /** Its code-behind and graphs; null until {@link UiDocuments#scripts} ran. */
    public UiScriptRuntime scripts() {
        return scripts;
    }

    void run(UiScriptRuntime loaded) {
        scripts = loaded;
    }

    /**
     * {@code dt} seconds of UI time pass: animations and scripts. Hosts call it once per frame before {@link #render},
     * next to {@code input().tick(dt)}.
     */
    public void frame(double dt) {
        ui.frame(dt);
    }

    /** The document's interaction model: route every host input event here. */
    public UiInputRouter input() {
        return router;
    }

    /**
     * Lays out at the frame's size and reconciles input and bindings with the new geometry (hover under a still
     * pointer, focus on an element that disappeared, open scopes, virtualized rows, pointer-anchored elements). The
     * first of a frame's three steps: {@code layout} → {@link #prepareProviders} (GL, outside any Skia frame) → the
     * host opens its Masonry frame → {@link #paint} → the host closes it.
     */
    public void layout(int width, int height, float uiScale, float pixelRatio) {
        ui.layout(new UiMetrics(width, height, uiScale, pixelRatio));
    }

    /**
     * Gives every host draw provider in view its GL phase ({@code UiDrawProvider.prepare}) for the geometry of the last
     * {@link #layout}. Call on the GL thread before the Masonry frame opens; a no-op for documents without providers.
     */
    public void prepareProviders() {
        ui.prepare();
    }

    /**
     * Paints the last {@link #layout} into {@code masonry}'s open frame (the host calls {@code beginFrame}/{@code
     * endFrame} around it and clears first).
     */
    public void paint(MasonryUI masonry) {
        painter.paint(masonry);
    }

    /**
     * {@link #layout} then {@link #paint} inside the host's already-open frame: for hosts whose providers need no GL
     * phase (raster tests). Hosts with GL providers use the three steps instead.
     */
    public void render(MasonryUI masonry, int width, int height, float uiScale, float pixelRatio) {
        layout(width, height, uiScale, pixelRatio);
        paint(masonry);
    }

    /** Pointer moved to device-pixel {@code (x, y)} on the frame. */
    public void pointerMove(float x, float y) {
        router.pointerMove(x, y);
    }

    /** Pointer left the frame. */
    public void pointerLeave() {
        router.pointerLeave();
    }

    public void pointerDown(float x, float y) {
        router.pointerDown(x, y, UiInputRouter.PRIMARY, 0);
    }

    /** @return the clicked element (pressed and released over the same enabled element), or null */
    public UiElement pointerUp(float x, float y) {
        router.pointerUp(x, y, UiInputRouter.PRIMARY, 0);
        return router.lastClick();
    }

    /** Focuses {@code el} from code; refused for elements that cannot take focus. */
    public void focus(UiElement el) {
        router.focus().focus(el);
    }

    public UiElement focused() {
        return router.focus().focused();
    }

    @Override
    public void close() {
        if (scripts != null) {
            scripts.close();
        }
        router.screenClosed();
        ui.close();
    }
}
