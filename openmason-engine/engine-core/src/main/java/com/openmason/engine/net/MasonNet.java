package com.openmason.engine.net;

import com.openmason.engine.abi.NetAbi;
import com.openmason.engine.abi.NetAbi.mnt_batch;
import com.openmason.engine.abi.NetAbi.mnt_event;
import com.openmason.engine.abi.NetAbi.mnt_options;
import com.openmason.engine.abi.NetAbi.mnt_stats;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of Mason networking ({@code mnt_*}, contract in {@code mason/net.h}, OpenMason #221). There is no Java
 * fallback: without the library a {@link NetworkServer} or {@link NetworkClient} throws with the reason.
 */
final class MasonNet {

    /** Event kinds. */
    static final int CONNECTED = NetAbi.MNT_CONNECTED, PACKET = NetAbi.MNT_PACKET, DISCONNECTED = NetAbi.MNT_DISCONNECTED,
        NOTE = NetAbi.MNT_NOTE;
    /** Flags of an event and of a connection's state. */
    static final int OPEN = NetAbi.MNT_OPEN, WRITABLE = NetAbi.MNT_WRITABLE, LOCAL = NetAbi.MNT_LOCAL;
    /** Flags of a send. */
    static final int DROPPABLE = NetAbi.MNT_DROPPABLE, LAST = NetAbi.MNT_LAST;

    /** {@code mnt_options}, {@code mnt_event}, {@code mnt_batch}, {@code mnt_stats}. */
    static final int OPTIONS_BYTES = (int) mnt_options.BYTES, EVENT_BYTES = (int) mnt_event.BYTES, BATCH_BYTES = (int) mnt_batch.BYTES, STATS_BYTES = (int) mnt_stats.BYTES;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = NetAbi.API.failure();
    /** Bit n = this library reads blobs of method n. */
    static final int BLOB_METHODS = FAILURE == null ? NetAbi.mnt_blob_methods() : 0;

    private MasonNet() {
    }

    static void require() {
        if (FAILURE != null) throw new NetException(FAILURE);
    }

    /** {@code result}, unless it is an error. */
    static long check(long result) {
        if (result >= 0) return result;
        throw new NetException(NetAbi.mnt_last_error().reinterpret(4096).getString(0));
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
