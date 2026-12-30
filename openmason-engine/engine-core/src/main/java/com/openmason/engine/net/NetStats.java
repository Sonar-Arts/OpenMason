package com.openmason.engine.net;

/** What went over TCP so far, all connections of a server or client together; bytes with their frames. */
public record NetStats(long packetsIn, long bytesIn, long packetsOut, long bytesOut, long writes) {
}
