#pragma once

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <vector>

namespace erhe::terrain {

// The color layer's dabs (doc/erhe/terrain.md "Color layer").
enum class Color_operation : unsigned int
{
    tint = 0, // the tint toward the dab's color
    wet,      // the wetness toward 255
    dry       // the wetness toward 0
};

[[nodiscard]] auto is_valid_color_operation(Color_operation operation) -> bool;
[[nodiscard]] auto c_str(Color_operation operation) -> const char*;

// One application of a color brush; the geometry is that of Brush_dab.
class Color_dab
{
public:
    Color_operation operation    {Color_operation::tint};
    glm::vec2       center       {0.0f, 0.0f};    // local (x, z) in metres
    float           radius       {1.0f};          // metres
    float           strength     {1.0f};          // full ranges (255 units) per second
    float           falloff      {0.5f};
    float           time_step    {1.0f / 60.0f};
    glm::u8vec3     color        {255, 255, 255}; // tint: the target
    std::uint32_t   sequence     {0};             // the dab's number in its stroke, seeding the dither
    Brush_shape     shape        {Brush_shape::sphere};
    float           center_height{0.0f};          // sphere: the local height of the centre
};

// Caller-owned buffers of apply_color_dab(), reused from dab to dab.
class Color_dab_scratch
{
public:
    std::vector<float>        heights;
    std::vector<std::uint8_t> valid;
    std::vector<Color_sample> samples;
};

// The dab shape is valid, the centre height finite, the operation and the brush shape values of their enums.
[[nodiscard]] auto is_valid_color_dab(const Terrain_data& terrain, const Color_dab& dab) -> bool;

// `tint` moved toward `target`: the farthest channel by floor(units + dither), the others to the nearest point of the
// line between them at that step; `units` at least the farthest distance gives `target`.
[[nodiscard]] auto move_tint(glm::u8vec3 tint, glm::u8vec3 target, double units, double dither) -> glm::u8vec3;

// Applies one valid color dab and returns the rectangle of samples it changed; a non-positive strength * time_step
// changes nothing. With a record, the tiles the dab changes are captured before they are written.
auto apply_color_dab(
    Terrain_data&        terrain,
    const Color_dab&     dab,
    Color_dab_scratch&   scratch,
    Color_stroke_record* record
) -> Sample_rectangle;

}
