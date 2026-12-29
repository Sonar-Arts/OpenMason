#include "uidoc/templates.hpp"

#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

namespace {

using ui::Value;

std::shared_ptr<ui::Node> node(std::string id, std::string type, ui::ValueMap style = {}) {
    auto n = std::make_shared<ui::Node>();
    n->name = id;
    n->id = std::move(id);
    n->type = std::move(type);
    n->style = std::move(style);
    return n;
}

NodePtr full_root(ui::NodeList children) {
    const auto root = node("root", "Box", {{"width", "100%"}, {"height", "100%"}, {"align-items", "center"}, {"justify-content", "center"}});
    root->children = std::move(children);
    return root;
}

void menu(author::Archive& a) {
    const auto title = node("title", "Label");
    title->classes = {"title"};
    title->props = {{"text", "Title"}};
    const auto panel = node("panel", "Box", {{"flex-direction", "column"}, {"align-items", "center"}, {"row-gap", 16}, {"padding-top", 32}, {"padding-bottom", 32}, {"padding-left", 48},
                                             {"padding-right", 48}});
    panel->classes = {"panel"};
    panel->children = {title};
    for (const auto& [id, text] : {std::pair{"play", "Play"}, std::pair{"settings", "Settings"}, std::pair{"quit", "Quit"}}) {
        const auto label = node(std::string(id) + "_label", "Label");
        label->name.clear();
        label->props = {{"text", text}};
        const auto button = node(id, "Button");
        button->classes = {"menu-button"};
        button->children = {label};
        panel->children.push_back(button);
    }
    a.document.root = full_root({panel});
    a.document.style_sheets = {"main"};

    ui::Sheet sheet;
    sheet.id = "main";
    sheet.variables = {{"--accent", "#E8D9A8"}};
    const auto rule = [&](const char* selector, ui::ValueMap style) {
        ui::Rule r;
        r.selector = selector;
        r.style = std::move(style);
        sheet.rules.push_back(std::move(r));
    };
    rule(".panel", {{"background-color", "#202020D0"}, {"border-radius", 6}});
    rule(".title", {{"font-size", 28}, {"color", "var(--accent)"}});
    rule(".menu-button", {{"width", 320}, {"height", 44}, {"align-items", "center"}, {"justify-content", "center"}});
    a.styles.emplace("main", std::move(sheet));
}

void button(author::Archive& a) {
    const auto label = node("label", "Label");
    ui::Binding text;
    text.target = "prop:text";
    text.path = ".label";
    label->bindings = {text};
    const auto root = node("button", "Button", {{"width", 320}, {"height", 44}, {"align-items", "center"}, {"justify-content", "center"}});
    root->children = {label};
    a.document.root = root;

    ui::Component c;
    ui::Param param;
    param.name = "label";
    param.type = ui::ValueType::kString;
    param.default_value = Value("Button");
    c.params = {param};
    ui::SignalDef clicked;
    clicked.name = "clicked";
    c.signals = {clicked};
    a.document.component = std::move(c);
}

}  // namespace

author::Archive make_document(Template t, const std::string& document_id, const std::string& display_name) {
    author::Archive a;
    a.manifest = new_manifest(document_id, t == Template::blank_component || t == Template::button_component, display_name);
    switch (t) {
        case Template::blank_screen: a.document.root = full_root({}); break;
        case Template::menu_screen: menu(a); break;
        case Template::blank_component:
            a.document.root = node("root", "Box");
            a.document.component = ui::Component{};
            break;
        case Template::button_component: button(a); break;
    }
    return a;
}

}  // namespace mason::editor::uidoc
