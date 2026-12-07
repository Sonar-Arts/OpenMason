package com.openmason.engine.format.oma;

import com.openmason.engine.anim.AnimClipDocument;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;

/**
 * Reads Open Mason Animation ({@code .omanim}) archives into an immutable {@link ParsedAnimClip} for runtime
 * playback.
 *
 * <p>A binding: the archive is parsed by the native codec (Cenda {@code libomformat}, {@code cm_*}, through
 * {@link AnimClipDocument}), which reads 1.0 to 1.3, so a clip's morph tracks arrive too. There is no Java parser
 * and no fallback (OpenMason #2): without the Cenda library a read throws. The archive layout is documented on
 * {@link OMAFormat} and, in full, on the native {@code omformat/omanim.hpp}.
 */
public class OMAReader {

    private static final Logger logger = LoggerFactory.getLogger(OMAReader.class);

    /** Thrown when the {@code .omanim} archive is structurally invalid. */
    public static class OMAParseException extends IOException {
        public OMAParseException(String message) { super(message); }
        public OMAParseException(String message, Throwable cause) { super(message, cause); }
    }

    /** Read a clip from raw {@code .omanim} archive bytes. */
    public ParsedAnimClip read(byte[] omaBytes) throws IOException {
        if (omaBytes == null) {
            throw new OMAParseException("OMA byte array is null");
        }
        ParsedAnimClip clip;
        try (AnimClipDocument doc = AnimClipDocument.read(omaBytes)) {
            clip = doc.toParsedClip();
        } catch (IOException e) {
            throw new OMAParseException(e.getMessage(), e);
        }
        logger.info("Parsed OMA clip '{}' ({} tracks, duration={}s, fps={}, loop={}, layer={})",
                clip.name(), clip.tracks().size(), clip.duration(), clip.fps(), clip.loop(), clip.layer().type());
        return clip;
    }

    /** Read a clip from an {@code .omanim} archive stream (read to its end; the caller closes it). */
    public ParsedAnimClip read(InputStream omaStream) throws IOException {
        return read(omaStream.readAllBytes());
    }
}
