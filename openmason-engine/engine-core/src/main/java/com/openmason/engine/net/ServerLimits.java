package com.openmason.engine.net;

/**
 * What one remote connection may cost the server. Applied to TCP connections only: one inside this process is the host's own
 * client.
 *
 * @param maxConnections            TCP connections open at once; further ones are closed
 * @param maxConnectionsPerAddress  TCP connections open at once from one remote IP
 * @param admissionTimeoutMillis    a connection that has not sent the admission packet within this long is closed
 * @param readIdleTimeoutSeconds    a connection that sends nothing for this long is closed
 * @param maxOutboundBytes          bytes waiting for a connection that is not reading them; past this it is closed
 * @param maxInboundFrameBytes      largest frame a client may send, its 4 length bytes included
 * @param packetsPerSecond          sustained packet rate before a kick
 * @param packetBurst               packets allowed in a burst
 * @param bytesPerSecond            sustained byte rate before a kick
 * @param byteBurst                 bytes allowed in a burst
 * @param readPauseDepth            packets waiting for the tick, per connection, at which it is not read any more
 * @param readResumeDepth           waiting packets at which it is read again
 */
public record ServerLimits(int maxConnections, int maxConnectionsPerAddress, long admissionTimeoutMillis, int readIdleTimeoutSeconds,
                           long maxOutboundBytes, int maxInboundFrameBytes, double packetsPerSecond, double packetBurst,
                           double bytesPerSecond, double byteBurst, int readPauseDepth, int readResumeDepth) {

    /**
     * Well above a legitimate client: a player sends some 20 state reports a second plus bursts of edits and inventory drags,
     * and its largest packet is under 70 KiB.
     */
    public static final ServerLimits DEFAULTS = new ServerLimits(64, 8, 5_000L, 60, 16L * 1024 * 1024, 256 * 1024,
        600, 2_400, 1024 * 1024, 4L * 1024 * 1024, 1024, 256);

    public ServerLimits {
        if (readResumeDepth >= readPauseDepth) throw new IllegalArgumentException("readResumeDepth must be below readPauseDepth");
    }
}
