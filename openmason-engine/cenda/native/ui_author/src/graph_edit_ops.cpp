// Edits of a behaviour graph, as operations.
#include "graph_editor.hpp"
#include "ops.hpp"

namespace mason::ui::author {

namespace {

std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    if (const Array* all = v.array()) for (const Value& s : *all) if (s.string() != nullptr) out.push_back(*s.string());
    return out;
}

GraphEditor::Ids ids(const Value& v) {
    std::vector<std::string> all = texts(v);
    return {all.begin(), all.end()};
}

ValueMap props(const Value& v) {
    ValueMap out;
    if (const Object* o = v.object()) for (const auto& [name, value] : *o) out.emplace(name, canonical(value));
    return out;
}

template <typename Read>
auto record(const Value& v, Read&& read) {
    RecordReader r(&v, {}, nullptr);
    return read(r);
}

std::vector<GraphPort> ports(const Value& v) {
    const Value of = Object{{"ports", v}};
    return record(of, [](RecordReader& r) { return r.list("ports", [](RecordReader& p) { return GraphPort{p.required_text("name"), p.required_text("type"), p.unknown()}; }); });
}

GraphEdge edge(const Value& v) {
    return record(v, [](RecordReader& e) { return GraphEdge{e.required_text("fromNode"), e.required_text("fromPort"), e.required_text("toNode"), e.required_text("toPort")}; });
}

// None when the caller left it out: a nil there is a value.
std::optional<Value> given(const Args& a, std::size_t i) { return i < a.values.array()->size() ? std::optional(a.at(i)) : std::nullopt; }

Value value_of(const PaletteEntry& e) {
    return Object{{"kind", e.kind}, {"title", e.title}, {"category", e.category}, {"doc", e.doc}, {"props", mason::ui::value_of(e.props)}};
}

using Edit = std::function<Value(GraphEditor&, const Args&)>;

// Where an edit is in a body, that comes first.
const std::map<std::string, Edit, std::less<>>& edits() {
    using E = GraphEditor;
    static const std::map<std::string, Edit, std::less<>> all{
        {"add_node", [](E& e, const Args& a) -> Value { return e.add_node(a.text(0), a.text(1), props(a.at(2)), a.number(3), a.number(4)); }},
        {"remove_nodes", [](E& e, const Args& a) -> Value { return e.remove_nodes(a.text(0), ids(a.at(1))), Value(); }},
        {"move_nodes", [](E& e, const Args& a) -> Value { return e.move_nodes(a.text(0), ids(a.at(1)), a.number(2), a.number(3)), Value(); }},
        {"place_node", [](E& e, const Args& a) -> Value { return e.place_node(a.text(0), a.text(1), a.number(2), a.number(3)), Value(); }},
        {"set_prop", [](E& e, const Args& a) -> Value { return e.set_prop(a.text(0), a.text(1), a.text(2), given(a, 3)), Value(); }},
        {"set_input", [](E& e, const Args& a) -> Value { return e.set_input(a.text(0), a.text(1), a.text(2), given(a, 3)), Value(); }},
        {"arrange", [](E& e, const Args& a) -> Value { return e.arrange(a.text(0)), Value(); }},
        {"connect", [](E& e, const Args& a) -> Value { return optional_text(e.connect(a.text(0), a.text(1), a.text(2), a.text(3), a.text(4))); }},
        {"disconnect", [](E& e, const Args& a) -> Value { return e.disconnect(a.text(0), edge(a.at(1))), Value(); }},
        {"disconnect_port", [](E& e, const Args& a) -> Value { return e.disconnect_port(a.text(0), a.text(1), a.text(2)), Value(); }},
        {"add_variable", [](E& e, const Args& a) -> Value { return e.add_variable(record(a.at(0), read_param)), Value(); }},
        {"set_variable", [](E& e, const Args& a) -> Value { return e.set_variable(record(a.at(0), read_param)), Value(); }},
        {"remove_variable", [](E& e, const Args& a) -> Value { return e.remove_variable(a.text(0)), Value(); }},
        {"rename_variable", [](E& e, const Args& a) -> Value { return e.rename_variable(a.text(0), a.text(1)), Value(); }},
        {"add_function", [](E& e, const Args& a) -> Value { return e.add_function(a.text(0), ports(a.at(1)), ports(a.at(2))), Value(); }},
        {"set_signature", [](E& e, const Args& a) -> Value { return e.set_signature(a.text(0), ports(a.at(1)), ports(a.at(2))), Value(); }},
        {"remove_function", [](E& e, const Args& a) -> Value { return e.remove_function(a.text(0)), Value(); }},
        {"rename_function", [](E& e, const Args& a) -> Value { return e.rename_function(a.text(0), a.text(1)), Value(); }},
        {"add_comment", [](E& e, const Args& a) -> Value { return e.add_comment(a.text(0), a.number(1), a.number(2), a.number(3), a.number(4), a.text(5)); }},
        {"edit_comment", [](E& e, const Args& a) -> Value { return e.edit_comment(a.text(0), a.number(1), a.number(2), a.number(3), a.number(4), a.text(5), a.text(6)), Value(); }},
        {"move_comment", [](E& e, const Args& a) -> Value { return e.move_comment(a.text(0), a.number(1), a.number(2)), Value(); }},
        {"remove_comment", [](E& e, const Args& a) -> Value { return e.remove_comment(a.text(0)), Value(); }},
        {"group", [](E& e, const Args& a) -> Value { return e.group(a.text(0), texts(a.at(1)), a.text(2)); }},
        {"ungroup", [](E& e, const Args& a) -> Value { return e.ungroup(a.text(0)), Value(); }},
        {"paste", [](E& e, const Args& a) -> Value { return text_list(e.paste(a.text(0), a.text(1), a.number(2), a.number(3))); }},
        {"duplicate", [](E& e, const Args& a) -> Value { return text_list(e.duplicate(a.text(0), ids(a.at(1)))); }},
        // Questions: they change nothing.
        {"link_problem", [](E& e, const Args& a) -> Value { return optional_text(e.link_problem(a.text(0), a.text(1), a.text(2), a.text(3), a.text(4))); }},
        {"copy", [](E& e, const Args& a) -> Value { return e.copy(a.text(0), ids(a.at(1))); }},
        {"palette", [](E& e, const Args& a) -> Value {
             Array out;
             for (const PaletteEntry& p : e.palette(a.text(0), a.text(1))) out.push_back(value_of(p));
             return out;
         }},
        {"options", [](E& e, const Args& a) -> Value { return text_list(e.options(a.text(0), a.text(1), a.text(2))); }},
        {"targets", [](E& e, const Args& a) -> Value { return text_list(e.targets(a.text(0), a.text(1))); }},
        {"nodes_targeting", [](E& e, const Args& a) -> Value {
             Array out;
             for (const auto& [body, node] : e.nodes_targeting(a.text(0))) {
                 Array row;
                 row.push_back(body);
                 row.push_back(node);
                 out.push_back(std::move(row));
             }
             return out;
         }},
    };
    return all;
}

}  // namespace

