/* Mason networking (mnt_*): TCP and in-process connections that carry a game's packets (OpenMason #221). Consumed by Java
 * via FFM (com.openmason.engine.net).
 *
 * A HOST is one end: a server that listens, or a client that connects. It owns its connections, one queue of what came in,
 * and one thread for its sockets (none while it is only used in-process). The GAME says what packets mean: here a packet is
 * a number and some bytes.
 *
 *  1. ON THE WIRE a packet is a frame: the length of what follows (4 bytes, big endian), the packet's number (varint), its
 *     body. In-process a packet's body arrives as it was sent, without a frame.
 *
 *  2. COMING IN. Connections, packets and disconnections are events of one queue, in order. The owner takes them with
 *     mnt_receive (one call per tick or frame: the events and all bodies in one piece of memory) and says with mnt_release
 *     that it has handled them. A connection that has mnt_options.pause_depth packets nobody handled yet is not read until
 *     only resume_depth are left, so a flood stays in the sender's TCP window.
 *
 *  3. GOING OUT. mnt_send copies the bytes once, for any number of connections, and never blocks. Between mnt_batch_begin
 *     and mnt_batch_end the calling thread's packets wait for mnt_batch_flush / _end, so that a tick is one write per
 *     connection. Other threads' packets go out at once.
 *
 *  4. LIMITS hold for connections a server accepted over TCP (all of mnt_options). A connection must first send the
 *     admission packet; until then its other packets are dropped. In-process connections and clients are not limited,
 *     but for max_frame and the pause.
 *
 * THREADS. Every call may come from any thread, also with a host or connection that is gone: it then does nothing. Only one
 * thread at a time may use mnt_receive / mnt_release of a host. Hosts and connections are numbers, never used again. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MNT_ABI_VERSION 1

enum {
    MNT_OK = 0,
    MNT_ERR_ARG = -1,     /* no such host, a bad address or option */
    MNT_ERR_NETWORK = -2, /* the system refused: mnt_last_error says why */
    MNT_ERR_TIMEOUT = -3, /* nobody answered in time */
    MNT_ERR_DATA = -4     /* bytes that are not what they should be */
};

typedef struct mnt_options {
    int32_t max_connections;     /* TCP connections open at once; 0 = any number (so for every limit here) */
    int32_t max_per_address;     /* ... from one IP address */
    int32_t admission_packet;    /* the packet that admits a connection; -1 = any does */
    int32_t max_frame;           /* bytes of the largest frame taken, its 4 length bytes included */
    int64_t admission_millis;    /* closed when not admitted by then */
    int64_t idle_millis;         /* closed when nothing came for so long */
    int64_t max_outbound;        /* closed when more bytes than this wait to be sent */
    double packets_per_second, packet_burst;
    double bytes_per_second, byte_burst;
    int32_t pause_depth, resume_depth; /* per connection */
} mnt_options;

/* mnt_event.kind */
enum {
    MNT_CONNECTED = 0,
    MNT_PACKET = 1,
    MNT_DISCONNECTED = 2, /* the body is why, as text; the connection's last event */
    MNT_NOTE = 3          /* the body is a line for the log */
};

/* mnt_event.flags, mnt_state */
enum {
    MNT_OPEN = 1,     /* mnt_state only */
    MNT_WRITABLE = 2, /* mnt_state only: not too much is waiting to be sent */
    MNT_LOCAL = 4     /* in-process */
};

typedef struct mnt_event {
    int64_t connection;
    int64_t age_nanos;  /* how long before this mnt_receive it came in */
    int64_t offset;     /* of the body in mnt_batch.bytes */
    int32_t length;
    int32_t kind;
    int32_t packet;     /* the packet's number; MNT_CONNECTED: what mnt_connect_local was given as tag */
    int32_t flags;
} mnt_event;

typedef struct mnt_batch {
    const mnt_event* events;
    const uint8_t* bytes;
    int64_t byte_count;
    int32_t count;
    int32_t waiting;    /* events that came in but are not part of this batch */
} mnt_batch;

/* mnt_send flags */
enum {
    MNT_DROPPABLE = 1, /* not sent to a connection that is not writable */
    MNT_LAST = 2       /* the connection closes once this is sent, after two seconds at the latest */
};

typedef struct mnt_stats {
    int64_t packets_in, bytes_in, packets_out, bytes_out, writes; /* over TCP; bytes with their frames */
} mnt_stats;

