// The surface settings of a terrain as registered properties
// (doc/editor/terrain.md "Surface settings as properties").

#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"

#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_property/dependency_property.hpp"

#include <glm/gtc/constants.hpp>

#include <mutex>
#include <utility>

namespace editor {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Object_reference;
using erhe::property::Property;
using erhe::property::Property_bridge;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

constexpr std::string_view c_group = "Terrain Surface";

constexpr erhe::property::Enum_entry c_checker_cells_entries[] = {
    {"2",    2},
    {"4",    4},
    {"8",    8},
    {"16",   16},
    {"32",   32},
    {"64",   64},
    {"128",  128},
    {"256",  256},
    {"512",  512},
    {"1024", 1024} // the largest region size
};
const erhe::property::Enum_info c_checker_cells_enum_info{"Terrain_checker_cells", c_checker_cells_entries};

[[nodiscard]] auto find_refusal(const Terrain& terrain, const Terrain_surface& surface) -> std::optional<std::string>
{
    for (std::optional<std::string> refusal : {
        snow_height_refusal     (surface.snow_height),
        checker_cells_refusal   (surface.checker_cells, terrain.get_data().get_region_size()),
        collision_level_refusal (surface.collision_level),
        blend_width_refusal     (surface.blend_width),
        height_influence_refusal(surface.height_influence),
        height_map_refusal      (surface.height_map),
        wetness_refusal         (surface.wetness),
        macro_variation_refusal (surface.macro_variation)
    }) {
        if (refusal.has_value()) {
            return refusal;
        }
    }
    return {};
}

// The bridge of one setting: read() and write() convert between the setting in Terrain_surface and the value.
template <typename T, typename Read, typename Write>
[[nodiscard]] auto make_metadata(Property_ui ui, Read read, Write write) -> Property_metadata
{
    ui.group = c_group;
    return Property_metadata{
        .default_value = erhe::property::make_value<T>(read(Terrain_surface{})),
        .flags         = erhe::property::Property_flags::none, // the terrain container is the serializer
        .ui            = std::move(ui),
        .bridge        = Property_bridge{
            .get = [read](const Dependency_object& object) -> Property_value {
                return erhe::property::make_value<T>(read(static_cast<const Terrain&>(object).get_surface()));
            },
            .set = [write](Dependency_object& object, const Property_value& value) {
                Terrain&        terrain = static_cast<Terrain&>(object);
                Terrain_surface surface = terrain.get_surface();
                write(surface, erhe::property::get_as<T>(value));
                terrain.write_surface(surface);
            },
            .validate = [write](const Dependency_object& object, const Property_value& value, std::string& out_error) -> bool {
                const Terrain&  terrain = static_cast<const Terrain&>(object);
                Terrain_surface surface = terrain.get_surface();
                write(surface, erhe::property::get_as<T>(value));
                const std::optional<std::string> refusal = find_refusal(terrain, surface);
                if (refusal.has_value()) {
                    out_error = refusal.value();
                    return false;
                }
                return true;
            }
        }
    };
}

template <typename T, typename Read, typename Write>
[[nodiscard]] auto register_setting(const std::string_view name, Property_ui ui, Read read, Write write) -> Property<T>
{
    return Property<T>::register_property(name, Terrain::property_owner_type(), make_metadata<T>(std::move(ui), read, write));
}

template <typename T, typename Read, typename Write>
[[nodiscard]] auto register_setting(const std::string_view name, const erhe::property::Enum_info& enum_info, Property_ui ui, Read read, Write write) -> Property<T>
{
    return Property<T>::register_property(name, Terrain::property_owner_type(), enum_info, make_metadata<T>(std::move(ui), read, write));
}

[[nodiscard]] auto make_height_map_metadata() -> Property_metadata
{
    Property_metadata metadata = make_metadata<Object_reference>(
        Property_ui{
            .tooltip              = "A texture of the scene's library the palette entries meet by, sampled at the Texture Source in its own UV transform. None blends linearly.",
            .label                = "Height Map",
            .reference_item_types = erhe::Item_type::texture
        },
        [](const Terrain_surface& surface) -> Object_reference {
            return Object_reference{std::dynamic_pointer_cast<Dependency_object>(surface.height_map.texture)};
        },
        [](Terrain_surface& surface, const Object_reference& value) {
            surface.height_map.texture = std::dynamic_pointer_cast<erhe::graphics::Texture>(value.object);
        }
    );
    metadata.bridge.validate = [](const Dependency_object& object, const Property_value& value, std::string& out_error) -> bool {
        const std::shared_ptr<Dependency_object>& referenced = std::get<Object_reference>(value).object;
        if (!referenced) {
            return true;
        }
        const erhe::graphics::Texture* const texture = dynamic_cast<const erhe::graphics::Texture*>(referenced.get());
        if (texture == nullptr) {
            out_error = "the height map is not a texture";
            return false;
        }
        const Scene_root* const                scene_root = dynamic_cast<const Scene_root*>(static_cast<const Terrain&>(object).get_item_host());
        const std::shared_ptr<Content_library> library    = (scene_root != nullptr) ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
        if (!library) {
            return true;
        }
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
        if (!library->has_item(*texture)) {
            out_error = "the height map is not in the scene's texture library";
            return false;
        }
        return true;
    };
    return metadata;
}

} // anonymous namespace

