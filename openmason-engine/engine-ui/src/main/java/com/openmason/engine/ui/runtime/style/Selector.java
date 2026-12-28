package com.openmason.engine.ui.runtime.style;

/**
 * One complex selector ({@code #panel > Label.title}) of a list.
 *
 * @param specificity as in USS and CSS: the {@code #name}s, then {@code .class}es and {@code :state}s, then types,
 *                    packed into one comparable number
 */
public record Selector(int specificity) {
}
