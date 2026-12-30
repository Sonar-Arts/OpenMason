package com.openmason.engine.input;

/** A key with exactly the modifiers it needs, or with {@link #ANY_MODIFIERS} whatever is held. Caps and Num Lock never count. */
public record KeyChord(int key, int modifiers) {

    public static final int ANY_MODIFIERS = -1;

    public static KeyChord any(int key) {
        return new KeyChord(key, ANY_MODIFIERS);
    }

    public static KeyChord exact(int key, int modifiers) {
        return new KeyChord(key, modifiers & 0xF);
    }
}
