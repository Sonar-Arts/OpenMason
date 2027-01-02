// A game's server and client over mason/net.h, which has the sockets, frames, queues and limits. What comes in goes to one
// thread, in order, when that thread asks.
//
//     mason::host::NetworkServer server(protocol, {}, protocol.id_of<Hello>(PacketDirection::serverbound));
//     server.start(NetAddress::local("world"), NetAddress::tcp_bind(25565));
//     server.begin_batch();                                   // a tick: everything sent in it is one write per connection
//     server.drain([&](const NetworkServer::Event& e) {
//         if (const Chat* chat = e.packet.as<Chat>()) server.connections().broadcast(Packet::of(*chat));
//     });
//     server.end_batch();
//
//     mason::host::NetworkClient client(protocol);
//     const auto connection = client.connect(NetAddress::tcp("localhost", 25565));    // throws NetError: why it cannot
//     connection->send(Packet::of(Hello{"Ada"}));
//     client.drain([&](const NetworkClient::Event& e) { ... }, 2'000'000);            // every frame, for about 2 ms
//
// A packet is encoded for every kind of connection, also for one inside this process; there its blobs are not compressed.
//
// THREADS. Sending and closing work from any thread, also on a connection or server that is gone: nothing happens then. Only one
// thread at a time drains, and receivers run on it. `warn` is called on whichever thread has something to report. A server or
// client may be shut down inside its receiver, but not destroyed there. The registry outlives it and everything that still sends.
#pragma once

#include "mason/host/error.hpp"
#include "mason/host/packets.hpp"
#include "mason/net.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

namespace mason::host {

// A server that cannot listen or a client that cannot connect; the message is one to show ("Connection refused: host:port").
struct NetError : Error {
    using Error::Error;
};

// Where a server listens and a client connects: a name inside this process, or a host and port.
struct NetAddress {
    bool is_local = false;
    std::string name;   // in this process, or the host ("" = every address of this machine, to listen on)
    int32_t port = -1;  // 0 = any free one, to listen on; -1 for one inside this process

    static NetAddress local(std::string name) { return {true, std::move(name), -1}; }
    static NetAddress tcp(std::string host, int32_t port) { return {false, std::move(host), port}; }
    static NetAddress tcp_bind(int32_t port) { return {false, "", port}; }

    std::string text() const { return is_local ? "LOCAL:" + name : "TCP:" + name + ":" + std::to_string(port); }
};

// What one remote connection may cost the server. For TCP connections only: one inside this process is the host's own client. The
// defaults are well above a legitimate client, which sends some 20 reports a second plus bursts, and under 70 KiB at once.
struct ServerLimits {
    int32_t max_connections = 64;                 // open at once; further ones are closed
    int32_t max_connections_per_address = 8;      // open at once from one remote IP
    int64_t admission_timeout_millis = 5'000;     // one that has not sent the admission packet within this long is closed
    int32_t read_idle_timeout_seconds = 60;       // one that sends nothing for this long is closed
    int64_t max_outbound_bytes = 16 * 1024 * 1024;  // waiting for one that does not read them; past this it is closed
    int32_t max_inbound_frame_bytes = 256 * 1024;   // the largest frame a client may send, its 4 length bytes included
    double packets_per_second = 600;              // sustained, before a kick
    double packet_burst = 2'400;
    double bytes_per_second = 1024 * 1024;
    double byte_burst = 4 * 1024 * 1024;
    int32_t read_pause_depth = 1024;              // packets waiting for the tick, per connection, at which it is not read any more
    int32_t read_resume_depth = 256;              // and at which it is read again
};

// What went over TCP so far, all connections of a server or client together; bytes with their frames.
struct NetStats {
    int64_t packets_in = 0, bytes_in = 0, packets_out = 0, bytes_out = 0, writes = 0;
};

namespace detail {

inline int64_t net_nanos() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline int64_t check_net(int64_t result) {
    if (result < 0) throw NetError(mnt_last_error());
    return result;
}

// What a thread encodes with; it keeps its memory.
inline PacketBuffer& packet_writer() {
    static thread_local PacketBuffer writer;
    return writer.clear();
}

// A value for as long as a call runs, then the one before it again.
template <class T>
class Meanwhile {
public:
    Meanwhile(T& place, T value) : place_(place), before_(std::exchange(place, value)) {}
    ~Meanwhile() { place_ = before_; }
    Meanwhile(const Meanwhile&) = delete;
    Meanwhile& operator=(const Meanwhile&) = delete;

private:
    T& place_;
    T before_;
};

// Somebody a packet goes to.
struct NetTarget {
    int64_t connection;
    bool local;
    int32_t peer_methods;
};

// A native host and the packets that go through it. Its connections hold it too, so that they may outlive their server.
class NetHost {
public:
    // What the two ends do with what comes in.
    class Handler {
    public:
        virtual void connected(int64_t connection, bool local) = 0;
        virtual bool accepts(int64_t connection) = 0;  // false: its packets are dropped
        virtual void packet(int64_t connection, Packet packet, int64_t received_nanos) = 0;
        virtual void malformed(int64_t connection, const std::string& why) = 0;
        virtual void disconnected(int64_t connection, std::string why) = 0;

