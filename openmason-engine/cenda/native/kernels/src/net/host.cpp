// The host: who is connected, what came in, what goes out. Its socket thread is in host_thread.cpp.
#include "host.hpp"

#include <atomic>
#include <chrono>
#include <cstring>

namespace mason::net {
namespace {

// More than kHigh waiting: not writable, until less than kLow is.
constexpr int64_t kHigh = 256 * 1024, kLow = 32 * 1024;
constexpr size_t kPacketCost = 96;  // what a waiting packet takes besides its bytes
constexpr int64_t kLinger = 2'000'000'000;
constexpr auto kCloseWait = std::chrono::milliseconds(250);

std::span<const uint8_t> as_bytes(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

}  // namespace

int64_t now_nanos() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int64_t next_id() {
    static std::atomic<int64_t> next{1};
    return next++;
}

size_t read_varint(const uint8_t* at, size_t size, int32_t* value) {
    uint32_t v = 0;
    for (size_t i = 0; i < std::min(size, kMaxVarint); i++) {
        v |= static_cast<uint32_t>(at[i] & 0x7F) << (7 * i);
        if ((at[i] & 0x80) == 0) {
            *value = static_cast<int32_t>(v);
            return i + 1;
        }
    }
    return 0;
}

size_t write_varint(uint8_t* at, int32_t value) {
    auto v = static_cast<uint32_t>(value);
    size_t n = 0;
    while (v & ~0x7Fu) {
        at[n++] = static_cast<uint8_t>((v & 0x7F) | 0x80);
        v >>= 7;
    }
    at[n++] = static_cast<uint8_t>(v);
    return n;
}

Outgoing frame_of(int32_t packet, std::span<const uint8_t> body) {
    uint8_t number[kMaxVarint];
    const size_t size = write_varint(number, packet);
    auto bytes = std::make_shared<std::vector<uint8_t>>(4 + size + body.size());
    const auto length = static_cast<uint32_t>(size + body.size());
    for (size_t i = 0; i < 4; i++) (*bytes)[i] = static_cast<uint8_t>(length >> (24 - 8 * i));
    std::memcpy(bytes->data() + 4, number, size);
    if (!body.empty()) std::memcpy(bytes->data() + 4 + size, body.data(), body.size());
    return {std::move(bytes), 4 + size, packet, 0, 0};
}

Outgoing with_blob(const Outgoing& raw) {
    const std::vector<uint8_t>& from = *raw.frame;
    const std::span<const uint8_t> bytes = std::span(from).subspan(raw.blob);
    const size_t head = raw.blob - raw.body;
    const auto length = static_cast<int64_t>(bytes.size());
    std::vector<uint8_t> body(head + static_cast<size_t>(mnt_blob_bound(length)));
    std::memcpy(body.data(), from.data() + raw.body, head);
    const int64_t written = mnt_blob_write(body.data() + head, static_cast<int64_t>(body.size() - head), bytes.data(), length, raw.methods);
    return frame_of(raw.packet, std::span<const uint8_t>(body).first(head + static_cast<size_t>(written)));
}

// Raw bytes count for what is mostly left of them, so that they do not fill the queue sooner than their blobs do.
size_t Outgoing::weight() const {
    const size_t raw = blob > 0 ? frame->size() - blob : 0;
    return frame->size() - raw + raw / 4 + kPacketCost;
}

ConnectionRef Host::find(int64_t id) const {
    const auto at = connections_.find(id);
    return at == connections_.end() || at->second->closed ? nullptr : at->second;
}

// ---- events

void Host::post(int64_t connection, int32_t kind, int32_t packet, std::span<const uint8_t> body, int32_t flags) {
    if (stopping_) return;  // nobody will ask
    mnt_event e{};
    e.connection = connection;
    e.age_nanos = now_nanos();
    e.offset = static_cast<int64_t>(back_.bytes.size());
    e.length = static_cast<int32_t>(body.size());
    e.kind = kind;
    e.packet = packet;
    e.flags = flags;
    back_.bytes.insert(back_.bytes.end(), body.begin(), body.end());
    back_.events.push_back(e);
}

void Host::post_text(int64_t connection, int32_t kind, std::string_view text, int32_t flags) {
    post(connection, kind, 0, as_bytes(text), flags);
}

int32_t Host::receive(int32_t max_events, mnt_batch* batch) {
    release();
    const std::lock_guard lock(mutex_);
    *batch = {};
    if (stopping_) return 0;
    if (front_at_ == front_.events.size()) {
        front_.events.clear();
        front_.bytes.clear();
        front_at_ = 0;
        constexpr size_t kKeep = 8u << 20;  // after a flood the room it needed is given back
        if (front_.bytes.capacity() > kKeep && back_.bytes.size() < kKeep / 4) front_ = {};
        std::swap(front_, back_);
    }
    const size_t count = std::min(front_.events.size() - front_at_, static_cast<size_t>(std::max(0, max_events)));
    const int64_t now = now_nanos();
    for (size_t i = front_at_; i < front_at_ + count; i++) front_.events[i].age_nanos = std::max<int64_t>(0, now - front_.events[i].age_nanos);
    handed_ = count;
    batch_out_ = count > 0;
    batch->events = front_.events.data() + front_at_;
    batch->bytes = front_.bytes.data();
    batch->byte_count = static_cast<int64_t>(front_.bytes.size());
    batch->count = static_cast<int32_t>(count);
    batch->waiting = static_cast<int32_t>(front_.events.size() - front_at_ - count + back_.events.size());
    return batch->count;
}

void Host::release() {
    const std::lock_guard lock(mutex_);
    bool resumed = false;
    for (size_t i = front_at_; i < front_at_ + handed_; i++) {
        const mnt_event& e = front_.events[i];
        if (e.kind != MNT_PACKET) continue;
        const auto at = connections_.find(e.connection);
        if (at == connections_.end()) continue;
        Connection& c = *at->second;
        c.queued--;
        if (c.paused && c.queued <= options_.resume_depth) {
            c.paused = false;
            resumed = true;
        }
    }
    front_at_ += handed_;
    handed_ = 0;
    batch_out_ = false;
    if (resumed) ring();
}

int32_t Host::waiting() {
    const std::lock_guard lock(mutex_);
    return static_cast<int32_t>(front_.events.size() - front_at_ - handed_ + back_.events.size());
}

bool Host::has_batch() {
    const std::lock_guard lock(mutex_);
    return batch_out_;
}

// ---- sending

void Host::enqueue(Connection& c, const Outgoing& o, bool wait_for_batch) {
    c.out.push_back(o);
    if (!c.local) {
        c.pending += static_cast<int64_t>(o.weight());
        if (c.pending > kHigh) c.writable = false;
    }
    if (!wait_for_batch) {
        c.ready = c.out.size();
    } else if (!c.batched) {
        c.batched = true;
        batch_.push_back(c.id);
    }
}

void Host::mark_writable(Connection& c) {
    if (c.pending < kLow) c.writable = true;
}

int32_t Host::send(std::span<const int64_t> to, int32_t packet, std::span<const uint8_t> body, int32_t flags,
                   int32_t blob_at, int32_t methods) {
    Outgoing o = frame_of(packet, body);
    if (blob_at >= 0) {
        o.blob = o.body + static_cast<size_t>(blob_at);
        o.methods = methods;
    }
    const bool last = (flags & MNT_LAST) != 0;
    int32_t sent = 0;
    std::vector<ConnectionRef> local;
    {
        const std::lock_guard lock(mutex_);
        const bool wait = !last && batch_owner_ == std::this_thread::get_id();
        for (const int64_t id : to) {
            const ConnectionRef c = find(id);
            if (!c || c->closing || stopping_ || (o.blob > 0 && c->local)) continue;
            if ((flags & MNT_DROPPABLE) != 0 && !c->writable) continue;
            if (c->accepted && options_.max_outbound > 0 && c->pending > options_.max_outbound) {
                post_text(c->id, MNT_NOTE, "Closing " + c->address + ": over " + std::to_string(options_.max_outbound) +
                          " bytes wait to be sent and are not being read", 0);
                end(*c, "Outbound buffer over " + std::to_string(options_.max_outbound) + " bytes");
                continue;
            }
            enqueue(*c, o, wait);
            sent++;
            if (last) {
                c->closing = true;
                c->close_at = now_nanos() + kLinger;
            }
            if (c->local && !wait) local.push_back(c);
        }
        if (!wait) ring();
    }
    for (const ConnectionRef& c : local) {
        deliver_local(c);
        if (last) end_local(c, "Closed by the other end");
    }
    return sent;
}

void Host::begin_batch() {
    const std::lock_guard lock(mutex_);
    batch_owner_ = std::this_thread::get_id();
}

void Host::flush_batch(bool end) {
    std::vector<ConnectionRef> local;
    {
        const std::lock_guard lock(mutex_);
        if (batch_owner_ != std::this_thread::get_id()) return;
        bool any = false;
        for (const int64_t id : batch_) {
            const auto at = connections_.find(id);
            if (at == connections_.end()) continue;
            Connection& c = *at->second;
            c.batched = false;
            c.ready = c.out.size();
            if (c.local) {
                local.push_back(at->second);
            } else {
                any = true;
            }
        }
        batch_.clear();
        if (end) batch_owner_ = {};
        if (any) ring();
    }
    for (const ConnectionRef& c : local) deliver_local(c);
}

int32_t Host::state(int64_t connection) {
    const std::lock_guard lock(mutex_);
    const ConnectionRef c = find(connection);
    if (!c || stopping_) return 0;
    return MNT_OPEN | (c->writable ? MNT_WRITABLE : 0) | (c->local ? MNT_LOCAL : 0);
}

void Host::set_kick(int32_t packet, std::span<const uint8_t> body, bool none) {
    const std::lock_guard lock(mutex_);
    kick_ = none ? Outgoing{} : frame_of(packet, body);
}

mnt_stats Host::stats() {
    const std::lock_guard lock(mutex_);
    return stats_;
}

// ---- in-process

int64_t Host::connect_local(const std::shared_ptr<Host>& client, const std::shared_ptr<Host>& server, int32_t tag) {
    const auto near_end = std::make_shared<Connection>(next_id(), client->options_);
    const auto far_end = std::make_shared<Connection>(next_id(), server->options_);
    near_end->local = far_end->local = true;
    near_end->peer = server;
    near_end->peer_id = far_end->id;
    far_end->peer = client;
    far_end->peer_id = near_end->id;
    {
        // First: the server may answer as soon as it knows of us.
        const std::lock_guard lock(client->mutex_);
        if (client->stopping_) return MNT_ERR_ARG;
        client->connections_.emplace(near_end->id, near_end);
        client->post(near_end->id, MNT_CONNECTED, tag, {}, MNT_LOCAL);
    }
    {
        const std::lock_guard lock(server->mutex_);
        if (!server->stopping_) {
            server->connections_.emplace(far_end->id, far_end);
            server->post(far_end->id, MNT_CONNECTED, tag, {}, MNT_LOCAL);
            return near_end->id;
        }
    }
    client->disconnect(near_end->id, "Nobody listens");
    return MNT_ERR_NETWORK;
}

void Host::deliver_local(const ConnectionRef& c) {
    const std::lock_guard lane(c->lane);
    std::vector<Outgoing> going;
    std::shared_ptr<Host> peer;
    {
        const std::lock_guard lock(mutex_);
        const auto end = c->out.begin() + static_cast<std::ptrdiff_t>(c->ready);
        going.assign(c->out.begin(), end);
        c->out.erase(c->out.begin(), end);
        c->ready = 0;
        peer = c->peer.lock();
    }
    if (peer && !going.empty()) peer->arrive(c->peer_id, going);
}

void Host::arrive(int64_t connection, std::span<const Outgoing> packets) {
    const std::lock_guard lock(mutex_);
    const ConnectionRef c = find(connection);
    if (!c) return;
    for (const Outgoing& o : packets) {
        c->queued++;
        post(connection, MNT_PACKET, o.packet, std::span(*o.frame).subspan(o.body), MNT_LOCAL);
    }
}

// Both ends hear of it; what was sent before arrives before.
void Host::end_local(const ConnectionRef& c, const std::string& why) {
    {
        const std::lock_guard lock(mutex_);
        c->ready = c->out.size();
    }
    deliver_local(c);
    std::shared_ptr<Host> peer;
    {
        const std::lock_guard lock(mutex_);
        if (!c->closed) end(*c, why);
        connections_.erase(c->id);
        peer = c->peer.lock();
    }
    if (!peer) return;
    const std::lock_guard lock(peer->mutex_);
    if (const ConnectionRef other = peer->find(c->peer_id)) {
        peer->end(*other, "Closed by the other end");
        peer->connections_.erase(other->id);
    }
}

// ---- the end

void Host::end(Connection& c, std::string_view why) {
    if (c.closed) return;
    c.closed = true;
    post_text(c.id, MNT_DISCONNECTED, why, c.local ? MNT_LOCAL : 0);
}

void Host::disconnect(int64_t connection, const std::string& why) {
    ConnectionRef c;
    {
        const std::lock_guard lock(mutex_);
        c = find(connection);
        if (!c) return;
        if (!c->local) {
            c->ready = c->out.size();  // the socket thread tries once more to send it
            end(*c, why);
            ring();
            return;
        }
    }
    end_local(c, why);
}

void Host::close() {
    std::vector<ConnectionRef> local;
    {
        const std::lock_guard lock(mutex_);
        if (stopping_) return;
        for (const auto& [id, c] : connections_) {
            c->ready = c->out.size();
            c->closing = true;
            if (c->local) local.push_back(c);
        }
    }
    for (const ConnectionRef& c : local) end_local(c, "Closed");
    std::unique_lock lock(mutex_);
    stopping_ = true;
    stop_at_ = now_nanos() + kLinger;
    for (const auto& [id, c] : connections_) {
        c->ready = c->out.size();
        c->closing = true;
        c->close_at = stop_at_;
    }
    ring();
    // Mostly the socket thread is done at once. Otherwise it goes on alone; the ports are free either way.
    stopped_.wait_for(lock, kCloseWait, [&] { return !running_; });
}

}  // namespace mason::net
