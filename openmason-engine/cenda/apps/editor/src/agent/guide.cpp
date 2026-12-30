#include "agent/guide.hpp"

#include "agent/args.hpp"
#include "core/embedded.hpp"
#include "core/files.hpp"

#include <algorithm>
#include <memory>

namespace mason::editor::agent {

namespace {

constexpr const char* kGuides[] = {"overview", "projects", "parts", "face_textures", "bones", "skinning", "attachments", "recipes",
                                   "saving", "ui_editor", "texture_editor", "animation", "scripting", "particles", "character", "animgraph"};
constexpr const char* kKnowledge[] = {"modeling_fundamentals", "texturing_pixel_art", "animation_practices", "tool_workflows", "pitfalls", "formats_conventions"};

Pages embedded(std::string_view folder, std::span<const char* const> ids) {
    Pages out;
    for (const char* const id : ids) {
        const auto text = embedded_file("/agent/" + std::string(folder) + "/" + id + ".md");
        if (!text) throw std::logic_error("no page " + std::string(id));
        out.pages.push_back({id, std::string(*text)});
    }
    return out;
}

std::string trimmed(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (std::size_t at = 0; at <= text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::vector<std::string> sections_of(std::string_view text) {
    std::vector<std::string> out(1);
    for (const std::string_view line : lines_of(text)) {
        if (line.starts_with("## ") && !out.back().empty()) out.emplace_back();
        out.back().append(line) += '\n';
    }
    return out;
}

// Every place of a name or an enum of the contract that lists the pages.
void list_pages(Tool& tool, const Pages& pages) {
    Array ids;
    for (const std::string& id : pages.ids()) ids.push_back(id);
    tool.schema.find("properties")->find("topic")->set("enum", std::move(ids));
}

}  // namespace

Pages Pages::guides() { return embedded("guide", kGuides); }
Pages Pages::knowledge() { return embedded("knowledge", kKnowledge); }

std::vector<std::string> Pages::ids() const {
    std::vector<std::string> out;
    for (const Page& p : pages) out.push_back(p.id);
    return out;
}

const std::string& Pages::page(std::string_view id) const {
    const auto at = std::ranges::find(pages, lower(trimmed(id)), &Page::id);
    if (at == pages.end()) throw invalid_choice("topic", id, ids());
    return at->text;
}

std::string Pages::index() const {
    std::string out = "Knowledge packs (call knowledge {topic:\"<name>\"} for one, {query:\"...\"} to search across all):\n";
    for (const Page& p : pages) {
        std::string first;
        for (std::string_view line : lines_of(p.text)) {
            line.remove_prefix(std::min(line.find_first_not_of('#'), line.size()));
            if (first = trimmed(line); !first.empty()) break;
        }
        out += "- " + p.id + ": " + first + "\n";
    }
    return out;
}

std::string Pages::search(std::string_view query, int most) const {
    std::vector<std::string> words(1);
    for (const char c : lower(query)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') words.back() += c;
        else if (!words.back().empty()) words.emplace_back();
    }
    struct Hit {
        int score;
        const std::string* page;
        std::string section;
    };
    std::vector<Hit> hits;
    for (const Page& p : pages) {
        for (std::string& section : sections_of(p.text)) {
            const std::string text = lower(section);
            int score = 0;
            for (const std::string& w : words) {
                if (w.size() < 2) continue;
                for (std::size_t at = 0; (at = text.find(w, at)) != std::string::npos; at += w.size()) ++score;
            }
            if (score > 0) hits.push_back({score, &p.id, std::move(section)});
        }
    }
    if (hits.empty()) {
        std::string known;
        for (const Page& p : pages) known += (known.empty() ? "" : ", ") + p.id;
        return "No knowledge sections match '" + std::string(query) + "'. Packs: [" + known + "] — try a topic directly.";
    }
    std::ranges::stable_sort(hits, std::greater{}, &Hit::score);
    std::string out;
    for (std::size_t i = 0; i < std::min(hits.size(), static_cast<std::size_t>(std::clamp(most, 1, 8))); ++i) {
        out += "[" + *hits[i].page + "]\n" + trimmed(hits[i].section) + "\n\n";
    }
    return trimmed(out);
}

ToolGroup knowledge_tools(Pages given, std::function<std::string(const std::string&, const std::string&, int)> libalex) {
    ToolGroup group = contract_group("core.knowledge");
    const auto packs = std::make_shared<const Pages>(std::move(given));
    list_pages(group.tool("knowledge"), *packs);
    group.handle("knowledge", [packs](const Value& args) {
        if (const auto topic = text_of(args, "topic")) return Reply::words(packs->page(*topic));
        if (const auto query = text_of(args, "query")) return Reply::words(packs->search(*query, int_or(args, "limit", 4)));
        return Reply::words(packs->index());
    });
    if (libalex) {
        ToolGroup search = contract_group("core.knowledge.libalex");
        search.handle("knowledge_search", [libalex = std::move(libalex)](const Value& args) {
            return Reply::words(libalex(need_text(args, "query"), text_of(args, "collection").value_or(""), int_or(args, "limit", 5)));
        });
        group.tools.push_back(std::move(search.tools.front()));
    }
    return group;
}

void handle_guide(ToolGroup& meta, Pages given) {
    const auto guides = std::make_shared<const Pages>(std::move(given));
    Tool& tool = meta.tool("describe_api");
    list_pages(tool, *guides);
    std::string more;
    for (const std::string& id : guides->ids()) {
        if (!std::ranges::contains(kGuides, std::string_view(id))) more += (more.empty() ? "" : ", ") + id;
    }
    if (!more.empty()) tool.description += " Plugin topics: " + more + ".";
    tool.run = [guides](const Value& args) { return Reply::words(guides->page(text_of(args, "topic").value_or("overview"))); };
}

}  // namespace mason::editor::agent
