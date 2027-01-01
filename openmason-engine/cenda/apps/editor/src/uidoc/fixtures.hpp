// The game a document runs against in the editor: data and answers from a fixture, with nothing behind them. It offers every contract the
// document declares, and remembers each call.
#pragma once

#include "contracts.hpp"
#include "ui_host/assets_in_use.hpp"
#include "uidoc/paint_objects.hpp"
#include "uidoc/ui_document.hpp"

#include <deque>

namespace mason::editor::uidoc {

using ui::host::AssetsInUse, ui::host::SheetPtr, ui::host::with_fallback;

inline constexpr std::string_view kFixtureEntry = "editor/fixtures.json";

class Fixtures {
public:
    struct Call {
        std::string action;
        ui::Value args;
        ui::CallSite site;
    };

    // Throws std::invalid_argument with everything that is wrong with it.
    Fixtures(const ui::Value& fixture, const author::Requirements& needs);
    static std::shared_ptr<Fixtures> parse(std::string_view json, std::string_view entry, const author::Requirements& needs);
    static std::shared_ptr<Fixtures> of(const author::Archive& document);  // its own (editor/fixtures.json), or an empty one
    Fixtures(const Fixtures&) = delete;
    Fixtures& operator=(const Fixtures&) = delete;

    const std::vector<Call>& calls() const { return calls_; }

    // Data. A change reaches the document at once. False: there is no such root. Throws std::invalid_argument for a value its type does not take.
    std::optional<ui::DataState> state(std::string_view root) const;
    bool set(std::string_view root, ui::DataState state);
    bool set(std::string_view root, ui::Value value) { return set(root, ui::DataState::ready(std::move(value))); }

    // Ends the oldest call of an action that waits; the document hears of it at the next drain.
    bool release(std::string_view action, ui::Value result);
    bool release_failure(std::string_view action, const std::string& message);
    std::size_t held(std::string_view action) const;
    int drain();  // once a frame

    // What it offers, and what a document needs beyond that: contracts, features, data roots nobody provides or it does not declare.
    author::HostProfile profile() const;
    std::vector<ui::Finding> activation(const author::Archive& document, AssetsInUse& assets) const;

    // --- For the document that runs on it ---
    struct Listener {
        std::function<void(const ui::Value& batch)> changed;                       // as Scope::changed takes it
        std::function<void(std::int64_t token, const ui::Value& outcome)> complete;
    };
    void connect(Listener listener) { listener_ = std::move(listener); }
    ui::Value answer(std::string_view question, const ui::Value& about);  // "root", "action", "state", ...
    static bool answers(std::string_view question);

private:
    struct Root {
        author::Fixture::Root def;
        ui::DataState state;
        bool observed = false;
    };
    struct Held {
        std::string action;
        std::int64_t token;
    };
    Root* find(std::string_view root);
    ui::Value start(const ui::Value& call);
    bool settle(std::string_view action, ui::Value outcome);

    author::Requirements needs_;
    std::vector<Root> roots_;
    std::vector<author::Fixture::Action> actions_;
    std::vector<Call> calls_;
    std::deque<Held> held_;
    std::vector<std::pair<std::int64_t, ui::Value>> done_;  // since the last drain
    Listener listener_;
};

}  // namespace mason::editor::uidoc
