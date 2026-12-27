package com.openmason.engine.ui.l10n;

import java.io.IOException;
import java.io.Reader;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;
import java.util.Properties;
import java.util.TreeMap;

/** The messages of one locale: key -> ICU-style pattern (docs/ui-program/ui-input.md section 8). The runtime formats them. */
public record MessageCatalog(Locale locale, Map<String, String> messages) {

    public MessageCatalog {
        Objects.requireNonNull(locale, "locale");
        messages = Map.copyOf(messages);
    }

    public static MessageCatalog of(Locale locale, Map<String, String> messages) {
        return new MessageCatalog(locale, messages);
    }

    /** A {@code .properties} file. */
    public static MessageCatalog load(Locale locale, Reader reader) throws IOException {
        Properties p = new Properties();
        p.load(reader);
        Map<String, String> messages = new TreeMap<>();
        p.stringPropertyNames().forEach(key -> messages.put(key, p.getProperty(key)));
        return of(locale, messages);
    }
}
