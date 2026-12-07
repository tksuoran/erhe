#include "texture_graph/texture_graph_ungroup.hpp"

#include <algorithm>
#include <cstddef>

namespace editor {

namespace {

// The channels a slot 0 type carries; 0 for sdf2d and fill, which link only to their own type.
[[nodiscard]] auto channel_count(const erhe::texgen::Value_type type) -> std::size_t
{
    switch (type) {
        case erhe::texgen::Value_type::grayscale: return 1;
        case erhe::texgen::Value_type::rgb:       return 3;
        case erhe::texgen::Value_type::rgba:      return 4;
        default:                                  return 0;
    }
}

} // anonymous namespace

auto texture_ungroup_conversion(
    const erhe::texgen::Value_type                  source,
    const std::span<const erhe::texgen::Value_type> crossed,
    const erhe::texgen::Value_type                  sink
) -> std::optional<erhe::texgen::Value_type>
{
    // A chain of slot 0 conversions keeps the first k channels, k the fewest along it, and extends them to the
    // sink (grey replicated, alpha 1); so the value differs from the direct link only when a crossed type is
    // narrower than both ends, and one conversion to the narrowest crossed type restores it.
    const std::size_t source_channels = channel_count(source);
    const std::size_t sink_channels   = channel_count(sink);
    if ((source_channels == 0) || (sink_channels == 0)) {
        return std::nullopt;
    }
    std::optional<erhe::texgen::Value_type> narrowest{};
    for (const erhe::texgen::Value_type type : crossed) {
        const std::size_t channels = channel_count(type);
        if ((channels != 0) && (!narrowest.has_value() || (channels < channel_count(narrowest.value())))) {
            narrowest = type;
        }
    }
    if (!narrowest.has_value() || (channel_count(narrowest.value()) >= std::min(source_channels, sink_channels))) {
        return std::nullopt;
    }
    return narrowest;
}

auto texture_ungroup_conversion_type_name(const erhe::texgen::Value_type type) -> std::string_view
{
    switch (type) {
        case erhe::texgen::Value_type::grayscale: return "switch_grayscale";
        case erhe::texgen::Value_type::rgb:       return "switch_rgb";
        default:                                  return "switch";
    }
}

} // namespace editor
