// mason/ui_author.h: decoding, dispatch, and keeping exceptions inside.
#include "mason/ui_author.h"

#include "ops.hpp"

#include <stdexcept>
#include <vector>

using namespace mason::ui;
using namespace mason::ui::author;

namespace {

thread_local std::string t_error;
thread_local std::vector<uint8_t> t_answer;

const Ops& operations() {
    static const Ops ops = [] {
        Ops all;
        add_format_ops(all);
        add_asset_ops(all);
        add_graph_ops(all);
        add_graph_edit_ops(all);
        add_check_ops(all);
        return all;
    }();
    return ops;
}

Value read(const uint8_t* bytes, int64_t length) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return decode({bytes, static_cast<std::size_t>(length)}, at, kDocumentDepth);
}

int64_t answer(const Value& v, const uint8_t** out) {
    t_answer.clear();
    encode(v, t_answer);
    *out = t_answer.data();
    return static_cast<int64_t>(t_answer.size());
}

int64_t refuse(int64_t code, const char* why) {
    t_error = why;
    return code;
}

}  // namespace

namespace mason::ui::author {

const Value& Args::at(std::size_t i) const {
    static const Value kNone;
    const Array* a = values.array();
    return a == nullptr || i >= a->size() ? kNone : (*a)[i];
}

const std::string& Args::text(std::size_t i) const {
    static const std::string kEmpty;
    const std::string* s = at(i).string();
    return s == nullptr ? kEmpty : *s;
}

double Args::number(std::size_t i) const { return at(i).number() == nullptr ? 0 : *at(i).number(); }

Value value_of(const Findings& f) {
    static constexpr const char* kNames[] = {"ERROR", "WARNING", "INFO"};
    Array out;
    for (const Finding& x : f.list) {
        Array row;
        for (const std::string_view s : {std::string_view(kNames[static_cast<int>(x.severity)]), std::string_view(x.code), std::string_view(x.entry), std::string_view(x.pointer), std::string_view(x.message)}) row.push_back(s);
        out.push_back(std::move(row));
    }
    return out;
}

Findings findings_from(const Value& v) {
    Findings out;
    const Array* rows = v.array();
    if (rows == nullptr) return out;
    for (const Value& row : *rows) {
        const Array* a = row.array();
        if (a == nullptr || a->size() != 5) continue;
        const auto s = [&](std::size_t i) { return (*a)[i].string() == nullptr ? std::string() : *(*a)[i].string(); };
        out.list.push_back({s(0) == "ERROR" ? Finding::Severity::kError : s(0) == "WARNING" ? Finding::Severity::kWarning : Finding::Severity::kInfo, s(1), s(2), s(3), s(4)});
    }
    return out;
}

}  // namespace mason::ui::author

int32_t mua_abi_version(void) { return MUA_ABI_VERSION; }
const char* mua_last_error(void) { return t_error.c_str(); }
int64_t mua_last_length(void) { return static_cast<int64_t>(t_answer.size()); }

int64_t mua_call(const char* operation, const uint8_t* in, int64_t in_len, mua_ask ask, void* user, const uint8_t** out) {
    try {
        const auto op = operations().find(operation);
        if (op == operations().end()) return refuse(MUA_ERR_ARG, (std::string("unknown operation ") + operation).c_str());
        const Value arguments = read(in, in_len);
        const Ask asking = [&](std::string_view question, const Value& about) -> Value {
            if (ask == nullptr) return {};
            std::vector<uint8_t> bytes;
            encode(about, bytes);
            const uint8_t* reply = nullptr;
            const int64_t length = ask(user, std::string(question).c_str(), bytes.data(), static_cast<int64_t>(bytes.size()), &reply);
            return read(reply, length);
        };
        return answer(op->second(Args{arguments, asking}), out);
    } catch (const FormatError& e) {
        answer(Object{{"what", e.what()}, {"findings", value_of(e.findings)}}, out);
        return refuse(MUA_ERR_FORMAT, e.what());
    } catch (const std::invalid_argument& e) {
        return refuse(MUA_ERR_ARG, e.what());
    } catch (const std::exception& e) {
        return refuse(MUA_ERR_STATE, e.what());
    }
}
