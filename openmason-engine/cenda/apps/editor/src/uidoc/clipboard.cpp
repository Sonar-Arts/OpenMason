#include "uidoc/clipboard.hpp"

#include "assets.hpp"
#include "omui.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/node_commands.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <array>

namespace mason::editor::uidoc {

namespace {

constexpr std::string_view kPrefix = "OPENMASON-UI-ELEMENTS/1:";
constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::string_view part = bytes.substr(i, 3);
        std::uint32_t n = 0;
        for (std::size_t k = 0; k < 3; k++) n = n << 8 | (k < part.size() ? static_cast<unsigned char>(part[k]) : 0u);
        for (std::size_t k = 0; k < 4; k++) out += k <= part.size() ? kDigits[n >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

// None when it is no base64. The "=" at the end may be missing, but not some of them.
std::optional<std::string> from_base64(std::string_view text) {
    const std::size_t end = text.find('=');
    if (end != std::string_view::npos) {
        if (text.size() % 4 != 0 || text.size() - end > 2 || text.find_first_not_of('=', end) != std::string_view::npos) return std::nullopt;
        text = text.substr(0, end);
    }
    if (text.size() % 4 == 1) return std::nullopt;
    std::string out;
    std::uint32_t n = 0;
    int bits = 0;
    for (const char c : text) {
        const std::size_t digit = kDigits.find(c);
        if (digit == std::string_view::npos) return std::nullopt;
        n = n << 6 | static_cast<std::uint32_t>(digit);
        if ((bits += 6) >= 8) out += static_cast<char>(n >> (bits -= 8) & 255);
    }
    return out;
}

}  // namespace

std::optional<author::Archive> copy_elements(const author::Archive& doc, const Keys& keys) {
    const NodePtr& root = doc.document.root;
    Keys ids = topmost(*root, document_nodes(keys));
    std::erase(ids, root->id);
    if (ids.empty()) return std::nullopt;

    auto holder = std::make_shared<ui::Node>(*make_node("clipboard_root", "Box"));
    for (const std::string& id : ids) holder->children.push_back(find(root, id));

    author::Archive out;
    out.manifest = new_manifest("openmason:clipboard", false, "Clipboard");
    out.document.root = holder;
    out.dependencies.rows = doc.dependencies.rows;
    const author::Ids needed = author::closure(doc, author::referenced(out), true);
    std::erase_if(out.dependencies.rows, [&](const author::Dependency& d) { return !needed.contains(d.id); });
    for (const author::Dependency& d : out.dependencies.rows) {
        if (const auto bytes = doc.assets.find(d.entry.value_or("")); bytes != doc.assets.end()) out.assets.insert(*bytes);
    }
    author::infer_features(out);
    return out;
}

std::string to_text(const author::Archive& payload) {
    try {
        return std::string(kPrefix) + base64(author::write_omui(payload));
    } catch (const ui::FormatError&) {
        return "";
    }
}

std::optional<author::Archive> elements_from_text(std::string_view text) {
    if (!text.starts_with(kPrefix)) return std::nullopt;
    text.remove_prefix(kPrefix.size());
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.remove_suffix(1);
    const std::optional<std::string> bytes = from_base64(text);
    if (!bytes) return std::nullopt;
    try {
        return author::read_omui(*bytes).archive;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

Command paste(author::Archive payload, const Place& at) {
    const std::size_t count = payload.document.root->children.size();
    std::string label = count == 1 ? "Paste element" : "Paste " + std::to_string(count) + " elements";
    return {std::move(label), [payload = std::make_shared<const author::Archive>(std::move(payload)), at](Edit& e) {
                require_container(e.require(at.parent), at.slot);
                for (const author::Dependency& row : payload->dependencies.rows) {
                    const auto bytes = payload->assets.find(row.entry.value_or(""));
                    ensure(e, row, bytes == payload->assets.end() ? nullptr : &bytes->second);
                }
                const Keys all = ids(*e.root());
                Names taken(all.begin(), all.end()), taken_names = names(*e.root());
                Place to = at;
                e.selection.clear();
                for (const NodePtr& n : payload->document.root->children) {
                    std::map<std::string, std::string> renamed;
                    const NodePtr copy = remapped(*n, taken, taken_names, renamed);
                    e.set_root(insert(e.root(), to, copy));
                    if (to.index != kLast) to.index++;
                    e.selection.push_back(copy->id);
                }
            }};
}

}  // namespace mason::editor::uidoc
