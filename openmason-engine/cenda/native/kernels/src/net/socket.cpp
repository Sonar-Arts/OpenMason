#include "socket.hpp"

#include "mason/net.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace mason::net {
namespace {

#ifdef _WIN32
using Length = int;
constexpr int kRefused = WSAECONNREFUSED, kTimedOut = WSAETIMEDOUT, kUnreachable = WSAEHOSTUNREACH,
              kNetUnreachable = WSAENETUNREACH, kInUse = WSAEADDRINUSE, kReset = WSAECONNRESET;
int last_error() { return WSAGetLastError(); }
bool would_block(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
bool interrupted(int e) { return e == WSAEINTR; }
SOCKET raw(Handle h) { return static_cast<SOCKET>(h); }
void start() {
    static const int started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    (void)started;
}
#else
using Length = socklen_t;
constexpr int kRefused = ECONNREFUSED, kTimedOut = ETIMEDOUT, kUnreachable = EHOSTUNREACH, kNetUnreachable = ENETUNREACH,
              kInUse = EADDRINUSE, kReset = ECONNRESET;
int last_error() { return errno; }
bool would_block(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINPROGRESS; }
bool interrupted(int e) { return e == EINTR; }
int raw(Handle h) { return h; }
void start() {}
#endif

std::string text_of(int error) {
    switch (error) {
        case kRefused: return "Connection refused";
        case kTimedOut: return "Connection timed out";
        case kUnreachable: return "No route to host";
        case kNetUnreachable: return "Network is unreachable";
        case kInUse: return "Address already in use";
        case kReset: return "Connection reset";
        default: return "Network error " + std::to_string(error);
    }
}

template <typename T>
bool option(Handle h, int level, int name, T value) {
    return setsockopt(raw(h), level, name, reinterpret_cast<const char*>(&value), static_cast<Length>(sizeof value)) == 0;
}

bool make_non_blocking(Handle h) {
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(raw(h), static_cast<long>(FIONBIO), &on) == 0;
#else
    const int flags = fcntl(h, F_GETFL, 0);
    return flags >= 0 && fcntl(h, F_SETFL, flags | O_NONBLOCK) == 0 && fcntl(h, F_SETFD, FD_CLOEXEC) == 0;
#endif
}

Socket open_socket(int family, int type) {
    start();
    Socket s(static_cast<Handle>(::socket(family, type, 0)));
    if (s.valid() && !make_non_blocking(s.handle())) s.close();
    return s;
}

// Small packets go out at once, and a dead peer is noticed some day.
void prepare(Handle h) {
    option(h, IPPROTO_TCP, TCP_NODELAY, 1);
    option(h, SOL_SOCKET, SO_KEEPALIVE, 1);
#ifdef SO_NOSIGPIPE
    option(h, SOL_SOCKET, SO_NOSIGPIPE, 1);
#endif
}

struct Found {
    addrinfo* list = nullptr;
    Found() = default;
    Found(const Found&) = delete;
    Found& operator=(const Found&) = delete;
    ~Found() {
        if (list) freeaddrinfo(list);
    }
};

bool look_up(const std::string& name, int32_t port, Found& found) {
    start();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    const std::string service = std::to_string(port);
    return getaddrinfo(name.c_str(), service.c_str(), &hints, &found.list) == 0 && found.list;
}

int32_t port_of(const sockaddr_storage& a) {
    if (a.ss_family == AF_INET6) return ntohs(reinterpret_cast<const sockaddr_in6*>(&a)->sin6_port);
    return ntohs(reinterpret_cast<const sockaddr_in*>(&a)->sin_port);
}

void describe(const sockaddr_storage& a, Accepted* out) {
    char text[INET6_ADDRSTRLEN] = "?";
    AddressKey key{};
    if (a.ss_family == AF_INET6) {
        std::memcpy(key.data(), &reinterpret_cast<const sockaddr_in6*>(&a)->sin6_addr, 16);
    } else {
        key[10] = key[11] = 0xFF;
        std::memcpy(key.data() + 12, &reinterpret_cast<const sockaddr_in*>(&a)->sin_addr, 4);
    }
    const bool v4 = std::all_of(key.begin(), key.begin() + 10, [](uint8_t b) { return b == 0; }) && key[10] == 0xFF && key[11] == 0xFF;
    if (v4) {
        inet_ntop(AF_INET, key.data() + 12, text, sizeof text);
    } else {
        inet_ntop(AF_INET6, key.data(), text, sizeof text);
    }
    out->key = key;
    out->address = (v4 ? text : "[" + std::string(text) + "]") + ":" + std::to_string(port_of(a));
}

int64_t now_millis() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// 0, or the error that ended it.
int connect_one(Socket& s, const addrinfo& to, int64_t deadline) {
    if (::connect(raw(s.handle()), to.ai_addr, static_cast<Length>(to.ai_addrlen)) == 0) return 0;
    const int error = last_error();
    if (!would_block(error) && !interrupted(error)) return error;
    for (;;) {
        const int64_t left = deadline - now_millis();
        if (left <= 0) return kTimedOut;
        Watch watch{s.handle(), false, true, false, false};
        wait_for({&watch, 1}, left);
        if (!watch.ready_write && !watch.ready_read) continue;
        int result = 0;
        Length size = sizeof result;
        if (getsockopt(raw(s.handle()), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&result), &size) != 0) return last_error();
        return result;
    }
}

}  // namespace

