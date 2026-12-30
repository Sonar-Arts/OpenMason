// What the FX tools need of the editor. Their documents are their own: no window shows them.
#pragma once

#include "fx/fx_export.hpp"
#include "fx/player.hpp"
#include "omformat/image.hpp"

#include <array>

namespace mason::editor::agent {

class FxDesk {
public:
    virtual ~FxDesk() = default;

    virtual const fx::FxExporter& exporter() = 0;  // to the formats there are, and into the game

    struct Shot {
        float yaw = 0.6f, pitch = 0.35f, distance = 5;  // about the target
        std::array<float, 3> target{};
        int size = 512;  // of the picture, each way
        bool floor = true;
    };
    // These particles as a game draws them, with the pictures that are in the document; `missing` gets the names of the others.
    virtual cenda::omformat::RgbaImage picture(const std::shared_ptr<mfx_system>& particles, const std::shared_ptr<const fx::omfx::Document>& of, const Shot& shot,
                                               std::vector<std::string>& missing) = 0;
};

}  // namespace mason::editor::agent
