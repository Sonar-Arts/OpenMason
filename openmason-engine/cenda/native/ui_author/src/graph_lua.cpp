#include "graph_lua.hpp"

#include "lua_signatures.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

namespace mason::ui::author {

namespace {

using Role = PlanNode::Role;

constexpr std::size_t kMaxLocals = 120;  // more live in a table: Lua takes 200 a function

constexpr std::string_view kKeywords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "global", "goto", "if", "in", "local", "nil", "not", "or",
                                          "repeat", "return", "then", "true", "until", "while"};
// What generated code uses by name: no local may hide it.
constexpr std::string_view kReserved[] = {"ui", "script", "dbg", "dbgv", "G", "F", "H", "V", "o", "text", "math", "string", "table", "utf8", "coroutine", "tostring", "tonumber",
                                          "ipairs", "pairs", "next", "select", "type", "error", "assert", "pcall", "xpcall", "require", "print", "rawget", "rawset", "rawequal", "rawlen",
                                          "setmetatable", "getmetatable", "load", "ev", "args", "dt", "value", "state", "_ENV", "_G"};

constexpr std::string_view kTextHelper = R"(-- Any value as text; integral floats print without ".0" (3.0 -> "3").
local function text(v)
  if math.type(v) == "float" and v == math.floor(v) and v > -2^53 and v < 2^53 then
    return string.format("%d", v)
  end
  return tostring(v)
end
)";

bool is_name(std::string_view s) { return is_lua_identifier(s) && std::ranges::find(kKeywords, s) == std::end(kKeywords); }

// The part of a name that an id gives: at most 40 characters, "_" for what no name has.
std::string name_part(std::string_view s) {
    std::string out;
    for (const char c : s) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte >= 0x80 && byte < 0xC0) continue;  // one "_" for a character, two for one of two UTF-16 units
        const bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        out += plain ? c : '_';
        if (byte >= 0xF0) out += '_';
        if (out.size() >= 40) break;
    }
    out.resize(std::min<std::size_t>(out.size(), 40));
    return out.empty() || (out[0] >= '0' && out[0] <= '9') ? "_" + out : out;
}

// 17 significant digits: the shortest ones that make the number, then zeros, as Java's %.17g.
std::string long_text(double n) {
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), n, std::chars_format::scientific).ptr;
    const std::string_view text(buffer.data(), static_cast<std::size_t>(end - buffer.data()));
    const std::size_t e = text.find('e');
    std::string digits;
    for (const char c : text.substr(0, e)) if (c != '.') digits += c;
    digits.resize(17, '0');
    int exponent = 0;
    std::from_chars(text.data() + e + (text[e + 1] == '+' ? 2 : 1), text.data() + text.size(), exponent);
    if (exponent < -4 || exponent >= 17) return digits.insert(1, ".") + std::string(text.substr(e));
    if (exponent < 0) return "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;
    return exponent == 16 ? digits : digits.insert(static_cast<std::size_t>(exponent) + 1, ".");
}

// One operand wherever it lands: a negative number goes in parentheses, as -2 ^ x is -(2 ^ x).
std::string number(double n) {
    if (std::isnan(n)) return "(0/0)";
    if (std::isinf(n)) return n > 0 ? "(1/0)" : "(-1/0)";
    if (n < 0) return "(-" + number(-n) + ")";
    if (is_integral(n)) return std::to_string(static_cast<int64_t>(n));
    return n < 1e-3 || n >= 1e7 ? long_text(n) : java_text(n);
}

std::string field_key(std::string_view key) { return is_name(key) ? std::string(key) : "[" + lua_quote(key) + "]"; }

std::string whose(const Body& b, const PlanNode& n) {  // as markers and the debugger name a node
    return b.ctx.function == nullptr ? n.id() : "fn:" + b.ctx.function->id + "/" + n.id();
}

// A name from `hint` that is not in `used` yet.
std::string unused(std::set<std::string, std::less<>>& used, std::string_view hint) {
    const std::string base = name_part(hint);
    std::string name = base;
    for (int i = 2; !used.insert(name).second; i++) name = base + "_" + std::to_string(i);
    return name;
}

}  // namespace

class LuaGenerator {
public:
    LuaGenerator(const GraphPlan& plan, bool debug) : plan_(plan), debug_(debug), names_(std::begin(kReserved), std::end(kReserved)) {
        names_.insert(std::begin(kKeywords), std::end(kKeywords));
    }

