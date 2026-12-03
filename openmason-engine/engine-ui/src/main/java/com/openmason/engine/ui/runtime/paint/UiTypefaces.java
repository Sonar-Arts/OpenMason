package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.UiBytes;
import io.github.humbleui.skija.Data;
import io.github.humbleui.skija.FontMgr;
import io.github.humbleui.skija.Typeface;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Map;
import java.util.Optional;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Document fonts ({@code font} dependencies), decoded once per content hash for the whole process:
 * every document naming the same bytes shares one {@link Typeface}. Faces are small and few, so
 * they live as long as the process (never closed: a {@code Font} built on one may outlive any
 * single document). Bytes that are not a font are remembered as a miss and logged once.
 */
public final class UiTypefaces {

    private static final Logger LOGGER = LoggerFactory.getLogger(UiTypefaces.class);
    private static final Map<String, Optional<Typeface>> BY_SHA = new ConcurrentHashMap<>();

    private UiTypefaces() {
    }

    /** The face for {@code bytes} (content hash {@code sha256}), or null when they are not a font. */
    public static Typeface get(String sha256, UiBytes bytes) {
        return BY_SHA.computeIfAbsent(sha256, k -> Optional.ofNullable(decode(k, bytes))).orElse(null);
    }

    private static Typeface decode(String sha256, UiBytes bytes) {
        try (Data data = Data.makeFromBytes(bytes.toArray())) {
            Typeface tf = FontMgr.getDefault().makeFromData(data);
            if (tf == null) {
                LOGGER.warn("UI font {} is not a font Skia can read", sha256);
            }
            return tf;
        } catch (RuntimeException | UnsatisfiedLinkError e) {
            LOGGER.warn("UI font {} could not be decoded: {}", sha256, e.getMessage());
            return null;
        }
    }
}
