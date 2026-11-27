#include "erhe_scene_renderer/shadow_caster_class.hpp"

#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/material.hpp"

namespace erhe::scene_renderer {

auto c_str(const Shadow_caster_class caster_class) -> const char*
{
    switch (caster_class) {
        case Shadow_caster_class::none:     return "none";
        case Shadow_caster_class::occluder: return "occluder";
        case Shadow_caster_class::tint:     return "tint";
        default:                            return "?";
    }
}

auto get_shadow_caster_class(const erhe::primitive::Material* const material, const Shadow_tint shadow_tint) -> Shadow_caster_class
{
    using erhe::primitive::Blending_class;
    using erhe::primitive::Material_blending_mode;

    const Blending_class blending = erhe::primitive::get_blending_class(material);
    if (shadow_tint == Shadow_tint::disabled) {
        return (blending == Blending_class::opaque) ? Shadow_caster_class::occluder : Shadow_caster_class::none;
    }
    switch (blending) {
        case Blending_class::opaque: {
            // Every leaf material: the class must not follow a material value
            // (diffuse_transmission 0 writes a black tint, a full shadow).
            const bool leaf = (material != nullptr) && (material->get_bxdf_model() == erhe::primitive::Bxdf_model::leaf);
            return leaf ? Shadow_caster_class::tint : Shadow_caster_class::occluder;
        }
        case Blending_class::alpha_tested: {
            return Shadow_caster_class::tint;
        }
        case Blending_class::translucent: {
            const Material_blending_mode mode = material->get_blending_mode();
            const bool filters_light =
                (mode == Material_blending_mode::alpha_blend) ||
                (mode == Material_blending_mode::multiply);
            return filters_light ? Shadow_caster_class::tint : Shadow_caster_class::none;
        }
        default: {
            return Shadow_caster_class::none;
        }
    }
}

} // namespace erhe::scene_renderer
