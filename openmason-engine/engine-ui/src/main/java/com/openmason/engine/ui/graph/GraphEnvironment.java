package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.OmuiArchive;

import java.util.Map;

/**
 * What a graph can see of its document (#291), for port resolution, checks and code generation: its elements, joined
 * through component instances, its clips and state machines, the annotated functions of its Lua, and its own contract.
 * {@link DocumentEnvironment} gathers one; every graph of the document can use it.
 *
 * @param document   without the parts no graph sees
 * @param components the component documents in it, by dependency id
 * @param scripts    the shared Lua modules it declares, by dependency id
 */
public record GraphEnvironment(OmuiArchive document, Map<String, OmuiArchive> components, Map<String, String> scripts) {
}
