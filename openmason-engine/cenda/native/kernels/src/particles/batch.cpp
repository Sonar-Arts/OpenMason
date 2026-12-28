#include "batch.hpp"

#include "../half.hpp"
#include "particle_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace mason::particles {

namespace {

constexpr float kHalfDiagonal = 0.70710677F;  // of a quad of size 1

struct Record {
    float position[3];
    uint8_t color[4];  // premultiplied; alpha is coverage * (1 - additive)
    uint16_t size, rotation;
    uint16_t frame, flags;
    uint16_t axis[3];  // velocity * stretch
    uint16_t softness;
};
static_assert(sizeof(Record) == MFX_RECORD_SIZE);

float side_of(const mfx_frame& f, float x, float y, float z) {
    return f.split[0] * x + f.split[1] * y + f.split[2] * z + f.split[3];
}

}  // namespace

std::array<float, 16> view_projection(const mfx_frame& f) {
    std::array<float, 16> out;
    for (size_t c = 0; c < 4; c++) {
        for (size_t r = 0; r < 4; r++) {
            float sum = 0.F;
            for (size_t k = 0; k < 4; k++) sum += f.projection[k * 4 + r] * f.view[c * 4 + k];
            out[c * 4 + r] = sum;
        }
    }
    return out;
}

std::array<float, 24> frustum_planes(const std::array<float, 16>& m) {
    std::array<float, 24> out;
    for (size_t p = 0; p < 6; p++) {
        const size_t row = p / 2;
        const float sign = p % 2 == 0 ? 1.F : -1.F;
        float* plane = &out[p * 4];
        for (size_t c = 0; c < 4; c++) plane[c] = m[c * 4 + 3] + sign * m[c * 4 + row];
        const float inverse = 1.F / std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        for (size_t c = 0; c < 4; c++) plane[c] *= inverse;
    }
    return out;
}

bool camera_above(const mfx_frame& f) { return side_of(f, f.camera[0], f.camera[1], f.camera[2]) >= 0.F; }

int64_t Batch::scratch_bytes() const {
    return static_cast<int64_t>(visible_.size() * (2 * sizeof(int32_t) + 2 * sizeof(uint16_t) + 2 * sizeof(float)));
}

int32_t Batch::prepare(const System& system, const mfx_frame& frame) {
    system_ = &system;
    count_ = behind_ = 0;
    sorted_ = false;
    if (const auto slots = static_cast<size_t>(system.slots()); visible_.size() < slots) {
        for (auto* v : {&visible_, &visible_scratch_}) v->resize(slots);
        for (auto* v : {&keys_, &keys_scratch_}) v->resize(slots);
        for (auto* v : {&size_, &depth_}) v->resize(slots);
    }
    if (system.live() == 0) return 0;
    const Point anchor = system.anchor();
    offset_[0] = static_cast<float>(anchor.x - frame.origin[0]);
    offset_[1] = static_cast<float>(anchor.y - frame.origin[1]);
    offset_[2] = static_cast<float>(anchor.z - frame.origin[2]);
    const std::array<float, 24> planes = frustum_planes(view_projection(frame));
    const float fx = -frame.view[2], fy = -frame.view[6], fz = -frame.view[10];
    const float reach = frame.max_distance * frame.max_distance;
    const float *px = system.columns[kPx].data(), *py = system.columns[kPy].data(), *pz = system.columns[kPz].data();
    const float *vx = system.columns[kVx].data(), *vy = system.columns[kVy].data(), *vz = system.columns[kVz].data();
    const float *age = system.columns[kAge].data(), *inv_life = system.columns[kInvLife].data();
    const float *size0 = system.columns[kSize0].data(), *size1 = system.columns[kSize1].data();
    float nearest = std::numeric_limits<float>::infinity(), farthest = -nearest;
    bool ordered = false;
    for (size_t i = 0; i < static_cast<size_t>(system.live()); i++) {
        const Compiled& e = system.effect(system.effect_id[i]);
        const float t = age[i] * inv_life[i];
        const float size = (size0[i] + (size1[i] - size0[i]) * t) * e.size_scale(t);
        if (size <= 0.F) continue;
        const float x = px[i] + offset_[0], y = py[i] + offset_[1], z = pz[i] + offset_[2];
        const float dx = x - frame.camera[0], dy = y - frame.camera[1], dz = z - frame.camera[2];
        if (dx * dx + dy * dy + dz * dz > reach) continue;
        float bound = size * kHalfDiagonal;
        if (e.stretched) bound += std::sqrt(vx[i] * vx[i] + vy[i] * vy[i] + vz[i] * vz[i]) * e.source.stretch;
        bool inside = true;
        for (size_t p = 0; p < 24 && inside; p += 4) {
            inside = planes[p] * x + planes[p + 1] * y + planes[p + 2] * z + planes[p + 3] >= -bound;
        }
        if (!inside) continue;
        const float depth = dx * fx + dy * fy + dz * fz;
        size_[i] = size;
        depth_[i] = depth;
        nearest = std::min(nearest, depth);
        farthest = std::max(farthest, depth);
        ordered = ordered || e.source.additive < 1.F;
        visible_[count_++] = static_cast<int32_t>(i);
    }
    // What only adds light looks the same in any order.
    if (ordered && count_ > 1 && farthest > nearest) {
        sort(nearest, farthest);
        sorted_ = true;
    }
    if (frame.splits != 0 && count_ > 0) split(frame);
    return count();
}

