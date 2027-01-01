package com.openmason.engine.entity.model;

import com.openmason.engine.abi.ModelLoadAbi;
import com.openmason.engine.abi.ModelLoadAbi.mml_face;
import com.openmason.engine.abi.ModelLoadAbi.mml_material;
import com.openmason.engine.abi.ModelLoadAbi.mml_mesh;
import com.openmason.engine.abi.ModelLoadAbi.mml_socket;
import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_joint_desc;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigJoint;
import com.openmason.engine.rig.SocketSet;
import org.joml.Vector3f;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * One loaded model (a variant of an entity, a state of a block): a handle on the engine's own ({@code mml_model},
 * {@code mason/model_load.h}, which has the rules of loading). Vertices are in model space at the rest pose. It never changes, any
 * thread may read it, and two are equal only when they are the same one. {@code UploadedModel} draws it from where it lies.
 *
 * <p>The native model goes when nothing refers to this object any more, nor to anything it handed out: its rig, its sockets, its
 * pictures.
 */
public final class EntityGeometry {

    /** Frees the model. What is made of its memory is bound to it and keeps it. */
    private final Arena arena = Arena.ofAuto();
    private final MemorySegment model, mesh;
    private final Rig rig;
    private volatile List<EntityPart> parts;
    private volatile List<EntityAttachmentPoint> attachmentPoints;
    private volatile Map<Integer, MaterialImage> materials;
    private SocketSet sockets;

    /** @see EntityModelLoader#geometry */
    EntityGeometry(byte[] omo) throws IOException {
        if (!ModelLoadAbi.API.available()) throw new IOException(ModelLoadAbi.API.failure());
        MemorySegment loaded;
        try (Arena once = Arena.ofConfined()) {
            loaded = ModelLoadAbi.mml_read(once.allocateFrom(ValueLayout.JAVA_BYTE, omo), omo.length, 0);
        }
        if (loaded.equals(MemorySegment.NULL)) throw new IOException("OMO model: " + error());
        model = loaded.reinterpret(arena, ModelLoadAbi::mml_destroy);
        mesh = mml_mesh.allocate(arena);
        ModelLoadAbi.mml_mesh_get(model, mesh);
        rig = Rig.within(bound(ModelLoadAbi.mml_rig(model), 0), joints(model, mml_mesh.get_part_count(mesh)));
    }

    private static String error() {
        return NativeApi.text(ModelLoadAbi.mml_last_error());
    }

    /** {@code bytes} of the model at {@code pointer}, which keep it alive. */
    private MemorySegment bound(MemorySegment pointer, long bytes) {
        return pointer.reinterpret(bytes, arena, null);
    }

    /** The {@code mml_model}, for the engine's passes; keep the segment for as long as they use it. */
    public MemorySegment nativeHandle() {
        return model;
    }

    // ---- the mesh: copies, for who computes on it ----

    public int vertexCount() {
        return mml_mesh.get_vertex_count(mesh);
    }

    public int indexCount() {
        return mml_mesh.get_index_count(mesh);
    }

    /** x, y, z of each vertex; a copy. */
    public float[] vertices() {
        return bound(mml_mesh.get_positions(mesh), 12L * vertexCount()).toArray(ValueLayout.JAVA_FLOAT);
    }

    /** u, v of each vertex, empty when the model has none; a copy. */
    public float[] texCoords() {
        if (mml_mesh.get_has_uvs(mesh) == 0) return new float[0];
        return bound(mml_mesh.get_uvs(mesh), 8L * vertexCount()).toArray(ValueLayout.JAVA_FLOAT);
    }

    /** Three a triangle; a copy. */
    public int[] indices() {
        return bound(mml_mesh.get_indices(mesh), 4L * indexCount()).toArray(ValueLayout.JAVA_INT);
    }

    /**
     * Two numbers a vertex, octahedral; the pair (-32768, -32768) marks the corner of a flat face. Null when all are. A copy.
     */
    public short[] normals() {
        MemorySegment normals = mml_mesh.get_normals(mesh);
        return normals.equals(MemorySegment.NULL) ? null : bound(normals, 4L * vertexCount()).toArray(ValueLayout.JAVA_SHORT);
    }