/* MNT_ABI_VERSION of the loaded library. */
int32_t mnt_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next mnt_ call on this thread. */
const char* mnt_last_error(void);

/* A host with no connections, or MNT_ERR_ARG. */
int64_t mnt_open(const mnt_options* options);

/* Closes a host and its connections. What was sent before still goes out, for two seconds at the most; the caller does not
 * wait for that longer than a moment. The memory of its last batch is gone. */
void mnt_close(int64_t host);

/* Listens for TCP connections; address NULL = on every address, port 0 = any free one. Returns the port. */
int32_t mnt_listen_tcp(int64_t host, const char* address, int32_t port);

/* Listens for in-process connections under a name that no other host of this process has. */
int32_t mnt_listen_local(int64_t host, const char* name);

/* Connects. Returns the connection; its MNT_CONNECTED is in the queue then. TCP waits for up to timeout_millis. */
int64_t mnt_connect_tcp(int64_t host, const char* name, int32_t port, int32_t timeout_millis);
int64_t mnt_connect_local(int64_t host, const char* name, int32_t tag);

/* The next events, at most max_events, in *batch. They stay valid until mnt_release, which has to follow: the events count
 * as handled then. Returns their number. */
int32_t mnt_receive(int64_t host, int32_t max_events, mnt_batch* batch);
void mnt_release(int64_t host);

/* How many events mnt_receive has to give. */
int32_t mnt_waiting(int64_t host);

/* Sends a packet to connections. Returns to how many it went: not to closed ones, nor to those MNT_DROPPABLE skips. One with
 * more than max_outbound waiting is closed. */
int32_t mnt_send(int64_t host, const int64_t* connections, int32_t count, int32_t packet, const uint8_t* body, int32_t length,
                 int32_t flags);

/* The same for a body that ends in a blob (below): from blob_at on `body` has its raw bytes, and the socket thread writes the
 * blob for peer_methods, so that the caller does not wait for the compression. Not for in-process connections. */
int32_t mnt_send_blob(int64_t host, const int64_t* connections, int32_t count, int32_t packet, const uint8_t* body, int32_t length,
                      int32_t blob_at, int32_t peer_methods, int32_t flags);

/* The calling thread's packets of this host wait from now on; go out, and wait again; go out, and no longer wait. The last two
 * do nothing on another thread than the one that began. */
void mnt_batch_begin(int64_t host);
void mnt_batch_flush(int64_t host);
void mnt_batch_end(int64_t host);

/* MNT_OPEN | MNT_WRITABLE | MNT_LOCAL of a connection; 0 when it is closed. */
int32_t mnt_state(int64_t host, int64_t connection);

/* Closes a connection. Its packets that came in and were not received yet are still delivered. */
void mnt_disconnect(int64_t host, int64_t connection, const char* why);

/* What a connection gets before it is closed for sending too fast. NULL = nothing. */
int32_t mnt_set_kick(int64_t host, int32_t packet, const uint8_t* body, int32_t length);

/* What went over TCP since mnt_open, all connections together. */
int32_t mnt_get_stats(int64_t host, mnt_stats* out);

/* Bytes compressed for the wire: one byte for the method, then for 0 (as they are) their varint length and the bytes, for 1
 * (zstd) the varint length of the raw bytes, that of the compressed ones, and those. mnt_blob_methods has bit n set for every
 * method n this library reads; a sender passes what its peer reads. Under 256 bytes, or when it does not help, method 0. */
int32_t mnt_blob_methods(void);

/* Room mnt_blob_write needs at most. */
int64_t mnt_blob_bound(int64_t length);

/* Returns the bytes written to out, or an error. */
int64_t mnt_blob_write(uint8_t* out, int64_t capacity, const uint8_t* raw, int64_t length, int32_t peer_methods);

/* Looks at a blob at the start of `bytes`: how long it is and how long it is raw. MNT_ERR_DATA when it is not whole, not known,
 * or larger than max_raw. */
int32_t mnt_blob_measure(const uint8_t* bytes, int64_t length, int64_t max_raw, int64_t* blob_length, int64_t* raw_length);

/* The raw bytes of a blob mnt_blob_measure accepted, to out of exactly raw_length. */
int32_t mnt_blob_read(const uint8_t* bytes, int64_t blob_length, uint8_t* out, int64_t raw_length);

#ifdef __cplusplus
}
#endif
