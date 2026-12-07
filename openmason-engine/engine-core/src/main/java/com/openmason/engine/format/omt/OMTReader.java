package com.openmason.engine.format.omt;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * Reads Open Mason Texture ({@code .omt}) archives into an {@link OMTArchive}: the canvas size and each layer's PNG
 * bytes, undecoded (callers decode with whatever image library suits them).
 *
 * <p>A binding: the archive is parsed by the native codec (Cenda {@code libomformat}, {@code co_omt_*}, through
 * {@link OmtDocument}). There is no Java parser and no fallback (OpenMason #3): without the Cenda library a read
 * throws. Face mappings, materials and unknown entries are not part of the {@link OMTArchive} view; use
 * {@link OmtDocument} for the whole file.
 */
public final class OMTReader {

    private static final Logger logger = LoggerFactory.getLogger(OMTReader.class);

    /** Read an OMT archive from raw ZIP bytes. */
    public OMTArchive read(byte[] omtBytes) throws IOException {
        if (omtBytes == null || omtBytes.length == 0) {
            throw new IOException("OMT data is empty");
        }
        try (OmtDocument doc = OmtDocument.read(omtBytes)) {
            OmtDocument.Info info = doc.info();
            if (info.width() <= 0 || info.height() <= 0) {
                throw new IOException("OMT manifest has no valid canvasSize: " + info.width() + "x" + info.height());
            }
            List<OmtDocument.Layer> stored = doc.layers();
            if (stored.isEmpty()) {
                throw new IOException("OMT manifest contains no layers");
            }
            List<OMTArchive.Layer> layers = new ArrayList<>(stored.size());
            for (OmtDocument.Layer layer : stored) {
                if (layer.png().length == 0) {
                    throw new IOException("OMT layer PNG missing from archive: " + layer.dataFile());
                }
                layers.add(new OMTArchive.Layer(layer.name(), layer.visible(), layer.opacity(), layer.png()));
            }
            int active = Math.max(0, Math.min(info.activeLayer(), layers.size() - 1));
            logger.debug("Read OMT archive: {}x{}, {} layer(s)", info.width(), info.height(), layers.size());
            return new OMTArchive(new OMTArchive.CanvasSize(info.width(), info.height()), layers, active);
        }
    }

    /** Read an OMT archive from a stream (read to its end; the caller closes it). */
    public OMTArchive read(InputStream in) throws IOException {
        return read(in.readAllBytes());
    }
}
