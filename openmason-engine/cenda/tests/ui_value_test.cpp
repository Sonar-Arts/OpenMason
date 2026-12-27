// UI runtime values: equality, the CL encoding, Java-shaped numbers.
#include "value.hpp"

#include <cstdio>
#include <stdexcept>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

Value round_trip(const Value& v) {
    std::vector<uint8_t> bytes;
    encode(v, bytes);
    std::size_t at = 0;
    Value back = decode(bytes, at);
    CHECK(at == bytes.size());
    for (std::size_t cut = 0; cut < bytes.size(); cut++) {  // every truncation is refused, none reads past the end
        std::size_t from = 0;
        bool threw = false;
        try { decode(std::span(bytes).first(cut), from); } catch (const std::runtime_error&) { threw = true; }
        CHECK(threw);
    }
    return back;
}
}  // namespace

int main() {
    const Value nested(Object{{"a", Array{1, true, Value(), "x"}}, {"b", Object{{"c", 2.5}}}});
    CHECK(round_trip(nested) == nested);
    CHECK(round_trip(Value()) == Value() && round_trip("\xC3\xA4") == Value("\xC3\xA4"));
    CHECK(Value(Object{{"x", 1}, {"y", 2}}) == Value(Object{{"y", 2}, {"x", 1}}));
    CHECK(!(Value(Array{1, 2}) == Value(Array{2, 1})) && !(Value(1) == Value(true)) && !(Value("") == Value()));
    CHECK(nested.field("b")->field("c")->number() != nullptr && nested.field("z") == nullptr && Value(1).field("a") == nullptr);
    CHECK(nested.type_name() == "object" && Value().type_name() == "null");
    // The exact bytes cenda/lua_host.h defines and Java's LuaValueWriter writes: a map's key is a whole string value.
    std::vector<uint8_t> bytes;
    encode(Object{{"k", true}}, bytes);
    CHECK((bytes == std::vector<uint8_t>{0x07, 1, 0, 0, 0, 0x05, 1, 0, 0, 0, 'k', 0x02}));
    std::size_t at = 0;
    const uint8_t huge[] = {0x06, 0xFF, 0xFF, 0xFF, 0x7F};  // an array of two billion values in five bytes
    bool threw = false;
    try { decode(huge, at); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);
    // Expected texts are java.lang.Double/Float.toString's.
    CHECK(java_text(12.5) == "12.5" && java_text(3.0) == "3.0" && java_text(0.0) == "0.0" && java_text(0.1f) == "0.1");
    CHECK(java_text(1e7) == "1.0E7" && java_text(1.5e-5) == "1.5E-5" && java_text(9999999.0) == "9999999.0" && java_text(0.001) == "0.001");
    CHECK(is_integral(-4) && !is_integral(0.5) && !is_integral(1e17));
    if (failures == 0) std::puts("ui_value: ok");
    return failures == 0 ? 0 : 1;
}
