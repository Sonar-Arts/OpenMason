#include "input_gate.hpp"

#include "instance.hpp"

#include <algorithm>

namespace mason::ui {

namespace {

using Words = std::set<std::string_view>;
const Words kTypedWithIme{"zh", "ja", "ko"};
const Words kRightToLeft{"ar", "he", "iw", "fa", "ur", "ps", "yi", "dv", "ug"};
// Latin script (Latin-1 or Latin Extended, which fonts commonly cover).
const Words kLatin{"", "en", "de", "fr", "es", "it", "pt", "nl", "da", "sv", "no", "nb", "nn", "fi", "is", "ga", "ca", "eu", "gl", "af", "id", "ms", "sw", "tl", "fil",
    "et", "lv", "lt", "pl", "cs", "sk", "sl", "hr", "bs", "hu", "ro", "tr", "az", "vi", "sq", "mt", "cy", "eo", "la", "zu", "xh", "yo"};
// Filters that keep a field to characters of the ASCII range.
const Words kNarrowFilters{"ascii", "digits", "integer", "decimal"};

}  // namespace

std::vector<Block> unmet_input(Instance& ui, std::string_view tag, const Capabilities& host) {
    std::string_view language = tag.substr(0, tag.find('-'));
    if (language == "und") language = {};
    std::vector<Block> out;
    for (const Element* e : ui.elements()) {
        const auto need = [&](const char* capability) {
            if (host.contains(capability) || std::ranges::find(out, capability, &Block::capability) != out.end()) return;
            out.push_back({capability, e->key, std::string(capability) + " is needed by " + e->key + " in " + std::string(tag) + " and this host does not provide it"});
        };
        const bool field = e->is("TextField"), text = field || e->is("Label");
        if (field) {
            need("KEYBOARD");
            need("TEXT_INPUT");
            need("CLIPBOARD");
            // Any character can be typed or pasted, and the game font has no emoji or CJK glyphs: they would draw as boxes.
            const std::string* filter = e->prop("inputFilter").string();
            if (filter == nullptr || !kNarrowFilters.contains(*filter)) {
                need("TEXT_INPUT_SUPPLEMENTARY");
                need("FONT_FALLBACK");
            }
            if (kTypedWithIme.contains(language)) need("IME_COMPOSITION");
        }
        if (text && kRightToLeft.contains(language)) {
            need("RTL_TEXT");
            need("COMPLEX_SHAPING");
        }
        if (text && !kLatin.contains(language)) need("FONT_FALLBACK");
        if (e->flag("draggable")) need("POINTER");
    }
    return out;
}

const std::vector<Block>& InputGate::poll(Instance& ui, std::string_view tag, const Capabilities& host) {
    const std::size_t elements = ui.elements().size();
    if (tag != tag_ || host != host_ || elements != elements_) {
        blocks_ = unmet_input(ui, tag, host);
        tag_ = tag, host_ = host, elements_ = elements;
    }
    return blocks_;
}

}  // namespace mason::ui
