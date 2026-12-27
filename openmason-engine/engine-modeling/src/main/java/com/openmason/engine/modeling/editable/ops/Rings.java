package com.openmason.engine.modeling.editable.ops;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Reads what insets and extrusions made: the face, n, its n quads, its n new vertices. */
final class Rings {

    private Rings() {
    }

    interface Made<T> {
        T of(int face, int[] quads, int[] vertices);
    }

    static <T> List<T> read(int[] r, Made<T> made) {
        List<T> out = new ArrayList<>();
        for (int i = 0; i < r.length; ) {
            int n = r[i + 1];
            int quads = i + 2;
            out.add(made.of(r[i], Arrays.copyOfRange(r, quads, quads + n), Arrays.copyOfRange(r, quads + n, quads + 2 * n)));
            i = quads + 2 * n;
        }
        return out;
    }
}