    std::string chunk() {
        variables();
        for (const auto& [id, b] : plan_.functions) if (!b.units.empty()) function(b);
        converters();
        for (const Unit& u : plan_.events.units) handler(u);
        hooks();
        return std::string(kChunkArguments) + "\nlocal G, F, H = {}, {}, {}\n" + (uses_text_ ? std::string(kTextHelper) : std::string()) + out_;
    }

    // --- Lines ---

    void line(const std::string& lua) {
        if (owes_marker_) {
            text("-- @node " + owner_ + (owner_kind_.empty() ? "" : " " + owner_kind_));
            written_ = owner_;
            owes_marker_ = false;
        }
        text(lua);
    }
    void open(const std::string& lua) { line(lua), indent_++; }
    void between(const std::string& lua) { indent_--, open(lua); }
    void close(const std::string& lua) { indent_--, line(lua); }

    // The lines from here on belong to a node; a marker is only written before a line, and when that changes something.
    void mark(const std::string& owner, std::string_view kind) {
        owes_marker_ = owner != written_;
        owner_ = owner;
        owner_kind_ = kind;
    }
    void mark(const Body& b, const PlanNode& n) { mark(whose(b, n), n.node->kind); }
    void unmark() { mark("-", ""); }

    std::string fresh(std::string_view hint) { return unused(names_, hint); }

    // --- What nodes write with ---

    std::string variable(std::string_view name) const {
        const auto it = variables_.find(name);
        return it == variables_.end() ? "nil" : it->second;
    }
    std::string text_of(const std::string& value) {
        uses_text_ = true;
        return "text(" + value + ")";
    }
    const std::string* output(PortKey port) const {
        const auto it = outputs_.find(port);
        return it == outputs_.end() ? nullptr : &it->second;
    }
    void trace(const Body& b, const PlanNode& n, std::string_view port, const std::string& value) {
        if (debug_) line("dbgv(" + lua_quote(whose(b, n)) + ", " + lua_quote(port) + ", " + value + ")");
    }

    // A statement and what follows it. One that is a block is entered, unless this is where the block is `defined`.
    void chain(const PlanNode& n, bool defined = false) {
        const Body& b = *body_;
        if (const auto block = blocks_.find(&n); block != blocks_.end() && !defined) return line("return " + block->second + "()");
        mark(b, n);
        if (debug_) line("dbg(" + lua_quote(whose(b, n)) + ")");
        Emit::Temporaries temporaries;
        std::vector<const PlanNode*> pure;
        pure_sources(n, pure);
        const bool returns = n.role == Role::kReturn, wrapped = !pure.empty() && !returns;
        if (wrapped) open("do");
        for (const PlanNode* p : pure) {
            mark(b, *p);
            write(b, *p, temporaries);
            for (const Port& o : p->ports.outputs) if (const auto t = temporaries.find({p->id(), o.name}); t != temporaries.end()) trace(b, *p, o.name, t->second);
        }
        mark(b, n);
        if (returns) return leave(n, temporaries);
        write(b, n, temporaries);
        mark(b, n);
        if (wrapped) close("end");
        if (!n.kind->owns_flow) follow(n, kThen);
    }

    void follow(const PlanNode& n, std::string_view port) {
        if (const PlanNode* next = body_->after(n, port)) chain(*next);
    }

private:
    static void write(Emit& e, const NodeKind& kind) {
        if (kind.write != nullptr) kind.write(e);
        else e.write(kind.lua);
    }
    void write(const Body& b, const PlanNode& n, Emit::Temporaries& temporaries) {
        Emit e(*this, b, n, temporaries);
        write(e, *n.kind);
    }

    void text(std::string_view lua) { out_.append(static_cast<std::size_t>(indent_) * 2, ' ').append(lua).append("\n"); }
    void blank() { out_ += '\n'; }

    void variables() {
        const std::vector<Param>& all = plan_.graph.variables;
        const bool table = all.size() > kMaxLocals;
        for (const Param& v : all) variables_[v.name] = table ? lua_index("V", v.name) : fresh("v_" + v.name);
        if (table) line("local V = {}");
        for (const Param& v : all) line((table ? "" : "local ") + variables_[v.name] + " = " + lua_literal(initial(v)));
    }

    static Value initial(const Param& v) {
        if (v.default_value && !v.default_value->is_null()) return *v.default_value;
        switch (v.type) {
            case ValueType::kBool: return false;
            case ValueType::kInt: case ValueType::kNumber: return 0;
            case ValueType::kString: return "";
            case ValueType::kList: return Array{};
            case ValueType::kObject: return Object{};
            default: return {};
        }
    }

    // --- Functions ---

