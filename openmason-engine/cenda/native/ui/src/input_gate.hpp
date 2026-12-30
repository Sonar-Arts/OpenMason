// The input part of showing a document (docs/ui-program/ui-input.md): what it needs of its host, in a language, that the host lacks. A host
// refuses a screen while there is anything; it is never shown with input quietly missing.
#pragma once

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

class Instance;

// One unmet need. `capability` is an InputCapability by name, `element` the key of the first element that needs it.
struct Block {
    std::string capability, element, reason;
};
using Capabilities = std::set<std::string, std::less<>>;

// `tag`: a BCP 47 tag as Java's Locale.toLanguageTag writes it.
std::vector<Block> unmet_input(Instance& ui, std::string_view tag, const Capabilities& host);

// Asked every frame: looks again only when the language, the host or the number of elements is another one.
class InputGate {
public:
    const std::vector<Block>& poll(Instance& ui, std::string_view tag, const Capabilities& host);

private:
    std::string tag_;
    Capabilities host_;
    std::size_t elements_ = 0;  // a document has at least one
    std::vector<Block> blocks_;
};

}  // namespace mason::ui