    protected:
        ~Handler() = default;
    };

    NetHost(const PacketRegistry& registry, PacketDirection inbound, const mnt_options& options, std::function<void(const std::string&)> warn)
        : registry_(registry),
          inbound_(inbound),
          outbound_(inbound == PacketDirection::serverbound ? PacketDirection::clientbound : PacketDirection::serverbound),
          warn_(std::move(warn)),
          host_(check_net(mnt_open(&options))) {
        if (!warn_) warn_ = [](const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); };
    }

    NetHost(const NetHost&) = delete;
    NetHost& operator=(const NetHost&) = delete;
    ~NetHost() { close(); }

    void warn(const std::string& text) const { warn_(text); }

    void close() {
        mnt_close(host_);
        const std::lock_guard lock(mutex_);
        closed_ = true;
        if (!draining_ && next_ < count_) release();  // the rest of a batch nobody will ask for
    }

    int32_t listen(const NetAddress& address) {
        if (address.is_local) return static_cast<int32_t>(check_net(mnt_listen_local(host_, address.name.c_str())));
        return static_cast<int32_t>(check_net(mnt_listen_tcp(host_, address.name.empty() ? nullptr : address.name.c_str(), address.port)));
    }

    int64_t connect(const NetAddress& address, int32_t timeout_millis) {
        if (address.is_local) return check_net(mnt_connect_local(host_, address.name.c_str(), 0));
        return check_net(mnt_connect_tcp(host_, address.name.c_str(), address.port, timeout_millis));
    }

    // ---- out

    // False when it is closed, or too busy for a droppable packet.
    bool send(const NetTarget& to, const Packet& packet, int32_t flags) const {
        const int32_t now = state(to.connection);
        if ((now & MNT_OPEN) == 0 || ((flags & MNT_DROPPABLE) != 0 && (now & MNT_WRITABLE) == 0)) return false;
        return encode_and_send({&to.connection, 1}, to, packet, flags) > 0;
    }

    // To many, encoding once for all that read the same.
    void send(std::vector<NetTarget> to, const Packet& packet, int32_t flags) const {
        std::vector<int64_t> ids;
        while (!to.empty()) {
            const NetTarget first = to.front();
            if (to.size() == 1) {
                send(first, packet, flags);
                return;
            }
            ids.clear();
            std::erase_if(to, [&](const NetTarget& t) {
                if (t.local != first.local || (!t.local && t.peer_methods != first.peer_methods)) return false;
                ids.push_back(t.connection);
                return true;
            });
            encode_and_send(ids, first, packet, flags);
        }
    }

    void set_kick(const Packet& packet) {
        PacketBuffer body;
        const int32_t number = registry_.encode_body(outbound_, packet, body);
        const uint8_t nothing = 0;  // a null body would mean no packet
        const std::span<const uint8_t> bytes = body.data();
        check_net(mnt_set_kick(host_, number, bytes.empty() ? &nothing : bytes.data(), static_cast<int32_t>(bytes.size())));
    }

