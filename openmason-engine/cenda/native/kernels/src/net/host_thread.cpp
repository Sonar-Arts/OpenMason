// The host's socket thread: accepts, reads and writes, and keeps the times.
#include "host.hpp"

#include <array>
#include <atomic>
#include <system_error>

#ifndef _WIN32
#include <pthread.h>
#endif

namespace mason::net {
namespace {

constexpr int64_t kNever = INT64_MAX;
constexpr int64_t kMilli = 1'000'000;
constexpr int64_t kAcceptPause = 100 * kMilli;  // when the system has no more sockets to give
constexpr size_t kChunk = 64 * 1024;
constexpr size_t kPieces = 64;                   // packets in one write
constexpr int kReadsAtOnce = 16;                // then the others have their turn

std::string because(const std::string& why) { return why.empty() ? "Connection closed" : why; }

// What tools (and a test for threads left behind) call it.
void name_thread() {
#if defined(__APPLE__)
    pthread_setname_np("mason-net");
#elif !defined(_WIN32)
    pthread_setname_np(pthread_self(), "mason-net");
#endif
}

}  // namespace

void Host::ring() {
    if (!wake_ || rung_ || !running_) return;
    rung_ = true;
    wake_->ring();
}

bool Host::start_thread(Failure* failure) {
    if (running_) return true;
    if (!wake_) wake_ = std::make_unique<Wake>();
    if (!wake_->valid()) {
        wake_.reset();
        *failure = {MNT_ERR_NETWORK, "The system gives no socket"};
        return false;
    }
    try {
        running_ = true;
        std::thread([self = shared_from_this()] { self->run(); }).detach();
    } catch (const std::system_error&) {
        running_ = false;
        *failure = {MNT_ERR_NETWORK, "The system gives no thread"};
        return false;
    }
    return true;
}

int32_t Host::listen_tcp(const std::string& address, int32_t port, Failure* failure) {
    Socket s = listen_on(address, &port, failure);
    if (!s.valid()) return failure->code;
    const std::lock_guard lock(mutex_);
    if (stopping_) return MNT_ERR_ARG;
    if (!start_thread(failure)) return failure->code;
    new_listeners_.push_back(std::move(s));
    ring();
    return port;
}

int64_t Host::connect_tcp(const std::string& name, int32_t port, int32_t timeout_millis, Failure* failure) {
    Socket s = connect_to(name, port, timeout_millis, failure);
    if (!s.valid()) return failure->code;
    const std::lock_guard lock(mutex_);
    if (stopping_) return MNT_ERR_ARG;
    if (!start_thread(failure)) return failure->code;
    const auto c = std::make_shared<Connection>(next_id(), options_);
    c->socket = std::move(s);
    c->address = name + ":" + std::to_string(port);
    c->last_read = now_nanos();
    connections_.emplace(c->id, c);
    post(c->id, MNT_CONNECTED, 0, {}, 0);
    ring();
    return c->id;
}

void Host::run() {
    name_thread();
    std::vector<Watch> watches;
    std::vector<ConnectionRef> watched;
    for (;;) {
        {
            const std::lock_guard lock(mutex_);
            for (Socket& s : new_listeners_) listeners_.push_back(std::move(s));
            new_listeners_.clear();
            if (stopping_) listeners_.clear();
        }
        int64_t wait = 0;
        {
            const std::lock_guard lock(mutex_);
            check_times(now_nanos());
            watched.clear();
            for (const auto& [id, c] : connections_) {
                if (!c->local && c->ready > 0 && !c->blocked) watched.push_back(c);
            }
        }
        for (const ConnectionRef& c : watched) write(c);
        remove_closed();
        {
            const std::lock_guard lock(mutex_);
            if (stopping_ && connections_.empty()) {
                running_ = false;
                stopped_.notify_all();
                return;
            }
            wait = plan(watches, watched, now_nanos());
        }
        wait_for(watches, wait);
        if (watches[0].ready_read) {
            wake_->drain();
            const std::lock_guard lock(mutex_);
            rung_ = false;
        }
        for (size_t i = 0; i < listeners_.size(); i++) {
            if (watches[1 + i].ready_read) accept_all(i);
        }
        for (size_t i = 0; i < watched.size(); i++) {
            const Watch& w = watches[1 + listeners_.size() + i];
            if (w.write && w.ready_write) {
                const std::lock_guard lock(mutex_);
                watched[i]->blocked = false;
            }
            if (w.read && w.ready_read) read(watched[i]);
        }
    }
}

// What to wait for, and for how many milliseconds: the wake socket, the listeners, then `watched`.
int64_t Host::plan(std::vector<Watch>& watches, std::vector<ConnectionRef>& watched, int64_t now) {
    int64_t next = stopping_ ? stop_at_ : kNever;
    watches.clear();
    watched.clear();
    watches.push_back({wake_->handle(), true, false, false, false});
    const bool accept = now >= accept_again_at_;
    if (!accept) next = std::min(next, accept_again_at_);
    for (const Socket& s : listeners_) watches.push_back({s.handle(), accept, false, false, false});
    for (const auto& [id, c] : connections_) {
        if (c->local) continue;
        // Sent or unpacked in part while nobody looked: no waiting.
        if (c->ready > 0 && !c->blocked) next = now;
        const bool read = !c->paused && !c->too_fast;
        watched.push_back(c);
        watches.push_back({c->socket.handle(), read, c->ready > 0 && c->blocked, false, false});
        if (c->closing) next = std::min(next, c->close_at);
        if (c->accepted && !c->admitted && options_.admission_millis > 0) next = std::min(next, c->admit_by);
        if (c->accepted && options_.idle_millis > 0) next = std::min(next, c->last_read + options_.idle_millis * kMilli);
    }
    if (next == kNever) return -1;
    return next <= now ? 0 : (next - now + kMilli - 1) / kMilli;
}

void Host::check_times(int64_t now) {
    std::vector<ConnectionRef> all;
    for (const auto& [id, c] : connections_) {
        if (!c->local && !c->closed) all.push_back(c);
    }
    for (const ConnectionRef& c : all) {
        if (c->closing && now >= c->close_at) {
            end(*c, "Closed");
            c->out.clear();
            c->ready = 0;
        } else if (c->accepted && !c->admitted && options_.admission_millis > 0 && now >= c->admit_by) {
            post_text(c->id, MNT_NOTE, "Closing " + c->address + ": not admitted within " + std::to_string(options_.admission_millis) + " ms", 0);
            end(*c, "Not admitted in time");
        } else if (c->accepted && options_.idle_millis > 0 && now >= c->last_read + options_.idle_millis * kMilli) {
            end(*c, "Nothing received for too long");
        } else if (!c->paused && !c->too_fast && c->in.size() >= 4) {
            take_frames(*c);  // what was left when it was paused
        }
    }
}

void Host::accept_all(size_t listener) {
    for (;;) {
        Accepted a;
        const Io io = accept_from(listeners_[listener], &a);
        if (io == Io::WouldBlock) return;
        if (io == Io::Closed) continue;
        const std::lock_guard lock(mutex_);
        if (io == Io::Failed) {
            accept_again_at_ = now_nanos() + kAcceptPause;
            return;
        }
        if (stopping_) return;
        const auto known = per_address_.find(a.key);
        const int32_t from_address = known == per_address_.end() ? 0 : known->second;
        if ((options_.max_connections > 0 && accepted_ >= options_.max_connections) ||
            (options_.max_per_address > 0 && from_address >= options_.max_per_address)) {
            post_text(0, MNT_NOTE, "Refusing connection from " + a.address + ": " + std::to_string(accepted_) + " open (" +
                      std::to_string(from_address) + " from that address)", 0);
            continue;
        }
        accepted_++;
        per_address_[a.key]++;
        const auto c = std::make_shared<Connection>(next_id(), options_);
        const int64_t now = now_nanos();
        c->socket = std::move(a.socket);
        c->key = a.key;
        c->address = std::move(a.address);
        c->accepted = true;
        c->admitted = false;
        c->admit_by = now + options_.admission_millis * kMilli;
        c->last_read = now;
        connections_.emplace(c->id, c);
        post(c->id, MNT_CONNECTED, 0, {}, 0);
    }
}

void Host::read(const ConnectionRef& c) {
    thread_local std::vector<uint8_t> chunk(kChunk);
    for (int i = 0; i < kReadsAtOnce; i++) {
        size_t got = 0;
        std::string why;
        const Io io = c->socket.read(chunk, &got, &why);
        if (io == Io::WouldBlock) return;
        const std::lock_guard lock(mutex_);
        if (c->closed) return;
        if (io != Io::Done) {
            end(*c, because(why));
            c->ready = 0;
            return;
        }
        stats_.bytes_in += static_cast<int64_t>(got);
        c->last_read = now_nanos();
        c->in.insert(c->in.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
        if (!take_frames(*c) || got < chunk.size()) return;
    }
}

// The whole frames that came in. False when this connection is not to be read for now.
bool Host::take_frames(Connection& c) {
    size_t at = 0;
    bool more = true;
    while (more && c.in.size() - at >= 4) {
        const uint8_t* p = c.in.data() + at;
        const uint32_t length = static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
        if (length > INT32_MAX || (options_.max_frame > 0 && static_cast<int64_t>(length) + 4 > options_.max_frame)) {
            end(c, "A frame of " + std::to_string(length) + " bytes is too long");
            more = false;
            break;
        }
        if (c.in.size() - at - 4 < length) break;
        more = take_packet(c, {p + 4, length});
        at += 4 + size_t{length};
    }
    if (c.closed || c.too_fast) {
        c.in = {};
        return false;
    }
    if (at > 0) c.in.erase(c.in.begin(), c.in.begin() + static_cast<std::ptrdiff_t>(at));
    return more;
}

bool Host::take_packet(Connection& c, std::span<const uint8_t> payload) {
    stats_.packets_in++;
    if (c.accepted) {
        const int64_t now = now_nanos();
        const bool too_many = options_.packets_per_second > 0 && !c.packets.take(1, now);
        if (too_many || (options_.bytes_per_second > 0 && !c.bytes.take(static_cast<double>(payload.size()), now))) {
            c.too_fast = true;
            post_text(c.id, MNT_NOTE, "Kicking " + c.address + ": sending too fast", 0);
            if (kick_.frame && !c.closing) {
                enqueue(c, kick_, false);
                c.closing = true;
                c.close_at = now + 2000 * kMilli;
            } else if (!c.closing) {
                end(c, "Sending too fast");
            }
            return false;
        }
    }
    int32_t packet = 0;
    const size_t number = read_varint(payload.data(), payload.size(), &packet);
    if (number == 0) {
        end(c, "A frame without a packet");
        return false;
    }
    if (!c.admitted) {
        if (options_.admission_packet >= 0 && packet != options_.admission_packet) return true;  // a stranger's: dropped
        c.admitted = true;
    }
    post(c.id, MNT_PACKET, packet, payload.subspan(number), 0);
    if (++c.queued >= options_.pause_depth && options_.pause_depth > 0) c.paused = true;
    return !c.paused;
}

// Only this thread takes packets off the queue, so their places stay while the lock is not held.
void Host::write_blobs(Connection& c) {
    for (size_t i = 0;; i++) {
        Outgoing raw;
        {
            const std::lock_guard lock(mutex_);
            const size_t end = std::min(c.ready, kPieces);
            while (i < end && c.out[i].blob == 0) i++;
            if (i >= end) return;
            raw = c.out[i];
        }
        Outgoing done = with_blob(raw);
        const std::lock_guard lock(mutex_);
        c.pending += static_cast<int64_t>(done.weight()) - static_cast<int64_t>(raw.weight());
        c.out[i] = std::move(done);
    }
}

void Host::write(const ConnectionRef& c) {
    for (;;) {
        write_blobs(*c);
        std::array<Piece, kPieces> pieces;
        std::array<Bytes, kPieces> held;  // the pieces stay while the lock is not held
        size_t count = 0;
        {
            const std::lock_guard lock(mutex_);
            for (; count < std::min(c->ready, pieces.size()); count++) {
                if (c->out[count].blob > 0) break;  // it came in a moment ago
                held[count] = c->out[count].frame;
                const size_t from = count == 0 ? c->offset : 0;
                pieces[count] = {held[count]->data() + from, held[count]->size() - from};
            }
        }
        if (count == 0) return;
        size_t sent = 0;
        std::string why;
        const Io io = c->socket.write(std::span(pieces).first(count), &sent, &why);
        const std::lock_guard lock(mutex_);
        if (io == Io::WouldBlock) {
            c->blocked = true;
            return;
        }
        if (io != Io::Done) {
            end(*c, because(why));
            c->ready = 0;
            return;
        }
        stats_.writes++;
        stats_.bytes_out += static_cast<int64_t>(sent);
        while (sent > 0) {
            const size_t left = c->out.front().frame->size() - c->offset;
            if (sent < left) {
                c->offset += sent;
                break;
            }
            sent -= left;
            c->offset = 0;
            c->pending -= static_cast<int64_t>(c->out.front().weight());
            c->out.pop_front();
            c->ready--;
            stats_.packets_out++;
        }
        mark_writable(*c);
    }
}

void Host::remove_closed() {
    const std::lock_guard lock(mutex_);
    for (auto at = connections_.begin(); at != connections_.end();) {
        const ConnectionRef c = at->second;
        if (c->local) {
            ++at;
            continue;
        }
        if (c->closing && c->out.empty()) end(*c, "Closed");
        if (!c->closed) {
            ++at;
            continue;
        }
        if (c->accepted) {
            accepted_--;
            const auto from = per_address_.find(c->key);
            if (from != per_address_.end() && --from->second <= 0) per_address_.erase(from);
        }
        c->socket.close();
        at = connections_.erase(at);
    }
}

}  // namespace mason::net
