#include "scene/scene_setting_properties.hpp"

#include "app_context.hpp"
#include "scene/generated/scene_settings.hpp"
#include "scene/scene_root.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/texture_graph_baker.hpp"

#include "erhe_scene/scene.hpp"

#include <fmt/format.h>

#include <string>
#include <string_view>
#include <utility>

namespace editor {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Property;
using erhe::property::Property_bridge;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

constexpr std::string_view c_group = "Scene Settings";

constexpr int c_max_cache_limit_mib = 1024 * 1024;

constexpr erhe::property::Enum_entry c_format_entries[] = {
    {"Uncompressed",      static_cast<int32_t>(Graph_bake_format::uncompressed)},
    {"Native Compressed", static_cast<int32_t>(Graph_bake_format::native_compressed)}
};
constexpr erhe::property::Enum_entry c_block_family_entries[] = {
    {"Automatic", static_cast<int32_t>(Graph_bake_block_family::automatic)},
    {"BC",        static_cast<int32_t>(Graph_bake_block_family::bc)},
    {"ASTC 4x4",  static_cast<int32_t>(Graph_bake_block_family::astc_4x4)}
};
constexpr erhe::property::Enum_entry c_encoder_entries[] = {
    {"GPU", static_cast<int32_t>(Graph_bake_encoder::gpu)},
    {"CPU", static_cast<int32_t>(Graph_bake_encoder::cpu)}
};
constexpr erhe::property::Enum_entry c_evaluation_entries[] = {
    {"Faster", static_cast<int32_t>(Graph_evaluation::faster)},
    {"Exact",  static_cast<int32_t>(Graph_evaluation::exact)}
};
const erhe::property::Enum_info c_format_enum_info      {"Graph_bake_format",       c_format_entries};
const erhe::property::Enum_info c_block_family_enum_info{"Graph_bake_block_family", c_block_family_entries};
const erhe::property::Enum_info c_encoder_enum_info     {"Graph_bake_encoder",      c_encoder_entries};
const erhe::property::Enum_info c_evaluation_enum_info  {"Graph_evaluation",        c_evaluation_entries};

// Null for an object that is no scene of the editor (a style, a scene after its close).
[[nodiscard]] auto get_scene_root(const Dependency_object& object) -> Scene_root*
{
    const erhe::scene::Scene* const scene = dynamic_cast<const erhe::scene::Scene*>(&object);
    return (scene != nullptr) ? dynamic_cast<Scene_root*>(scene->get_item_host()) : nullptr;
}

template <typename T>
[[nodiscard]] auto make_metadata(T Scene_settings::* const member, Property_ui ui) -> Property_metadata
{
    ui.group = c_group;
    return Property_metadata{
        .default_value = erhe::property::make_value<T>(Scene_settings{}.*member),
        .ui            = std::move(ui),
        .bridge        = Property_bridge{
            .get = [member](const Dependency_object& object) -> Property_value {
                const Scene_root* const scene_root = get_scene_root(object);
                return erhe::property::make_value<T>((scene_root != nullptr) ? (scene_root->get_scene_settings().*member) : (Scene_settings{}.*member));
            },
            .set = [member](Dependency_object& object, const Property_value& value) {
                Scene_root* const scene_root = get_scene_root(object);
                if (scene_root != nullptr) {
                    scene_root->get_scene_settings().*member = erhe::property::get_as<T>(value);
                }
            }
        }
    };
}

template <typename T>
[[nodiscard]] auto register_enum(const std::string_view name, const erhe::property::Enum_info& enum_info, T Scene_settings::* const member, Property_ui ui) -> Property<T>
{
    return Property<T>::register_property(name, erhe::scene::Scene::property_owner_type(), enum_info, make_metadata<T>(member, std::move(ui)));
}

[[nodiscard]] auto register_cache_limit(const std::string_view name, int Scene_settings::* const member, Property_ui ui) -> Property<int>
{
    ui.min  = 0.0f;
    ui.max  = static_cast<float>(c_max_cache_limit_mib);
    ui.step = 8.0f;
    Property_metadata metadata = make_metadata<int>(member, std::move(ui));
    metadata.bridge.validate = [](const Dependency_object&, const Property_value& value, std::string& out_error) -> bool {
        const int limit_mib = std::get<int>(value);
        if ((limit_mib >= 0) && (limit_mib <= c_max_cache_limit_mib)) {
            return true;
        }
        out_error = fmt::format("a cache limit is 0 to {} MiB", c_max_cache_limit_mib);
        return false;
    };
    return Property<int>::register_property(name, erhe::scene::Scene::property_owner_type(), std::move(metadata));
}

} // anonymous namespace