void Socket::close() {
    if (handle_ == kNoHandle) return;
#ifdef _WIN32
    closesocket(raw(handle_));
#else
    ::close(handle_);
#endif
    handle_ = kNoHandle;
}

Io Socket::read(std::span<uint8_t> into, size_t* got, std::string* why) {
    for (;;) {
#ifdef _WIN32
        const auto n = ::recv(raw(handle_), reinterpret_cast<char*>(into.data()), static_cast<int>(into.size()), 0);
#else
        const auto n = ::recv(handle_, into.data(), into.size(), 0);
#endif
        if (n > 0) {
            *got = static_cast<size_t>(n);
            return Io::Done;
        }
        if (n == 0) return Io::Closed;
        const int error = last_error();
        if (interrupted(error)) continue;
        if (would_block(error)) return Io::WouldBlock;
        *why = text_of(error);
        return Io::Failed;
    }
}

Io Socket::write(std::span<const Piece> pieces, size_t* sent, std::string* why) {
    constexpr size_t kMost = 64;
    const size_t count = std::min(pieces.size(), kMost);
    for (;;) {
#ifdef _WIN32
        WSABUF buffers[kMost];
        for (size_t i = 0; i < count; i++) {
            buffers[i].buf = const_cast<char*>(reinterpret_cast<const char*>(pieces[i].data));
            buffers[i].len = static_cast<ULONG>(pieces[i].size);
        }
        DWORD n = 0;
        const bool ok = WSASend(raw(handle_), buffers, static_cast<DWORD>(count), &n, 0, nullptr, nullptr) == 0;
#else
        iovec buffers[kMost];
        for (size_t i = 0; i < count; i++) buffers[i] = {const_cast<uint8_t*>(pieces[i].data), pieces[i].size};
        msghdr message{};
        message.msg_iov = buffers;
        message.msg_iovlen = static_cast<decltype(message.msg_iovlen)>(count);
#ifdef MSG_NOSIGNAL
        const ssize_t n = ::sendmsg(handle_, &message, MSG_NOSIGNAL);
#else
        const ssize_t n = ::sendmsg(handle_, &message, 0);
#endif
        const bool ok = n >= 0;
#endif
        if (ok) {
            *sent = static_cast<size_t>(n);
            return Io::Done;
        }
        const int error = last_error();
        if (interrupted(error)) continue;
        if (would_block(error)) return Io::WouldBlock;
        *why = text_of(error);
        return Io::Failed;
    }
}

Socket listen_on(const std::string& address, int32_t* port, Failure* failure) {
    const auto attempt = [&](const sockaddr* at, Length size, int family) -> Socket {
        Socket s = open_socket(family, SOCK_STREAM);
        if (!s.valid()) {
            *failure = {MNT_ERR_NETWORK, text_of(last_error())};
            return {};
        }
#ifndef _WIN32
        option(s.handle(), SOL_SOCKET, SO_REUSEADDR, 1);  // there it would let two servers share a port
#endif
        if (family == AF_INET6) option(s.handle(), IPPROTO_IPV6, IPV6_V6ONLY, 0);
        sockaddr_storage bound{};
        Length length = sizeof bound;
        if (::bind(raw(s.handle()), at, size) != 0 || ::listen(raw(s.handle()), 128) != 0 ||
            getsockname(raw(s.handle()), reinterpret_cast<sockaddr*>(&bound), &length) != 0) {
            *failure = {MNT_ERR_NETWORK, text_of(last_error()) + ": port " + std::to_string(*port)};
            return {};
        }
        *port = port_of(bound);
        return s;
    };
    if (address.empty()) {
        sockaddr_in6 every6{};
        every6.sin6_family = AF_INET6;
        every6.sin6_port = htons(static_cast<uint16_t>(*port));
        Socket s = attempt(reinterpret_cast<const sockaddr*>(&every6), sizeof every6, AF_INET6);
        if (s.valid()) return s;
        sockaddr_in every4{};  // a machine without IPv6
        every4.sin_family = AF_INET;
        every4.sin_port = every6.sin6_port;
        return attempt(reinterpret_cast<const sockaddr*>(&every4), sizeof every4, AF_INET);
    }
    Found found;
    if (!look_up(address, *port, found)) {
        *failure = {MNT_ERR_NETWORK, "Unknown host: " + address};
        return {};
    }
    return attempt(found.list->ai_addr, static_cast<Length>(found.list->ai_addrlen), found.list->ai_family);
}

