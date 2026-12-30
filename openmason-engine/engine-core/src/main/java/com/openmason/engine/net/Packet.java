package com.openmason.engine.net;

/**
 * What goes over a connection: an immutable carrier of data, typically a record of the game, with a {@link PacketCodec} under
 * a number in a {@link PacketRegistry}. The engine knows no packet but this interface.
 */
public interface Packet {
}
