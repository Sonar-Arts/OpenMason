package com.openmason.main.systems.project;

import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartMeshRebuilder;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.main.systems.rendering.model.editable.BlockModel;
import com.openmason.main.systems.rendering.model.factory.BlankModelFactory;
import com.openmason.main.systems.rendering.model.io.omo.OMOSerializer;
import com.openmason.main.systems.rendering.model.io.omo.OmoExportAssembler;
import org.joml.Vector3f;

import java.io.IOException;
import java.nio.file.Path;

/** A starter model of a project template, built and saved without a window or GL. */
final class TemplateModelDocument {

    private final ModelPartManager parts = new ModelPartManager();
    private PartMeshRebuilder.RebuildResult mesh;

    TemplateModelDocument() {
        parts.setMeshConsumer(result -> mesh = result);
    }

    void addPart(PartShapeFactory.Shape shape, String name, Vector3f size, Vector3f position) {
        ModelPartDescriptor part = parts.addPartFromGeometry(name, PartShapeFactory.createGeometry(shape, name, size), new Vector3f());
        parts.setPartTransform(part.id(), new PartTransform(new Vector3f(), new Vector3f(position), new Vector3f(), new Vector3f(1, 1, 1)));
    }

    void addPart(String name, PartMeshRebuilder.PartGeometry geometry) {
        parts.addPartFromGeometry(name, geometry, new Vector3f());
    }

    /** Throws when there is nothing to save or the file cannot be written. */
    void write(Path file, String name) throws IOException {
        if (mesh == null || mesh.totalVertexCount() == 0) {
            throw new IOException("the model has no visible geometry");
        }
        var data = new OMOFormat.MeshData(mesh.combinedVertices(), mesh.combinedTexCoords(), mesh.combinedIndices(),
                mesh.triangleToFaceId(), "FLAT");
        BlockModel model = new BlankModelFactory().createBlankCube();
        model.setName(name);
        OMOSerializer serializer = new OMOSerializer();
        var entries = OmoExportAssembler.extractPartEntries(parts, data, false);
        if (entries != null && !entries.isEmpty()) {
            serializer.setPartEntries(entries);
        }
        if (!serializer.save(model, file.toString(), data)) {
            throw new IOException("the file could not be written");
        }
    }
}
