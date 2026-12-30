// The system's TCP sockets behind one face for POSIX and Windows, for mason/net.h. All sockets here are non-blocking.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace mason::net {

#ifdef _WIN32
using Handle = std::uintptr_t;
inline constexpr Handle kNoHandle = ~static_cast<Handle>(0);
#else
using Handle = int;
inline constexpr Handle kNoHandle = -1;
#endif

// An IP address, IPv4 as IPv6 writes it, so that one machine has one key.
using AddressKey = std::array<uint8_t, 16>;

struct Failure {
    int32_t code = 0;  // MNT_ERR_*
    std::string why;
};

// How a transfer ended that did not fail.
enum class Io { Done, WouldBlock, Closed, Failed };

struct Piece {
    const uint8_t* data;
    size_t size;
};

class Socket {
public:
    Socket() = default;
    explicit Socket(Handle handle) : handle_(handle) {}
    Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_, kNoHandle)) {}
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = std::exchange(other.handle_, kNoHandle);
        }
        return *this;
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { close(); }

    void close();
    Handle handle() const { return handle_; }
    bool valid() const { return handle_ != kNoHandle; }

    // What was read; *got bytes with Done. Closed = the peer is done.
    Io read(std::span<uint8_t> into, size_t* got, std::string* why);
    Io write(std::span<const Piece> pieces, size_t* sent, std::string* why);

private:
    Handle handle_ = kNoHandle;
};

struct Accepted {
    Socket socket;
    AddressKey key{};
    std::string address;  // "1.2.3.4:5678"
};

// address "" = every address of the machine, IPv6 and IPv4. *port gets the one it has.
Socket listen_on(const std::string& address, int32_t* port, Failure* failure);
Io accept_from(Socket& listener, Accepted* out);
// Tries the addresses `name` has, IPv4 first, within the time.
Socket connect_to(const std::string& name, int32_t port, int64_t timeout_millis, Failure* failure);

struct Watch {
    Handle handle = kNoHandle;
    bool read = false, write = false;
    bool ready_read = false, ready_write = false;  // out; an error or hang-up sets both
};

// Waits until a watched socket is ready. timeout_millis < 0 = for ever.
void wait_for(std::span<Watch> watches, int64_t timeout_millis);

// Ends a wait_for from another thread.
class Wake {
public:
    Wake();
    bool valid() const { return receiver_.valid(); }
    Handle handle() const { return receiver_.handle(); }
    void ring();
    void drain();

private:
    Socket receiver_, sender_;
};

}  // namespace mason::net