const Property<float> Terrain::snow_height_property = register_setting<float>(
    "snow_height",
    Property_ui{
        .min     = -max_terrain_height,
        .max     = max_terrain_height,
        .step    = 0.5f,
        .tooltip = "Snow covers the terrain above this height in metres, blended over the 10 m below it. Applied when the edit ends.",
        .commit  = Property_ui::Commit::on_release, // rebuilds every chunk
        .label   = "Snow Height"
    },
    [](const Terrain_surface& surface) -> float { return surface.snow_height; },
    [](Terrain_surface& surface, const float value) { surface.snow_height = value; }
);

const Property<Terrain::Checker_cells> Terrain::checker_cells_property = register_setting<Terrain::Checker_cells>(
    "checker_cells", c_checker_cells_enum_info,
    Property_ui{.tooltip = "Checker cells along each region side, up to one cell per sample quad", .label = "Checker Cells"},
    [](const Terrain_surface& surface) -> Checker_cells { return static_cast<Checker_cells>(surface.checker_cells); },
    [](Terrain_surface& surface, const Checker_cells value) { surface.checker_cells = static_cast<int>(value); }
);

const Property<int> Terrain::collision_level_property = register_setting<int>(
    "collision_level",
    Property_ui{
        .min          = 0.0f,
        .max          = static_cast<float>(max_collision_level),
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "The chunk level of detail the collision bodies are built from: 0 is the sample grid, 4 the coarsest. Applied when the edit ends.",
        .commit       = Property_ui::Commit::on_release, // rebuilds every body
        .label        = "Collision Level"
    },
    [](const Terrain_surface& surface) -> int { return surface.collision_level; },
    [](Terrain_surface& surface, const int value) { surface.collision_level = value; }
);

const Property<bool> Terrain::height_blend_property = register_setting<bool>(
    "height_blend",
    Property_ui{
        .tooltip =
            "Palette entries meet by the Height Map: an entry lies over the entries before it and shows first "
            "where the height map is low. Without a height map the entries blend linearly.",
        .label = "Height Blend"
    },
    [](const Terrain_surface& surface) -> bool { return surface.height_blend == Terrain_height_blend::on; },
    [](Terrain_surface& surface, const bool value) { surface.height_blend = value ? Terrain_height_blend::on : Terrain_height_blend::off; }
);

const Property<float> Terrain::blend_width_property = register_setting<float>(
    "blend_width",
    Property_ui{
        .min          = 0.0f,
        .max          = 1.0f,
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "Width of the height blend's ramp: near 0 a hard boundary, 1 a soft one",
        .label        = "Blend Width"
    },
    [](const Terrain_surface& surface) -> float { return surface.blend_width; },
    [](Terrain_surface& surface, const float value) { surface.blend_width = value; }
);

