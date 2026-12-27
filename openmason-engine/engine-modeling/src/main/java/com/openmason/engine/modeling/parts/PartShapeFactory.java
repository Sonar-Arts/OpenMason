package com.openmason.engine.modeling.parts;

import com.openmason.engine.modeling.ModelPart;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry;
import org.joml.Vector3f;

/** The primitives a part can start as ({@code med_shape}). Their front is -Z. */
public final class PartShapeFactory {

    private PartShapeFactory() {
        throw new UnsupportedOperationException("Factory class");
    }

    /** In the order of {@code MED_CUBE} ... */
    public enum Shape {
        CUBE("Cube", "Standard 6-face cube with quad topology"),
        PYRAMID("Pyramid", "4-sided pyramid with triangular faces and a quad base"),
        PANE("Pane", "Flat single-face quad for thin surfaces like leaves or signs"),
        SPRITE("Sprite", "Single-sided flat quad with one universal texture face"),
        CYLINDER("Cylinder", "Tube/column with rounded sides and capped ends"),
        CONE("Cone", "Single-apex circular base with triangular sides"),
        SPHERE("Sphere", "UV sphere built from latitude/longitude quads"),
        HEMISPHERE("Hemisphere", "Half-sphere dome with a flat circular base"),
        WEDGE("Wedge", "Triangular prism with a sloped top"),
        TORUS("Torus", "Ring shape with major and minor radii"),
        CROSS("Cross", "Two perpendicular double-faced panes forming an X (foliage-style)");

        private final String displayName;
        private final String description;

        Shape(String displayName, String description) {
            this.displayName = displayName;
            this.description = description;
        }

        public String getDisplayName() {
            return displayName;
        }

        public String getDescription() {
            return description;
        }

        /** The icon's file name. */
        public String iconFilename() {
            return displayName.toLowerCase(java.util.Locale.ROOT) + ".svg";
        }
    }

    /** A shape as a model part around the origin. Where every face has two triangles, it says so. */
    public static ModelPart create(Shape shape, String name, Vector3f size) {
        PartGeometry g = createGeometry(shape, name, size);
        boolean quads = shape == Shape.CUBE || shape == Shape.SPHERE || shape == Shape.TORUS;
        return new ModelPart(name, new Vector3f(), g.vertices(), g.texCoords(), g.indices(), quads ? 2 : null);
    }

    /** {@link #create} one unit wide, high and deep. */
    public static ModelPart createUnit(Shape shape, String name) {
        return create(shape, name, new Vector3f(1, 1, 1));
    }

    /** A shape with the face each triangle belongs to. */
    public static PartGeometry createGeometry(Shape shape, String name, Vector3f size) {
        return NativeModel.shape(shape.ordinal(), size);
    }
}