const Property<Graph_bake_format> Scene_setting_properties::graph_bake_format_property = register_enum<Graph_bake_format>(
    "graph_bake_format", c_format_enum_info, &Scene_settings::graph_bake_format,
    Property_ui{
        .tooltip = "The version of the texture graph bakes the editor keeps on the GPU. A graph shown in a Texture Graph window is uncompressed. A prepared run is always compressed.",
        .label   = "Texture Graph Bakes"
    }
);

const Property<Graph_bake_block_family> Scene_setting_properties::graph_bake_block_family_property = register_enum<Graph_bake_block_family>(
    "graph_bake_block_family", c_block_family_enum_info, &Scene_settings::graph_bake_block_family,
    Property_ui{
        .tooltip = "The block family of the compressed texture graph bakes. Automatic is BC where the device samples it, else ASTC 4x4. A device that samples one family uses that one. An Export takes the family of its target.",
        .label   = "Compressed Bake Family"
    }
);

const Property<Graph_bake_encoder> Scene_setting_properties::graph_bake_encoder_property = register_enum<Graph_bake_encoder>(
    "graph_bake_encoder", c_encoder_enum_info, &Scene_settings::graph_bake_encoder,
    Property_ui{
        .tooltip =
            "The encoder of the compressed texture graph bakes, also of those an Export writes. GPU falls back to the CPU encoder on a "
            "graphics backend without a GPU encoder, for a format the GPU encoder does not write, for ASTC 4x4 with alpha and after a "
            "failed GPU encode. Each choice has its own stored bakes.",
        .label = "Compressed Bake Encoder"
    }
);

const Property<Graph_evaluation> Scene_setting_properties::graph_evaluation_property = register_enum<Graph_evaluation>(
    "graph_evaluation", c_evaluation_enum_info, &Scene_settings::graph_evaluation,
    Property_ui{
        .tooltip =
            "How texture graph nodes that read an input many times per texel evaluate it (Multi Warp). Faster renders the input to a "
            "texture once, which changes detail finer than its texels. Exact computes the input at every read, as Material Maker does. "
            "A node's own Evaluation overrides this.",
        .label = "Graph Evaluation"
    }
);

const Property<int> Scene_setting_properties::cache_limit_pc_property = register_cache_limit(
    "cache_limit_pc_mib", &Scene_settings::cache_limit_pc_mib,
    Property_ui{
        .tooltip = "The size in MiB the cache database of computed data may reach when this scene runs from a prepared asset on a PC. 0 keeps only what the open scenes use.",
        .label   = "Cache Limit (PC)"
    }
);

const Property<int> Scene_setting_properties::cache_limit_quest_property = register_cache_limit(
    "cache_limit_quest_mib", &Scene_settings::cache_limit_quest_mib,
    Property_ui{
        .tooltip = "The size in MiB the cache database of computed data may reach when this scene runs from a prepared asset on a Quest. 0 keeps only what the open scenes use.",
        .label   = "Cache Limit (Quest)"
    }
);

void on_scene_setting_changed(App_context& context, Scene_root& scene_root, const erhe::property::Dependency_property& property)
{
    if (context.texture_graph_baker == nullptr) {
        return;
    }
    Texture_graph_baker& baker = *context.texture_graph_baker;
    if (&property == &Scene_setting_properties::graph_bake_format_property.get()) {
        baker.on_bake_format_changed(scene_root);
    } else if (&property == &Scene_setting_properties::graph_bake_block_family_property.get()) {
        baker.on_bake_family_changed(scene_root);
    } else if (&property == &Scene_setting_properties::graph_bake_encoder_property.get()) {
        baker.on_bake_encoder_changed(scene_root);
    } else if (&property == &Scene_setting_properties::graph_evaluation_property.get()) {
        baker.on_graph_evaluation_changed(scene_root);
    } else if (
        (&property == &Scene_setting_properties::cache_limit_pc_property.get()) ||
        (&property == &Scene_setting_properties::cache_limit_quest_property.get())
    ) {
        baker.get_bake_store().on_cache_limit_changed();
    }
}

}
