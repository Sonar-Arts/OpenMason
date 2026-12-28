package com.openmason.engine.rendering.particles.omfx;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.foreign.MemorySegment;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

/**
 * Reads and writes {@code .omfx} v2 (OM #101), the engine-owned, game-neutral source format for FX systems.
 *
 * <h2>Container</h2>
 * A zip archive, like OMO/OMT:
 * <pre>
 * manifest.json   { "format": "openmason.fx", "version": 2, "id": "campfire", "author": "...",
 *                   "extensions": { "&lt;namespace&gt;:&lt;name&gt;": { ...game data, kept byte for byte... } } }
 * system.json     the FX system: effects, emitters (timeline), exposed parameters, bindings, events, light,
 *                 sound definitions + cues, and the sprite table (see below)
 * graphs/*.json   the FX graph IR ({@code openmason.fxgraph}) of each effect that has custom modules
 * textures/*      embedded sprites, PNG or OMT
 * sounds/*        embedded samples of the shared {@code format.sound} definitions
 * (anything else) game data entries, written back unchanged
 * </pre>
 *
 * <h2>system.json</h2>
 * <pre>{@code
 * { "effects":    [ { ...an openmason.particles v1 effect..., "graph": "graphs/fire.json" } ],
 *   "emitters":   [ { "name": "fire", "effect": "fire", "offset": [0, 0, 0], "delay": 0,
 *                     "duration": "forever", "loops": 1, "interval": 0, "burst": 0, "rateScale": 1,
 *                     "sizeScale": 1, "speedScale": 1, "tint": "#FFFFFFFF", "direction": null } ],
 *   "parameters": [ { "name": "intensity", "type": "float", "default": 1 },
 *                   { "name": "wind", "type": "vector", "default": [1, 0, 0] },
 *                   { "name": "tint", "type": "color", "default": [1, 1, 1, 1] } ],
 *   "bindings":   [ { "parameter": "intensity", "target": "rate", "emitter": null, "scale": 1, "bias": 0 } ],
 *   "events":     [ { "trigger": "collision", "source": "debris", "spawnInto": "dust", "count": 2,
 *                     "inherit": 0.1, "chance": 1, "forward": null, "sound": null } ],
 *   "light":      { "color": "#FF9A48FF", "intensity": 1.4, "radius": 9, "keys": [[0, 1]], "loopKeys": false,
 *                   "flicker": 0.3, "flickerHz": 7, "offset": [0, 0.4, 0] },
 *   "sounds":     [ ...the shared sounds[] wire shape (event, file|resource, checksum, volume, pitch)... ],
 *   "cues":       [ { "trigger": "play", "emitter": null, "sound": "fire-ignite", "volume": 1 } ],
 *   "sprites":    [ { "name": "smoke_0", "file": "textures/smoke_0.png" } ] }
 * }</pre>
 * Effects are stored once by name; emitters and sub-emitters reference them. A texture name an effect lists that
 * the sprite table leaves out is the host's to resolve. Every member is written, so a write/read round trip
 * reproduces the document exactly; writing is deterministic (fixed entry order and timestamps).
 *
 * <p>Malformed documents fail with an {@link IOException} saying what and where. Version 1 {@code .omfx} files
 * (plain {@code openmason.particles} JSON) are read by {@link OmfxMigration}.
 */
public final class OmfxCodec {

    /** The manifest's {@code format}. */
    public static final String FORMAT = "openmason.fx";
    /** The version this engine writes and reads. */
    public static final int VERSION = 2;
    public static final String FILE_EXTENSION = ".omfx";

    public static final String MANIFEST = "manifest.json";
    public static final String SYSTEM = "system.json";
    public static final String GRAPHS_DIR = "graphs/";
    public static final String TEXTURES_DIR = "textures/";
    public static final String SOUNDS_DIR = "sounds/";

    private static final ObjectMapper MAPPER = new ObjectMapper();

    private OmfxCodec() {
    }

    /** True when {@code bytes} start like a zip archive (a v2 document; v1 is JSON text). */
    public static boolean isArchive(byte[] bytes) {
        return bytes != null && bytes.length >= 4 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3
                && bytes[3] == 4;
    }

