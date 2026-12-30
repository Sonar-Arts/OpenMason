package com.openmason.engine.net;

/** A server that cannot listen or a client that cannot connect; the message is one to show ("Connection refused: host:port"). */
public final class NetException extends RuntimeException {

    NetException(String message) {
        super(message);
    }
}
