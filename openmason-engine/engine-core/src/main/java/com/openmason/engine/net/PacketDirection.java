package com.openmason.engine.net;

/** Which way a packet goes: {@link #SERVERBOUND} from a client to the server, {@link #CLIENTBOUND} from it to a client. */
public enum PacketDirection {
    SERVERBOUND,
    CLIENTBOUND
}
