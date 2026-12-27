package com.openmason.engine.ui.l10n;

import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;

/** The language documents speak: catalogs and the player's locale. Open documents follow every change. */
public final class UiLocalizer {

    private final Map<Locale, MessageCatalog> catalogs = new HashMap<>();
    private Locale locale = Locale.ENGLISH;
    private boolean pseudo;
    private int revision;

    /** English, which is also what a message falls back to. */
    public static UiLocalizer english() {
        return new UiLocalizer();
    }

    /** Replaces the locale's catalog. */
    public void addCatalog(MessageCatalog catalog) {
        catalogs.put(Objects.requireNonNull(catalog, "catalog").locale(), catalog);
        revision++;
    }

    public Collection<MessageCatalog> catalogs() {
        return Collections.unmodifiableCollection(catalogs.values());
    }

    public Locale locale() {
        return locale;
    }

    public void setLocale(Locale newLocale) {
        locale = Objects.requireNonNull(newLocale, "locale");
        revision++;
    }

    /** Accented, bracketed, longer text: shows what is hard-coded or does not fit. */
    public void setPseudo(boolean on) {
        pseudo = on;
        revision++;
    }

    public boolean pseudo() {
        return pseudo;
    }

    /** Grows with every change. */
    public int revision() {
        return revision;
    }
}