    public static OmfxDocument read(Path file) throws IOException {
        return read(Files.readAllBytes(file));
    }

    public static OmfxDocument read(byte[] bytes) throws IOException {
        return document(ParticleApi.read(arena -> {
            MemorySegment file = ParticleApi.segment(arena, bytes);
            return (MemorySegment) ParticleApi.DOCUMENT_READ.invokeExact(file, (long) bytes.length);
        }));
    }

    /** Reads a v2 document; the stream is read to its end but not closed. */
    public static OmfxDocument read(InputStream in) throws IOException {
        return read(in.readAllBytes());
    }

    static OmfxDocument document(byte[] wire) {
        return FxWire.document(new FxWire.Reader(wire), e -> e);
    }

    private static byte[] wire(OmfxDocument doc) throws IOException {
        try {
            return FxWire.encode(doc, FxWire::put);
        } catch (IllegalArgumentException e) {
            throw new IOException("cannot write " + doc.id() + ": " + e.getMessage(), e);
        }
    }

    /** The document as archive bytes. */
    public static byte[] write(OmfxDocument doc) throws IOException {
        byte[] wire = wire(doc);
        return ParticleApi.read(arena -> {
            MemorySegment w = ParticleApi.segment(arena, wire);
            return (MemorySegment) ParticleApi.DOCUMENT_WRITE.invokeExact(w, (long) wire.length);
        });
    }

    /** Writes the document to {@code file} through a sibling temp file, so a failed write leaves the old file. */
    public static void write(OmfxDocument doc, Path file) throws IOException {
        byte[] bytes = write(doc);
        Path abs = file.toAbsolutePath();
        Path dir = abs.getParent();
        if (dir != null) {
            Files.createDirectories(dir);
        }
        Path tmp = Files.createTempFile(dir, abs.getFileName().toString(), ".tmp");
        try {
            Files.write(tmp, bytes);
            try {
                Files.move(tmp, abs, StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            } catch (IOException atomicUnsupported) {
                Files.move(tmp, abs, StandardCopyOption.REPLACE_EXISTING);
            }
        } finally {
            Files.deleteIfExists(tmp);
        }
    }

    /** Writes the document as a zip archive; the stream is not closed. */
    public static void write(OmfxDocument doc, OutputStream out) throws IOException {
        out.write(write(doc));
    }

    // ------------------------------------------------------------------------------------------------
    // Editable view (editors, MCP tools)
    // ------------------------------------------------------------------------------------------------

    /**
     * The document's system as an editable {@code system.json} tree: the archive form with every graph inline (a
     * {@code openmason.fxgraph} object in its effect) and no {@code sprites} table — the document's sprites and
     * sound files are its own, untouched by edits of this view. Feed an edited copy to {@link #withSystemJson}.
     */
    public static ObjectNode toSystemJson(OmfxDocument doc) {
        try {
            byte[] wire = wire(doc);
            return (ObjectNode) MAPPER.readTree(ParticleApi.read(arena -> {
                MemorySegment w = ParticleApi.segment(arena, wire);
                return (MemorySegment) ParticleApi.DOCUMENT_JSON.invokeExact(w, (long) wire.length);
            }));
        } catch (IOException e) {
            throw new IllegalStateException(doc.id() + ": " + e.getMessage(), e);
        }
    }

    /**
     * {@code doc} with its system replaced by {@code system} (the {@link #toSystemJson} shape; graphs inline or
     * omitted), read by the same strict reader as a file. The id, author, sprites, extensions and extra files are
     * kept; embedded sound defs must name sound files the document already holds (files no def uses any more are
     * dropped); a {@code sprites} member is ignored. Fails with a reason, leaving {@code doc} as it was.
     */
    public static OmfxDocument withSystemJson(OmfxDocument doc, JsonNode system) throws IOException {
        byte[] wire = wire(doc), json = MAPPER.writeValueAsBytes(system);
        return document(ParticleApi.read(arena -> {
            MemorySegment w = ParticleApi.segment(arena, wire), j = ParticleApi.segment(arena, json);
            return (MemorySegment) ParticleApi.DOCUMENT_WITH_JSON.invokeExact(w, (long) wire.length, j, (long) json.length);
        }));
    }
}
