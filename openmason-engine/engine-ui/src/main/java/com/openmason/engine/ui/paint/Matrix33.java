package com.openmason.engine.ui.paint;

/** A row-major 3x3 matrix. */
public record Matrix33(float... mat) {

    public Matrix33 {
        if (mat.length != 9) {
            throw new IllegalArgumentException("a 3x3 matrix has 9 values, got " + mat.length);
        }
    }

    public static Matrix33 makeTranslate(float dx, float dy) {
        return new Matrix33(1, 0, dx, 0, 1, dy, 0, 0, 1);
    }

    public static Matrix33 makeScale(float sx, float sy) {
        return new Matrix33(sx, 0, 0, 0, sy, 0, 0, 0, 1);
    }

    /** {@code this x other}: {@code other} applies first. */
    public Matrix33 makeConcat(Matrix33 other) {
        float[] a = mat;
        float[] b = other.mat;
        float[] out = new float[9];
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 3; col++) {
                out[row * 3 + col] = a[row * 3] * b[col] + a[row * 3 + 1] * b[3 + col] + a[row * 3 + 2] * b[6 + col];
            }
        }
        return new Matrix33(out);
    }
}
