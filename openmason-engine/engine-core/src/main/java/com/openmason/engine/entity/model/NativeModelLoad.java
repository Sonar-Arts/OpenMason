package com.openmason.engine.entity.model;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.omo.MaskPlan;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigJoint;
import com.openmason.engine.rig.RigModel;
import com.openmason.engine.rig.RigMorphs;
import com.openmason.engine.rig.Skin;
import org.joml.Vector3f;

import java.io.IOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The FFM binding of the native model loader ({@code mason/model_load.h}, {@code mml_*}, OpenMason #196), which has the rules: from
 * an OMO document to an {@link EntityGeometry}. There is no Java fallback.
 */
final class NativeModelLoad {

    /** Must equal {@code MML_ABI_VERSION} in model_load.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code mml_mesh}: 8 pointers, 8 counts, 6 floats. */
    private static final long MESH_BYTES = 120;
    private static final long MESH_LOW = 96;
    private static final long FACE_BYTES = 24;
    private static final long MATERIAL_BYTES = 48;
    /** {@code cr_joint_desc} and its flags. */
    private static final long JOINT_BYTES = 80;
    private static final int HAS_GEOMETRY = 1;
    private static final int HIDDEN = 2;

    private static final NativeApi API = NativeApi.open("Mason model loading", "mml_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mml_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle LOAD = API.function("mml_load", FunctionDescriptor.of(ADDR, ADDR, I32));
    private static final MethodHandle DESTROY = API.function("mml_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle MESH = API.function("mml_mesh_get", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle JOINTS = API.function("mml_joints", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle WEIGHTS = API.function("mml_weights", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle MATERIAL = API.function("mml_material_get", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
    private static final MethodHandle TAKE_RIG = API.function("mml_take_rig", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle TAKE_MORPHS = API.function("mml_take_morphs", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle TAKE_GROUPS = API.function("mml_take_groups", FunctionDescriptor.of(ADDR, ADDR));

    private NativeModelLoad() {
    }

    /** @throws IOException when the model cannot be drawn (no mesh, a broken picture), or the native library is unavailable */
    static EntityGeometry load(OmoDocument doc) throws IOException {
        if (!API.available()) throw new IOException(API.failure());
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment model = (MemorySegment) LOAD.invokeExact(doc.handle(), 0);
            if (model.equals(MemorySegment.NULL)) {
                throw new IOException("OMO model: " + NativeApi.text((MemorySegment) LAST_ERROR.invokeExact()));
            }
            try {
                return geometry(arena, model, doc);
            } finally {
                DESTROY.invokeExact(model);
            }
        } catch (IOException e) {
            throw e;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static EntityGeometry geometry(Arena arena, MemorySegment model, OmoDocument doc) throws Throwable {
        MemorySegment mesh = arena.allocate(MESH_BYTES, 8);
        int unused = (int) MESH.invokeExact(model, mesh);
        long vertices = mesh.get(I32, 64);
        long indices = mesh.get(I32, 68);
        long influences = mesh.get(I32, 72);
        int partCount = mesh.get(I32, 80);
        int jointCount = mesh.get(I32, 84);
        boolean hasUvs = mesh.get(I32, 92) != 0;

        List<RigJoint> joints = joints(arena, model, partCount, jointCount);
        MemorySegment morphs = (MemorySegment) TAKE_MORPHS.invokeExact(model);
        RigMorphs targets = morphs.equals(MemorySegment.NULL) ? null : RigMorphs.adopt(morphs);
        Rig rig = Rig.adopt(joints, (MemorySegment) TAKE_RIG.invokeExact(model));
        MemorySegment groups = (MemorySegment) TAKE_GROUPS.invokeExact(model);
        MaskPlan plan = groups.equals(MemorySegment.NULL) ? null : MaskPlan.adopt(groups);

        PackedSkin packed = new PackedSkin(array(mesh, 40, I32, vertices * 2).toArray(I32),
                array(mesh, 48, I16, influences * 2).toArray(I16));
        RigModel rigModel = RigModel.of(joints, partCount, array(mesh, 32, I32, vertices).toArray(I32), weights(arena, model),
                targets, rig, packed);
        boolean flat = mesh.get(ADDR, 24).equals(MemorySegment.NULL);
        return new EntityGeometry(
                array(mesh, 0, F32, vertices * 3).toArray(F32),
                hasUvs ? array(mesh, 8, F32, vertices * 2).toArray(F32) : new float[0],
                array(mesh, 16, I32, indices).toArray(I32),
                parts(doc, joints.getFirst(), faces(mesh, partCount)),
                materials(arena, model, mesh.get(I32, 88)),
                mesh.get(F32, MESH_LOW + 4),
                sockets(doc), rigModel,
                flat ? null : array(mesh, 24, I16, vertices * 2).toArray(I16), plan);
    }

    private static MemorySegment array(MemorySegment struct, long pointer, ValueLayout of, long count) {
        return struct.get(ADDR, pointer).reinterpret(count * of.byteSize());
    }

    private static List<List<EntityFace>> faces(MemorySegment mesh, int partCount) {
        List<List<EntityFace>> of = new ArrayList<>(partCount);
        for (int p = 0; p < partCount; p++) of.add(new ArrayList<>());
        long count = mesh.get(I32, 76);
        MemorySegment faces = mesh.get(ADDR, 56).reinterpret(count * FACE_BYTES);
        for (long f = 0; f < count * FACE_BYTES; f += FACE_BYTES) {
            of.get(faces.get(I32, f)).add(new EntityFace(faces.get(I32, f + 4), faces.get(I32, f + 8), faces.get(I32, f + 12),
                    faces.get(I32, f + 16)));
        }
        return of;
    }

    /** As the document has them; a model without parts is one at rest. */
    private static List<EntityPart> parts(OmoDocument doc, RigJoint first, List<List<EntityFace>> faces) {
        List<OMOFormat.PartEntry> entries = doc.parts();
        if (entries.isEmpty()) {
            return List.of(new EntityPart(first.id(), first.name(), null, new Vector3f(), new Vector3f(), new Vector3f(),
                    new Vector3f(1), faces.getFirst()));
        }
        List<EntityPart> out = new ArrayList<>(entries.size());
        for (OMOFormat.PartEntry p : entries) {
            out.add(new EntityPart(p.id(), p.name(), p.parentId(),
                    new Vector3f(p.originX(), p.originY(), p.originZ()), new Vector3f(p.posX(), p.posY(), p.posZ()),
                    new Vector3f(p.rotX(), p.rotY(), p.rotZ()), new Vector3f(p.scaleX(), p.scaleY(), p.scaleZ()),
                    faces.get(out.size()), p.visible()));
        }
        return out;
    }

    private static List<EntityAttachmentPoint> sockets(OmoDocument doc) {
        List<EntityAttachmentPoint> out = new ArrayList<>();
        for (OMOFormat.AttachmentPointEntry a : doc.attachmentPoints()) {
            out.add(new EntityAttachmentPoint(a.id(), a.name(), a.parentPartId(), a.parentPartName(),
                    new Vector3f(a.posX(), a.posY(), a.posZ()), new Vector3f(a.rotX(), a.rotY(), a.rotZ()),
                    new Vector3f(a.scaleX(), a.scaleY(), a.scaleZ())));
        }
        return out;
    }

    private static List<RigJoint> joints(Arena arena, MemorySegment model, int partCount, int count) throws Throwable {
        MemorySegment idsOut = arena.allocate(ADDR);
        MemorySegment namesOut = arena.allocate(ADDR);
        MemorySegment descs = ((MemorySegment) JOINTS.invokeExact(model, idsOut, namesOut)).reinterpret(JOINT_BYTES * count);
        MemorySegment ids = idsOut.get(ADDR, 0).reinterpret(ADDR.byteSize() * count);
        MemorySegment names = namesOut.get(ADDR, 0).reinterpret(ADDR.byteSize() * count);
        List<RigJoint> out = new ArrayList<>(count);
        for (int j = 0; j < count; j++) {
            MemorySegment d = descs.asSlice(JOINT_BYTES * j, JOINT_BYTES);
            int flags = d.get(I32, 8);
            out.add(new RigJoint(NativeApi.text(ids.getAtIndex(ADDR, j)), NativeApi.text(names.getAtIndex(ADDR, j)),
                    j < partCount ? RigJoint.Kind.PART : RigJoint.Kind.BONE, d.get(I32, 0), (flags & HAS_GEOMETRY) != 0,
                    vector(d, 16), vector(d, 28), vector(d, 40), vector(d, 52), vector(d, 64), (flags & HIDDEN) != 0));
        }
        return out;
    }

    private static Vector3f vector(MemorySegment s, long offset) {
        return new Vector3f(s.get(F32, offset), s.get(F32, offset + 4), s.get(F32, offset + 8));
    }

    private static List<Skin.Influence> weights(Arena arena, MemorySegment model) throws Throwable {
        MemorySegment out = arena.allocate(ADDR, 4);
        int rows = (int) WEIGHTS.invokeExact(model, out, out.asSlice(8), out.asSlice(16), out.asSlice(24));
        if (rows == 0) return List.of();
        int[] vertices = array(out, 0, I32, rows).toArray(I32);
        int[] offsets = array(out, 8, I32, rows + 1L).toArray(I32);
        int[] joints = array(out, 16, I32, offsets[rows]).toArray(I32);
        float[] weights = array(out, 24, F32, offsets[rows]).toArray(F32);
        List<Skin.Influence> list = new ArrayList<>(rows);
        for (int r = 0; r < rows; r++) {
            list.add(new Skin.Influence(vertices[r], Arrays.copyOfRange(joints, offsets[r], offsets[r + 1]),
                    Arrays.copyOfRange(weights, offsets[r], offsets[r + 1])));
        }
        return list;
    }

    private static Map<Integer, MaterialImage> materials(Arena arena, MemorySegment model, int count) throws Throwable {
        Map<Integer, MaterialImage> out = new HashMap<>();
        MemorySegment m = arena.allocate(MATERIAL_BYTES, 8);
        for (int i = 0; i < count; i++) {
            int unused = (int) MATERIAL.invokeExact(model, i, m);
            int width = m.get(I32, 20);
            int height = m.get(I32, 24);
            out.put(m.get(I32, 16), new MaterialImage(width, height,
                    m.get(ADDR, 8).reinterpret(4L * width * height).toArray(ValueLayout.JAVA_BYTE),
                    m.get(I32, 28) == 0 ? null : m.asSlice(32, 16).toArray(F32)));
        }
        return out;
    }
}
