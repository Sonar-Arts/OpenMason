// What a mud_host's address (mason/ui_data.h) leads to, for the parts of this library that are given one.
#pragma once

#include "host_data.hpp"
#include "mason/ui_data.h"

struct mud_host {
    // Whom it asks; nobody once it is closed, which a document that is still connected may outlive.
    struct Asked {
        mud_ask ask;
        void* user;
    };

    std::shared_ptr<Asked> asked;
    std::shared_ptr<mason::ui::HostData> data;
    std::vector<uint8_t> result;  // of the last mud_call
};
