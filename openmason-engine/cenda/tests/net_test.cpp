// Networking (mnt_*, OpenMason #221): what the Java tests of the Netty version checked, over real sockets, and hostile bytes.

#include "mason/net.h"
#include "net/socket.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace mason::net;
using Data = std::vector<uint8_t>;

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

constexpr int32_t kHello = 1, kBlob = 2, kKick = 9;

mnt_options limits() {
    mnt_options o{};
    o.max_connections = 64;
    o.max_per_address = 8;
    o.admission_packet = kHello;
    o.max_frame = 64 * 1024;
    o.admission_millis = 5000;
    o.idle_millis = 60'000;
    o.max_outbound = 1 << 20;
    o.packets_per_second = 600;
    o.packet_burst = 2400;
    o.bytes_per_second = 1 << 20;
    o.byte_burst = 4 << 20;
    o.pause_depth = 1024;
    o.resume_depth = 256;
    return o;
}

mnt_options client_options() {
    mnt_options o{};
    o.admission_packet = -1;
    o.max_frame = 8 << 20;
    o.pause_depth = 8192;
    o.resume_depth = 2048;
    return o;
}

struct Event {
    int64_t connection;
    int32_t kind, packet, flags;
    Data body;
    std::string text() const { return {body.begin(), body.end()}; }
};

struct End {
    int64_t host;
    explicit End(const mnt_options& o) : host(mnt_open(&o)) {}
    End(const End&) = delete;
    End& operator=(const End&) = delete;
    ~End() { mnt_close(host); }

    std::vector<Event> take(int32_t most = 1 << 20) {
        std::vector<Event> all;
        mnt_batch b;
        mnt_receive(host, most, &b);
        for (int32_t i = 0; i < b.count; i++) {
            const mnt_event& e = b.events[i];
            all.push_back({e.connection, e.kind, e.packet, e.flags, Data(b.bytes + e.offset, b.bytes + e.offset + e.length)});
        }
        mnt_release(host);
        return all;
    }
    // Everything that comes until `enough` of it is there.
    std::vector<Event> until(const std::function<bool(const std::vector<Event>&)>& enough, int millis = 5000) {
        std::vector<Event> all;
        for (int i = 0; i < millis && !enough(all); i++) {
            for (Event& e : take()) all.push_back(std::move(e));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(enough(all));
        return all;
    }
    std::vector<Event> until_kind(int32_t kind, size_t count = 1, int millis = 5000) {
        return until([&](const std::vector<Event>& all) { return count_of(all, kind) >= count; }, millis);
    }
    static size_t count_of(const std::vector<Event>& all, int32_t kind) {
        size_t n = 0;
        for (const Event& e : all) n += e.kind == kind;
        return n;
    }
    int32_t send(int64_t c, int32_t packet, const Data& body, int32_t flags = 0) const {
        return mnt_send(host, &c, 1, packet, body.data(), static_cast<int32_t>(body.size()), flags);
    }
};

// A peer that says what it likes.
struct Raw {
    Socket socket;
    explicit Raw(int32_t port) {
        Failure f;
        socket = connect_to("127.0.0.1", port, 3000, &f);
        CHECK(socket.valid());
    }
    bool write(const Data& bytes) {
        size_t at = 0;
        for (int i = 0; at < bytes.size() && i < 2000; i++) {
            const Piece p{bytes.data() + at, bytes.size() - at};
            size_t sent = 0;
            std::string why;
            const Io io = socket.write({&p, 1}, &sent, &why);
            if (io == Io::Done) {
                at += sent;
            } else if (io == Io::WouldBlock) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } else {
                return false;
            }
        }
        return at == bytes.size();
    }
    Data got;
    bool closed_within(int millis) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(millis);
        while (std::chrono::steady_clock::now() < end) {
            uint8_t buffer[4096];
            size_t n = 0;
            std::string why;
            const Io io = socket.read(buffer, &n, &why);
            if (io == Io::Done) {
                got.insert(got.end(), buffer, buffer + n);
            } else if (io == Io::WouldBlock) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } else {
                return true;
            }
        }
        return false;
    }
};