    void begin_batch() const { mnt_batch_begin(host_); }
    void flush_batch() const { mnt_batch_flush(host_); }
    void end_batch() const { mnt_batch_end(host_); }

    int32_t state(int64_t connection) const { return mnt_state(host_, connection); }
    void disconnect(int64_t connection, const std::string& why) const { mnt_disconnect(host_, connection, why.c_str()); }

    NetStats stats() const {
        mnt_stats s{};
        if (mnt_get_stats(host_, &s) < 0) return {};
        return {s.packets_in, s.bytes_in, s.packets_out, s.bytes_out, s.writes};
    }

    // ---- in

    // Events that wait to be handled.
    int32_t waiting() const { return count_ - next_ + mnt_waiting(host_); }

    // Handles up to `most` events for about the budget; at least one if there is any. What is left waits for the next call.
    void drain(int32_t most, int64_t budget_nanos, Handler& handler) {
        const int64_t start = net_nanos();
        const Draining draining(*this);
        for (int32_t left = most; left > 0; left--) {
            if (next_ == count_ && !receive(std::min(left, 256))) return;
            const mnt_event event = batch_.events[next_++];
            try {
                handle(event, handler);
            } catch (const std::exception& e) {
                warn_("Error handling an event of connection " + std::to_string(event.connection) + ": " + e.what());
            } catch (...) {
                warn_("Error handling an event of connection " + std::to_string(event.connection));
            }
            if (next_ == count_) release();
            if (net_nanos() - start >= budget_nanos) return;
        }
    }

private:
    // While one is there the batch belongs to the thread that drains, also when the host is closed meanwhile.
    class Draining {
    public:
        explicit Draining(NetHost& host) : host_(host) {
            const std::lock_guard lock(host_.mutex_);
            outer_ = std::exchange(host_.draining_, true);
        }
        ~Draining() {
            const std::lock_guard lock(host_.mutex_);
            host_.draining_ = outer_;
            if (!outer_ && host_.closed_ && host_.next_ < host_.count_) host_.release();
        }
        Draining(const Draining&) = delete;
        Draining& operator=(const Draining&) = delete;

    private:
        NetHost& host_;
        bool outer_ = false;
    };

    bool receive(int32_t most) {
        received_at_ = net_nanos();
        next_ = 0;
        count_ = mnt_receive(host_, most, &batch_);
        return count_ > 0;
    }

    void release() {
        next_ = count_ = 0;
        mnt_release(host_);
    }

    void handle(const mnt_event& event, Handler& handler) {
        const std::span<const uint8_t> body =
            event.length > 0 ? std::span<const uint8_t>(batch_.bytes + event.offset, static_cast<size_t>(event.length)) : std::span<const uint8_t>();
        const int64_t c = event.connection;
        switch (event.kind) {
            case MNT_CONNECTED: handler.connected(c, (event.flags & MNT_LOCAL) != 0); break;
            case MNT_PACKET: {
                if (!handler.accepts(c)) return;
                Packet packet;
                try {
                    PacketBuffer in(body);
                    packet = registry_.decode_body(inbound_, event.packet, in);
                } catch (const std::exception& malformed) {
                    const std::string why = malformed.what();
                    handler.malformed(c, why);
                    disconnect(c, "Malformed packet: " + why);
                    return;
                }
                handler.packet(c, std::move(packet), received_at_ - event.age_nanos);
                break;
            }
            case MNT_DISCONNECTED: handler.disconnected(c, std::string(body.begin(), body.end())); break;
            default: warn_(std::string(body.begin(), body.end()));
        }
    }