const Property<float> Terrain::height_influence_property = register_setting<float>(
    "height_influence",
    Property_ui{
        .min          = 0.0f,
        .max          = 1.0f,
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "How far the heights move the boundary: 0 is the linear blend, as with Height Blend off",
        .label        = "Height Influence"
    },
    [](const Terrain_surface& surface) -> float { return surface.height_influence; },
    [](Terrain_surface& surface, const float value) { surface.height_influence = value; }
);

const Property<Object_reference> Terrain::height_map_property =
    Property<Object_reference>::register_property("height_map", Terrain::property_owner_type(), make_height_map_metadata());

const Property<erhe::primitive::Texture_channel> Terrain::height_map_channel_property = register_setting<erhe::primitive::Texture_channel>(
    "height_map_channel", erhe::primitive::c_texture_channel_enum_info,
    Property_ui{.tooltip = "The channel of the height map read as the height (alpha for a texture that holds the height in alpha)", .label = "Height Channel"},
    [](const Terrain_surface& surface) -> erhe::primitive::Texture_channel { return surface.height_map.channel; },
    [](Terrain_surface& surface, const erhe::primitive::Texture_channel value) { surface.height_map.channel = value; }
);

const Property<float> Terrain::height_map_rotation_property = register_setting<float>(
    "height_map_rotation",
    Property_ui{
        .min          = -glm::two_pi<float>(),
        .max          = glm::two_pi<float>(),
        .presentation = Property_ui::Presentation::angle_degrees,
        .tooltip      = "Rotation of the height map's texture coordinate",
        .label        = "Height Map Rotation"
    },
    [](const Terrain_surface& surface) -> float { return surface.height_map.rotation; },
    [](Terrain_surface& surface, const float value) { surface.height_map.rotation = value; }
);

const Property<glm::vec2> Terrain::height_map_scale_property = register_setting<glm::vec2>(
    "height_map_scale",
    Property_ui{
        .min     = 0.001f,
        .max     = 100.0f,
        .step    = 0.001f,
        .tooltip = "Height map repeats per unit of the Texture Source (per metre): 0.1 repeats every 10 m",
        .label   = "Height Map Scale"
    },
    [](const Terrain_surface& surface) -> glm::vec2 { return surface.height_map.scale; },
    [](Terrain_surface& surface, const glm::vec2 value) { surface.height_map.scale = value; }
);

const Property<glm::vec2> Terrain::height_map_offset_property = register_setting<glm::vec2>(
    "height_map_offset",
    Property_ui{
        .min     = -1000.0f,
        .max     = 1000.0f,
        .step    = 0.01f,
        .tooltip = "Offset of the height map's texture coordinate, in repeats",
        .label   = "Height Map Offset"
    },
    [](const Terrain_surface& surface) -> glm::vec2 { return surface.height_map.offset; },
    [](Terrain_surface& surface, const glm::vec2 value) { surface.height_map.offset = value; }
);

const Property<erhe::primitive::Texgen_mode> Terrain::texture_source_property = register_setting<erhe::primitive::Texgen_mode>(
    "texture_source", erhe::primitive::c_texgen_mode_enum_info,
    Property_ui{
        .tooltip =
            "The texture coordinate of the palette materials' textures, each in its own UV transform. "
            "World XZ: the world position in metres. Terrain UV: the terrain's texture coordinates in metres, area preserving once generated.",
        .label = "Texture Source"
    },
    [](const Terrain_surface& surface) -> erhe::primitive::Texgen_mode { return surface.texture_source; },
    [](Terrain_surface& surface, const erhe::primitive::Texgen_mode value) { surface.texture_source = value; }
);

