package com.openmason.main.systems.rendering.model.io.omo;

import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.parts.PartMeshRebuilder;
import com.openmason.engine.rendering.viewer.transform.TransformState;
import com.openmason.main.systems.rendering.model.editable.BlockModel;
import com.openmason.main.systems.rendering.model.editable.CubeGeometry;
import com.openmason.main.systems.skeleton.AttachmentStore;
import com.openmason.main.systems.skeleton.BoneStore;
import com.openmason.main.systems.skeleton.RigWiring;
import com.openmason.main.systems.skeleton.SkinStore;
import com.openmason.main.systems.skeleton.vertexdata.VertexDataAuthoring;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The editor's OMO load and save order, without a viewport or GPU texture upload. */
final class HeadlessOmo {

    private HeadlessOmo() {
    }

    record Session(EditableModel model, BlockModel block, BoneStore bones,
                   SkinStore skins, VertexDataAuthoring data, TransformState transform) {
        Session(EditableModel model, BlockModel block, BoneStore bones, SkinStore skins,
                VertexDataAuthoring data) {
            this(model, block, bones, skins, data, new TransformState());
        }
    }

    /** A new editing session with an empty native model. */
    static Session create(String name, Path texture) {
        EditableModel model = new EditableModel();
        BoneStore bones = new BoneStore();
        SkinStore skins = new SkinStore();
        RigWiring.connect(model.getPartManager(), bones, skins);
        VertexDataAuthoring data = new VertexDataAuthoring(model.getPartManager());
        BlockModel block = new BlockModel(name, new CubeGeometry(), texture);
        return new Session(model, block, bones, skins, data, new TransformState());
    }

    /** The editor's load order, without its GPU texture upload. */
    static Session open(Path file) {
        return open(file, null);
    }

    /** {@link #open(Path)}, with the file's sockets put into {@code sockets} (null = left out). */
    static Session open(Path file, AttachmentStore sockets) {
        OMODeserializer reader = new OMODeserializer();
        BlockModel block = reader.load(file.toString());
        assertNotNull(block, "open " + file.getFileName());
        OMOFormat.MeshData mesh = reader.getLastLoadedMeshData();
        assertNotNull(mesh);

        EditableModel model = new EditableModel();
        BoneStore bones = new BoneStore();
        SkinStore skins = new SkinStore();
        RigWiring.connect(model.getPartManager(), bones, skins);
        bones.load(reader.getLastLoadedBoneEntries(), false);

        List<OMOFormat.PartEntry> entries = reader.getLastLoadedPartEntries();
        Map<Integer, Integer> faceIds = null;
        if (entries != null && !entries.isEmpty()) {
            faceIds = OmoPartRestorer.restore(model.getPartManager(), mesh, entries,
                    reader.getLastLoadedBoneEntries()).faceIds();
        } else {
            model.loadMeshDataAsPart(mesh, block.getName());
        }
        restoreFaceTextures(model, reader, faceIds);

        VertexDataAuthoring data = new VertexDataAuthoring(model.getPartManager());
        data.load(reader.getLastLoadedVertexGroups(), reader.getLastLoadedMorphs());
        String root = model.getPartManager().getAllParts().isEmpty() ? null
                : model.getPartManager().getAllParts().getFirst().id();
        model.getShading().load(mesh, entries, reader.getLastLoadedShadingData(), root);
        skins.load(reader.getLastLoadedSkinData(), id -> {
            PartMeshRebuilder.PartGeometry geometry = model.getPartManager().getPartGeometry(id);
            return geometry != null ? geometry.vertexCount() : 0;
        });

        TransformState transform = new TransformState();
        OMOFormat.ModelTransform saved = reader.getLastLoadedModelTransform();
        if (saved != null) {
            transform.setPosition(saved.posX(), saved.posY(), saved.posZ());
            transform.setRotation(saved.rotX(), saved.rotY(), saved.rotZ());
            transform.setScale(saved.scaleX(), saved.scaleY(), saved.scaleZ());
        }
        if (sockets != null) sockets.load(reader.getLastLoadedAttachmentPointEntries());
        return new Session(model, block, bones, skins, data, transform);
    }

    /** The editor's save order, without its GPU texture upload. */
    static void save(Session session, Path target) throws IOException {
        save(session, target, null);
    }

    /** {@link #save(Session, Path)}, with sockets (null = none). */
    static void save(Session session, Path target, AttachmentStore sockets) throws IOException {
        EditableModel model = session.model();
        OMOFormat.MeshData mesh = model.toMeshData();
        assertNotNull(mesh);
        List<OMOFormat.PartEntry> entries = OmoExportAssembler.extractPartEntries(
                model.getPartManager(), mesh, true);
        OMOSerializer writer = new OMOSerializer();
        writer.setMeshData(mesh);
        OMOFormat.FaceTextureData textures = OmoExportAssembler.extractFaceTextureData(
                model.getFaceTextureManager());
        if (textures != null) writer.setFaceTextureData(textures, Map.of());
        writer.setPartEntries(entries);
        writer.setSkinData(OmoSkinExport.toSavedLayout(
                session.skins(), model.getPartManager(), session.bones(), entries));
        writer.setShadingData(model.getShading().toSavedLayout(mesh, entries));
        OmoVertexDataCarry carry = session.data().carry();
        writer.setVertexGroups(carry.groupsInSavedLayout(model.getPartManager(), entries));
        writer.setMorphs(carry.morphsInSavedLayout(model.getPartManager(), entries));
        writer.setBoneEntries(session.bones().getBones());
        TransformState t = session.transform();
        writer.setModelTransform(new OMOFormat.ModelTransform(
                t.getPositionX(), t.getPositionY(), t.getPositionZ(),
                t.getRotationX(), t.getRotationY(), t.getRotationZ(),
                t.getScaleX(), t.getScaleY(), t.getScaleZ()));
        if (sockets != null && !sockets.isEmpty()) writer.setAttachmentPointEntries(sockets.getPoints());
        Path parent = target.toAbsolutePath().getParent();
        if (parent != null) Files.createDirectories(parent);
        assertTrue(writer.save(session.block(), target.toString(), mesh), "save " + target.getFileName());
    }

    private static void restoreFaceTextures(EditableModel model, OMODeserializer reader,
                                            Map<Integer, Integer> faceIds) {
        OMOFormat.FaceTextureData data = reader.getLastLoadedFaceTextureData();
        if (data == null) return;
        for (OMOFormat.MaterialEntry entry : data.materials()) {
            model.getFaceTextureManager().registerMaterial(new MaterialDefinition(entry.materialId(),
                    entry.name() == null || entry.name().isBlank() ? "Material" : entry.name(), 0,
                    MaterialDefinition.RenderLayer.valueOf(entry.renderLayer()),
                    new MaterialDefinition.MaterialProperties(entry.emissive(), entry.tintColor(),
                            entry.baseColor())));
        }
        for (OMOFormat.FaceMappingEntry entry : data.mappings()) {
            Integer face = faceIds == null ? entry.faceId() : faceIds.get(entry.faceId());
            if (face == null) continue;
            model.getFaceTextureManager().setFaceMapping(new FaceTextureMapping(face, entry.materialId(),
                    new FaceTextureMapping.UVRegion(entry.u0(), entry.v0(), entry.u1(), entry.v1()),
                    FaceTextureMapping.UVRotation.fromDegrees(entry.uvRotationDegrees()), entry.autoResize()));
        }
        if (!data.mappings().isEmpty()) {
            model.adoptAuthoredUVs();
            model.refreshUVs();
        }
    }
}