    void begin(const Body& b, const Unit& u) {
        body_ = &b;
        unit_ = &u;
        outputs_.clear();
        blocks_.clear();
    }

    void function(const Body& b) {
        begin(b, b.units.front());
        const PlanNode& entry = *unit_->entry;
        std::string parameters;
        for (const Port& p : entry.ports.outputs) {
            if (p.is_exec()) continue;
            const std::string& name = outputs_[{entry.id(), p.name}] = fresh("a_" + p.name);
            parameters.append(parameters.empty() ? "" : ", ").append(name);
        }
        blank();
        mark(b, entry);
        open(lua_index("F", b.function_id()) + " = function(" + parameters + ")");
        if (plan_.facts.at(b.function_id()).statement) unit_body();
        else chain(*unit_->nodes.back(), true);  // its return node
        close("end");
        unmark();
    }

    void converters() {
        for (const auto& [id, facts] : plan_.facts) {
            const Body& b = plan_.functions.at(id);
            if (!facts.converter || b.units.empty()) continue;
            const PortType type = function_ports(b.ctx.function->outputs, false).front().type;
            blank();
            line("-- Pure one-in-one-out function: also a binding converter.");
            line("ui.converter(" + lua_quote(id) + ", { result = " + lua_quote(std::string(word(type)) + (type == PortType::kAny ? "" : "?")) + ", to = " + lua_index("F", id) + " })");
        }
    }

    // return [exit,] outputs: which exec output it leaves by, when there are several.
    void leave(const PlanNode& n, Emit::Temporaries& temporaries) {
        const std::vector<Port> exits = function_ports(body_->ctx.function->outputs, true);
        std::string values = Emit(*this, *body_, n, temporaries).arguments();
        if (exits.size() > 1) {
            const auto exit = std::ranges::find(exits, text_or(*n.node, "output"), &Port::name);
            values = std::to_string(exit == exits.end() ? 1 : exit - exits.begin() + 1) + (values.empty() ? "" : ", ") + values;
        }
        line(values.empty() ? "do return end" : "do return " + values + " end");
    }

    // --- Events ---

    static std::string handler_name(const PlanNode& n) { return lua_index("H", n.id()); }

    void handler(const Unit& u) {
        begin(plan_.events, u);
        blank();
        mark(*body_, *u.entry);
        open(handler_name(*u.entry) + " = function(" + std::string(u.entry->kind->arguments) + ")");
        unit_body();
        close("end");
        unmark();
    }

    // Calls fn(node, its handler) for the events `which` picks, under their markers.
    template <typename Which, typename Fn>
    void each_event(Which&& which, Fn&& fn) {
        for (const Unit& u : plan_.events.units) {
            if (!which(*u.entry)) continue;
            mark(plan_.events, *u.entry);
            fn(*u.entry, handler_name(*u.entry));
        }
        unmark();
    }

    void hooks() {
        const auto of = [](Trigger t) { return [t](const PlanNode& n) { return n.kind->trigger == t; }; };
        const auto is_custom = [](const PlanNode& n) { return n.node->kind == kOnCustom; };
        const auto attach = [this](const PlanNode& n, const std::string& handler) {
            Emit::Temporaries none;
            line(Emit(*this, plan_.events, n, none).fill(n.kind->lua) + ", " + handler + ")");
        };
        const auto any = [this](const auto& which) { return std::ranges::any_of(plan_.events.units, [&](const Unit& u) { return which(*u.entry); }); };
        // Custom events are attached on loading, so that what any on_open raises reaches them.
        if (any(is_custom)) {
            blank();
            each_event(is_custom, attach);
        }
        blank();
        open("function G.on_open()");
        each_event([&](const PlanNode& n) { return n.kind->trigger == Trigger::kHandler && !is_custom(n); }, attach);
        each_event(of(Trigger::kOpen), [this](const PlanNode&, const std::string& handler) { line("ui.async(" + handler + ")"); });
        close("end");
        const auto hook = [&](Trigger t, const std::string& head, const std::string& call) {
            if (!any(of(t))) return;
            blank();
            open("function " + head);
            each_event(of(t), [&](const PlanNode&, const std::string& handler) { line(handler + call); });
            close("end");
        };
        hook(Trigger::kUpdate, "G.update(dt)", "(dt)");
        hook(Trigger::kClose, "G.on_close()", "()");
        blank();
        line("return G");
    }

    // --- Units ---