    // Returns to how many it went. All of them read what `as` reads.
    int32_t encode_and_send(std::span<const int64_t> to, const NetTarget& as, const Packet& packet, int32_t flags) const {
        PacketBuffer& out = packet_writer();
        int32_t number = 0;
        try {
            // Inside this process nobody compresses, and a raw blob is for the socket thread.
            if (!as.local) out.set_peer_methods(as.peer_methods).keep_blob_raw();
            number = registry_.encode_body(outbound_, packet, out);
        } catch (const std::exception& e) {
            warn_("Not sent, cannot be encoded: " + name_of(packet) + ": " + e.what());
            return 0;
        }
        const std::span<const uint8_t> body = out.data();
        const auto count = static_cast<int32_t>(to.size());
        const auto length = static_cast<int32_t>(body.size());
        if (const int32_t blob = out.raw_blob_at(); blob >= 0) {
            return mnt_send_blob(host_, to.data(), count, number, body.data(), length, blob, as.peer_methods, flags);
        }
        return mnt_send(host_, to.data(), count, number, body.data(), length, flags);
    }

    std::string name_of(const Packet& packet) const {
        try {
            return registry_.name(outbound_, packet);
        } catch (const std::exception&) {
            return "a packet";
        }
    }

    const PacketRegistry& registry_;
    const PacketDirection inbound_, outbound_;
    std::function<void(const std::string&)> warn_;
    const int64_t host_;

    std::mutex mutex_;  // for the two below, and for the batch while nobody drains
    bool draining_ = false;
    bool closed_ = false;
    mnt_batch batch_{};
    int32_t count_ = 0, next_ = 0;  // events of the batch, and how many were taken
    int64_t received_at_ = 0;
};

}  // namespace detail

// A server's connection to one client, with what the game attaches to it (typically its player).
class ServerConnection {
public:
    // Made by NetworkServer.
    ServerConnection(std::shared_ptr<detail::NetHost> host, int64_t id, bool local) : host_(std::move(host)), id_(id), local_(local) {}

    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;

    // Its number: later connections have higher ones, and none is used again.
    int64_t id() const { return id_; }

    // True for a client in this process: the host's own.
    bool local() const { return local_; }
    bool active() const { return host_->state(id_) != 0; }

    // False while much waits to be sent: droppable packets are skipped then.
    bool writable() const { return (host_->state(id_) & MNT_WRITABLE) != 0; }

    // A droppable packet is skipped while the connection is not writable: for what the next tick makes good anyway. A connection
    // with more waiting than ServerLimits::max_outbound_bytes is closed. False when it was skipped, cannot be encoded, or the
    // connection is closed.
    bool send(const Packet& packet, bool droppable = false) { return host_->send(target(), packet, droppable ? MNT_DROPPABLE : 0); }

    // Sends a last packet and closes once it is out, or after two seconds when the client does not read. It stays open when the
    // packet cannot be encoded.
    void send_and_close(const Packet& packet) { host_->send(target(), packet, MNT_LAST); }

    void close() { host_->disconnect(id_, "Closed by the server"); }

    // Compress for this client from now on, with the methods its handshake named (its mnt_blob_methods).
    void set_peer_methods(int32_t methods) { peer_methods_ = methods; }
    int32_t peer_methods() const { return peer_methods_; }

    // What the game keeps with it. Something that holds the connection in turn keeps both alive until it is taken off again.
    template <class T>
    void set_attachment(std::shared_ptr<T> value) { attach(std::move(value), typeid(T)); }
    void set_attachment(std::nullptr_t) { attach(nullptr, typeid(void)); }

    // Null when there is none. Throws Error when it is of another type: T is the one it was set with.
    template <class T>
    std::shared_ptr<T> attachment() const {
        const std::lock_guard lock(mutex_);
        if (!attachment_) return nullptr;
        if (attachment_type_ != typeid(T)) throw Error(std::string("the attachment is no ") + typeid(T).name());
        return std::static_pointer_cast<T>(attachment_);
    }

private:
    friend class NetworkServer;
    friend class Connections;

    detail::NetTarget target() const { return {id_, local_, peer_methods_}; }

