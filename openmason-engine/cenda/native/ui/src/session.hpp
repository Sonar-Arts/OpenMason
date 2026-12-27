// Everything behind one mui_instance. Each part of the runtime is a class over the Instance, in its own files, and
// answers its own range of mui_call operations in abi_<part>.cpp.
#pragma once

#include "instance.hpp"

#include "mason/ui.h"

#include <memory>
#include <stdexcept>
#include <vector>

namespace mason::ui {

struct Session {
    Session(std::shared_ptr<const Document> document, Context context, const mui_host& callbacks);
    ~Session();

    const mui_host host;
    Instance ui;
    std::vector<uint8_t> result;  // of the last mui_call

    // Asks the host (MUI_HOST_*); null for no answer.
    Value ask(int32_t op, const Value& question) const { return ask(host, op, question); }
    static Value ask(const mui_host& host, int32_t op, const Value& question);
};

// The arguments of a call: an array, read by position. Throws std::invalid_argument for what does not fit.
struct Args {
    const Value& value;

    const Value& at(std::size_t i) const;
    double number(std::size_t i) const;
    float real(std::size_t i) const { return static_cast<float>(number(i)); }
    const std::string& text(std::size_t i) const;
    Element& element(Instance& ui, std::size_t i) const;
};

}  // namespace mason::ui