    // The outputs others read, the blocks, then the chain of the entry.
    void unit_body() {
        const Body& b = *body_;
        const PlanNode& entry = *unit_->entry;
        const auto each_read = [&](auto&& fn) {
            for (const PlanNode* n : unit_->nodes) {
                if (n->role != Role::kEntry) for (const Port& p : n->ports.outputs) if (b.read.contains({n->id(), p.name})) fn(*n, p.name);
            }
        };
        std::size_t locals = unit_->blocks.size();
        each_read([&](const PlanNode&, const std::string&) { locals++; });
        const bool table = locals > kMaxLocals;
        std::set<std::string, std::less<>> fields;
        const auto name = [&](const std::string& hint, const char* prefix) { return table ? "o." + unused(fields, hint) : fresh(prefix + hint); };
        if (table) line("local o = {}");

        std::string declared;
        each_read([&](const PlanNode& n, const std::string& port) {
            const std::string& output = outputs_[{n.id(), port}] = name(n.id() + "_" + port, "o_");
            if (&n != &entry) declared.append(declared.empty() ? "" : ", ").append(output);
        });
        each_read([&](const PlanNode& n, const std::string& port) {
            if (&n != &entry) return;
            const std::string& output = outputs_[{n.id(), port}];
            const std::string_view arguments = n.kind->arguments;  // a table with the outputs, or the outputs themselves
            line((table ? "" : "local ") + output + " = " + (arguments == "ev" || arguments == "args" ? lua_index(arguments, port) : port));
            trace(b, n, port, output);
        });
        if (debug_) line("dbg(" + lua_quote(whose(b, entry)) + ")");
        if (!declared.empty() && !table) line("local " + declared);

        std::string blocks;
        for (const PlanNode* n : unit_->blocks) blocks.append(blocks.empty() ? "" : ", ").append(blocks_[n] = name("b_" + n->id(), ""));
        if (!blocks.empty() && !table) line("local " + blocks);
        for (const PlanNode* n : unit_->blocks) {
            mark(b, *n);
            open(blocks_[n] + " = function()");
            chain(*n, true);
            close("end");
            mark(b, entry);
        }
        follow(entry, kThen);
    }

    // The pure nodes a node reads, through others too, each after what it reads itself.
    void pure_sources(const PlanNode& n, std::vector<const PlanNode*>& out) const {
        for (const Port& p : n.ports.inputs) {
            const PlanNode* source = p.is_exec() ? nullptr : body_->source(n, p.name);
            if (source == nullptr || source->role != Role::kPure || std::ranges::find(out, source) != out.end()) continue;
            pure_sources(*source, out);
            out.push_back(source);
        }
    }

    const GraphPlan& plan_;
    const bool debug_;

    std::string out_;
    int indent_ = 0;
    std::string written_ = "-", owner_, owner_kind_;  // whose the lines are: as the last marker says, and from now on
    bool owes_marker_ = false;

    std::set<std::string, std::less<>> names_;
    bool uses_text_ = false;
    std::map<std::string, std::string, std::less<>> variables_;

    const Body* body_ = nullptr;
    const Unit* unit_ = nullptr;
    std::map<PortKey, std::string> outputs_;  // of the unit
    std::map<const PlanNode*, std::string> blocks_;
};

std::string graph_chunk(const GraphPlan& plan, bool debug) { return LuaGenerator(plan, debug).chunk(); }

// --- Text -------------------------------------------------------------------------------------------------

std::string lua_quote(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') out.append("\\").push_back(c);
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (byte >= 0x20 && byte < 0x7F) out += c;
        else out.append("\\").append(byte < 100 ? byte < 10 ? "00" : "0" : "").append(std::to_string(byte));
    }
    return out + '"';
}

std::string lua_literal(const Value& v) {
    std::string out = "{";
    const auto item = [&](const std::string& text) { out.append(out.size() > 1 ? ", " : " ").append(text); };
    if (const bool* b = v.boolean()) return *b ? "true" : "false";
    if (const double* n = v.number()) return number(*n);
    if (const std::string* s = v.string()) return lua_quote(*s);
    if (const Array* a = v.array()) for (const Value& i : *a) item(lua_literal(i));
    else if (const Object* o = v.object()) for (const auto& [key, value] : *o) item(field_key(key) + " = " + lua_literal(value));
    else return "nil";
    return out + (out.size() > 1 ? " }" : "}");
}

std::string lua_index(std::string_view table, std::string_view key) { return std::string(table) + (is_name(key) ? "." : "") + field_key(key); }

// --- Emit -------------------------------------------------------------------------------------------------

