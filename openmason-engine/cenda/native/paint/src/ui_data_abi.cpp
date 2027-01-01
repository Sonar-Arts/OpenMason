// mason/ui_data.h over the host's side of the data contract: decoding, dispatch, and keeping exceptions inside.
#include "ui_data_abi.hpp"

#include "paint_internal.hpp"

#include <stdexcept>
#include <utility>

using namespace mason::ui;

struct mud_source {
    std::shared_ptr<HostSource> data;
    std::vector<uint8_t> result;  // of the last mud_state or mud_items
};

namespace {

// Runs an entry point; no exception crosses the ABI.
template <typename Fn>
auto checked(Fn&& fn) -> decltype(fn()) {
    try {
        try {
            return fn();
        } catch (const std::invalid_argument& e) {
            return mason::paint::fail(MUD_ERR_ARG, e.what());
        } catch (const std::out_of_range& e) {
            return mason::paint::fail(MUD_ERR_RANGE, e.what());
        } catch (const std::exception& e) {
            return mason::paint::fail(MUD_ERR_STATE, e.what());
        }
    } catch (...) {  // no memory for the message either
        return MUD_ERR_STATE;
    }
}

HostSource::Bytes span_of(const uint8_t* bytes, int64_t length) {
    return bytes == nullptr || length <= 0 ? HostSource::Bytes() : HostSource::Bytes(bytes, static_cast<std::size_t>(length));
}

Value read(const uint8_t* bytes, int64_t length) {
    const HostSource::Bytes span = span_of(bytes, length);
    std::size_t at = 0;
    return span.empty() ? Value() : decode(span, at, kDocumentDepth);
}

int64_t write(const Value& value, std::vector<uint8_t>& buffer, const uint8_t** out) {
    buffer.clear();
    encode(value, buffer);
    *out = buffer.data();
    return static_cast<int64_t>(buffer.size());
}

// The arguments of a call, by position. Throws std::invalid_argument for what does not fit.
struct Args {
    const Value value;