Data frame(int32_t id, const Data& body, size_t trailing = 0) {
    const auto n = static_cast<uint32_t>(1 + body.size() + trailing);
    Data out{static_cast<uint8_t>(n >> 24), static_cast<uint8_t>(n >> 16), static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n), static_cast<uint8_t>(id)};
    out.insert(out.end(), body.begin(), body.end());
    out.insert(out.end(), trailing, 0);
    return out;
}

int32_t listen(const End& s) {
    const int32_t port = mnt_listen_tcp(s.host, nullptr, 0);
    CHECK(port > 0);
    return port;
}

void test_loopback() {
    End server(limits()), client(client_options());
    CHECK(mnt_connect_local(client.host, "game", 5) == MNT_ERR_NETWORK && std::strstr(mnt_last_error(), "Nobody listens as game"));
    CHECK(mnt_listen_local(server.host, "game") == MNT_OK && mnt_listen_local(client.host, "game") == MNT_ERR_ARG);
    const int64_t c = mnt_connect_local(client.host, "game", 5);
    CHECK(c > 0 && mnt_state(client.host, c) == (MNT_OPEN | MNT_WRITABLE | MNT_LOCAL));
    for (uint8_t i = 0; i < 3; i++) CHECK(client.send(c, 300 + i, {i, 7}) == 1);
    const auto got = server.take();  // at once: no thread in between
    CHECK(got.size() == 4 && got[0].kind == MNT_CONNECTED && got[0].packet == 5 && (got[0].flags & MNT_LOCAL));
    for (uint8_t i = 0; got.size() == 4 && i < 3; i++) CHECK(got[1u + i].packet == 300 + i && got[1u + i].body == Data({i, 7}));
    const int64_t s = got[0].connection;

    mnt_batch_begin(server.host);  // a tick arrives in one piece
    CHECK(server.send(s, 1, {1}) == 1 && server.send(s, 2, {}) == 1);
    CHECK(client.take().size() == 1);  // its MNT_CONNECTED
    std::thread([&] { mnt_batch_end(server.host); }).join();
    CHECK(client.take().empty());  // that was not the thread which began
    mnt_batch_flush(server.host);
    CHECK(client.take().size() == 2);
    CHECK(server.send(s, 3, {}) == 1 && client.take().empty());
    mnt_batch_end(server.host);
    CHECK(client.take().size() == 1 && server.send(s, 4, {}) == 1 && client.take().size() == 1);

    CHECK(client.send(c, 8, {1}) == 1);
    mnt_disconnect(client.host, c, "bye");
    CHECK(mnt_state(client.host, c) == 0 && mnt_state(server.host, s) == 0 && client.send(c, 8, {}) == 0 && server.send(s, 8, {}) == 0);
    const auto last = server.take(), mine = client.take();
    CHECK(last.size() == 2 && last[0].packet == 8 && last[1].kind == MNT_DISCONNECTED);
    CHECK(mine.size() == 1 && mine[0].kind == MNT_DISCONNECTED && mine[0].text() == "bye");

    const int64_t again = mnt_connect_local(client.host, "game", 6);
    const int64_t far_end = server.take().at(0).connection;
    CHECK(server.send(far_end, kKick, {4}, MNT_LAST) == 1 && mnt_state(client.host, again) == 0);
    const auto kicked = client.take();
    CHECK(kicked.size() == 3 && kicked[1].packet == kKick && kicked[2].kind == MNT_DISCONNECTED);
}

