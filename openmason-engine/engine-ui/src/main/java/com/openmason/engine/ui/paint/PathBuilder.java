package com.openmason.engine.ui.paint;

import java.util.Arrays;

/** Collects an outline's points for a {@link Path}. */
public final class PathBuilder implements AutoCloseable {

    private byte[] verbs = new byte[16];
    private float[] points = new float[32];
    private int verbCount;
    private int pointFloats;

    public PathBuilder moveTo(float x, float y) {
        return add('M', x, y);
    }

    public PathBuilder lineTo(float x, float y) {
        return add('L', x, y);
    }

    public PathBuilder closePath() {
        verb('Z');
        return this;
    }

    public Path build() {
        return Path.of(verbs, verbCount, points, pointFloats);
    }

    private PathBuilder add(char verb, float x, float y) {
        verb(verb);
        if (pointFloats + 2 > points.length) {
            points = Arrays.copyOf(points, points.length * 2);
        }
        points[pointFloats++] = x;
        points[pointFloats++] = y;
        return this;
    }

    private void verb(char verb) {
        if (verbCount == verbs.length) {
            verbs = Arrays.copyOf(verbs, verbCount * 2);
        }
        verbs[verbCount++] = (byte) verb;
    }

    /** Nothing to free: here so a builder can sit in a try-with-resources. */
    @Override
    public void close() {
    }
}
