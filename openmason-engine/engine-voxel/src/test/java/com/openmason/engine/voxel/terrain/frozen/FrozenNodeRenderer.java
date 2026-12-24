package com.openmason.engine.voxel.terrain.frozen;

import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.voxel.mms.mmsCore.MmsQuadCodec;
import com.openmason.engine.voxel.mms.mmsCore.MmsSharedQuadIndexBuffer;
import com.openmason.engine.voxel.mms.mmsCore.MmsVertexFormat;
import com.openmason.engine.voxel.world.LodMesh;
import org.joml.FrustumIntersection;
import org.joml.Matrix4fc;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL13;
import org.lwjgl.opengl.GL15;
import org.lwjgl.opengl.GL20;
import org.lwjgl.opengl.GL30;
import org.lwjgl.opengl.GL31;
import org.lwjgl.opengl.GL32;

import java.lang.foreign.MemorySegment;
import java.util.ArrayList;
import java.util.List;

/** Stonebreak's octree LOD drawing ({@code OctreeLodRenderer}) without its game: a buffer, texture and draw per node. */
public final class FrozenNodeRenderer {

    private static final class Node {
        long originX, originY, originZ;
        int level, cellSize;
        int quadBuffer, quadTexture, quadCount;
        int waterBuffer, waterTexture, waterCount;
        float[] b;
        float fade;
    }

    private final List<Node> nodes = new ArrayList<>();
    private final List<Node> drawList = new ArrayList<>();
    private final FrustumIntersection frustum = new FrustumIntersection();
    private int vao;

    public void show(LodMesh mesh, float fade) {
        Node n = new Node();
        n.level = mesh.level();
        n.cellSize = mesh.cellSize();
        n.originX = mesh.originX();
        n.originY = mesh.originY();
        n.originZ = mesh.originZ();
        n.b = mesh.bounds();
        n.fade = fade;
        n.quadCount = mesh.quadCount();
        n.waterCount = mesh.waterCount();
        if (n.quadCount > 0) {
            n.quadBuffer = GL15.glGenBuffers();
            n.quadTexture = upload(n.quadBuffer, mesh.quads(), n.quadCount);
        }
        if (n.waterCount > 0) {
            n.waterBuffer = GL15.glGenBuffers();
            n.waterTexture = upload(n.waterBuffer, mesh.water(), n.waterCount);
        }
        nodes.add(n);
    }

    private static int upload(int buffer, MemorySegment records, int count) {
        long bytes = (long) count * LodMesh.QUAD_BYTES;
        GL15.glBindBuffer(GL31.GL_TEXTURE_BUFFER, buffer);
        GL15.nglBufferData(GL31.GL_TEXTURE_BUFFER, bytes, records.address(), GL15.GL_STATIC_DRAW);
        GL15.glBindBuffer(GL31.GL_TEXTURE_BUFFER, 0);
        int tex = GL11.glGenTextures();
        GL11.glBindTexture(GL31.GL_TEXTURE_BUFFER, tex);
        GL31.glTexBuffer(GL31.GL_TEXTURE_BUFFER, GL30.GL_RGBA32UI, buffer);
        GL11.glBindTexture(GL31.GL_TEXTURE_BUFFER, 0);
        return tex;
    }

    /** Returns the nodes in the frustum. */
    public int view(Matrix4fc viewProj) {
        drawList.clear();
        frustum.set(viewProj);
        for (Node n : nodes) {
            if (n.fade <= 0f || (n.quadCount == 0 && n.waterCount == 0)) continue;
            float ox = RenderOrigin.relativeX(n.originX);
            float oy = RenderOrigin.relativeY(n.originY);
            float oz = RenderOrigin.relativeZ(n.originZ);
            float cs = n.cellSize;
            if (frustum.testAab(ox + n.b[0] * cs, oy + n.b[1] * cs, oz + n.b[2] * cs, ox + n.b[3] * cs, oy + n.b[4] * cs,
                    oz + n.b[5] * cs)) {
                drawList.add(n);
            }
        }
        // Nearest first, by the distance from the render origin.
        drawList.sort((a, b) -> Float.compare(distance(a), distance(b)));
        return drawList.size();
    }

    private static float distance(Node n) {
        float x = RenderOrigin.relativeX(n.originX) + (n.b[0] + n.b[3]) * 0.5f * n.cellSize;
        float y = RenderOrigin.relativeY(n.originY) + (n.b[1] + n.b[4]) * 0.5f * n.cellSize;
        float z = RenderOrigin.relativeZ(n.originZ) + (n.b[2] + n.b[5]) * 0.5f * n.cellSize;
        return x * x + y * y + z * z;
    }

    /** The solid nodes, then the fading ones. */
    public void draw(boolean water, int fadeLocation) {
        draw(water, fadeLocation, false);
        draw(water, fadeLocation, true);
    }

    private void draw(boolean water, int fadeLocation, boolean fading) {
        if (vao == 0) {
            vao = GL30.glGenVertexArrays();
            GL30.glBindVertexArray(vao);
            GL15.glBindBuffer(GL15.GL_ELEMENT_ARRAY_BUFFER, MmsSharedQuadIndexBuffer.id());
        }
        GL30.glBindVertexArray(vao);
        GL13.glActiveTexture(GL13.GL_TEXTURE0 + MmsQuadCodec.QUAD_TEXTURE_UNIT);
        for (Node n : drawList) {
            int quads = water ? n.waterCount : n.quadCount;
            if (quads == 0 || n.fade < 1f != fading) continue;
            GL20.glUniform1f(fadeLocation, n.fade);
            GL11.glBindTexture(GL31.GL_TEXTURE_BUFFER, water ? n.waterTexture : n.quadTexture);
            GL20.glVertexAttrib4f(MmsVertexFormat.ORIGIN_LOCATION, RenderOrigin.relativeX(n.originX),
                RenderOrigin.relativeY(n.originY), RenderOrigin.relativeZ(n.originZ), -(4f + n.level));
            int max = MmsQuadCodec.MAX_QUADS_PER_DRAW;
            for (int first = 0; first < quads; first += max) {
                int count = Math.min(max, quads - first);
                GL32.glDrawElementsBaseVertex(GL11.GL_TRIANGLES, count * 6, GL11.GL_UNSIGNED_SHORT, 0L, first * 4);
            }
        }
        GL20.glUniform1f(fadeLocation, 1f);
        GL11.glBindTexture(GL31.GL_TEXTURE_BUFFER, 0);
        GL13.glActiveTexture(GL13.GL_TEXTURE0);
        GL30.glBindVertexArray(0);
        GL20.glVertexAttrib4f(MmsVertexFormat.ORIGIN_LOCATION, 0f, 0f, 0f, 1f);
    }

    public void delete() {
        for (Node n : nodes) {
            GL11.glDeleteTextures(new int[] {n.quadTexture, n.waterTexture});
            GL15.glDeleteBuffers(new int[] {n.quadBuffer, n.waterBuffer});
        }
        GL30.glDeleteVertexArrays(vao);
    }
}
