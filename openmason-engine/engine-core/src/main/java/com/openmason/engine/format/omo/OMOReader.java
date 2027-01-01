package com.openmason.engine.format.omo;

import com.openmason.engine.abi.ModelAbi;
import com.openmason.engine.abi.ModelAbi.co_face_mapping;
import com.openmason.engine.abi.ModelAbi.co_material;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.mesh.ParsedFaceMapping;
import com.openmason.engine.format.mesh.ParsedMaterialData;
import com.openmason.engine.format.mesh.ParsedMeshData;

import java.io.IOException;
import java.io.InputStream;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.IntFunction;

/**
 * What an {@code .omo} says about its mesh, faces and materials, for who computes on that (block stamps and textures, shapes); a
 * model is drawn from an {@code EntityGeometry}. The codec is native ({@code co_doc}, {@code cenda/model.h}).
 */
public class OMOReader {

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /**
     * @param meshData            null when the model has none
     * @param defaultTextureBytes its {@code texture.omt}, or null
     */
    public record ReadResult(ParsedMeshData meshData, List<ParsedFaceMapping> faceMappings, List<ParsedMaterialData> materials,
                             byte[] defaultTextureBytes) {
    }

    /** @throws IOException when the bytes are no {@code .omo}, or the native library is unavailable */
    public ReadResult read(InputStream omo) throws IOException {
        return read(omo.readAllBytes());
    }

    /** @throws IOException when the bytes are no {@code .omo}, or the native library is unavailable */
    public ReadResult read(byte[] omo) throws IOException {
        if (!ModelAbi.API.available()) throw new IOException(ModelAbi.API.failure());
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment doc = ModelAbi.co_doc_read(arena.allocateFrom(ValueLayout.JAVA_BYTE, omo), omo.length, MemorySegment.NULL);
            if (doc.equals(MemorySegment.NULL)) throw new IOException("invalid .omo: " + NativeApi.text(ModelAbi.co_last_error()));
            try {
                MemorySegment pointer = arena.allocate(ValueLayout.ADDRESS);
                byte[] texture = bytes(pointer, ModelAbi.co_doc_texture(doc, pointer));
                return new ReadResult(mesh(doc, arena), mappings(doc, arena), materials(doc, arena), texture);
            } finally {
                ModelAbi.co_doc_destroy(doc);
            }
        }
    }

    private static ParsedMeshData mesh(MemorySegment doc, Arena arena) {
        if ((ModelAbi.co_doc_flags(doc) & ModelAbi.CO_DOC_HAS_MESH) == 0) return null;
        IntFunction<MemorySegment> array = which -> {
            MemorySegment out = arena.allocate(ValueLayout.ADDRESS);
            long n = ModelAbi.co_doc_mesh_array(doc, which, out);
            return n < 0 ? null : n == 0 ? MemorySegment.NULL : out.get(ValueLayout.ADDRESS, 0).reinterpret(4 * n);
        };
        return new ParsedMeshData(floats(array.apply(ModelAbi.CO_MESH_VERTICES)), floats(array.apply(ModelAbi.CO_MESH_TEX_COORDS)),
                ints(array.apply(ModelAbi.CO_MESH_INDICES)), ints(array.apply(ModelAbi.CO_MESH_TRIANGLE_FACE_IDS)),
                NativeApi.text(ModelAbi.co_doc_get_string(doc, ModelAbi.CO_FIELD_UV_MODE)));
    }

    private static float[] floats(MemorySegment array) {
        return array == null ? null : array.toArray(F32);
    }

    private static int[] ints(MemorySegment array) {
        return array == null ? null : array.toArray(I32);
    }

    private static List<ParsedFaceMapping> mappings(MemorySegment doc, Arena arena) {
        int n = ModelAbi.co_doc_face_mappings_get(doc, MemorySegment.NULL, 0);
        MemorySegment s = co_face_mapping.allocate(arena, n);
        ModelAbi.co_doc_face_mappings_get(doc, s, n);
        List<ParsedFaceMapping> out = new ArrayList<>(n);
        for (long o = 0; o < co_face_mapping.BYTES * n; o += co_face_mapping.BYTES) {
            out.add(new ParsedFaceMapping(co_face_mapping.get_face_id(s, o), co_face_mapping.get_material_id(s, o),
                    co_face_mapping.get_u0(s, o), co_face_mapping.get_v0(s, o), co_face_mapping.get_u1(s, o),
                    co_face_mapping.get_v1(s, o), co_face_mapping.get_uv_rotation_degrees(s, o),
                    co_face_mapping.get_auto_resize(s, o) != 0));
        }
        return out;
    }

    private static List<ParsedMaterialData> materials(MemorySegment doc, Arena arena) {
        Map<String, byte[]> images = images(doc, arena);
        int n = ModelAbi.co_doc_materials_get(doc, MemorySegment.NULL, 0);
        MemorySegment s = co_material.allocate(arena, n);
        ModelAbi.co_doc_materials_get(doc, s, n);
        List<ParsedMaterialData> out = new ArrayList<>(n);
        for (long o = 0; o < co_material.BYTES * n; o += co_material.BYTES) {
            String file = NativeApi.text(co_material.get_texture_file(s, o));
            float[] color = null;
            if (co_material.get_has_base_color(s, o) != 0) {
                color = new float[4];
                for (int c = 0; c < 4; c++) color[c] = co_material.get_base_color(s, o, c);
            }
            out.add(new ParsedMaterialData(co_material.get_material_id(s, o), NativeApi.text(co_material.get_name(s, o)), file,
                    file == null ? null : images.get(file), NativeApi.text(co_material.get_render_layer(s, o)),
                    co_material.get_emissive(s, o) != 0, co_material.get_tint_color(s, o), color));
        }
        return out;
    }

    private static Map<String, byte[]> images(MemorySegment doc, Arena arena) {
        MemorySegment name = arena.allocate(ValueLayout.ADDRESS), data = arena.allocate(ValueLayout.ADDRESS), size = arena.allocate(I64);
        Map<String, byte[]> out = new HashMap<>();
        for (int i = 0; i < ModelAbi.co_doc_entry_count(doc, ModelAbi.CO_ENTRIES_IMAGES); i++) {
            ModelAbi.co_doc_entry_get(doc, ModelAbi.CO_ENTRIES_IMAGES, i, name, data, size);
            byte[] png = bytes(data, size.get(I64, 0));
            out.put(NativeApi.text(name.get(ValueLayout.ADDRESS, 0)), png == null ? new byte[0] : png);
        }
        return out;
    }

    /** What {@code pointer} points to; null when that is nothing. */
    private static byte[] bytes(MemorySegment pointer, long size) {
        return size <= 0 ? null : pointer.get(ValueLayout.ADDRESS, 0).reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
    }
}
