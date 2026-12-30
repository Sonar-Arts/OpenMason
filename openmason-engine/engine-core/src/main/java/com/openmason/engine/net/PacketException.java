package com.openmason.engine.net;

/** Bytes that are not the packet they claim to be, or a packet that breaks the limits of its own fields. */
public final class PacketException extends IllegalArgumentException {

    public PacketException(String message) {
        super(message);
    }
}
