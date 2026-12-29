// What the C functions share (abi.cpp, rig_abi.cpp).
#pragma once

#include "model.hpp"

#include <algorithm>
#include <new>
#include <type_traits>

struct med_model : mason::edit::Model {
    using Model::Model;
    std::vector<med_face_winding> winding;
    std::vector<mason::edit::Shading::Summary> shadings;  // the strings of the last summary
};
struct med_snapshot : mason::edit::Snapshot {};

namespace mason::edit {

extern thread_local std::string t_error;

// Runs a call. What it throws becomes a code (null for a pointer) and med_last_error.
template <typename F>
auto guarded(F&& body) -> decltype(body()) {
    using Result = decltype(body());
    int32_t code;
    try {
        t_error.clear();
        return body();
    } catch (const Refused& e) {
        t_error = e.what();
        code = e.code;
    } catch (const std::bad_alloc&) {
        t_error = "out of memory";
        code = MED_ERR_MEMORY;
    } catch (const std::exception& e) {
        t_error = e.what();
        code = MED_ERR_ARG;
    }
    if constexpr (std::is_pointer_v<Result>) {
        return nullptr;
    } else if constexpr (!std::is_void_v<Result>) {
        return static_cast<Result>(code);
    }
}

inline void need(bool ok, const char* what) {
    if (!ok) throw Refused(MED_ERR_ARG, what);
}

template <typename T>
std::span<const T> given(const T* data, int64_t count) {
    need(count >= 0 && (count == 0 || data != nullptr), "a null array, or a negative count");
    return {data, static_cast<size_t>(count)};
}

// An edit of the model, reported into the caller's change.
template <typename F>
int32_t edit_model(med_model* m, med_change* change, F&& body) {
    return guarded([&]() -> int32_t {
        need(m != nullptr, "no model");
        if (change != nullptr) *change = {};
        med_change unseen{};
        return body(change != nullptr ? *change : unseen);
    });
}

}  // namespace mason::edit