    void attach(std::shared_ptr<void> value, std::type_index type) {
        {
            const std::lock_guard lock(mutex_);
            attachment_type_ = type;
            attachment_.swap(value);
        }
        // What was there ends here, outside of the lock: its end may use this connection.
    }

    const std::shared_ptr<detail::NetHost> host_;
    const int64_t id_;
    const bool local_;
    bool broken_ = false;  // it sent something malformed: what it sent after that counts no more. The draining thread's
    std::atomic<int32_t> peer_methods_{0};
    mutable std::mutex mutex_;  // for the two below
    std::shared_ptr<void> attachment_;
    std::type_index attachment_type_ = typeid(void);
};

// The connections of a server by number, so in the order they came, and what goes to all of them.
class Connections {
public:
    using Ref = std::shared_ptr<ServerConnection>;

    explicit Connections(std::shared_ptr<detail::NetHost> host) : host_(std::move(host)) {}

    // Which connections broadcasts reach: the game leaves out who has not joined yet. Called on the thread that broadcasts.
    void set_broadcast_filter(std::function<bool(const ServerConnection&)> filter) {
        auto shared = std::make_shared<const std::function<bool(const ServerConnection&)>>(std::move(filter));
        const std::lock_guard lock(mutex_);
        filter_ = std::move(shared);
    }

    size_t size() const {
        const std::lock_guard lock(mutex_);
        return by_id_.size();
    }

    // Those of this moment.
    std::vector<Ref> all() const {
        const std::lock_guard lock(mutex_);
        std::vector<Ref> out;
        out.reserve(by_id_.size());
        for (const auto& [id, c] : by_id_) out.push_back(c);
        return out;
    }

    // Null when it is gone.
    Ref find(int64_t id) const {
        const std::lock_guard lock(mutex_);
        const auto found = by_id_.find(id);
        return found == by_id_.end() ? nullptr : found->second;
    }

    void broadcast(const Packet& packet, bool droppable = false) const { broadcast_except(nullptr, packet, droppable); }

    void broadcast_except(const ServerConnection* except, const Packet& packet, bool droppable = false) const {
        std::shared_ptr<const std::function<bool(const ServerConnection&)>> filter;
        {
            const std::lock_guard lock(mutex_);
            filter = filter_;
        }
        std::vector<detail::NetTarget> to;
        const std::vector<Ref> everybody = all();
        for (const Ref& c : everybody) {
            if (c.get() != except && (!filter || !*filter || (*filter)(*c))) to.push_back(c->target());
        }
        host_->send(std::move(to), packet, droppable ? MNT_DROPPABLE : 0);
    }

private:
    friend class NetworkServer;

    void add(const Ref& c) {
        const std::lock_guard lock(mutex_);
        by_id_.emplace(c->id(), c);
    }

    Ref remove(int64_t id) {
        const std::lock_guard lock(mutex_);
        const auto found = by_id_.find(id);
        if (found == by_id_.end()) return nullptr;
        Ref c = std::move(found->second);
        by_id_.erase(found);
        return c;
    }

    const std::shared_ptr<detail::NetHost> host_;
    mutable std::mutex mutex_;  // for the two below
    std::map<int64_t, Ref> by_id_;
    std::shared_ptr<const std::function<bool(const ServerConnection&)>> filter_;
};

// Takes connections over TCP and from inside this process.
class NetworkServer final : private detail::NetHost::Handler {
public:
    enum class Kind { connect, packet, disconnect };

    // Something that came in.
    struct Event {
        Kind kind;
        std::shared_ptr<ServerConnection> connection;
        Packet packet;           // of Kind::packet
        std::string reason;      // of Kind::disconnect
        int64_t received_nanos;  // when it arrived, by std::chrono::steady_clock, however late it is drained
    };
    using Receiver = std::function<void(const Event&)>;