const Property<float> Terrain::wet_roughness_property = register_setting<float>(
    "wet_roughness",
    Property_ui{
        .min          = 0.0f,
        .max          = 1.0f,
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "The roughness of fully wet ground: the painted wetness moves the roughness toward it, never up. Drawn under a palette only.",
        .label        = "Wet Roughness"
    },
    [](const Terrain_surface& surface) -> float { return surface.wetness.roughness; },
    [](Terrain_surface& surface, const float value) { surface.wetness.roughness = value; }
);

const Property<float> Terrain::wet_darkening_property = register_setting<float>(
    "wet_darkening",
    Property_ui{
        .min          = 0.0f,
        .max          = 1.0f,
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "The share of the base color fully wet ground removes. Drawn under a palette only.",
        .label        = "Wet Darkening"
    },
    [](const Terrain_surface& surface) -> float { return surface.wetness.darkening; },
    [](Terrain_surface& surface, const float value) { surface.wetness.darkening = value; }
);

const Property<bool> Terrain::macro_variation_property = register_setting<bool>(
    "macro_variation",
    Property_ui{
        .tooltip =
            "Multiplies the base color by two colors driven by noise of the world position at two scales, "
            "with and without a palette; breaks the repetition of tiled textures seen from far away.",
        .label = "Macro Variation"
    },
    [](const Terrain_surface& surface) -> bool { return surface.macro_variation.mode == erhe::primitive::Macro_variation_mode::on; },
    [](Terrain_surface& surface, const bool value) {
        surface.macro_variation.mode = value ? erhe::primitive::Macro_variation_mode::on : erhe::primitive::Macro_variation_mode::off;
    }
);

const Property<glm::vec3> Terrain::macro_color_1_property = register_setting<glm::vec3>(
    "macro_color_1",
    Property_ui{.presentation = Property_ui::Presentation::color, .tooltip = "The color shown where the noise at Macro Scale 1 is low (linear)", .label = "Macro Color 1"},
    [](const Terrain_surface& surface) -> glm::vec3 { return surface.macro_variation.color_0; },
    [](Terrain_surface& surface, const glm::vec3 value) { surface.macro_variation.color_0 = value; }
);

const Property<glm::vec3> Terrain::macro_color_2_property = register_setting<glm::vec3>(
    "macro_color_2",
    Property_ui{.presentation = Property_ui::Presentation::color, .tooltip = "The color shown where the noise at Macro Scale 2 is low (linear)", .label = "Macro Color 2"},
    [](const Terrain_surface& surface) -> glm::vec3 { return surface.macro_variation.color_1; },
    [](Terrain_surface& surface, const glm::vec3 value) { surface.macro_variation.color_1 = value; }
);

const Property<float> Terrain::macro_scale_1_property = register_setting<float>(
    "macro_scale_1",
    Property_ui{.min = min_macro_scale, .max = max_macro_scale, .step = 0.5f, .tooltip = "The noise cell size of Macro Color 1, in metres", .label = "Macro Scale 1"},
    [](const Terrain_surface& surface) -> float { return surface.macro_variation.scale_0; },
    [](Terrain_surface& surface, const float value) { surface.macro_variation.scale_0 = value; }
);

const Property<float> Terrain::macro_scale_2_property = register_setting<float>(
    "macro_scale_2",
    Property_ui{.min = min_macro_scale, .max = max_macro_scale, .step = 0.5f, .tooltip = "The noise cell size of Macro Color 2, in metres", .label = "Macro Scale 2"},
    [](const Terrain_surface& surface) -> float { return surface.macro_variation.scale_1; },
    [](Terrain_surface& surface, const float value) { surface.macro_variation.scale_1 = value; }
);

const Property<float> Terrain::macro_strength_property = register_setting<float>(
    "macro_strength",
    Property_ui{
        .min          = 0.0f,
        .max          = 1.0f,
        .presentation = Property_ui::Presentation::slider,
        .tooltip      = "0 leaves the base color as it is, 1 applies the colors fully",
        .label        = "Macro Strength"
    },
    [](const Terrain_surface& surface) -> float { return surface.macro_variation.strength; },
    [](Terrain_surface& surface, const float value) { surface.macro_variation.strength = value; }
);

} // namespace editor
