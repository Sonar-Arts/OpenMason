// One end of the networking of mason/net.h: its connections, its queue of events, its socket thread.
#pragma once

#include "mason/net.h"
#include "socket.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace mason::net {

int64_t now_nanos();
int64_t next_id();  // for a connection

// An unsigned LEB128 number of up to 32 bits. Returns its bytes, 0 when it is cut off or too long.
size_t read_varint(const uint8_t* at, size_t size, int32_t* value);
size_t write_varint(uint8_t* at, int32_t value);
inline constexpr size_t kMaxVarint = 5;

// Up to `capacity` at once, filled again at `per_second`. Starts full.
class TokenBucket {
public:
    TokenBucket(double capacity, double per_second) : capacity_(capacity), per_nano_(per_second / 1e9), tokens_(capacity) {}
    bool take(double amount, int64_t now) {
        if (started_) tokens_ = std::min(capacity_, tokens_ + static_cast<double>(std::max<int64_t>(0, now - last_)) * per_nano_);
        started_ = true;
        last_ = now;
        if (tokens_ < amount) return false;
        tokens_ -= amount;
        return true;
    }

private:
    double capacity_, per_nano_, tokens_;
    int64_t last_ = 0;
    bool started_ = false;
};

class Host;

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

// A packet on its way out: the bytes on the wire, and where its body starts for one that stays in the process.
struct Outgoing {
    Bytes frame;
    size_t body = 0;
    int32_t packet = 0;
    size_t blob = 0;       // from here on raw bytes that the socket thread makes a blob of; 0 = none
    int32_t methods = 0;
    size_t weight() const;
};

Outgoing frame_of(int32_t packet, std::span<const uint8_t> body);
// The frame with its blob written.
Outgoing with_blob(const Outgoing& raw);

struct Connection {
    Connection(int64_t number, const mnt_options& o)
        : id(number), packets(o.packet_burst, o.packets_per_second), bytes(o.byte_burst, o.bytes_per_second) {}

    const int64_t id;
    bool local = false;
    bool closed = false;  // its MNT_DISCONNECTED is in the queue; the socket thread takes the rest away

    // In-process: the other end.
    std::weak_ptr<Host> peer;
    int64_t peer_id = 0;
    std::mutex lane;  // held while packets go over, so that two threads cannot swap them; taken before any host's lock

    // TCP. The socket and `in` belong to the socket thread.
    Socket socket;
    std::vector<uint8_t> in;
    AddressKey key{};
    std::string address;
    bool accepted = false;   // by a listener: the limits hold
    bool admitted = true;
    bool too_fast = false;   // nothing more is read
    bool blocked = false;    // the socket takes no more for now
    bool closing = false;    // closes once everything is out
    int64_t close_at = 0, admit_by = 0, last_read = 0;
    TokenBucket packets, bytes;

    std::deque<Outgoing> out;
    size_t ready = 0;    // so many of `out` may go; the others wait for their batch
    size_t offset = 0;   // sent of the first
    int64_t pending = 0;
    bool writable = true;
    bool batched = false;

    int32_t queued = 0;  // packets nobody has handled yet
    bool paused = false;
};

using ConnectionRef = std::shared_ptr<Connection>;

class Host : public std::enable_shared_from_this<Host> {
public:
    explicit Host(const mnt_options& options) : options_(options) {}

    int32_t listen_tcp(const std::string& address, int32_t port, Failure* failure);
    int64_t connect_tcp(const std::string& name, int32_t port, int32_t timeout_millis, Failure* failure);
    static int64_t connect_local(const std::shared_ptr<Host>& client, const std::shared_ptr<Host>& server, int32_t tag);

    int32_t receive(int32_t max_events, mnt_batch* batch);
    void release();
    int32_t waiting();
    bool has_batch();

    int32_t send(std::span<const int64_t> to, int32_t packet, std::span<const uint8_t> body, int32_t flags, int32_t blob_at = -1, int32_t methods = 0);
    void begin_batch();
    void flush_batch(bool end);
    int32_t state(int64_t connection);
    void disconnect(int64_t connection, const std::string& why);
    void set_kick(int32_t packet, std::span<const uint8_t> body, bool none);
    mnt_stats stats();
    void close();

private:
    struct Queue {
        std::vector<mnt_event> events;  // age_nanos = when it came in, until received
        std::vector<uint8_t> bytes;
    };

    // All of these with mutex_ held.
    ConnectionRef find(int64_t id) const;
    void post(int64_t connection, int32_t kind, int32_t packet, std::span<const uint8_t> body, int32_t flags);
    void post_text(int64_t connection, int32_t kind, std::string_view text, int32_t flags);
    void enqueue(Connection& c, const Outgoing& o, bool wait_for_batch);
    void end(Connection& c, std::string_view why);
    static void mark_writable(Connection& c);
    void ring();
    bool start_thread(Failure* failure);
    bool take_frames(Connection& c);
    bool take_packet(Connection& c, std::span<const uint8_t> payload);

    void deliver_local(const ConnectionRef& c);
    void arrive(int64_t connection, std::span<const Outgoing> packets);
    void end_local(const ConnectionRef& c, const std::string& why);

    // The socket thread.
    void run();
    int64_t plan(std::vector<Watch>& watches, std::vector<ConnectionRef>& watched, int64_t now);
    void check_times(int64_t now);
    void accept_all(size_t listener);
    void read(const ConnectionRef& c);
    void write(const ConnectionRef& c);
    void write_blobs(Connection& c);
    void remove_closed();

    const mnt_options options_;
    std::mutex mutex_;
    std::unordered_map<int64_t, ConnectionRef> connections_;
    std::map<AddressKey, int32_t> per_address_;
    int32_t accepted_ = 0;
    Queue back_, front_;
    size_t front_at_ = 0, handed_ = 0;
    bool batch_out_ = false;
    std::thread::id batch_owner_{};
    std::vector<int64_t> batch_;
    Outgoing kick_;
    mnt_stats stats_{};

    std::unique_ptr<Wake> wake_;
    bool rung_ = false, running_ = false, stopping_ = false;
    int64_t stop_at_ = 0, accept_again_at_ = 0;
    std::condition_variable stopped_;
    std::vector<Socket> listeners_;      // the socket thread's, once started
    std::vector<Socket> new_listeners_;
};

}  // namespace mason::net