    // admission_packet: the number of the packet a TCP connection has to send first (the game's handshake), within
    // ServerLimits::admission_timeout_millis; what it sends before is dropped. -1 = any.
    explicit NetworkServer(const PacketRegistry& registry, const ServerLimits& limits = {}, int32_t admission_packet = -1,
                           std::function<void(const std::string&)> warn = {})
        : host_(std::make_shared<detail::NetHost>(registry, PacketDirection::serverbound, options(limits, admission_packet), std::move(warn))),
          connections_(host_) {}

    NetworkServer(const NetworkServer&) = delete;
    NetworkServer& operator=(const NetworkServer&) = delete;
    ~NetworkServer() { shutdown(); }

    // What a connection is told before it is closed for sending too fast. Without one it is just closed.
    void set_kick_packet(const Packet& packet) { host_->set_kick(packet); }

    // Listens, on each address that is there. Throws NetError when it cannot.
    void start(const std::optional<NetAddress>& local, const std::optional<NetAddress>& tcp) {
        if (local) host_->listen(*local);
        if (tcp) tcp_port_ = host_->listen(*tcp);
    }

    // The port it listens on, also when it was started with port 0; -1 = not over TCP.
    int32_t tcp_port() const { return tcp_port_; }

    Connections& connections() { return connections_; }
    const Connections& connections() const { return connections_; }

    // Handles what is there now, not what arrives meanwhile, and at most `most` events. A receiver that throws is reported and
    // loses that one event.
    void drain(const Receiver& receiver, int32_t most = std::numeric_limits<int32_t>::max()) {
        const detail::Meanwhile<const Receiver*> now(receiver_, &receiver);
        host_->drain(std::min(most, host_->waiting()), std::numeric_limits<int64_t>::max(), *this);
    }

    // From here on this thread's packets wait for flush_batch or end_batch, so that a tick is one write per connection. Packets
    // of other threads go out at once.
    void begin_batch() { host_->begin_batch(); }
    void flush_batch() { host_->flush_batch(); }
    void end_batch() { host_->end_batch(); }

    NetStats stats() const { return host_->stats(); }

    // Closes everything; what was sent before still goes out.
    void shutdown() { host_->close(); }

private:
    static mnt_options options(const ServerLimits& limits, int32_t admission_packet) {
        if (limits.read_resume_depth >= limits.read_pause_depth) throw Error("read_resume_depth must be below read_pause_depth");
        mnt_options o{};
        o.max_connections = limits.max_connections;
        o.max_per_address = limits.max_connections_per_address;
        o.admission_packet = admission_packet;
        o.max_frame = limits.max_inbound_frame_bytes;
        o.admission_millis = limits.admission_timeout_millis;
        o.idle_millis = limits.read_idle_timeout_seconds * int64_t{1000};
        o.max_outbound = limits.max_outbound_bytes;
        o.packets_per_second = limits.packets_per_second;
        o.packet_burst = limits.packet_burst;
        o.bytes_per_second = limits.bytes_per_second;
        o.byte_burst = limits.byte_burst;
        o.pause_depth = limits.read_pause_depth;
        o.resume_depth = limits.read_resume_depth;
        return o;
    }

    void connected(int64_t id, bool local) override {
        auto c = std::make_shared<ServerConnection>(host_, id, local);
        connections_.add(c);
        (*receiver_)({Kind::connect, std::move(c), {}, {}, detail::net_nanos()});
    }

    bool accepts(int64_t id) override {
        const auto c = connections_.find(id);
        return c && !c->broken_;
    }

    void packet(int64_t id, Packet packet, int64_t received_nanos) override {
        (*receiver_)({Kind::packet, connections_.find(id), std::move(packet), {}, received_nanos});
    }

    void malformed(int64_t id, const std::string& why) override {
        if (const auto c = connections_.find(id)) c->broken_ = true;
        host_->warn("Closing connection " + std::to_string(id) + ": malformed packet (" + why + ")");
    }

    void disconnected(int64_t id, std::string why) override {
        if (auto c = connections_.remove(id)) (*receiver_)({Kind::disconnect, std::move(c), {}, std::move(why), detail::net_nanos()});
    }