std::string_view Emit::prop(std::string_view name) const {
    const PropSpec* spec = node_.kind->prop(name);
    const std::string* fallback = spec == nullptr || !spec->default_value ? nullptr : spec->default_value->string();
    return text_or(node(), name, fallback == nullptr ? std::string_view() : std::string_view(*fallback));
}

bool Emit::is_default(std::string_view name) const { return prop(name) == *node_.kind->prop(name)->default_value->string(); }

std::string Emit::in(std::string_view port) const {
    const Port& target = *node_.ports.input(port);
    if (const PlanNode* source = body_.source(node_, port)) {
        const std::string& from = body_.link_into(node_, port)->from_port;
        const PortKey key{source->id(), from};
        std::string value = "nil";
        if (source->role != Role::kPure) {
            if (const std::string* output = to_.output(key)) value = *output;
        } else if (const auto t = temporaries_.find(key); t != temporaries_.end()) {
            value = t->second;
        }
        return assign(source->ports.output(from)->type, target.type) == Assign::kToText ? as_text(value) : value;
    }
    if (const auto literal = node().inputs.find(port); literal != node().inputs.end()) return lua_literal(literal->second);
    return target.default_value ? lua_literal(*target.default_value) : "nil";
}

std::string Emit::out(std::string_view port) {
    std::string& name = temporaries_[{node_.id(), node_.ports.output(port)->name}];
    if (name.empty()) name = local("t_" + node_.id() + "_" + std::string(port));
    return name;
}

std::string Emit::arguments() const {
    std::string out;
    for (const Port& p : node_.ports.inputs) if (!p.is_exec()) out.append(out.empty() ? "" : ", ").append(in(p.name));
    return out;
}

std::string Emit::as_text(const std::string& value) const { return to_.text_of(value); }

std::string Emit::fill(std::string_view pattern) {
    std::string out;
    while (!pattern.empty()) {
        const char sign = pattern[0];
        pattern.remove_prefix(1);
        const auto end = std::ranges::find_if_not(pattern, [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; });
        const std::string_view name = pattern.substr(0, static_cast<std::size_t>(end - pattern.begin()));
        if (sign == '{' && pattern.starts_with('}')) {
            std::string fields;
            for (const Port& p : node_.ports.inputs) if (!p.is_exec()) fields.append(fields.empty() ? " " : ", ").append(field_key(p.name)).append(" = ").append(in(p.name));
            out.append("{").append(fields).append(fields.empty() ? "}" : " }");
            pattern.remove_prefix(1);
            continue;
        }
        if (name.empty() || !std::string_view("$^@#'").contains(sign)) {
            out += sign;
            continue;
        }
        pattern.remove_prefix(name.size() + (sign == '\'' ? 1 : 0));
        out += sign == '$' ? in(name) : sign == '^' ? this->out(name) : sign == '#' ? to_.variable(prop(name)) : sign == '@' ? "ui.get(" + lua_quote(prop(name)) + ")" : lua_quote(prop(name));
    }
    return out;
}

void Emit::write(std::string_view pattern) {
    for (std::size_t end; (end = pattern.find('\n')) != std::string_view::npos; pattern.remove_prefix(end + 1)) line(fill(pattern.substr(0, end)));
    request(fill(pattern));
}

void Emit::line(const std::string& lua) { to_.line(lua); }

void Emit::request(const std::string& call) {
    const PropSpec* wait = node_.kind->prop("wait");
    line(wait != nullptr && flag_prop(node(), "wait", wait->default_value->is_true()) ? "ui.await(" + call + ")" : call);
}

std::string Emit::local(std::string_view hint) const { return to_.fresh(hint); }

void Emit::set(std::string_view port, const std::string& value) {
    const std::string* output = to_.output({node_.id(), port});
    if (output == nullptr) return;
    line(*output + " = " + value);
    to_.trace(body_, node_, port, *output);
}

void Emit::mark() { to_.mark(body_, node_); }

void Emit::open(const std::string& lua) {
    mark();
    to_.open(lua);
}

void Emit::between(const std::string& lua) {
    mark();
    to_.between(lua);
}

void Emit::close(const std::string& lua) {
    mark();
    to_.close(lua);
}

void Emit::follow(std::string_view port) {
    to_.follow(node_, port);
    mark();
}

std::string Emit::follower(std::string_view port) {
    if (!leads_on(port)) return {};
    const std::string name = local("run_" + node_.id() + "_" + std::string(port));
    to_.open("local function " + name + "()");
    to_.follow(node_, port);
    mark();
    to_.close("end");
    return name;
}

}  // namespace mason::ui::author
