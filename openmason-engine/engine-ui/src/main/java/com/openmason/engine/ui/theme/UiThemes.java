package com.openmason.engine.ui.theme;

import java.util.Map;
import java.util.ServiceLoader;

/** The theme of this process (#384): every {@link UiThemeProvider} on the module path, found once, lazily. */
public final class UiThemes {

    private static volatile UiTheme installed;

    private UiThemes() {
    }

    public static UiTheme installed() {
        UiTheme t = installed;
        if (t == null) {
            synchronized (UiThemes.class) {
                t = installed;
                if (t == null) {
                    installed = t = compose(ServiceLoader.load(UiThemeProvider.class));
                }
            }
        }
        return t;
    }

    /** What {@code providers} contribute, in order. */
    public static UiTheme compose(Iterable<? extends UiThemeProvider> providers) {
        UiTheme.Builder theme = new UiTheme.Builder();
        for (UiThemeProvider p : providers) {
            p.contribute(theme);
            p.widgetAliases().forEach(theme::widgetAlias);
        }
        return theme.build();
    }

    /** Every legacy bare widget type of the installed theme and the namespaced one it stands for. */
    public static Map<String, String> widgetAliases() {
        return installed().widgetAliases();
    }

    /** {@code type}, or the namespaced type it is a legacy alias of. */
    public static String canonicalType(String type) {
        return installed().canonicalType(type);
    }
}
