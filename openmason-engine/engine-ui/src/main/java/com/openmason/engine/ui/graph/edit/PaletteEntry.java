package com.openmason.engine.ui.graph.edit;

import com.openmason.engine.format.omui.UiValue;

import java.util.Map;

/**
 * One item of the node palette: a kind with properties filled in. Annotated Lua functions,
 * graph functions and variables each get their own entries ({@code lua:call} with
 * {@code function} set, ...), so they are found by name like any built-in node.
 */
public record PaletteEntry(String kind, String title, String category, String doc, Map<String, UiValue> props) {
}
