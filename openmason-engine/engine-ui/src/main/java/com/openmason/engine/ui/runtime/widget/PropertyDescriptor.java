package com.openmason.engine.ui.runtime.widget;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.data.ValueType;

import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/**
 * One property of a game's widget.
 *
 * @param defaultValue value when the document sets none ({@link UiValue#NULL} = none)
 * @param keywords     accepted values for string properties, or empty when any string is valid
 */
public record PropertyDescriptor(String name, ValueType type, UiValue defaultValue, String description,
                                 Set<String> keywords) {

    public PropertyDescriptor {
        Objects.requireNonNull(name, "name");
        Objects.requireNonNull(type, "type");
        defaultValue = defaultValue == null ? UiValue.NULL : defaultValue;
        keywords = keywords == null ? Set.of() : Set.copyOf(keywords);
        description = description == null ? "" : description;
    }

    public PropertyDescriptor(String name, ValueType type, UiValue defaultValue, String description) {
        this(name, type, defaultValue, description, Set.of());
    }

    Map<String, Object> wire() {
        return Map.of("name", name, "type", type.wire(), "default", defaultValue, "description", description,
            "keywords", List.copyOf(keywords));
    }
}
