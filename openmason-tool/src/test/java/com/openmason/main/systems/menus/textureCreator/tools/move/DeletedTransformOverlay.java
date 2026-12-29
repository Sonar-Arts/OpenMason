package com.openmason.main.systems.menus.textureCreator.tools.move;

import com.openmason.main.systems.menus.textureCreator.canvas.CanvasState;

import java.awt.Rectangle;
import java.util.EnumMap;
import java.util.Map;

/**
 * Which handle of a transform is under the mouse: {@code TransformOverlayRenderer} of the Java Texture Editor, which is gone (#208),
 * without what it drew, copied as it was. The answers in {@code geometry.txt} were made with it, so it is never changed.
 */
public final class DeletedTransformOverlay {

    private static final float HANDLE_SIZE = 8.0f;
    private static final float PIVOT_RADIUS = 5.0f;

    public static TransformHandle detectHandle(float mouseX,
                                 float mouseY,
                                 Rectangle bounds,
                                 TransformationState transform,
                                 CanvasState canvasState,
                                 float canvasDisplayX,
                                 float canvasDisplayY) {

        double[][] corners = computeCorners(bounds, transform);
        Map<TransformHandle, float[]> positions = computeHandlePositions(
                corners, bounds, transform, canvasState, canvasDisplayX, canvasDisplayY);

        // Check for handle hits
        TransformHandle closest = TransformHandle.NONE;
        double closestDistance = Double.POSITIVE_INFINITY;

        for (Map.Entry<TransformHandle, float[]> entry : positions.entrySet()) {
            TransformHandle handle = entry.getKey();
            float[] point = entry.getValue();

            double distance = Math.hypot(mouseX - point[0], mouseY - point[1]);
            double threshold;
            if (handle == TransformHandle.PIVOT_CENTER) {
                threshold = PIVOT_RADIUS * 1.5;
            } else if (handle == TransformHandle.ROTATE) {
                threshold = HANDLE_SIZE * 0.6; // Match rotation handle radius
            } else {
                threshold = HANDLE_SIZE;
            }

            if (distance <= threshold && distance < closestDistance) {
                closest = handle;
                closestDistance = distance;
            }
        }

        return closest;
    }

    private static double[][] computeCorners(Rectangle bounds, TransformationState transform) {
        return new double[][]{
                TransformMath.mapLocalToCanvas(0.0, 0.0, bounds, transform),
                TransformMath.mapLocalToCanvas(bounds.width, 0.0, bounds, transform),
                TransformMath.mapLocalToCanvas(bounds.width, bounds.height, bounds, transform),
                TransformMath.mapLocalToCanvas(0.0, bounds.height, bounds, transform)
        };
    }

    private static float[][] toScreen(double[][] corners,
                                      CanvasState canvasState,
                                      float offsetX,
                                      float offsetY) {
        float[][] result = new float[corners.length][2];
        float zoom = canvasState.getZoomLevel();
        float panX = canvasState.getPanOffsetX();
        float panY = canvasState.getPanOffsetY();

        for (int i = 0; i < corners.length; i++) {
            result[i][0] = (float) (corners[i][0] * zoom + panX + offsetX);
            result[i][1] = (float) (corners[i][1] * zoom + panY + offsetY);
        }
        return result;
    }

    private static Map<TransformHandle, float[]> computeHandlePositions(double[][] corners,
                                                                        Rectangle bounds,
                                                                        TransformationState transform,
                                                                        CanvasState canvasState,
                                                                        float offsetX,
                                                                        float offsetY) {
        Map<TransformHandle, float[]> positions = new EnumMap<>(TransformHandle.class);
        float[][] screen = toScreen(corners, canvasState, offsetX, offsetY);

        float[] tl = screen[0];
        float[] tr = screen[1];
        float[] br = screen[2];
        float[] bl = screen[3];

        // Corner handles
        positions.put(TransformHandle.SCALE_NORTH_WEST, tl);
        positions.put(TransformHandle.SCALE_NORTH_EAST, tr);
        positions.put(TransformHandle.SCALE_SOUTH_EAST, br);
        positions.put(TransformHandle.SCALE_SOUTH_WEST, bl);

        // Edge midpoint handles
        float[] topCenter = midpoint(tl, tr);
        positions.put(TransformHandle.SCALE_NORTH, topCenter);
        positions.put(TransformHandle.SCALE_EAST, midpoint(tr, br));
        positions.put(TransformHandle.SCALE_SOUTH, midpoint(br, bl));
        positions.put(TransformHandle.SCALE_WEST, midpoint(bl, tl));

        // Rotation handle (above top center)
        float rotationHandleOffset = 30.0f; // pixels above the selection
        float[] rotationHandle = new float[]{topCenter[0], topCenter[1] - rotationHandleOffset};
        positions.put(TransformHandle.ROTATE, rotationHandle);

        // Center pivot point
        double[] centerLocal = {bounds.width / 2.0, bounds.height / 2.0};
        double[] centerCanvas = TransformMath.mapLocalToCanvas(centerLocal[0], centerLocal[1], bounds, transform);
        float[] centerScreen = toScreen(new double[][]{centerCanvas}, canvasState, offsetX, offsetY)[0];
        positions.put(TransformHandle.PIVOT_CENTER, centerScreen);

        return positions;
    }

    private static float[] midpoint(float[] a, float[] b) {
        return new float[]{(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f};
    }
}