Io accept_from(Socket& listener, Accepted* out) {
    sockaddr_storage from{};
    Length size = sizeof from;
    Socket s(static_cast<Handle>(::accept(raw(listener.handle()), reinterpret_cast<sockaddr*>(&from), &size)));
    if (!s.valid()) {
        const int error = last_error();
        if (would_block(error)) return Io::WouldBlock;
        return interrupted(error) || error == kReset ? Io::Closed : Io::Failed;
    }
    if (!make_non_blocking(s.handle())) return Io::Closed;
    prepare(s.handle());
    describe(from, out);
    out->socket = std::move(s);
    return Io::Done;
}

Socket connect_to(const std::string& name, int32_t port, int64_t timeout_millis, Failure* failure) {
    const int64_t deadline = now_millis() + timeout_millis;
    Found found;
    if (!look_up(name, port, found)) {
        *failure = {MNT_ERR_NETWORK, "Unknown host: " + name};
        return {};
    }
    int error = kUnreachable;
    for (const bool v4 : {true, false}) {
        for (const addrinfo* at = found.list; at; at = at->ai_next) {
            if ((at->ai_family == AF_INET) != v4 || (at->ai_family != AF_INET && at->ai_family != AF_INET6)) continue;
            Socket s = open_socket(at->ai_family, SOCK_STREAM);
            if (!s.valid()) {
                error = last_error();
                continue;
            }
            error = connect_one(s, *at, deadline);
            if (error == 0) {
                prepare(s.handle());
                return s;
            }
        }
    }
    *failure = {error == kTimedOut ? MNT_ERR_TIMEOUT : MNT_ERR_NETWORK, text_of(error) + ": " + name + ":" + std::to_string(port)};
    return {};
}

void wait_for(std::span<Watch> watches, int64_t timeout_millis) {
    std::vector<pollfd> polled;
    polled.reserve(watches.size());
    for (Watch& w : watches) {
        w.ready_read = w.ready_write = false;
        // A socket nobody asks about is left out: its hang-up would end every wait at once.
        if (!w.read && !w.write) continue;
        pollfd p{};
        p.fd = raw(w.handle);
        p.events = static_cast<short>((w.read ? POLLIN : 0) | (w.write ? POLLOUT : 0));
        polled.push_back(p);
    }
    const int timeout = timeout_millis < 0 ? -1 : static_cast<int>(std::min<int64_t>(timeout_millis, 60'000));
#ifdef _WIN32
    const int ready = WSAPoll(polled.data(), static_cast<ULONG>(polled.size()), timeout);
#else
    const int ready = ::poll(polled.data(), static_cast<nfds_t>(polled.size()), timeout);
#endif
    if (ready <= 0) return;
    size_t i = 0;
    for (Watch& w : watches) {
        if (!w.read && !w.write) continue;
        const int events = polled[i++].revents;
        const bool broken = (events & (POLLERR | POLLHUP | POLLNVAL)) != 0;
        w.ready_read = broken || (events & POLLIN) != 0;
        w.ready_write = broken || (events & POLLOUT) != 0;
    }
}

Wake::Wake() {
    // A UDP socket that sends to itself: the same on every system, and a full one still wakes.
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Length size = sizeof here;
    Socket in = open_socket(AF_INET, SOCK_DGRAM), out = open_socket(AF_INET, SOCK_DGRAM);
    if (!in.valid() || !out.valid() || ::bind(raw(in.handle()), reinterpret_cast<const sockaddr*>(&here), size) != 0 ||
        getsockname(raw(in.handle()), reinterpret_cast<sockaddr*>(&here), &size) != 0 ||
        ::connect(raw(out.handle()), reinterpret_cast<const sockaddr*>(&here), size) != 0) {
        return;
    }
    receiver_ = std::move(in);
    sender_ = std::move(out);
}

void Wake::ring() {
    const uint8_t one = 1;
    const Piece piece{&one, 1};
    size_t sent = 0;
    std::string why;
    sender_.write({&piece, 1}, &sent, &why);
}

void Wake::drain() {
    uint8_t bytes[16];
    size_t got = 0;
    std::string why;
    while (receiver_.read(bytes, &got, &why) == Io::Done) {
    }
}

}  // namespace mason::net
