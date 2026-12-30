// The mpr_* functions' error text and the end of the road for exceptions.
#pragma once

#include "mason/program.h"

#include <cstdint>
#include <exception>
#include <string>

namespace mason::program {

void set_error(const std::string& text);
void clear_error();

inline int32_t fail(int32_t code, const std::string& why) {
    set_error(why);
    return code;
}

// Only memory runs out in here.
template <typename F>
int32_t guarded(F&& f) {
    try {
        return f();
    } catch (const std::exception& e) {
        return fail(MPR_ERR_MEMORY, e.what());
    }
}

template <typename F>
auto guarded_pointer(F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const std::exception& e) {
        set_error(e.what());
        return nullptr;
    }
}

}  // namespace mason::program
