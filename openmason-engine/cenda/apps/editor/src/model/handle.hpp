// Owns an object of the engine's C ABI.
#pragma once

#include <memory>

namespace mason::editor {

template <auto Destroy>
struct Destroyer {
    template <typename T>
    void operator()(T* p) const {
        Destroy(p);
    }
};
template <typename T, auto Destroy>
using Handle = std::unique_ptr<T, Destroyer<Destroy>>;

}  // namespace mason::editor
