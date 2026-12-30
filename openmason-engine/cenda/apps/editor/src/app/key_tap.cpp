#include "app/key_tap.hpp"

#include "mason/platform.h"

namespace mason::editor {

namespace {
std::vector<KeyTap*> g_taps;
}

KeyTap::KeyTap() { g_taps.push_back(this); }
KeyTap::~KeyTap() { std::erase(g_taps, this); }

void KeyTap::tell(const mpl_event& e) {
    if (g_taps.empty()) return;
    if (e.type == MPL_EVENT_KEY) {
        const Key k{mpl_layout_key(e.a, e.b), e.c, e.d};
        for (KeyTap* const t : g_taps) t->keys.push_back(k);
    } else if (e.type == MPL_EVENT_CHARACTER) {
        for (KeyTap* const t : g_taps) t->characters.push_back(static_cast<char32_t>(e.a));
    }
}

}  // namespace mason::editor
