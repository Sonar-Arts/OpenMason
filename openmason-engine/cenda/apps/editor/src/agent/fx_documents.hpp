// The FX documents of agents, by their id: the name of the system. In memory until they are saved, each with its undo history; used from any thread.
#pragma once

#include "agent/args.hpp"
#include "agent/fx_desk.hpp"
#include "agent/services.hpp"
#include "omformat/omfx.hpp"

#include <deque>

namespace mason::editor::agent {

class FxDocuments {
public:
    using DocumentPtr = std::shared_ptr<const fx::omfx::Document>;
    static constexpr std::size_t kMostSteps = 64;

    explicit FxDocuments(const Services& s) : main_(s.main), files_(s.files), desk_(s.fx) {}

    Reply presets() const;
    Reply create(const Value& args);
    Reply open(const Value& args);  // a library of version 1 becomes a document for each effect
    Reply documents() const;
    Reply get(const Value& args) const;
    Reply set(const Value& args);    // of all it says or of none
    Reply sprite(const Value& args);
    Reply undo(const Value& args);
    Reply save(const Value& args);
    Reply export_document(const Value& args) const;
    Reply close(const Value& args);

    DocumentPtr document(const Value& args) const;  // "id", which may be left out when there is only one

private:
    struct Session {
        std::string id;
        DocumentPtr now;
        fs::path file;  // empty: none of its own
        bool unsaved = false;
        std::string origin;  // "new", "preset:campfire", "file", "migrated-v1:old.omfx"
        std::vector<DocumentPtr> undo, redo;  // the latest last
    };
    std::vector<Session>::const_iterator find(const std::string& id) const;
    const Session& session(const Value& args) const;
    Session& session(const Value& args) { return const_cast<Session&>(std::as_const(*this).session(args)); }
    static Fields about(const Session& s);
    static void commit(Session& s, fx::omfx::Document next);

    MainThread& main_;
    FileWriter& files_;
    FxDesk* desk_;
    mutable std::mutex mutex_;
    std::vector<Session> open_;  // in the order they were opened
};

}  // namespace mason::editor::agent
