// mason/ui.h over the runtime: decoding, dispatch, and keeping exceptions inside.
#include "mason/ui.h"

#include "session.hpp"

#include <stdexcept>

using namespace mason::ui;

namespace {

thread_local std::string g_error;

template <typename Fn>
auto guarded(Fn&& fn, decltype(fn()) on_throw) -> decltype(fn()) {
    try {
        return fn();
    } catch (const std::exception& e) {
        g_error = e.what();
    } catch (...) {
        g_error = "unknown error";
    }
    return on_throw;
}

Value read(const uint8_t* bytes, int64_t length, int depth = kValueDepth) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return decode({bytes, static_cast<std::size_t>(length)}, at, depth);
}

const Value& field(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}

Context context_of(const Value& setup, const mui_host& host) {
    Context c;
    c.widgets = WidgetTable::read(field(setup, "widgets"));
    if (const Array* theme = field(setup, "theme").array()) for (const Value& s : *theme) c.theme.push_back(read_sheet(s));
    if (const double* grid = field(setup, "pixelGrid").number()) c.pixel_grid = static_cast<float>(*grid);
    c.component = [host](const std::string& id) {
        const Value v = ask(host, MUI_HOST_COMPONENT, id);
        return v.is_null() ? nullptr : read_document(v);
    };
    c.sheet = [host](const std::string& id) {
        const Value v = ask(host, MUI_HOST_STYLESHEET, id);
        return v.is_null() ? nullptr : read_sheet(v);
    };
    c.sprite_pivot = [host](const std::string& ref) -> std::optional<std::pair<double, double>> {
        const Value v = ask(host, MUI_HOST_SPRITE_PIVOT, ref);
        const Array* p = v.array();
        if (p == nullptr || p->size() != 2) return std::nullopt;
        return std::pair(*(*p)[0].number(), *(*p)[1].number());
    };
    if (host.measure != nullptr) {
        c.measure = [host](const Element& e, float w, MeasureMode wm, float h, MeasureMode hm, float scale) {
            float out[2] = {0, 0};
            host.measure(host.user, e.key.c_str(), w, static_cast<int32_t>(wm), h, static_cast<int32_t>(hm), scale, out);
            return Size{out[0], out[1]};
        };
    }
    if (host.baseline != nullptr) {
        c.baseline = [host](const Element& e, float w, float h, float scale) { return host.baseline(host.user, e.key.c_str(), w, h, scale); };
    }
    return c;
}

Value value_of(const Rect& r) {
    return Array{static_cast<double>(r.x), static_cast<double>(r.y), static_cast<double>(r.width), static_cast<double>(r.height)};
}

Value value_of(const ValueMap& m) { return Object(m.begin(), m.end()); }

Value dump(Instance& ui) {
    Array out;
    for (const Element* e : ui.elements()) {
        Array classes(e->classes.begin(), e->classes.end());
        out.push_back(Object{{"key", e->key}, {"type", e->node->type}, {"classes", std::move(classes)}, {"values", value_of(e->computed.values)},
            {"customs", value_of(e->computed.customs)}, {"layout", value_of(e->layout_rect)}, {"rect", value_of(e->rect)}, {"bounds", value_of(e->bounds)},
            {"scroll", Array{static_cast<double>(e->scroll_x), static_cast<double>(e->scroll_y), static_cast<double>(e->max_scroll_x), static_cast<double>(e->max_scroll_y)}}});
    }
    return out;
}

Value write(Element& e, const std::string& target, const Value& value) {
    const std::size_t colon = target.find(':');
    const std::string kind = target.substr(0, colon), name = target.substr(colon == std::string::npos ? 0 : colon + 1);
    if (kind == "prop") return e.write_prop(name, value);
    if (kind == "style") return e.write_style(name, value);
    if (kind == "class") return e.write_class(name, value.is_true());
    throw std::invalid_argument("not a target: " + target);
}

