// Noise over a layer. The numbers are the Java editor's, so a seed gives the same picture.
#pragma once

#include "paint/pixels.hpp"

namespace mason::editor::paint {

struct NoiseSettings {
    enum class Kind { simplex, value, white };
    static constexpr std::array<const char*, 3> kNames{"Simplex", "Value", "White"};

    Kind kind = Kind::simplex;
    float strength = 0.5f;
    bool gradient = false;
    float scale = 1.0f, blur = 0.3f;
    int octaves = 4;
    float spread = 0.5f, softness = 0.2f;
    std::int64_t seed = 0;

    friend bool operator==(const NoiseSettings&, const NoiseSettings&) = default;
};

class NoiseSource {
public:
    virtual ~NoiseSource() = default;
    virtual float at(float x, float y) const = 0;  // 0 to 1

    static std::unique_ptr<const NoiseSource> of(NoiseSettings::Kind kind, std::int64_t seed);
};

// Without the diffusion, as the little picture in the panel shows it.
float plain_noise(const NoiseSource& source, const NoiseSettings& s, int x, int y, int width, int height);
void apply_noise(const Surface& on, const NoiseSettings& s);

}  // namespace mason::editor::paint
