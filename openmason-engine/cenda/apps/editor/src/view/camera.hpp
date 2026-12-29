// The viewer's camera and the matrices it draws with. The formulas, float by float, are those of the Java viewer (JOML), so
// the same camera shows the same pixels.
#pragma once

#include <array>
#include <optional>

namespace mason::editor {

using Vec3 = std::array<float, 3>;
using Mat4 = std::array<float, 16>;  // column by column

Mat4 identity();
Mat4 product(const Mat4& a, const Mat4& b);  // b first, then a
std::optional<Mat4> inverse_affine(const Mat4& m);  // of moves, turns and scales; none when one is by nothing
Vec3 transformed(const Mat4& m, const Vec3& p);      // a point, by one of those
Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up);
Mat4 perspective(float fov_y, float aspect, float near_plane, float far_plane);

// A look that is no camera's. The models may have a projection of their own.
struct Lens {
    Mat4 view = identity(), projection = identity(), models = identity();
};

class Camera {
public:
    enum class Mode { orbit, walk };

    static constexpr float kMinDistance = 0.05f, kMaxDistance = 100, kMaxPitch = 89, kMinFov = 10, kMaxFov = 120;

    Mode mode() const { return mode_; }
    void set_mode(Mode mode) { mode_ = mode; }

    // Drags in pixels, times the settings' sensitivities.
    void rotate(float dx, float dy);
    void pan(float dx, float dy);
    void zoom(float wheel);
    void reset();                                    // glides back to the start
    void frame(const Vec3& low, const Vec3& high);  // so that this box fills the view
    void update(float seconds);
    void walk(float forward, float right, float up);

    void set(float distance, float pitch, float yaw, float fov);
    void set_target(const Vec3& t) { target_ = t; }
    float distance() const { return distance_; }
    float pitch() const { return pitch_; }
    float yaw() const { return yaw_; }
    float fov() const { return fov_; }
    Vec3 target() const;

    Vec3 position() const;
    Mat4 view() const;
    Mat4 projection(float aspect) const;

    float mouse_sensitivity = 3, pan_sensitivity = 1;

private:
    struct WalkState {
        Vec3 position{0, 5, 15}, wanted_position{0, 5, 15};
        float yaw = -90, pitch = 0, wanted_yaw = -90, wanted_pitch = 0;
        float speed = 10;
    };

    Mode mode_ = Mode::orbit;
    float distance_ = 15, yaw_ = 315, pitch_ = 25, fov_ = 45;
    float wanted_distance_ = 15, wanted_yaw_ = 315, wanted_pitch_ = 25;
    Vec3 target_{};
    WalkState walk_;
};

// Toward the preview's key light, which stays above the viewer's left shoulder.
Vec3 preview_light(const Mat4& view);

}  // namespace mason::editor
