package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.MaterialImage;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL12;

import java.lang.ref.Reference;
import java.util.HashMap;
import java.util.Map;

/**
 * A loaded model on the GPU, all {@link ModelRenderer} needs to draw it: its {@link ModelGpuMesh}, its {@link ModelDrawPlan} and a
 * texture (nearest, clamped) for each material the plan draws. Needs a GL context.
 */
public final class UploadedModel implements AutoCloseable, MaterialTextures {

    private final ModelGpuMesh mesh = new ModelGpuMesh();
    private final ModelDrawPlan plan;
    private final Map<Integer, Integer> textures = new HashMap<>();
    private final Map<Integer, float[]> baseColors = new HashMap<>();
    private long textureBytes;

    private UploadedModel(EntityGeometry geometry) {
        plan = ModelDrawPlan.of(geometry);
        mesh.upload(geometry);
        for (int id : plan.materials()) {
            MaterialImage image = geometry.materials().get(id);
            textures.put(id, texture(image));
            if (image.baseColor() != null) baseColors.put(id, image.baseColor());
            textureBytes += 4L * image.width() * image.height();
        }
        GpuMemoryTracker.getInstance().track(GpuMemoryTracker.Category.TEXTURE_ATLAS, textureBytes);
    }

    public static UploadedModel upload(EntityGeometry geometry) {
        return new UploadedModel(geometry);
    }

    public ModelGpuMesh mesh() {
        return mesh;
    }

    public ModelDrawPlan plan() {
        return plan;
    }

    /** The material's texture; batches without one are skipped. */
    @Override
    public int textureFor(int materialId) {
        return textures.getOrDefault(materialId, -1);
    }

    /** What multiplies the material's texture, or null = white. */
    @Override
    public float[] baseColorFor(int materialId) {
        return baseColors.get(materialId);
    }

    private static int texture(MaterialImage image) {
        int texture = GL11.glGenTextures();
        GL11.glBindTexture(GL11.GL_TEXTURE_2D, texture);
        GL11.glTexParameteri(GL11.GL_TEXTURE_2D, GL11.GL_TEXTURE_MIN_FILTER, GL11.GL_NEAREST);
        GL11.glTexParameteri(GL11.GL_TEXTURE_2D, GL11.GL_TEXTURE_MAG_FILTER, GL11.GL_NEAREST);
        GL11.glTexParameteri(GL11.GL_TEXTURE_2D, GL11.GL_TEXTURE_WRAP_S, GL12.GL_CLAMP_TO_EDGE);
        GL11.glTexParameteri(GL11.GL_TEXTURE_2D, GL11.GL_TEXTURE_WRAP_T, GL12.GL_CLAMP_TO_EDGE);
        GL11.nglTexImage2D(GL11.GL_TEXTURE_2D, 0, GL11.GL_RGBA8, image.width(), image.height(), 0, GL11.GL_RGBA,
                GL11.GL_UNSIGNED_BYTE, image.pixels().address());
        Reference.reachabilityFence(image);
        GL11.glBindTexture(GL11.GL_TEXTURE_2D, 0);
        return texture;
    }

    @Override
    public void close() {
        mesh.close();
        textures.values().forEach(GL11::glDeleteTextures);
        textures.clear();
        GpuMemoryTracker.getInstance().untrack(GpuMemoryTracker.Category.TEXTURE_ATLAS, textureBytes);
        textureBytes = 0;
    }
}