Value call(Instance& ui, int32_t op, const Value& in) {
    const Args a{in};
    switch (op) {
        case MUI_OP_DUMP: return dump(ui);
        case MUI_OP_DIAGNOSTICS: {
            static constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};
            Array out;
            for (const Diagnostic& d : ui.diagnostics()) out.push_back(Array{kSeverities[static_cast<int>(d.severity)], d.code, d.element, d.message});
            return out;
        }
        case MUI_OP_HIT: {
            const Element* e = ui.hit(a.real(0), a.real(1));
            return e == nullptr ? Value() : Value(e->key);
        }
        case MUI_OP_WRITE: return write(a.element(ui, 0), a.text(1), a.at(2));
        case MUI_OP_STATE: a.element(ui, 0).set_state(a.text(1), a.at(2).is_true()); return {};
        case MUI_OP_SCROLL: a.element(ui, 0).scroll_to(a.real(1), a.real(2)); return {};
        case MUI_OP_POINTER:
            if (in.is_null()) ui.set_pointer(NAN, NAN);
            else ui.set_pointer(a.real(0), a.real(1));
            return {};
        default: throw std::invalid_argument("unknown operation " + std::to_string(op));
    }
}

}  // namespace

struct mui_instance {
    mui_instance(std::shared_ptr<const Document> document, Context context)
        : session(std::move(document), std::move(context), InputHost{}), ui(session.ui) {}

    Session session;
    Instance& ui;
    std::vector<uint8_t> result;  // of the last mui_call
};

namespace mason::ui {

Value ask(const mui_host& host, int32_t op, const Value& question) {
    if (host.ask == nullptr) return {};
    std::vector<uint8_t> in;
    encode(question, in);
    const uint8_t* out = nullptr;
    const int64_t length = host.ask(host.user, op, in.data(), static_cast<int64_t>(in.size()), &out);
    return read(out, length, kDocumentDepth);
}

const Value& Args::at(std::size_t i) const {
    const Array* a = value.array();
    if (a == nullptr || i >= a->size()) throw std::invalid_argument("missing argument " + std::to_string(i));
    return (*a)[i];
}

double Args::number(std::size_t i) const {
    const double* n = at(i).number();
    if (n == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a number");
    return *n;
}

const std::string& Args::text(std::size_t i) const {
    const std::string* s = at(i).string();
    if (s == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a string");
    return *s;
}

Element& Args::element(Instance& instance, std::size_t i) const {
    Element* e = instance.find(text(i));
    if (e == nullptr) throw std::invalid_argument("no element " + text(i));
    return *e;
}

}  // namespace mason::ui

int32_t mui_abi_version(void) { return MUI_ABI_VERSION; }
const char* mui_last_error(void) { return g_error.c_str(); }

mui_instance* mui_open(const uint8_t* setup, int64_t length, const mui_host* host) {
    return guarded([&]() -> mui_instance* {
        const Value v = read(setup, length, kDocumentDepth);
        const mui_host callbacks = host == nullptr ? mui_host{} : *host;
        return new mui_instance(read_document(field(v, "document")), context_of(v, callbacks));
    }, nullptr);
}

void mui_close(mui_instance* ui) { delete ui; }

int32_t mui_frame(mui_instance* ui, double seconds) {
    return guarded([&]() -> int32_t {
        ui->session.frame(seconds);
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int32_t mui_layout(mui_instance* ui, float width, float height, float ui_scale, float pixel_ratio) {
    return guarded([&]() -> int32_t {
        ui->session.layout({width, height, ui_scale, pixel_ratio});
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int64_t mui_call(mui_instance* ui, int32_t op, const uint8_t* in, int64_t in_len, const uint8_t** out) {
    return guarded([&]() -> int64_t {
        const Value result = call(ui->ui, op, read(in, in_len));
        ui->result.clear();
        encode(result, ui->result);
        *out = ui->result.data();
        return static_cast<int64_t>(ui->result.size());
    }, static_cast<int64_t>(MUI_ERR_ARG));
}
