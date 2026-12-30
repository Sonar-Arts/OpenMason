// The C face of the networking (mason/net.h): numbers for hosts, errors as codes.
#include "host.hpp"

#include <new>
#include <utility>

using namespace mason::net;

namespace {

thread_local std::string t_error;

int32_t fail(Failure f) {
    t_error = std::move(f.why);
    return f.code;
}

struct Registry {
    std::mutex mutex;
    std::unordered_map<int64_t, std::shared_ptr<Host>> hosts;
    std::unordered_map<int64_t, std::shared_ptr<Host>> leaving;  // closed while somebody still reads their batch
    std::map<std::string, int64_t> names;
    int64_t next = 1;
};

// Never destroyed: a socket thread may outlive main().
Registry& registry() {
    static Registry* const r = new Registry;
    return *r;
}

std::shared_ptr<Host> host_of(int64_t number) {
    Registry& r = registry();
    const std::lock_guard lock(r.mutex);
    const auto at = r.hosts.find(number);
    return at == r.hosts.end() ? nullptr : at->second;
}

std::span<const uint8_t> bytes_of(const uint8_t* at, int32_t length) { return {at, static_cast<size_t>(length)}; }

const Failure kNoHost{MNT_ERR_ARG, "There is no such host"};
const Failure kNoMemory{MNT_ERR_ARG, "Out of memory"};

// What a call does with its host; no exception leaves the library.
template <typename F>
auto with(int64_t number, decltype(std::declval<F>()(std::declval<Host&>())) without, F&& f) -> decltype(without) {
    t_error.clear();
    try {
        if (const auto host = host_of(number)) return f(*host);
        fail(kNoHost);
    } catch (const std::bad_alloc&) {
        fail(kNoMemory);
    }
    return without;
}

}  // namespace

