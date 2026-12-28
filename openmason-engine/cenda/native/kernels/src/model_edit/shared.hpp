// A value that copies share until one of them is changed: undo steps hold every part, and an edit changes one.
#pragma once

#include <memory>
#include <utility>

namespace mason::edit {

template <typename T>
class Shared {
public:
    Shared() : value_(std::make_shared<T>()) {}
    Shared(T value) : value_(std::make_shared<T>(std::move(value))) {}  // NOLINT: stands for the value

    const T& operator*() const { return *value_; }
    const T* operator->() const { return value_.get(); }
    // To change it. What others share stays as it is.
    T& edit() {
        if (value_.use_count() > 1) value_ = std::make_shared<T>(*value_);
        return *value_;
    }
    bool is(const Shared& o) const { return value_ == o.value_; }

private:
    std::shared_ptr<T> value_;
};

}  // namespace mason::edit
