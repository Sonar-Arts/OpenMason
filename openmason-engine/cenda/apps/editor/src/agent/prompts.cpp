#include "agent/prompts.hpp"

#include "agent/args.hpp"

namespace mason::editor::agent {

std::optional<Value> confirm(ApprovalGate* gate, Approval approval, int timeout_seconds) {
    const auto declined = [](std::string_view reason, std::string_view message) -> std::optional<Value> {
        return Value(Object{{"opened", false}, {"reason", reason}, {"message", message}});
    };
    if (!gate) return declined("approval_unavailable", "the Open Mason UI is not running — this needs a human to approve");
    const int seconds = timeout_seconds <= 0 ? 60 : std::min(timeout_seconds, 240);
    switch (gate->ask(std::move(approval), std::chrono::seconds(seconds))) {
        case Decision::approved: return std::nullopt;
        case Decision::busy: return declined("busy", "another confirmation dialog is already open in Open Mason — retry shortly");
        case Decision::timeout: return declined("timeout", "the request timed out without a user decision");
        case Decision::declined: break;
    }
    return declined("user_declined", "the user declined the request");
}

}  // namespace mason::editor::agent