    /** The lowest point of what is drawn at rest: the model's feet, which a renderer puts on the ground. */
    public float restMinY() {
        return mml_mesh.get_low(mesh, 1);
    }

    /** The box round what is drawn at rest: minX, minY, minZ, maxX, maxY, maxZ. */
    public float[] restBox() {
        float[] box = new float[6];
        for (int c = 0; c < 3; c++) {
            box[c] = mml_mesh.get_low(mesh, c);
            box[c + 3] = mml_mesh.get_high(mesh, c);
        }
        return box;
    }

    /** {@link #restBox} in a pose of its rig; null when no face draws anything. */
    public float[] posedBox(JointPalette pose) {
        requireOurs(pose);
        try (Arena once = Arena.ofConfined()) {
            MemorySegment box = once.allocate(24, 4);
            int drawn = ModelLoadAbi.mml_posed_box(model, pose.nativeSkin(), pose.count(), box, box.asSlice(12));
            return drawn < 0 ? null : box.toArray(ValueLayout.JAVA_FLOAT);
        }
    }

    /** {@link #vertices} in a pose of its rig, as the graphics card skins them. */
    public float[] posedVertices(JointPalette pose) {
        requireOurs(pose);
        try (Arena once = Arena.ofConfined()) {
            MemorySegment out = once.allocate(12L * vertexCount(), 4);
            if (ModelLoadAbi.mml_posed_vertices(model, pose.nativeSkin(), pose.count(), out) < 0) throw new IllegalStateException(error());
            return out.toArray(ValueLayout.JAVA_FLOAT);
        }
    }

    private void requireOurs(JointPalette pose) {
        if (pose.count() != rig.jointCount()) throw new IllegalArgumentException("a pose of another rig");
    }

    // ---- what it is made of ----

    /** The skeleton: joint i is part i, the bones follow. */
    public Rig rig() {
        return rig;
    }

    /** In the order they draw. A model without parts has one, at rest. */
    public List<EntityPart> parts() {
        List<EntityPart> known = parts;
        if (known != null) return known;
        List<EntityPart> out = new ArrayList<>();
        for (RigJoint joint : rig.joints().subList(0, mml_mesh.get_part_count(mesh))) {
            out.add(new EntityPart(joint.id(), joint.name(), new Vector3f(joint.origin()), new Vector3f(joint.pos()),
                    new Vector3f(joint.rotDeg()), new Vector3f(joint.scale()), !joint.hidden()));
        }
        return parts = Collections.unmodifiableList(out);
    }

    /** The faces a part draws, in their order. Made anew each time. */
    public List<EntityFace> faces(int part) {
        List<EntityFace> out = new ArrayList<>();
        long end = mml_face.BYTES * mml_mesh.get_face_count(mesh);
        MemorySegment faces = bound(mml_mesh.get_faces(mesh), end);
        for (long f = 0; f < end; f += mml_face.BYTES) {
            if (mml_face.get_part(faces, f) != part) continue;
            out.add(new EntityFace(mml_face.get_face(faces, f), mml_face.get_material(faces, f), mml_face.get_first(faces, f),
                    mml_face.get_count(faces, f)));
        }
        return out;
    }

