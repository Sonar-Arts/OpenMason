package com.openmason.main.systems.themes.utils;

import imgui.ImDrawList;
import imgui.ImGui;
import imgui.ImVec2;
import imgui.type.ImFloat;

/**
 * Shared X/Y/Z transform-field widget — colored axis pill + drag float per axis.
 *
 * <p>Single responsibility: present a three-axis numeric input in the
 * Open Mason house style (red X, green Y, blue Z), cell by cell for the
 * property panel's inspector rows.
 */
public final class TransformGroupWidget {

    private static final float AXIS_PILL_WIDTH = 18.0f;
    private static final float AXIS_PILL_SPACING = 4.0f;

    private TransformGroupWidget() {
    }

    /** Width of the colored axis pill, for callers computing cell layouts. */
    public static float axisPillWidth() {
        return AXIS_PILL_WIDTH;
    }

    /** Spacing between the axis pill and its drag field. */
    public static float axisPillSpacing() {
        return AXIS_PILL_SPACING;
    }

    /**
     * Render one axis cell (colored pill + drag float) with an explicit field
     * width, so callers can lay several cells on a single line. The axis color
     * follows the house style: red X, green Y, blue Z.
     *
     * @return {@code true} if the value was edited this frame
     */
    public static boolean renderAxisCell(String axisLabel, String id, ImFloat value,
                                         float speed, String format, float fieldWidth) {
        float[] rgb = axisColor(axisLabel);
        return renderAxisField(axisLabel, id, value, speed, format,
                rgb[0], rgb[1], rgb[2], fieldWidth);
    }

    private static float[] axisColor(String axisLabel) {
        return switch (axisLabel) {
            case "Y" -> new float[]{0.25f, 0.72f, 0.25f};
            case "Z" -> new float[]{0.25f, 0.45f, 0.90f};
            default -> new float[]{0.85f, 0.25f, 0.25f};
        };
    }

    /** Render a single axis cell: colored pill + drag float of {@code fieldWidth}. */
    private static boolean renderAxisField(String axisLabel, String id, ImFloat value,
                                           float speed, String format,
                                           float colorR, float colorG, float colorB,
                                           float fieldWidth) {
        float pillHeight = ImGui.getFrameHeight();

        ImDrawList drawList = ImGui.getWindowDrawList();
        ImVec2 cursor = ImGui.getCursorScreenPos();

        int pillColor = ImGui.colorConvertFloat4ToU32(colorR, colorG, colorB, 0.25f);
        int textColor = ImGui.colorConvertFloat4ToU32(colorR, colorG, colorB, 1.0f);
        drawList.addRectFilled(cursor.x, cursor.y,
                cursor.x + AXIS_PILL_WIDTH, cursor.y + pillHeight, pillColor, 3.0f);

        ImVec2 textSize = new ImVec2();
        ImGui.calcTextSize(textSize, axisLabel);
        float textX = cursor.x + (AXIS_PILL_WIDTH - textSize.x) * 0.5f;
        float textY = cursor.y + (pillHeight - textSize.y) * 0.5f;
        drawList.addText(textX, textY, textColor, axisLabel);

        ImGui.dummy(AXIS_PILL_WIDTH, pillHeight);
        ImGui.sameLine(0, AXIS_PILL_SPACING);

        ImGui.pushItemWidth(fieldWidth);
        boolean changed = ImGui.dragFloat("##axis_" + id, value.getData(), speed, 0, 0, format);
        ImGui.popItemWidth();
        return changed;
    }
}
