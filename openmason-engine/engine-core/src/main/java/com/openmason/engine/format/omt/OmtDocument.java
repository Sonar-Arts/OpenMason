package com.openmason.engine.format.omt;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

import static com.openmason.engine.format.omt.CendaOmt.ADDR;
import static com.openmason.engine.format.omt.CendaOmt.F32;
import static com.openmason.engine.format.omt.CendaOmt.I32;
import static com.openmason.engine.format.omt.CendaOmt.I64;

/**
 * An {@code .omt} texture (Open Mason Texture) as the native codec holds it: the manifest (canvas, layers, active
 * layer, face mappings, materials, unknown sections) plus every archive entry. Layer and material PNGs are bytes;
 * nothing here decodes pixels. Reading and writing are {@code libomformat}'s ({@code co_omt_*}, OpenMason #3): the
 * written manifest is byte-identical to the retired Jackson writer's, and sections or entries this class does not
 * model survive a read and write untouched.
 *
 * <p>Not thread-safe: one thread at a time. Freed by {@link #close()} or, as a backstop, when unreachable.
 */
public final class OmtDocument implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    /** Canvas size, active layer index and the manifest's line ending (kept on write). */
    public record Info(int width, int height, int activeLayer, boolean crlf) {
    }

    /**
     * One layer in draw order (bottom first). {@code png} is the entry named {@code dataFile}, or empty when the
     * archive lacks it. The array is this record's own copy.
     */
    public record Layer(String name, String dataFile, byte[] png, float opacity, boolean visible) {
        public Layer {
            name = name == null ? "" : name;
            dataFile = dataFile == null ? "" : dataFile;
            png = png == null ? new byte[0] : png;
        }
    }

    /** A face's UV rectangle on a material. */
    public record FaceMapping(int faceId, int materialId, float u0, float v0, float u1, float v1, int uvRotation) {
    }

    /** A material; its PNG is the entry named {@code textureFile} ({@link #entries()}). */
    public record Material(int materialId, String name, String renderLayer, String textureFile) {
        public Material {
            name = name == null ? "" : name;
            renderLayer = renderLayer == null ? "" : renderLayer;
            textureFile = textureFile == null ? "" : textureFile;
        }
    }

    /** An archive entry that is neither the manifest nor a layer's PNG (material PNGs, unknown files). */
    public record Entry(String name, byte[] data) {
    }

    private static final class State implements Runnable {
        private MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null && !h.equals(MemorySegment.NULL)) {
                try {
                    CendaOmt.DESTROY.invokeExact(h);
                } catch (Throwable ignored) {
                    // best effort at shutdown
                }
            }
        }
    }

    private final State state;
    private final Cleaner.Cleanable cleanable;

    private OmtDocument(MemorySegment handle) {
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
    }

    /** True when the native codec is loaded. */
    public static boolean isAvailable() {
        return CendaOmt.isAvailable();
    }

    private static void requireAvailable() throws IOException {
        if (!CendaOmt.isAvailable()) {
            throw new IOException("Cenda model module unavailable: " + CendaOmt.unavailableReason());
        }
    }

    /** An empty texture: version "1.0", 16 x 16, no layers. */
    public static OmtDocument create() {
        if (!CendaOmt.isAvailable()) {
            throw new IllegalStateException("Cenda model module unavailable: " + CendaOmt.unavailableReason());
        }
        try {
            MemorySegment h = (MemorySegment) CendaOmt.CREATE.invokeExact();
            if (h.equals(MemorySegment.NULL)) throw new IllegalStateException("co_omt_create: " + CendaOmt.lastError());
            return new OmtDocument(h);
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    /** Parses an {@code .omt} archive. */
    public static OmtDocument read(byte[] bytes) throws IOException {
        requireAvailable();
        Objects.requireNonNull(bytes, "bytes");
        if (bytes.length == 0) throw new IOException("empty .omt");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = arena.allocate(bytes.length);
            MemorySegment.copy(bytes, 0, data, ValueLayout.JAVA_BYTE, 0, bytes.length);
            MemorySegment h = (MemorySegment) CendaOmt.READ.invokeExact(data, (long) bytes.length, MemorySegment.NULL);
            if (h.equals(MemorySegment.NULL)) throw new IOException("invalid .omt: " + CendaOmt.lastError());
            return new OmtDocument(h);
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    /** Serializes the archive: manifest, then each layer's PNG, then the other entries in their order. */
    public byte[] write() throws IOException {
        MemorySegment bytes;
        try {
            bytes = (MemorySegment) CendaOmt.WRITE.invokeExact(h());
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
        if (bytes.equals(MemorySegment.NULL)) throw new IOException("co_omt_write: " + CendaOmt.lastError());
        try {
            long size = (long) CendaOmt.BYTES_SIZE.invokeExact(bytes);
            MemorySegment data = (MemorySegment) CendaOmt.BYTES_DATA.invokeExact(bytes);
            return size <= 0 ? new byte[0] : data.reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        } finally {
            try {
                CendaOmt.BYTES_DESTROY.invokeExact(bytes);
            } catch (Throwable ignored) {
                // nothing left to do
            }
        }
    }

    @Override
    public void close() {
        cleanable.clean();
    }

    private MemorySegment h() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("OmtDocument is closed");
        return h;
    }

    private static void check(int rc, String what) {
        if (rc >= 0) return;
        String message = what + ": " + CendaOmt.lastError();
        if (rc == CendaOmt.ERR_ARG || rc == CendaOmt.ERR_RANGE) throw new IllegalArgumentException(message);
        throw new IllegalStateException(message);
    }

    // --- Manifest ----------------------------------------------------------------------------------------------

    /** The manifest's {@code version} ("" when the file has none). */
    public String version() {
        try {
            String v = CendaOmt.string((MemorySegment) CendaOmt.VERSION.invokeExact(h()));
            return v == null ? "" : v;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public void setVersion(String version) {
        try (Arena arena = Arena.ofConfined()) {
            check((int) CendaOmt.SET_VERSION.invokeExact(h(), arena.allocateFrom(version)), "co_omt_set_version");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public Info info() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(CendaOmt.INFO_BYTES, 4);
            check((int) CendaOmt.INFO_GET.invokeExact(h(), s), "co_omt_info_get");
            return new Info(s.get(I32, 0), s.get(I32, 4), s.get(I32, 8), s.get(I32, 12) != 0);
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public void setInfo(Info info) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(CendaOmt.INFO_BYTES, 4);
            s.set(I32, 0, info.width());
            s.set(I32, 4, info.height());
            s.set(I32, 8, info.activeLayer());
            s.set(I32, 12, info.crlf() ? 1 : 0);
            check((int) CendaOmt.INFO_SET.invokeExact(h(), s), "co_omt_info_set");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public List<Layer> layers() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = h();
            int n = (int) CendaOmt.LAYERS_GET.invokeExact(h, MemorySegment.NULL, 0);
            check(n, "co_omt_layers_get");
            MemorySegment s = arena.allocate(CendaOmt.LAYER_BYTES * Math.max(1, n), 8);
            check((int) CendaOmt.LAYERS_GET.invokeExact(h, s, n), "co_omt_layers_get");
            List<Layer> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long o = CendaOmt.LAYER_BYTES * i;
                out.add(new Layer(CendaOmt.string(s.get(ADDR, o)), CendaOmt.string(s.get(ADDR, o + 8)),
                    bytes(s.get(ADDR, o + 16), s.get(I64, o + 24)), s.get(F32, o + 32), s.get(I32, o + 36) != 0));
            }
            return out;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    /** Replaces the layer list (names and PNG bytes are copied). */
    public void setLayers(List<Layer> layers) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = layerStructs(arena, layers);
            check((int) CendaOmt.LAYERS_SET.invokeExact(h(), s, layers.size()), "co_omt_layers_set");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    static MemorySegment layerStructs(Arena arena, List<Layer> layers) {
        MemorySegment s = arena.allocate(CendaOmt.LAYER_BYTES * Math.max(1, layers.size()), 8);
        for (int i = 0; i < layers.size(); i++) {
            Layer l = layers.get(i);
            long o = CendaOmt.LAYER_BYTES * i;
            s.set(ADDR, o, arena.allocateFrom(l.name()));
            s.set(ADDR, o + 8, arena.allocateFrom(l.dataFile()));
            MemorySegment png = MemorySegment.NULL;
            if (l.png().length > 0) {
                png = arena.allocate(l.png().length);
                MemorySegment.copy(l.png(), 0, png, ValueLayout.JAVA_BYTE, 0, l.png().length);
            }
            s.set(ADDR, o + 16, png);
            s.set(I64, o + 24, (long) l.png().length);
            s.set(F32, o + 32, l.opacity());
            s.set(I32, o + 36, l.visible() ? 1 : 0);
        }
        return s;
    }

    public List<FaceMapping> faceMappings() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = h();
            int n = (int) CendaOmt.MAPPINGS_GET.invokeExact(h, MemorySegment.NULL, 0);
            check(n, "co_omt_mappings_get");
            MemorySegment s = arena.allocate(CendaOmt.MAPPING_BYTES * Math.max(1, n), 4);
            check((int) CendaOmt.MAPPINGS_GET.invokeExact(h, s, n), "co_omt_mappings_get");
            List<FaceMapping> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long o = CendaOmt.MAPPING_BYTES * i;
                out.add(new FaceMapping(s.get(I32, o), s.get(I32, o + 4), s.get(F32, o + 8), s.get(F32, o + 12),
                    s.get(F32, o + 16), s.get(F32, o + 20), s.get(I32, o + 24)));
            }
            return out;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public void setFaceMappings(List<FaceMapping> mappings) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(CendaOmt.MAPPING_BYTES * Math.max(1, mappings.size()), 4);
            for (int i = 0; i < mappings.size(); i++) {
                FaceMapping m = mappings.get(i);
                long o = CendaOmt.MAPPING_BYTES * i;
                s.set(I32, o, m.faceId());
                s.set(I32, o + 4, m.materialId());
                s.set(F32, o + 8, m.u0());
                s.set(F32, o + 12, m.v0());
                s.set(F32, o + 16, m.u1());
                s.set(F32, o + 20, m.v1());
                s.set(I32, o + 24, m.uvRotation());
                s.set(I32, o + 28, 0);
            }
            check((int) CendaOmt.MAPPINGS_SET.invokeExact(h(), s, mappings.size()), "co_omt_mappings_set");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public List<Material> materials() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = h();
            int n = (int) CendaOmt.MATERIALS_GET.invokeExact(h, MemorySegment.NULL, 0);
            check(n, "co_omt_materials_get");
            MemorySegment s = arena.allocate(CendaOmt.MATERIAL_BYTES * Math.max(1, n), 8);
            check((int) CendaOmt.MATERIALS_GET.invokeExact(h, s, n), "co_omt_materials_get");
            List<Material> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long o = CendaOmt.MATERIAL_BYTES * i;
                out.add(new Material(s.get(I32, o + 24), CendaOmt.string(s.get(ADDR, o)),
                    CendaOmt.string(s.get(ADDR, o + 8)), CendaOmt.string(s.get(ADDR, o + 16))));
            }
            return out;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    public void setMaterials(List<Material> materials) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(CendaOmt.MATERIAL_BYTES * Math.max(1, materials.size()), 8);
            for (int i = 0; i < materials.size(); i++) {
                Material m = materials.get(i);
                long o = CendaOmt.MATERIAL_BYTES * i;
                s.set(ADDR, o, arena.allocateFrom(m.name()));
                s.set(ADDR, o + 8, arena.allocateFrom(m.renderLayer()));
                s.set(ADDR, o + 16, arena.allocateFrom(m.textureFile()));
                s.set(I32, o + 24, m.materialId());
                s.set(I32, o + 28, 0);
            }
            check((int) CendaOmt.MATERIALS_SET.invokeExact(h(), s, materials.size()), "co_omt_materials_set");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    // --- Other entries -------------------------------------------------------------------------------------------

    /** Entries that are not layers (material PNGs, unknown files), in archive order. */
    public List<Entry> entries() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = h();
            int n = (int) CendaOmt.ENTRY_COUNT.invokeExact(h);
            check(n, "co_omt_entry_count");
            MemorySegment name = arena.allocate(ADDR), data = arena.allocate(ADDR), size = arena.allocate(I64);
            List<Entry> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                check((int) CendaOmt.ENTRY_GET.invokeExact(h, i, name, data, size), "co_omt_entry_get");
                out.add(new Entry(CendaOmt.string(name.get(ADDR, 0)), bytes(data.get(ADDR, 0), size.get(I64, 0))));
            }
            return out;
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    /** The entry called {@code name}, or null. */
    public byte[] entry(String name) {
        for (Entry e : entries()) {
            if (e.name().equals(name)) return e.data();
        }
        return null;
    }

    /** Replaces or appends an entry by name; {@code data} null removes it. The manifest and layer files are refused. */
    public void setEntry(String name, byte[] data) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bytes = MemorySegment.NULL;
            long size = 0;
            if (data != null) {
                bytes = arena.allocate(Math.max(1, data.length));
                MemorySegment.copy(data, 0, bytes, ValueLayout.JAVA_BYTE, 0, data.length);
                size = data.length;
            }
            check((int) CendaOmt.ENTRY_SET.invokeExact(h(), arena.allocateFrom(name), bytes, size), "co_omt_entry_set");
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    private static byte[] bytes(MemorySegment data, long size) {
        if (size <= 0 || data.equals(MemorySegment.NULL)) return new byte[0];
        return data.reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
    }
}
