#pragma once

#include <algorithm>
#include <cmath>

namespace erhe::usd {

// The unit conversions between a USD attribute and the erhe property it
// drives, shared by the static values and the time samples of both directions
// (doc/erhe/usd.md, "Time samples").

// A camera's field of view from an aperture and the focal length, both in the
// same unit (USD tenths of a scene unit; the ratio is all that matters).
[[nodiscard]] inline auto fov_from_aperture(const float aperture, const float focal_length) -> float
{
    return 2.0f * std::atan(0.5f * aperture / focal_length);
}

[[nodiscard]] inline auto aperture_from_fov(const float fov, const float focal_length) -> float
{
    return 2.0f * focal_length * std::tan(0.5f * fov);
}

// USD's camera `exposure` is a stop; erhe's is the linear multiplier of it.
[[nodiscard]] inline auto exposure_from_stops(const float stops) -> float
{
    return std::pow(2.0f, stops);
}

[[nodiscard]] inline auto stops_from_exposure(const float exposure) -> float
{
    return std::log2(exposure);
}

// UsdLux `shaping:cone:angle` is the outer half angle in degrees and
// `shaping:cone:softness` the fraction of it the inner angle falls short by.
inline void spot_angles_from_cone(
    const float cone_angle_degrees,
    const float softness,
    float&      out_outer,
    float&      out_inner
)
{
    const float pi = 3.14159265358979323846f;
    out_outer = cone_angle_degrees * (pi / 180.0f);
    out_inner = out_outer * std::max(0.0f, 1.0f - softness);
}

inline void cone_from_spot_angles(
    const float outer,
    const float inner,
    float&      out_cone_angle_degrees,
    float&      out_softness
)
{
    const float pi = 3.14159265358979323846f;
    out_cone_angle_degrees = outer * (180.0f / pi);
    out_softness           = (outer > 0.0f) ? std::max(0.0f, 1.0f - (inner / outer)) : 0.0f;
}

} // namespace erhe::usd
