// What agents can read: the guides of describe_api and the packs of knowledge (agent/guide, agent/knowledge, and those of plugins).
#pragma once

#include "agent/tool.hpp"

namespace mason::editor::agent {

struct Pages {
    struct Page {
        std::string id, text;
    };
    std::vector<Page> pages;

    static Pages guides();
    static Pages knowledge();
    std::vector<std::string> ids() const;
    // Throws Refusal, which lists them.
    const std::string& page(std::string_view id) const;
    std::string index() const;                               // a line for each
    std::string search(std::string_view words, int most) const;  // the sections ("## ") with most of the words, best first
};

// Both groups. libalex: searches this machine's library; empty when there is none, and then nor is its tool.
ToolGroup knowledge_tools(Pages packs, std::function<std::string(const std::string& query, const std::string& collection, int most)> libalex = {});
void handle_guide(ToolGroup& meta, Pages guides);  // describe_api

}  // namespace mason::editor::agent
