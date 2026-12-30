// Bindings, key edges, mouse buttons (mip_*) and the fixed step (mfs_*) against what the Java they replaced answered (OpenMason #221).

#include "mason/fixed_step.h"
#include "mason/input.h"
#include "recorded.hpp"

#include <array>
#include <memory>

using namespace recorded;
using Words = std::vector<std::string>;

namespace {

const std::string kFixtures = PLATFORM_FIXTURES "/";

struct Free {
    void operator()(mip_map* m) const { mip_map_destroy(m); }
    void operator()(mip_keys* k) const { mip_keys_destroy(k); }
};
using Map = std::unique_ptr<mip_map, Free>;

Map actions(int count) {
    std::vector<std::string> ids;
    for (int i = 0; i < count; ++i) ids.push_back("act." + std::to_string(i));
    std::vector<const char*> names;
    for (const std::string& id : ids) names.push_back(id.c_str());
    return Map(mip_map_create(names.data(), count));
}

std::vector<mip_chord> chords(const std::string& s) {
    std::vector<mip_chord> out;
    if (s == "-") return out;
    for (const std::string& c : split(s, ',')) {
        const Words parts = split(c, ':');
        out.push_back({number(parts[0]), number(parts[1])});
    }
    return out;
}

std::vector<int32_t> buttons(const std::string& s) {
    std::vector<int32_t> out;
    if (s != "-") {
        for (const std::string& b : split(s, ',')) out.push_back(number(b));
    }
    return out;
}

void set_keys(mip_map* m, int action, const std::string& s) {
    const auto c = chords(s);
    CHECK(mip_map_set_keys(m, action, c.data(), static_cast<int32_t>(c.size())) == MIP_OK);
}

void maps() {
    Map map;
    std::string id, text, wire;
    int asked = -1;
    const auto read = [&] {
        if (!id.empty()) CHECK(mip_map_read(map.get(), id.c_str(), text.c_str()) == MIP_OK);
        id.clear(), text.clear();
    };
    replay(kFixtures + "action_map.txt", ' ', [&](const Words& w, const std::string& line) {
        if (w[0] == "map") {
            map = actions(number(w[1]));
            asked = -1;
        } else if (w[0] == "keys") {
            set_keys(map.get(), number(w[1]), w[2]);
        } else if (w[0] == "pads") {
            const auto b = buttons(w[2]);
            CHECK(mip_map_set_buttons(map.get(), number(w[1]), b.data(), static_cast<int32_t>(b.size())) == MIP_OK);
        } else if (w[0] == "read" || w[0] == "read-end") {
            read();
            if (w.size() > 1) id = w[1];
        } else if (w[0] == "entry") {
            text += line.substr(6) + '\n';
        } else if (w[0] == "bound") {
            const int action = number(w[1]);
            std::array<mip_chord, 8> k{};
            std::array<int32_t, 8> b{};
            const auto keys = chords(w[2]);
            const auto pads = buttons(w[3]);
            CHECK(mip_map_keys(map.get(), action, k.data(), 8) == static_cast<int32_t>(keys.size()));
            CHECK(mip_map_buttons(map.get(), action, b.data(), 8) == static_cast<int32_t>(pads.size()));
            for (std::size_t i = 0; i < keys.size(); ++i) CHECK(k[i].key == keys[i].key && k[i].modifiers == keys[i].modifiers);
            for (std::size_t i = 0; i < pads.size(); ++i) CHECK(b[i] == pads[i]);
        } else if (w[0] == "wire") {
            const Words at = split(line.substr(5), '|');
            const int action = number(at[0].substr(4));
            if (action != asked) {
                CHECK(wire.empty());  // everything it said before was in the recording
                wire = mip_map_text(map.get(), action);
                asked = action;
            }
            CHECK(wire.starts_with(at[1] + '\n'));
            wire.erase(0, at[1].size() + 1);
        } else if (w[0] == "key") {
            CHECK(mip_map_for_key(map.get(), number(w[1]), number(w[2])) == number(w[3]));
        } else if (w[0] == "pad") {
            CHECK(mip_map_for_button(map.get(), number(w[1])) == number(w[2]));
        } else {
            CHECK(!"known");
        }
    });

    const char* const twice[] = {"a", "a"};
    CHECK(!mip_map_create(twice, 2));
    const Map a = actions(2), b(mip_map_copy(a.get()));
    CHECK(mip_map_equal(a.get(), b.get()));
    CHECK(mip_map_read(b.get(), "act.1", "key:65+\nkey:+\n") == MIP_OK);  // Java threw at the second
    CHECK(!mip_map_equal(a.get(), b.get()) && std::string(mip_map_text(b.get(), 1)) == "key:65\n");
    CHECK(mip_map_read(b.get(), "act.1", "") == MIP_OK && mip_map_equal(a.get(), b.get()));
    CHECK(mip_map_set_keys(b.get(), 2, nullptr, 0) == MIP_ERR_ARG && mip_map_set_keys(b.get(), -1, nullptr, 0) == MIP_ERR_ARG);
}

void edges() {
    std::array<uint8_t, MIP_KEY_COUNT> down{}, masked{};
    std::unique_ptr<mip_keys, Free> keys;
    Map map;
    const auto at = [](const std::string& s) { return static_cast<std::size_t>(number(s)); };
    replay(kFixtures + "key_edges.txt", ' ', [&](const Words& w, const std::string&) {
        const auto k = w.size() > 1 ? number(w[1]) : 0;
        if (w[0] == "keys") {
            down.fill(0);
            masked.fill(0);
            keys.reset(mip_keys_create(down.data(), [](void* m, int32_t key) -> int32_t { return static_cast<uint8_t*>(m)[key]; }, masked.data()));
            map = actions(4);
        } else if (w[0] == "bind") {
            set_keys(map.get(), k, w[2]);
        } else if (w[0] == "down") {
            down[at(w[1])] = w[2] == "1";
        } else if (w[0] == "mask") {
            masked[at(w[1])] = w[2] == "1";
        } else if (w[0] == "once") {
            CHECK(mip_key_pressed(keys.get(), k) == number(w[2]));
        } else if (w[0] == "is") {
            CHECK(mip_key_down(keys.get(), k) == number(w[2]));
        } else if (w[0] == "physical") {
            CHECK((k >= 0 && k < MIP_KEY_COUNT && down[at(w[1])]) == (w[2] == "1"));
        } else if (w[0] == "reset") {
            mip_key_forget(keys.get(), k);
        } else if (w[0] == "action-once") {
            CHECK(mip_action_pressed(keys.get(), map.get(), k) == number(w[2]));
        } else if (w[0] == "action-held") {
            CHECK(mip_action_down(keys.get(), map.get(), k) == number(w[2]));
        } else if (w[0] == "action-reset") {
            mip_action_forget(keys.get(), map.get(), k);
        } else {
            CHECK(!"known");
        }
    });
}

void mouse() {
    mip_buttons b{};
    replay(kFixtures + "mouse_buttons.txt", ' ', [&](const Words& w, const std::string&) {
        if (w[0] == "on-button") {
            mip_buttons_event(&b, number(w[1]), number(w[2]));
        } else if (w[0] == "clear") {
            mip_buttons_clear(&b);
        } else {
            const int32_t i = number(w[1]);
            CHECK((i >= 0 && i < MIP_BUTTON_COUNT && b.down[i]) == (w[2] == "1"));
        }
    });
}

void steps() {
    mfs_step s{};
    replay(kFixtures + "timing.txt", ' ', [&](const Words& w, const std::string&) {
        if (w[0] == "step") {
            CHECK(mfs_init(&s, number<int64_t>(w[1]), number(w[2])) == 0);
        } else if (w[0] == "advance") {
            CHECK(mfs_advance(&s, number<int64_t>(w[1])) == number<int64_t>(w[2]));
        } else if (w[0] == "take") {
            CHECK(mfs_take(&s) == number(w[1]));
        } else if (w[0] == "pending") {
            CHECK(mfs_ready(&s) == number(w[1]) && same(mfs_fraction(&s), real64(w[2])) && s.waiting == number<int64_t>(w[3]));
        } else if (w[0] == "reset-at") {
            mfs_restart(&s, number<int64_t>(w[1]));
        } else if (w[0] == "reset") {
            s.waiting = 0, s.started = 0;
        }  // the rest is mason/platform.h's
    });
    CHECK(mfs_init(&s, 0, 5) != 0 && mfs_init(&s, 1, 0) != 0);
}

}  // namespace

int main() {
    CHECK(mip_abi_version() == MIP_ABI_VERSION && mfs_abi_version() == MFS_ABI_VERSION);
    maps();
    edges();
    mouse();
    steps();
    return failures ? 1 : 0;
}
