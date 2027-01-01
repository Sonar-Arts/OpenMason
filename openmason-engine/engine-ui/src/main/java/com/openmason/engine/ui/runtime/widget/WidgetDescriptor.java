package com.openmason.engine.ui.runtime.widget;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * A widget type of a game's own. The engine's are native, and so are the properties every widget has (focus,
 * navigation, tooltips, accessibility).
 *
 * @param type            as documents name it: {@code stonebreak:ItemSlot}
 * @param version         highest {@code typeVersion} it understands
 * @param acceptsChildren whether children lay out inside it
 * @param measured        whether its size comes from its content (text, images) instead of children
 */
public record WidgetDescriptor(String type, int version, List<PropertyDescriptor> properties, boolean acceptsChildren,
                               boolean measured, String description) {

    public WidgetDescriptor {
        Objects.requireNonNull(type, "type");
        properties = List.copyOf(properties);
        description = description == null ? "" : description;
    }

    public static WidgetDescriptor of(String type, int version, boolean acceptsChildren, boolean measured,
                                      String description, List<PropertyDescriptor> properties) {
        return new WidgetDescriptor(type, version, properties, acceptsChildren, measured, description);
    }

    /** As native code registers it (mui_set_widgets), which also checks it. */
    public Map<String, Object> wire(String role) {
        Map<String, Object> out = new LinkedHashMap<>();
        out.put("type", type);
        out.put("version", version);
        out.put("acceptsChildren", acceptsChildren);
        out.put("measured", measured);
        out.put("description", description);
        out.put("properties", properties.stream().map(PropertyDescriptor::wire).toList());
        out.put("role", role);
        return out;
    }
}