    const Value& at(std::size_t i) const {
        static const Value kNone;
        return value.array() != nullptr && i < value.array()->size() ? (*value.array())[i] : kNone;
    }
    double number(std::size_t i) const {
        if (at(i).number() == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a number");
        return *at(i).number();
    }
    int whole(std::size_t i) const { return static_cast<int>(number(i)); }
    const std::string& text(std::size_t i) const {
        if (at(i).string() == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a string");
        return *at(i).string();
    }
};

HostData::Callbacks callbacks(const std::shared_ptr<mud_host::Asked>& asked) {
    const auto ask = [asked](const char* question, const Value& about) -> Value {
        if (asked->ask == nullptr) return {};
        std::vector<uint8_t> in;
        encode(about, in);
        const uint8_t* out = nullptr;
        const int64_t length = asked->ask(asked->user, question, in.data(), static_cast<int64_t>(in.size()), &out);
        return read(out, length);
    };
    HostData::Callbacks c;
    c.start = [ask](const Value& call) { return ask("start", call); };
    c.cancel = [ask](std::int64_t call) { return ask("cancel", static_cast<double>(call)); };
    c.validate = [ask](const Value& edit) { return ask("validate", edit); };
    c.run = [ask](std::int64_t task) { ask("run", static_cast<double>(task)); };
    c.log = [ask](Diagnostic::Severity severity, const std::string& line) {
        ask("log", Array{severity == Diagnostic::Severity::kError ? "ERROR" : "WARNING", line});
    };
    c.thread_name = [ask] {
        const Value name = ask("thread", {});
        return name.string() == nullptr ? std::string() : *name.string();
    };
    return c;
}

Value call(HostData& host, std::string_view operation, const Args& a) {
    if (operation == "root") {
        const auto* source = reinterpret_cast<const mud_source*>(static_cast<std::uintptr_t>(a.number(1)));
        host.add_root(a.text(0), source->data, a.text(2), a.whole(3), a.at(4).is_null() ? std::nullopt : std::optional(a.text(4)));
    } else if (operation == "action") {
        host.add_action(a.text(0), a.whole(1), a.at(2));
    } else if (operation == "offer") {
        host.offer(a.text(0), a.whole(1));
    } else if (operation == "provider") {
        host.offer_provider(a.text(0), a.whole(1));
    } else if (operation == "complete") {
        host.complete(static_cast<std::int64_t>(a.number(0)), a.at(1));
    } else if (operation == "advance_epoch") {
        host.advance_epoch(a.text(0));
    } else if (operation == "describe") {
        return host.describe();
    } else {
        throw std::invalid_argument("unknown operation " + std::string(operation));
    }
    return {};
}

}  // namespace

int32_t mud_abi_version(void) { return MUD_ABI_VERSION; }
const char* mud_last_error(void) { return mason::paint::g_error.c_str(); }

mud_host* mud_open(mud_ask ask, void* user) {
    return mason::paint::guarded([&]() -> mud_host* {
        auto asked = std::make_shared<mud_host::Asked>(mud_host::Asked{ask, user});
        auto data = std::make_shared<HostData>(callbacks(asked));
        return new mud_host{std::move(asked), std::move(data), {}};
    }, nullptr);
}

void mud_close(mud_host* host) {
    if (host == nullptr) return;
    host->asked->ask = nullptr;
    delete host;
}

int32_t mud_drain(mud_host* host) {
    return checked([&]() -> int32_t { return host->data->drain(); });
}

int32_t mud_post_task(mud_host* host, int64_t task) {
    return checked([&]() -> int32_t { return host->data->post(task), MUD_OK; });
}

int64_t mud_call(mud_host* host, const char* operation, const uint8_t* in, int64_t in_len, const uint8_t** out) {
    return checked([&]() -> int64_t {
        const std::shared_ptr<HostData> data = host->data;
        return write(call(*data, operation, Args{read(in, in_len)}), host->result, out);
    });
}

mud_source* mud_source_open(const uint8_t* in, int64_t in_len) {
    return mason::paint::guarded([&]() -> mud_source* {
        const Args a{read(in, in_len)};
        return new mud_source{std::make_shared<HostSource>(a.at(0), a.at(1).is_null() ? std::nullopt : std::optional(DataState::read(a.at(1)))), {}};
    }, nullptr);
}

void mud_source_close(mud_source* source) { delete source; }

int32_t mud_set(mud_source* source, const uint8_t* state, int64_t length) {
    return checked([&]() -> int32_t { return source->data->set(span_of(state, length)), MUD_OK; });
}

int32_t mud_post(mud_source* source, const uint8_t* state, int64_t length) {
    return checked([&]() -> int32_t { return source->data->post(span_of(state, length)), MUD_OK; });
}

int32_t mud_edit(mud_source* source, const uint8_t* change, int64_t length) {
    return checked([&]() -> int32_t {
        const Args a{read(change, length)};
        const std::string& kind = a.text(0);
        HostSource& s = *source->data;
        if (kind == "remove") return s.remove(a.text(1)) ? 1 : 0;
        if (kind == "insert") s.insert(a.at(1).is_null() ? std::nullopt : std::optional(a.whole(1)), a.at(2));
        else if (kind == "update") s.update(a.at(1));
        else if (kind == "move") s.move(a.whole(1), a.whole(2));
        else throw std::invalid_argument("unknown edit " + kind);
        return 1;
    });
}

int64_t mud_state(mud_source* source, const uint8_t** out) {
    return checked([&]() -> int64_t { return write(source->data->state().wire(), source->result, out); });
}

int64_t mud_items(mud_source* source, const uint8_t** out) {
    return checked([&]() -> int64_t { return write(source->data->items(), source->result, out); });
}

int32_t mud_observers(const mud_source* source) { return static_cast<int32_t>(source->data->observers()); }

int64_t mud_type_problem(const uint8_t* in, int64_t in_len, const uint8_t** out) {
    return checked([&]() -> int64_t {
        thread_local std::vector<uint8_t> result;
        const Args a{read(in, in_len)};
        const std::string problem = DataType::read(a.at(0)).problem(a.at(1));
        return write(problem.empty() ? Value() : Value(problem), result, out);
    });
}