// `a`: a name of edits(), [its arguments], the graph, a scene or nil when it needs no ports, and then the JSON of the
// annotations or nil.
void add_graph_edit_ops(Ops& ops) {
    const auto run = [](const Args& a, auto&& answer) -> Value {
        const auto edit = edits().find(a.text(0));
        if (edit == edits().end()) throw std::invalid_argument("unknown edit " + a.text(0));
        const GraphScene scene(a.at(3));
        GraphEditor e(graph_from(a.at(2)), read_layout(a.text(4)), &scene.env);
        return answer(e, edit->second(e, Args{a.at(1), a.ask}));
    };
    ops["graph_ask"] = [run](const Args& a) -> Value { return run(a, [](const GraphEditor&, Value answer) { return answer; }); };
    // {answer}, and when something was done {label, graph, annotated, layout: JSON or nil}; `annotated`: the layout counts
    ops["graph_edit"] = [run](const Args& a) -> Value {
        return run(a, [](const GraphEditor& e, Value answer) -> Value {
            Object out{{"answer", std::move(answer)}};
            if (e.label.empty()) return out;
            out.emplace_back("label", e.label);
            out.emplace_back("graph", write_graph(e.graph, Form::kFull));
            out.emplace_back("annotated", e.annotated);
            out.emplace_back("layout", e.layout.empty() ? Value() : Value(write_layout(e.layout)));
            return out;
        });
    };
    ops["graph_layout"] = [](const Args& a) -> Value { return author::value_of(read_layout(a.text(0))); };  // JSON
}

}  // namespace mason::ui::author
