#include "agent/args.hpp"
#include "agent/script_desk.hpp"
#include "agent/services.hpp"
#include "script/library.hpp"

namespace mason::editor::agent {

namespace {

using script::Library;

class Scripts {
public:
    explicit Scripts(const Services& s) : main_(s.main), desk_(s.scripts) {}

    Reply list() const {
        const Library all = library();
        Array scripts;
        for (const Library::Entry& e : all.list()) {
            scripts.push_back(Object{{"name", e.name}, {"language", e.language}, {"sizeBytes", e.bytes}, {"modifiedMillis", e.changed}, {"example", e.example}});
        }
        return Object{{"directory", to_utf8(all.folder())}, {"scripts", std::move(scripts)}};
    }

    Reply read(const Value& args) const {
        const std::string name = need_text(args, "name");
        std::string source = library().read(name);
        return Object{{"name", Library::checked(name)}, {"language", Library::language_of(Library::checked(name))}, {"source", std::move(source)}};
    }

    Reply save(const Value& args) const {
        const std::string name = need_text(args, "name");
        const Library all = library();
        all.save(name, need_text(args, "source"), flag_or(args, "overwrite", false));
        return Object{{"ok", true}, {"name", Library::checked(name)}, {"directory", to_utf8(all.folder())}};
    }

    Reply remove(const Value& args) const {
        const std::string name = need_text(args, "name");
        library().remove(name);
        return Object{{"ok", true}, {"deleted", Library::checked(name)}};
    }

    Reply open_window(const Value& args) const {
        std::string name;
        if (const auto wanted = text_of(args, "script")) {
            name = Library::checked(*wanted);
            library().read(name);  // it has to be there
        }
        if (!desk_ || !main_.run([&] { return desk_->show_window(name); })) throw Refusal("Scripting window unavailable — is the UI running?");
        return Object{{"ok", true}, {"visible", true}};
    }

private:
    Library library() const {
        if (!desk_) throw Refusal("Editor not initialized");
        return Library(main_.run([&] { return desk_->library(); }));
    }

    MainThread& main_;
    ScriptDesk* desk_;
};

}  // namespace

ToolGroup script_library_tools(const Services& s) {
    ToolGroup g = contract_group("scripting.library");
    const Scripts all(s);
    g.handle("script_list", [all](const Value&) { return all.list(); });
    g.handle("script_read", [all](const Value& a) { return all.read(a); });
    g.handle("script_save", [all](const Value& a) { return all.save(a); });
    g.handle("script_delete", [all](const Value& a) { return all.remove(a); });
    g.handle("scripting_open_window", [all](const Value& a) { return all.open_window(a); });
    return g;
}

}  // namespace mason::editor::agent