void test_tcp() {
    End server(limits()), client(client_options());
    const int32_t port = listen(server);
    const int64_t c = mnt_connect_tcp(client.host, "localhost", port, 3000);
    CHECK(c > 0 && mnt_state(client.host, c) == (MNT_OPEN | MNT_WRITABLE));
    client.send(c, kHello, {});
    Data large(60'000);
    for (size_t i = 0; i < large.size(); i++) large[i] = static_cast<uint8_t>(i * 7);
    client.send(c, 1'000'000, large);
    client.send(c, -5, {3});
    const auto got = server.until_kind(MNT_PACKET, 3);
    CHECK(got.size() == 4 && got[2].packet == 1'000'000 && got[2].body == large && got[3].packet == -5 && got[3].body == Data{3});

    // A tick is one write.
    const int64_t s = got.at(0).connection;
    mnt_stats before, after;
    mnt_get_stats(server.host, &before);
    mnt_batch_begin(server.host);
    for (uint8_t i = 0; i < 50; i++) server.send(s, 3, {i});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    mnt_get_stats(server.host, &after);
    CHECK(after.packets_out == before.packets_out);
    mnt_batch_end(server.host);
    const auto fifty = client.until_kind(MNT_PACKET, 50);
    for (size_t i = 0; i < 50; i++) CHECK(fifty.at(i + 1).body == Data{static_cast<uint8_t>(i)});
    mnt_get_stats(server.host, &after);
    CHECK(after.writes == before.writes + 1 && after.packets_out == before.packets_out + 50 && after.bytes_out == before.bytes_out + 50 * 6);

    // Another thread's packets do not wait for the batch.
    mnt_batch_begin(server.host);
    std::thread([&] { server.send(s, 4, {}); }).join();
    client.until_kind(MNT_PACKET);
    mnt_batch_end(server.host);

    // A blob is written on the way.
    Data body{9, 8};
    body.insert(body.end(), large.begin(), large.end());
    mnt_get_stats(server.host, &before);
    CHECK(mnt_send_blob(server.host, &s, 1, 7, body.data(), static_cast<int32_t>(body.size()), 2, mnt_blob_methods(), 0) == 1);
    CHECK(mnt_send_blob(server.host, &s, 1, 8, body.data(), 2, 2, mnt_blob_methods(), 0) == 1);  // of nothing
    CHECK(mnt_send_blob(server.host, &s, 1, 8, body.data(), 2, 3, 0, 0) == 0);
    const auto blobs = client.until_kind(MNT_PACKET, 2);
    const Data& blob = blobs.at(0).body;
    int64_t length = 0, raw = 0;
    Data out(large.size());
    CHECK(blob.at(0) == 9 && blob.at(1) == 8 && blob.at(2) == 1);
    CHECK(mnt_blob_measure(blob.data() + 2, static_cast<int64_t>(blob.size()) - 2, 1 << 20, &length, &raw) == MNT_OK);
    CHECK(length + 2 == static_cast<int64_t>(blob.size()) && raw == 60'000 && length < 5000);
    CHECK(mnt_blob_read(blob.data() + 2, length, out.data(), raw) == MNT_OK && out == large);
    CHECK(blobs.at(1).body == Data({9, 8, 0, 0}));

    // The last packet arrives before the end.
    server.send(s, kKick, {1, 2}, MNT_LAST);
    const auto end = client.until_kind(MNT_DISCONNECTED);
    CHECK(end.size() == 2 && end[0].packet == kKick && mnt_state(client.host, c) == 0);
    server.until_kind(MNT_DISCONNECTED);

    CHECK(mnt_connect_tcp(client.host, "no.such.host.invalid", port, 1000) == MNT_ERR_NETWORK && std::strstr(mnt_last_error(), "Unknown host"));
    int32_t free_port = 0;
    {
        Failure f;
        const Socket probe = listen_on("127.0.0.1", &free_port, &f);
    }
    CHECK(mnt_connect_tcp(client.host, "127.0.0.1", free_port, 1000) < 0 && std::strstr(mnt_last_error(), "refused"));
    CHECK(mnt_listen_tcp(client.host, "127.0.0.1", port) == MNT_ERR_NETWORK && std::strstr(mnt_last_error(), "in use"));
}

void test_admission() {
    mnt_options o = limits();
    o.admission_millis = 200;
    End server(o);
    const int32_t port = listen(server);
    Raw silent(port), polite(port);
    Data bytes = frame(kBlob, {3, 1, 2, 3});  // a stranger's traffic
    const Data hello = frame(kHello, {0, 0, 0, 7});
    bytes.insert(bytes.end(), hello.begin(), hello.end());
    polite.write(bytes);
    const auto got = server.until_kind(MNT_PACKET);
    CHECK(End::count_of(got, MNT_PACKET) == 1 && got.back().packet == kHello && got.back().body == Data({0, 0, 0, 7}));
    CHECK(silent.closed_within(3000));
    CHECK(!polite.closed_within(300));
}

void test_connection_limits() {
    mnt_options o = limits();
    o.max_per_address = 2;
    End server(o);
    const int32_t port = listen(server);
    Raw a(port), b(port);
    a.write(frame(kHello, {}));
    b.write(frame(kHello, {}));
    server.until_kind(MNT_PACKET, 2);
    Raw c(port);
    CHECK(c.closed_within(3000));
    CHECK(server.until_kind(MNT_NOTE).back().text().find("2 open (2 from that address)") != std::string::npos);
    CHECK(!a.closed_within(50) && !b.closed_within(50));
    a.socket.close();
    server.until_kind(MNT_DISCONNECTED);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Raw d(port);
    d.write(frame(kHello, {}));
    server.until_kind(MNT_PACKET);
    CHECK(!d.closed_within(50));
}

void test_flood() {
    mnt_options o = limits();
    o.packets_per_second = 20;
    o.packet_burst = 50;
    End server(o);
    const Data why{'n', 'o'};
    mnt_set_kick(server.host, kKick, why.data(), 2);
    Raw s(listen(server));
    Data burst;
    for (int i = 0; i < 50; i++) {
        const Data f = frame(kHello, {});
        burst.insert(burst.end(), f.begin(), f.end());
    }
    s.write(burst);
    CHECK(End::count_of(server.until_kind(MNT_PACKET, 50), MNT_NOTE) == 0);
    burst.resize(5 * 10);
    s.write(burst);
    CHECK(s.closed_within(3000) && s.got == frame(kKick, why));
    const auto rest = server.until_kind(MNT_DISCONNECTED);
    CHECK(End::count_of(rest, MNT_PACKET) <= 2 && End::count_of(rest, MNT_NOTE) == 1);
}

void test_bad_frames() {
    End server(limits());
    const int32_t port = listen(server);
    const auto closes = [&](const Data& bytes, const char* what) {
        Raw s(port);
        s.write(frame(kHello, {9}));
        s.write(bytes);
        const bool closed = s.closed_within(3000);
        const auto got = server.until_kind(MNT_DISCONNECTED);
        if (!closed || End::count_of(got, MNT_PACKET) != 1) std::fprintf(stderr, "bad frame: %s\n", what);
        CHECK(closed && End::count_of(got, MNT_PACKET) == 1);
    };
    closes({0, 0, 0, 0}, "empty");
    closes({0, 1, 0, 0}, "64 KiB with its length is over");
    closes({0x7F, 0xFF, 0xFF, 0xFF, 1, 2}, "gigabytes");
    closes({0xFF, 0xFF, 0xFF, 0xFF, 1, 2}, "negative");
    closes({0, 0, 0, 2, 0x80, 0x80}, "the number is cut off");
    closes({0, 0, 0, 6, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 1}, "the number is too long");

    Raw most(port);  // the largest there is
    Data f = frame(kHello, Data(64 * 1024 - 5));
    most.write(f);
    CHECK(server.until_kind(MNT_PACKET).back().body.size() == 64 * 1024 - 5);

    Raw slow(port);  // a byte at a time
    for (const uint8_t b : frame(kHello, {1, 2, 3})) {
        slow.write({b});
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(server.until_kind(MNT_PACKET).back().body == Data({1, 2, 3}));
}

void test_idle() {
    mnt_options o = limits();
    o.idle_millis = 200;
    End server(o);
    Raw s(listen(server));
    s.write(frame(kHello, {}));
    CHECK(!s.closed_within(100) && s.closed_within(3000));
    CHECK(server.until_kind(MNT_DISCONNECTED).back().text().find("too long") != std::string::npos);
}

void test_peer_that_never_reads() {
    mnt_options o = limits();
    o.max_outbound = 512 * 1024;
    End server(o);
    Raw s(listen(server));
    s.write(frame(kHello, {}));
    const int64_t c = server.until_kind(MNT_PACKET).back().connection;
    const Data body(64 * 1024);
    int64_t sent = 0;
    bool skipped = false;
    for (int i = 0; i < 5000 && mnt_state(server.host, c) != 0; i++) {
        if ((mnt_state(server.host, c) & MNT_WRITABLE) == 0) skipped |= server.send(c, kBlob, {1}, MNT_DROPPABLE) == 0;
        sent += server.send(c, kBlob, body);
        if (i % 16 == 15) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(mnt_state(server.host, c) == 0 && skipped && sent < 4096);
    server.until_kind(MNT_DISCONNECTED);
}

void test_pause() {
    mnt_options o = limits();
    o.pause_depth = 8;
    o.resume_depth = 2;
    End server(o);
    const int32_t port = listen(server);
    Raw flood(port), quiet(port);
    Data burst;
    for (uint8_t i = 0; i < 20; i++) {
        const Data f = frame(kHello, {i});
        burst.insert(burst.end(), f.begin(), f.end());
    }
    flood.write(burst);
    for (int i = 0; i < 2000 && mnt_waiting(server.host) < 10; i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(mnt_waiting(server.host) == 2 + 8);  // the connections, and no more than the pause allows
    quiet.write(frame(kHello, {99}));          // one connection's backlog does not stop another
    for (int i = 0; i < 2000 && mnt_waiting(server.host) < 11; i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(mnt_waiting(server.host) == 11);
    std::vector<uint8_t> seen;
    flood.socket.close();  // what it sent still counts
    const auto all = server.until_kind(MNT_DISCONNECTED);
    for (const Event& e : all) {
        if (e.kind == MNT_PACKET && e.body.at(0) != 99) seen.push_back(e.body[0]);
    }
    CHECK(seen.size() == 20);
    for (size_t i = 0; i < seen.size(); i++) CHECK(seen[i] == i);
}

void test_receive_in_parts() {
    End server(limits()), client(client_options());
    mnt_listen_local(server.host, "parts");
    const int64_t c = mnt_connect_local(client.host, "parts", 0);
    for (uint8_t i = 0; i < 5; i++) client.send(c, i, {i});
    mnt_batch b;
    CHECK(mnt_waiting(server.host) == 6 && mnt_receive(server.host, 3, &b) == 3 && b.waiting == 3 && b.events[2].packet == 1);
    client.send(c, 5, {5});  // while the first is being read
    CHECK(b.bytes[b.events[2].offset] == 1 && b.events[2].age_nanos >= 0);
    mnt_release(server.host);
    CHECK(mnt_receive(server.host, 100, &b) == 3 && b.events[0].packet == 2 && b.waiting == 1);

    // The host goes while its batch is being read.
    mnt_close(server.host);
    CHECK(b.bytes[b.events[2].offset] == 4);
    mnt_release(server.host);
    CHECK(mnt_receive(server.host, 100, &b) == 0 && b.count == 0 && mnt_waiting(server.host) == 0);
    CHECK(End::count_of(client.take(), MNT_DISCONNECTED) == 1);
}

void test_close_sends_first() {
    End client(client_options());
    const mnt_options o = limits();
    const int64_t server = mnt_open(&o);
    const int32_t port = mnt_listen_tcp(server, "127.0.0.1", 0);
    const int64_t c = mnt_connect_tcp(client.host, "127.0.0.1", port, 3000);
    client.send(c, kHello, {});
    mnt_batch b;
    int64_t s = 0;
    for (int i = 0; i < 3000 && s == 0; i++) {
        mnt_receive(server, 10, &b);
        for (int32_t k = 0; k < b.count; k++) s = b.events[k].kind == MNT_PACKET ? b.events[k].connection : s;
        mnt_release(server);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const Data body(100'000, 5);
    CHECK(mnt_send(server, &s, 1, kBlob, body.data(), 100'000, 0) == 1);
    mnt_close(server);
    CHECK(mnt_state(server, s) == 0 && mnt_send(server, &s, 1, kBlob, nullptr, 0, 0) == 0);
    const auto got = client.until_kind(MNT_DISCONNECTED);
    CHECK(got.size() == 3 && got[1].body == body);
    const int32_t again = mnt_listen_tcp(client.host, "127.0.0.1", port);  // the port is free
    CHECK(again == port);
}

// Whatever arrives, the server lives, answers others, and does not grow.
void test_hostile_bytes() {
    mnt_options o = limits();
    o.max_connections = o.max_per_address = 0;  // a slow machine still has them all open when the last one comes
    o.admission_packet = -1;
    End server(o);
    const int32_t port = listen(server);
    std::mt19937 twister(221);
    const auto rnd = [&] { return static_cast<uint32_t>(twister()); };
    for (int round = 0; round < 150; round++) {
        Raw s(port);
        Data bytes;
        for (uint32_t frames = rnd() % 6; frames > 0; frames--) {
            Data f = frame(static_cast<int32_t>(rnd() % 128), Data(rnd() % 300, static_cast<uint8_t>(rnd())));
            for (uint32_t hits = rnd() % 4; hits > 0; hits--) f[rnd() % std::min<size_t>(f.size(), rnd() % 2 ? 6 : 400)] = static_cast<uint8_t>(rnd());
            if (rnd() % 5 == 0) f.resize(rnd() % f.size());
            bytes.insert(bytes.end(), f.begin(), f.end());
        }
        for (uint32_t extra = rnd() % 2 ? rnd() % 40 : 0; extra > 0; extra--) bytes.push_back(static_cast<uint8_t>(rnd()));
        for (size_t at = 0; at < bytes.size();) {
            const size_t n = std::min<size_t>(bytes.size() - at, 1 + rnd() % 200);
            if (!s.write(Data(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + n)))) break;
            at += n;
        }
        if (round % 10 == 0) server.take();
    }
    Raw good(port);
    good.write(frame(kHello, {42}));
    // Anywhere among them: the end of an earlier peer may be noticed after it.
    server.until([](const std::vector<Event>& all) { return std::any_of(all.begin(), all.end(), [](const Event& e) { return e.body == Data{42}; }); });
}

// Threads that send, tick, connect and close at once.
void test_threads() {
    End server(limits());
    mnt_listen_local(server.host, "threads");
    mnt_options o = client_options();
    const int32_t port = listen(server);
    std::atomic<bool> stop{false};
    std::atomic<int64_t> received{0};
    std::thread tick([&] {
        while (!stop) {
            mnt_batch_begin(server.host);
            for (const Event& e : server.take()) {
                if (e.kind != MNT_PACKET) continue;
                received++;
                server.send(e.connection, 3, e.body);
                if (e.body.at(0) == 200) mnt_disconnect(server.host, e.connection, "enough");
            }
            mnt_batch_end(server.host);
        }
    });
    std::vector<std::thread> clients;
    for (int t = 0; t < 4; t++) {
        clients.emplace_back([&, t] {
            for (int round = 0; round < 10; round++) {
                const End client(o);
                const int64_t c = t % 2 ? mnt_connect_local(client.host, "threads", t) : mnt_connect_tcp(client.host, "127.0.0.1", port, 3000);
                std::thread second([&] {
                    for (uint8_t i = 0; i < 50; i++) client.send(c, kHello, {i});
                });
                for (uint8_t i = 0; i < 50; i++) client.send(c, kHello, {i});
                second.join();
                client.send(c, kHello, {200});
            }
        });
    }
    for (std::thread& t : clients) t.join();
    for (int i = 0; i < 5000 && received == 0; i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // `tick` may not have had a turn yet
    stop = true;
    tick.join();
    CHECK(received > 0);
}

void test_blobs() {
    std::mt19937 rnd(5);
    for (const int64_t length : {0, 1, 255, 256, 4096, 300'000}) {
        for (const bool dull : {true, false}) {
            Data raw(static_cast<size_t>(length));
            for (size_t i = 0; i < raw.size(); i++) raw[i] = static_cast<uint8_t>(dull ? i / 512 : rnd());
            for (const int32_t methods : {0, mnt_blob_methods()}) {
                Data blob(static_cast<size_t>(mnt_blob_bound(length)));
                const int64_t n = mnt_blob_write(blob.data(), static_cast<int64_t>(blob.size()), raw.data(), length, methods);
                CHECK(n > 0);
                blob.resize(static_cast<size_t>(n));
                CHECK((blob[0] == 1) == (methods != 0 && dull && length >= 256));
                Data longer = blob;
                longer.push_back(1);
                int64_t size = 0, back = 0;
                CHECK(mnt_blob_measure(longer.data(), n + 1, length, &size, &back) == MNT_OK && size == n && back == length);
                CHECK(mnt_blob_measure(blob.data(), n - 1, length, &size, &back) == MNT_ERR_DATA);
                if (length > 0) CHECK(mnt_blob_measure(blob.data(), n, length - 1, &size, &back) == MNT_ERR_DATA);
                Data out(raw.size());
                CHECK(mnt_blob_read(blob.data(), n, out.data(), length) == MNT_OK && out == raw);
            }
        }
    }
    Data bad(64), out(4096);
    for (int i = 0; i < 20'000; i++) {
        for (uint8_t& b : bad) b = static_cast<uint8_t>(rnd());
        bad[0] = static_cast<uint8_t>(rnd() % 3);
        int64_t size = 0, raw = 0;
        if (mnt_blob_measure(bad.data(), 64, 4096, &size, &raw) == MNT_OK) mnt_blob_read(bad.data(), size, out.data(), raw);
    }
}

void test_arguments() {
    mnt_options o = limits();
    o.resume_depth = o.pause_depth;
    CHECK(mnt_open(&o) == MNT_ERR_ARG && mnt_open(nullptr) == MNT_ERR_ARG);
    CHECK(mnt_listen_tcp(12345, nullptr, 0) == MNT_ERR_ARG && mnt_connect_tcp(12345, "x", 1, 1) == MNT_ERR_ARG);
    mnt_close(12345);
    mnt_release(12345);
    End e(limits());
    CHECK(mnt_listen_tcp(e.host, nullptr, 70'000) == MNT_ERR_ARG && mnt_connect_tcp(e.host, "", 1, 1) == MNT_ERR_ARG);
    CHECK(mnt_state(e.host, 99'999) == 0 && e.send(99'999, 1, {}) == 0);
}

}  // namespace

int main() {
    CHECK(mnt_abi_version() == MNT_ABI_VERSION);
    test_arguments();
    test_blobs();
    test_loopback();
    test_receive_in_parts();
    test_tcp();
    test_admission();
    test_connection_limits();
    test_flood();
    test_bad_frames();
    test_idle();
    test_peer_that_never_reads();
    test_pause();
    test_close_sends_first();
    test_hostile_bytes();
    test_threads();
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    return failures ? 1 : 0;
}