extern "C" {

int32_t mnt_abi_version(void) { return MNT_ABI_VERSION; }

const char* mnt_last_error(void) { return t_error.c_str(); }

int64_t mnt_open(const mnt_options* options) {
    t_error.clear();
    if (!options || (options->pause_depth > 0 && options->resume_depth >= options->pause_depth))
        return fail({MNT_ERR_ARG, "No options, or resume_depth is not below pause_depth"});
    try {
        auto host = std::make_shared<Host>(*options);
        Registry& r = registry();
        const std::lock_guard lock(r.mutex);
        r.hosts.emplace(r.next, std::move(host));
        return r.next++;
    } catch (const std::bad_alloc&) {
        return fail(kNoMemory);
    }
}

void mnt_close(int64_t number) {
    Registry& r = registry();
    std::shared_ptr<Host> host;
    {
        const std::lock_guard lock(r.mutex);
        const auto at = r.hosts.find(number);
        if (at == r.hosts.end()) return;
        host = at->second;
        std::erase_if(r.names, [&](const auto& name) { return name.second == number; });
        r.hosts.erase(at);
        if (host->has_batch()) r.leaving.emplace(number, host);
    }
    host->close();
}

int32_t mnt_listen_tcp(int64_t host, const char* address, int32_t port) {
    return with(host, MNT_ERR_ARG, [&](Host& h) -> int32_t {
        if (port < 0 || port > 65535) return fail({MNT_ERR_ARG, "Not a port: " + std::to_string(port)});
        Failure failure;
        const int32_t bound = h.listen_tcp(address ? address : "", port, &failure);
        return bound < 0 ? fail(failure) : bound;
    });
}

int32_t mnt_listen_local(int64_t host, const char* name) {
    t_error.clear();
    if (!name || !*name) return fail({MNT_ERR_ARG, "No name"});
    Registry& r = registry();
    const std::lock_guard lock(r.mutex);
    if (!r.hosts.contains(host)) return fail(kNoHost);
    if (!r.names.emplace(name, host).second) return fail({MNT_ERR_ARG, "Another host listens as " + std::string(name)});
    return MNT_OK;
}

int64_t mnt_connect_tcp(int64_t host, const char* name, int32_t port, int32_t timeout_millis) {
    return with(host, int64_t{MNT_ERR_ARG}, [&](Host& h) -> int64_t {
        if (!name || !*name || port < 1 || port > 65535) return fail({MNT_ERR_ARG, "Not an address"});
        Failure failure;
        const int64_t c = h.connect_tcp(name, port, timeout_millis, &failure);
        return c < 0 ? fail(failure) : c;
    });
}

int64_t mnt_connect_local(int64_t host, const char* name, int32_t tag) {
    return with(host, int64_t{MNT_ERR_ARG}, [&](Host& h) -> int64_t {
        std::shared_ptr<Host> server;
        {
            Registry& r = registry();
            const std::lock_guard lock(r.mutex);
            const auto at = r.names.find(name ? name : "");
            if (at != r.names.end()) server = r.hosts.at(at->second);
        }
        const int64_t c = server ? Host::connect_local(h.shared_from_this(), server, tag) : int64_t{MNT_ERR_NETWORK};
        return c < 0 ? fail({static_cast<int32_t>(c), "Nobody listens as " + std::string(name ? name : "")}) : c;
    });
}

int32_t mnt_receive(int64_t host, int32_t max_events, mnt_batch* batch) {
    if (!batch) return 0;
    *batch = {};
    return with(host, 0, [&](Host& h) { return h.receive(max_events, batch); });
}

void mnt_release(int64_t number) {
    if (const auto host = host_of(number)) {
        host->release();
        return;
    }
    Registry& r = registry();
    const std::lock_guard lock(r.mutex);
    r.leaving.erase(number);
}

int32_t mnt_waiting(int64_t host) {
    return with(host, 0, [](Host& h) { return h.waiting(); });
}

int32_t mnt_send(int64_t host, const int64_t* connections, int32_t count, int32_t packet, const uint8_t* body, int32_t length,
                 int32_t flags) {
    if (count <= 0 || !connections || length < 0 || (length > 0 && !body)) return 0;
    return with(host, 0, [&](Host& h) {
        return h.send({connections, static_cast<size_t>(count)}, packet, bytes_of(body, length), flags);
    });
}

int32_t mnt_send_blob(int64_t host, const int64_t* connections, int32_t count, int32_t packet, const uint8_t* body, int32_t length,
                      int32_t blob_at, int32_t peer_methods, int32_t flags) {
    if (count <= 0 || !connections || length < 0 || (length > 0 && !body) || blob_at < 0 || blob_at > length) return 0;
    return with(host, 0, [&](Host& h) {
        return h.send({connections, static_cast<size_t>(count)}, packet, bytes_of(body, length), flags, blob_at, peer_methods);
    });
}

void mnt_batch_begin(int64_t host) {
    with(host, 0, [](Host& h) { return h.begin_batch(), 0; });
}

void mnt_batch_flush(int64_t host) {
    with(host, 0, [](Host& h) { return h.flush_batch(false), 0; });
}

void mnt_batch_end(int64_t host) {
    with(host, 0, [](Host& h) { return h.flush_batch(true), 0; });
}

int32_t mnt_state(int64_t host, int64_t connection) {
    return with(host, 0, [&](Host& h) { return h.state(connection); });
}

void mnt_disconnect(int64_t host, int64_t connection, const char* why) {
    with(host, 0, [&](Host& h) { return h.disconnect(connection, why ? why : "Closed"), 0; });
}

int32_t mnt_set_kick(int64_t host, int32_t packet, const uint8_t* body, int32_t length) {
    return with(host, MNT_ERR_ARG, [&](Host& h) -> int32_t {
        if (length < 0) return fail({MNT_ERR_ARG, "Less than no bytes"});
        h.set_kick(packet, bytes_of(body, body ? length : 0), body == nullptr);
        return MNT_OK;
    });
}

int32_t mnt_get_stats(int64_t host, mnt_stats* out) {
    if (!out) return MNT_ERR_ARG;
    *out = {};
    return with(host, MNT_ERR_ARG, [&](Host& h) -> int32_t {
        *out = h.stats();
        return MNT_OK;
    });
}

}  // extern "C"