    /** What the faces wear, by material id, ascending. A material without a picture or a colour is none. */
    public Map<Integer, MaterialImage> materials() {
        Map<Integer, MaterialImage> known = materials;
        if (known != null) return known;
        Map<Integer, MaterialImage> out = new LinkedHashMap<>();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment m = mml_material.allocate(once);
            for (int i = 0; i < mml_mesh.get_material_count(mesh); i++) {
                ModelLoadAbi.mml_material_get(model, i, m);
                int width = mml_material.get_width(m), height = mml_material.get_height(m);
                float[] color = null;
                if (mml_material.get_has_color(m) != 0) {
                    color = new float[4];
                    for (int c = 0; c < 4; c++) color[c] = mml_material.get_color(m, c);
                }
                out.put(mml_material.get_id(m),
                        new MaterialImage(width, height, bound(mml_material.get_rgba(m), 4L * width * height), color));
            }
        }
        return materials = Collections.unmodifiableMap(out);
    }

    /** The sockets as they were authored; {@link #sockets} is where they are in a pose. */
    public List<EntityAttachmentPoint> attachmentPoints() {
        List<EntityAttachmentPoint> known = attachmentPoints;
        if (known != null) return known;
        List<EntityAttachmentPoint> out = new ArrayList<>();
        try (Arena once = Arena.ofConfined()) {
            MemorySegment s = mml_socket.allocate(once);
            for (int i = 0; i < ModelLoadAbi.mml_socket_count(model); i++) {
                ModelLoadAbi.mml_socket_get(model, i, s);
                out.add(new EntityAttachmentPoint(NativeApi.text(mml_socket.get_id(s)), NativeApi.text(mml_socket.get_name(s)),
                        NativeApi.text(mml_socket.get_joint_id(s)), NativeApi.text(mml_socket.get_joint_name(s)),
                        new Vector3f(mml_socket.get_pos(s, 0), mml_socket.get_pos(s, 1), mml_socket.get_pos(s, 2)),
                        new Vector3f(mml_socket.get_rot_deg(s, 0), mml_socket.get_rot_deg(s, 1), mml_socket.get_rot_deg(s, 2)),
                        new Vector3f(mml_socket.get_scale(s, 0), mml_socket.get_scale(s, 1), mml_socket.get_scale(s, 2))));
            }
        }
        return attachmentPoints = Collections.unmodifiableList(out);
    }

    /** The model's sockets on its rig, one set for everybody: never close it or add to it. */
    public synchronized SocketSet sockets() {
        if (sockets == null) sockets = newSockets();
        return sockets;
    }

    /** The model's sockets and a character's, which win over the model's own of the same name; the caller's. */
    public SocketSet sockets(CharacterDefinition character) {
        SocketSet set = newSockets();
        set.addCharacter(character);
        return set;
    }

    private SocketSet newSockets() {
        MemorySegment set = ModelLoadAbi.mml_sockets(model);
        if (set.equals(MemorySegment.NULL)) throw new IllegalStateException(error());
        return SocketSet.adopt(set, rig);
    }

    /** Static, so that the rig's list does not hold on to this object. */
    private static java.util.function.Supplier<List<RigJoint>> joints(MemorySegment model, int partCount) {
        return () -> {
            int count = RigAbi.cr_rig_joint_count(ModelLoadAbi.mml_rig(model));
            List<RigJoint> out = new ArrayList<>(count);
            try (Arena once = Arena.ofConfined()) {
                MemorySegment strings = once.allocate(ValueLayout.ADDRESS, 2);
                long pointer = ValueLayout.ADDRESS.byteSize();
                MemorySegment descs = ModelLoadAbi.mml_joints(model, strings, strings.asSlice(pointer)).reinterpret(cr_joint_desc.BYTES * count);
                MemorySegment ids = strings.getAtIndex(ValueLayout.ADDRESS, 0).reinterpret(pointer * count);
                MemorySegment names = strings.getAtIndex(ValueLayout.ADDRESS, 1).reinterpret(pointer * count);
                for (int j = 0; j < count; j++) {
                    MemorySegment d = descs.asSlice(cr_joint_desc.BYTES * j, cr_joint_desc.BYTES);
                    int flags = cr_joint_desc.get_flags(d);
                    out.add(new RigJoint(NativeApi.text(ids.getAtIndex(ValueLayout.ADDRESS, j)),
                            NativeApi.text(names.getAtIndex(ValueLayout.ADDRESS, j)),
                            j < partCount ? RigJoint.Kind.PART : RigJoint.Kind.BONE, cr_joint_desc.get_parent(d),
                            (flags & RigAbi.CR_JOINT_HAS_GEOMETRY) != 0, vector(d, cr_joint_desc.origin), vector(d, cr_joint_desc.pos),
                            vector(d, cr_joint_desc.rot_deg), vector(d, cr_joint_desc.scale), vector(d, cr_joint_desc.endpoint),
                            (flags & RigAbi.CR_JOINT_HIDDEN) != 0));
                }
            }
            java.lang.ref.Reference.reachabilityFence(model);
            return out;
        };
    }

    private static Vector3f vector(MemorySegment s, long offset) {
        return new Vector3f(s.get(ValueLayout.JAVA_FLOAT, offset), s.get(ValueLayout.JAVA_FLOAT, offset + 4),
                s.get(ValueLayout.JAVA_FLOAT, offset + 8));
    }
}
