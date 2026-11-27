#pragma once

#include <cstdint>

namespace erhe::primitive {
    class Material;
}

namespace erhe::scene_renderer {

// Whether the shadow passes draw the tint maps (doc/erhe/shadows.md
// "Transparent shadows"): the graphics preset's shadow_tint with the maps
// allocated.
enum class Shadow_tint : uint8_t
{
    disabled = 0,
    enabled  = 1
};

// What a primitive is to a shadow pass.
enum class Shadow_caster_class : uint8_t
{
    none     = 0, // casts nothing
    occluder = 1, // writes the depth / distance map
    tint     = 2  // multiplies its transmittance into the tint map
};

[[nodiscard]] auto c_str(Shadow_caster_class caster_class) -> const char*;

// The one classification of the draw lists and the render buckets; a
// primitive without a material is the opaque default material.
[[nodiscard]] auto get_shadow_caster_class(const erhe::primitive::Material* material, Shadow_tint shadow_tint) -> Shadow_caster_class;

} // namespace erhe::scene_renderer