    const std::shared_ptr<detail::NetHost> host_;
    Connections connections_;
    const Receiver* receiver_ = nullptr;  // of the drain that runs
    std::atomic<int32_t> tcp_port_{-1};
};

// A client's connection to its server.
class ClientConnection {
public:
    // Made by NetworkClient.
    ClientConnection(std::shared_ptr<detail::NetHost> host, int64_t id, bool local) : host_(std::move(host)), to_{id, local, 0} {}

    bool active() const { return host_->state(to_.connection) != 0; }

    // A droppable packet is skipped while much waits to be sent. False when it was skipped, cannot be encoded, or the connection
    // is closed.
    bool send(const Packet& packet, bool droppable = false) { return host_->send(to_, packet, droppable ? MNT_DROPPABLE : 0); }

    void close() { host_->disconnect(to_.connection, "Closed by the client"); }

private:
    const std::shared_ptr<detail::NetHost> host_;
    const detail::NetTarget to_;
};

// Connects to one server.
class NetworkClient final : private detail::NetHost::Handler {
public:
    enum class Kind { connect, packet, disconnect };

    // Something that came in.
    struct Event {
        Kind kind;
        Packet packet;       // of Kind::packet
        std::string reason;  // of Kind::disconnect
    };
    using Receiver = std::function<void(const Event&)>;

    explicit NetworkClient(const PacketRegistry& registry, std::function<void(const std::string&)> warn = {})
        : host_(std::make_shared<detail::NetHost>(registry, PacketDirection::clientbound, options(), std::move(warn))) {}

    NetworkClient(const NetworkClient&) = delete;
    NetworkClient& operator=(const NetworkClient&) = delete;
    ~NetworkClient() { shutdown(); }

    // Connects, which may take seconds. Throws NetError with a reason to show when it cannot.
    std::shared_ptr<ClientConnection> connect(const NetAddress& address) {
        constexpr int32_t timeout_millis = 5'000;
        auto made = std::make_shared<ClientConnection>(host_, host_->connect(address, timeout_millis), address.is_local);
        const std::lock_guard lock(mutex_);
        connection_ = made;
        return made;
    }

    // Null before it connected.
    std::shared_ptr<ClientConnection> connection() const {
        const std::lock_guard lock(mutex_);
        return connection_;
    }

    // Handles events for about the budget, at least one; the others wait for the next call. So a backlog, after a stall, is not
    // handled in one frame. Without a budget: everything that came in. A receiver that throws is reported and loses that one event.
    void drain(const Receiver& receiver, int64_t budget_nanos = std::numeric_limits<int64_t>::max()) {
        const detail::Meanwhile<const Receiver*> now(receiver_, &receiver);
        host_->drain(std::numeric_limits<int32_t>::max(), budget_nanos, *this);
    }

    NetStats stats() const { return host_->stats(); }

    void shutdown() { host_->close(); }

private:
    static mnt_options options() {
        mnt_options o{};
        o.admission_packet = -1;
        o.max_frame = 8 * 1024 * 1024;  // the largest a server may send
        o.pause_depth = 8192;           // packets that wait for the game at which nothing more is read
        o.resume_depth = 2048;          // and at which it goes on
        return o;
    }

    void connected(int64_t, bool) override { (*receiver_)({Kind::connect, {}, {}}); }
    bool accepts(int64_t) override { return !broken_; }
    void packet(int64_t, Packet packet, int64_t) override { (*receiver_)({Kind::packet, std::move(packet), {}}); }
    void malformed(int64_t, const std::string& why) override {
        broken_ = true;
        host_->warn("Leaving the server: malformed packet (" + why + ")");
    }
    void disconnected(int64_t, std::string why) override { (*receiver_)({Kind::disconnect, {}, std::move(why)}); }

    const std::shared_ptr<detail::NetHost> host_;
    const Receiver* receiver_ = nullptr;  // of the drain that runs
    bool broken_ = false;                 // the server sent something malformed: what came after it counts no more
    mutable std::mutex mutex_;
    std::shared_ptr<ClientConnection> connection_;
};

}  // namespace mason::host