// Far first, by 16-bit depth, equal ones in pool order.
void Batch::sort(float nearest, float farthest) {
    const float scale = 65535.F / (farthest - nearest);
    for (size_t j = 0; j < count_; j++) {
        const int32_t q = to_int(static_cast<double>((depth_[static_cast<size_t>(visible_[j])] - nearest) * scale));
        keys_[j] = static_cast<uint16_t>(65535 - std::clamp(q, 0, 65535));
    }
    for (unsigned shift = 0; shift < 16; shift += 8) {
        std::array<uint32_t, 256> starts{};
        for (size_t j = 0; j < count_; j++) starts[(keys_[j] >> shift) & 0xFFU]++;
        uint32_t sum = 0;
        for (uint32_t& s : starts) sum += std::exchange(s, sum);
        for (size_t j = 0; j < count_; j++) {
            const uint32_t to = starts[(keys_[j] >> shift) & 0xFFU]++;
            keys_scratch_[to] = keys_[j];
            visible_scratch_[to] = visible_[j];
        }
        keys_.swap(keys_scratch_);
        visible_.swap(visible_scratch_);
    }
}

// What is across the plane from the camera first, both sides in their order.
void Batch::split(const mfx_frame& frame) {
    const bool above = camera_above(frame);
    const auto beyond = [&](int32_t particle) {
        const auto i = static_cast<size_t>(particle);
        return (side_of(frame, system_->columns[kPx][i] + offset_[0], system_->columns[kPy][i] + offset_[1],
                        system_->columns[kPz][i] + offset_[2]) >= 0.F) != above;
    };
    size_t before = 0;
    for (size_t j = 0; j < count_; j++) {
        if (beyond(visible_[j])) visible_[behind_++] = visible_[j]; else visible_scratch_[before++] = visible_[j];
    }
    std::copy_n(visible_scratch_.begin(), before, visible_.begin() + static_cast<std::ptrdiff_t>(behind_));
}

void Batch::pack(void* records) const {
    auto* out = static_cast<unsigned char*>(records);
    for (size_t k = 0; k < count_; k++, out += sizeof(Record)) {
        const auto i = static_cast<size_t>(visible_[k]);
        const Compiled& e = system_->effect(system_->effect_id[i]);
        const float t = system_->columns[kAge][i] * system_->columns[kInvLife][i];

        const auto [key, w] = segment(e.color_t, t);
        const float *from = &e.color_rgba[key * 4], *to = w == 0.F ? from : from + 4;
        const uint32_t tint = system_->tint[i];
        float color[4];
        for (size_t c = 0; c < 4; c++) color[c] = from[c] + (to[c] - from[c]) * w;
        const float alpha = color[3] * (static_cast<float>(tint & 0xFFU) * (1.F / 255.F)) * e.fade(t);

        float angle = system_->columns[kRot][i];
        if (static_cast<double>(angle) > kPi || static_cast<double>(angle) < -kPi) {
            angle -= kTwoPi * static_cast<float>(std::floor((static_cast<double>(angle) + kPi) / static_cast<double>(kTwoPi)));
        }
        const auto frames = static_cast<int32_t>(e.frames.size());
        const int32_t pick = e.animate ? std::min(to_int(static_cast<double>(t * static_cast<float>(frames))), frames - 1)
                                       : system_->frame_offset[i];

        Record r;
        for (size_t c = 0; c < 3; c++) {
            r.position[c] = system_->columns[kPx + c][i] + offset_[c];
            const float lit = color[c] * static_cast<float>((tint >> (24 - 8 * c)) & 0xFFU);
            r.color[c] = static_cast<uint8_t>(to_int(static_cast<double>(lit * alpha + 0.5F)));
            r.axis[c] = float_to_half(system_->columns[kVx + c][i] * (e.stretched ? e.source.stretch : 0.F));
        }
        r.color[3] = static_cast<uint8_t>(to_int(static_cast<double>(alpha * (1.F - e.source.additive) * 255.F + 0.5F)));
        r.size = float_to_half(size_[i]);
        r.rotation = float_to_half(angle);
        // After a replacement the texture picked at birth may be gone.
        r.frame = static_cast<uint16_t>(e.frames[static_cast<size_t>(pick % frames)]);
        r.flags = static_cast<uint16_t>((e.source.emissive ? MFX_FLAG_EMISSIVE : 0)
                                        | (static_cast<int32_t>(e.source.orientation) << MFX_ORIENTATION_SHIFT));
        r.softness = float_to_half(e.source.softness);
        std::memcpy(out, &r, sizeof r);
    }
}

}  // namespace mason::particles
