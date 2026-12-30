/**
 * Open Mason engine UI: the JVM's side of the native UI runtime (libmason_paint, #5, #201, #220): imported documents
 * and open ones, the data and actions a game offers them, its theme and draw providers on the Mason canvas.
 * Builds on {@code openmason.engine.core} only.
 */
module openmason.engine.ui {

    requires transitive openmason.engine.core;

    exports com.openmason.engine.ui.data;
    exports com.openmason.engine.ui.diag;
    exports com.openmason.engine.ui.masonry;
    exports com.openmason.engine.ui.masonry.textures;
    exports com.openmason.engine.ui.paint;
    exports com.openmason.engine.ui.rendering;
    exports com.openmason.engine.ui.runtime;
    exports com.openmason.engine.ui.runtime.anim;
    exports com.openmason.engine.ui.runtime.input;
    exports com.openmason.engine.ui.runtime.widget;
    exports com.openmason.engine.ui.script;
    exports com.openmason.engine.ui.theme;

    // UI theme registry (#384): games contribute surfaces, symbols and widgets as services
    uses com.openmason.engine.ui.theme.UiThemeProvider;
}
