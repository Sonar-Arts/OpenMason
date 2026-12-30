package com.openmason.engine.net;

/**
 * Writes and reads the body of one packet type; its number and length are the engine's. Stateless.
 */
public interface PacketCodec<T extends Packet> {

    void encode(PacketBuffer out, T packet);

    /** Reads what {@link #encode} wrote, all of it: bytes left over make the packet malformed. */
    T decode(PacketBuffer in);
}
