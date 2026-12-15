#include "erhe_gltf/gltf_animation.hpp"

#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"

#include <fmt/format.h>

namespace erhe::gltf {

auto append_property_channel(
    erhe::scene::Animation&                 animation,
    const std::shared_ptr<erhe::Item_base>& target,
    const std::string_view                  property_name,
    const std::size_t                       sampler_index
) -> std::string
{
    if (!target) {
        return "no target";
    }
    const erhe::property::Dependency_property* const property = erhe::property::Property_registry::get().find_for_object(*target, property_name);
    if (property == nullptr) {
        return fmt::format("{} has no such property", target->get_type_name());
    }
    if (erhe::scene::get_component_count(*property) == 0) {
        return fmt::format("a {} value has no keyframe form", erhe::property::c_str(property->get_type()));
    }
    if (sampler_index >= animation.samplers.size()) {
        return fmt::format("no sampler {}", sampler_index);
    }
    const erhe::scene::Animation_sampler& sampler         = animation.samplers[sampler_index];
    const bool                            cubic           = (sampler.interpolation_mode == erhe::scene::Animation_interpolation_mode::CUBICSPLINE);
    const std::size_t                     component_count = erhe::scene::get_component_count(*property);
    const std::size_t                     value_count     = sampler.timestamps.size() * component_count * (cubic ? 3 : 1);
    if (sampler.timestamps.empty() || (sampler.data.size() != value_count)) {
        return fmt::format(
            "sampler {} holds {} values for {} keys of {} components",
            sampler_index, sampler.data.size(), sampler.timestamps.size(), component_count
        );
    }
    animation.channels.push_back(
        erhe::scene::Animation_channel{
            .property       = property,
            .sampler_index  = sampler_index,
            .target         = target,
            .start_position = 0,
            .value_offset   = cubic ? component_count : std::size_t{0}
        }
    );
    return {};
}

} // namespace erhe::gltf
