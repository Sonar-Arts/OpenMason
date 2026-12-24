package com.openmason.engine.assets;

/** An asset has no value: it failed to load, or could not be used where it was asked for. */
public final class AssetException extends Exception {

    AssetException(String message, Throwable cause) {
        super(message, cause);
    }
}
