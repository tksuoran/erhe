#include "game/character_properties.hpp"

#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"
#include "scene/scene_root.hpp"

#include "erhe_property/attached_group.hpp"
#include "erhe_property/enum_info.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/xform.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace editor {

using erhe::property::Dependency_object;
using erhe::property::Dependency_property;
using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

namespace {

constexpr std::string_view c_group = "Character";

constexpr erhe::property::Enum_entry c_character_kind_entries[] = {
    {"none",   static_cast<int32_t>(Character_kind::none)  },
    {"player", static_cast<int32_t>(Character_kind::player)},
    {"bot",    static_cast<int32_t>(Character_kind::bot)   }
};

} // anonymous namespace

const erhe::property::Enum_info c_character_kind_enum_info{"Character_kind", c_character_kind_entries};

auto c_str(const Character_kind kind) -> const char*
{
    switch (kind) {
        case Character_kind::none:   return "none";
        case Character_kind::player: return "player";
        case Character_kind::bot:    return "bot";
        default:                     return "?";
    }
}

auto Character::property_owner_type() -> erhe::property::Owner_type
{
    // No Item<> allocates the id: it sits directly under the root and only qualifies the names.
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(
        erhe::property::root_owner_type, "Character"
    );
    return s_id;
}

// The key property comes first, so the rest of the group can take attached_group_visible_when on it.
const Property<Character_kind> Character::kind_property = Property<Character_kind>::register_attached(
    "kind", Character::property_owner_type(), erhe::scene::Node::property_owner_type(), c_character_kind_enum_info,
    Property_metadata{
        .default_value    = erhe::property::make_value(Character_kind::none),
        .property_changed = erhe::scene::node_system_property_changed,
        .ui               = Property_ui{
            .group   = c_group,
            .tooltip = "This node is a game character, the player's or a bot: the node is where it starts",
            .label   = "Character Kind"
        }
    }
);

namespace {

const Character_settings c_defaults{};

// The navigation settings the scene's characters default to (R4 of doc/plans/simple_game.md).
[[nodiscard]] auto get_navigation_defaults(const Dependency_object& object) -> Navigation_settings
{
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&object);
    if (node == nullptr) {
        return Navigation_settings{};
    }
    const Scene_root* const scene_root = dynamic_cast<const Scene_root*>(node->get_item_host());
    if (scene_root == nullptr) {
        return Navigation_settings{};
    }
    const std::optional<Scene_export_settings>& export_settings = scene_root->get_scene_settings().export_settings;
    return export_settings.has_value() ? export_settings->navigation : Navigation_settings{};
}

// A setting is never below `min`, so a controller is always made from values its backend accepts.
[[nodiscard]] auto make_setting_metadata(
    const float                                       default_value,
    const float                                       min_value,
    const std::optional<float>                        max_value,
    const std::string_view                            label,
    const std::string_view                            tooltip,
    const erhe::property::Compute_default_callback&   compute_default
) -> Property_metadata
{
    return Property_metadata{
        .default_value    = default_value,
        .property_changed = erhe::scene::node_system_property_changed,
        .coerce           = [min_value, max_value](const Dependency_object&, const Property_value& value) -> Property_value {
            float v = std::get<float>(value);
            if (!std::isfinite(v)) {
                v = min_value;
            }
            v = std::max(v, min_value);
            if (max_value.has_value()) {
                v = std::min(v, max_value.value());
            }
            return Property_value{v};
        },
        .ui               = Property_ui{
            .min          = min_value,
            .max          = max_value,
            .step         = 0.01f,
            .group        = c_group,
            .tooltip      = tooltip,
            .label        = label,
            .visible_when = erhe::property::attached_group_visible_when(Character::kind_property.get())
        },
        .compute_default  = compute_default
    };
}

[[nodiscard]] auto register_setting(
    const char*                                       name,
    const float                                       default_value,
    const float                                       min_value,
    const std::optional<float>                        max_value,
    const std::string_view                            label,
    const std::string_view                            tooltip,
    const erhe::property::Compute_default_callback&   compute_default = {}
) -> Property<float>
{
    return Property<float>::register_attached(
        name, Character::property_owner_type(), erhe::scene::Node::property_owner_type(),
        make_setting_metadata(default_value, min_value, max_value, label, tooltip, compute_default)
    );
}

} // anonymous namespace

const Property<float> Character::radius_property = register_setting(
    "radius", c_defaults.radius, 0.05f, {}, "Radius", "Capsule radius, meters; defaults to the scene's navigation agent radius",
    [](const Dependency_object& object) -> Property_value { return get_navigation_defaults(object).agent_radius; }
);
const Property<float> Character::height_property = register_setting(
    "height", c_defaults.height, 0.2f, {}, "Height", "Feet to the top of the capsule, meters, at least twice the radius; defaults to the scene's navigation agent height",
    [](const Dependency_object& object) -> Property_value { return get_navigation_defaults(object).agent_height; }
);
const Property<float> Character::max_slope_property = register_setting(
    "max_slope", c_defaults.max_slope, 0.0f, 89.0f, "Max Slope", "Steepest walkable ground, degrees from up; defaults to the scene's navigation agent max slope",
    [](const Dependency_object& object) -> Property_value { return get_navigation_defaults(object).agent_max_slope; }
);
const Property<float> Character::max_climb_property = register_setting(
    "max_climb", c_defaults.max_climb, 0.0f, {}, "Max Climb", "Highest ledge stepped up, meters; defaults to the scene's navigation agent max climb",
    [](const Dependency_object& object) -> Property_value { return get_navigation_defaults(object).agent_max_climb; }
);
const Property<float> Character::mass_property                = register_setting("mass",                c_defaults.mass,                0.1f, {},   "Mass",                "kg; presses on what the character stands on");
const Property<float> Character::max_push_force_property      = register_setting("max_push_force",      c_defaults.max_push_force,      0.0f, {},   "Max Push Force",      "N; the most the character pushes a dynamic body with");
const Property<float> Character::walk_speed_property          = register_setting("walk_speed",          c_defaults.walk_speed,          0.0f, {},   "Walk Speed",          "m/s at speed scale 1");
const Property<float> Character::max_speed_scale_property     = register_setting("max_speed_scale",     c_defaults.max_speed_scale,     0.0f, {},   "Max Speed Scale",     "Upper clamp of the speed scale (running)");
const Property<float> Character::ground_acceleration_property = register_setting("ground_acceleration", c_defaults.ground_acceleration, 0.0f, {},   "Ground Acceleration", "m/s^2 toward the target speed while grounded");
const Property<float> Character::ground_braking_property      = register_setting("ground_braking",      c_defaults.ground_braking,      0.0f, {},   "Ground Braking",      "m/s^2 toward rest while grounded without input");
const Property<float> Character::air_control_property         = register_setting("air_control",         c_defaults.air_control,         0.0f, 1.0f, "Air Control",         "Fraction of the ground acceleration while airborne");
const Property<float> Character::jump_height_property         = register_setting("jump_height",         c_defaults.jump_height,         0.0f, {},   "Jump Height",         "Apex of a jump from level ground, meters");
const Property<float> Character::coyote_time_property         = register_setting("coyote_time",         c_defaults.coyote_time,         0.0f, {},   "Coyote Time",         "Seconds after leaving the ground a jump still fires");
const Property<float> Character::jump_buffer_time_property    = register_setting("jump_buffer_time",    c_defaults.jump_buffer_time,    0.0f, {},   "Jump Buffer Time",    "Seconds a jump request waits for the ground");
const Property<float> Character::turn_rate_property           = register_setting("turn_rate",           c_defaults.turn_rate,           0.0f, {},   "Turn Rate",           "Degrees per second toward the wanted facing");
const Property<float> Character::terminal_fall_speed_property = register_setting("terminal_fall_speed", c_defaults.terminal_fall_speed, 0.0f, {},   "Terminal Fall Speed", "m/s; the fastest fall");

namespace {

const Bot_settings c_bot_defaults{};

[[nodiscard]] auto is_bot(const Dependency_object& object) -> bool
{
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&object);
    return (node != nullptr) && (node->get_value(Character::kind_property) == Character_kind::bot);
}

} // anonymous namespace

const Property<float> Character::bot_speed_scale_property = Property<float>::register_attached(
    "bot_speed_scale", Character::property_owner_type(), erhe::scene::Node::property_owner_type(),
    [] {
        Property_metadata metadata = make_setting_metadata(
            c_bot_defaults.speed_scale, 0.0f, {}, "Bot Speed Scale",
            "The speed scale a bot walks its path at; clamped to the max speed scale", {}
        );
        metadata.ui.visible_when = erhe::property::attached_group_visible_when(Character::kind_property.get(), is_bot);
        return metadata;
    }()
);

auto Character::get_setting_properties() -> const std::array<Character_setting_property, setting_count>&
{
    static const std::array<Character_setting_property, setting_count> s_properties{{
        {"radius",              &Character_settings::radius,              &radius_property             },
        {"height",              &Character_settings::height,              &height_property             },
        {"max_slope",           &Character_settings::max_slope,           &max_slope_property          },
        {"max_climb",           &Character_settings::max_climb,           &max_climb_property          },
        {"mass",                &Character_settings::mass,                &mass_property               },
        {"max_push_force",      &Character_settings::max_push_force,      &max_push_force_property     },
        {"walk_speed",          &Character_settings::walk_speed,          &walk_speed_property         },
        {"max_speed_scale",     &Character_settings::max_speed_scale,     &max_speed_scale_property    },
        {"ground_acceleration", &Character_settings::ground_acceleration, &ground_acceleration_property},
        {"ground_braking",      &Character_settings::ground_braking,      &ground_braking_property     },
        {"air_control",         &Character_settings::air_control,         &air_control_property        },
        {"jump_height",         &Character_settings::jump_height,         &jump_height_property        },
        {"coyote_time",         &Character_settings::coyote_time,         &coyote_time_property        },
        {"jump_buffer_time",    &Character_settings::jump_buffer_time,    &jump_buffer_time_property   },
        {"turn_rate",           &Character_settings::turn_rate,           &turn_rate_property          },
        {"terminal_fall_speed", &Character_settings::terminal_fall_speed, &terminal_fall_speed_property}
    }};
    return s_properties;
}

auto Character::all_properties() -> const std::vector<const Dependency_property*>&
{
    static const std::vector<const Dependency_property*> s_properties = []() {
        std::vector<const Dependency_property*> properties;
        properties.push_back(kind_property.get_ptr());
        for (const Character_setting_property& setting : get_setting_properties()) {
            properties.push_back(setting.property->get_ptr());
        }
        properties.push_back(bot_speed_scale_property.get_ptr());
        return properties;
    }();
    return s_properties;
}

auto carries_character(const erhe::scene::Node& node) -> bool
{
    return erhe::property::carries_attached_group(node, Character::kind_property.get());
}

auto get_character_kind(const erhe::scene::Node& node) -> Character_kind
{
    return node.get_value(Character::kind_property);
}

auto resolve_character_settings(const erhe::scene::Node& node) -> Character_settings
{
    Character_settings settings{};
    for (const Character_setting_property& setting : Character::get_setting_properties()) {
        settings.*(setting.member) = node.get_value(*setting.property);
    }
    // The backend's capsule needs its two half spheres.
    settings.height = std::max(settings.height, (2.0f * settings.radius) + 0.01f);
    return settings;
}

auto resolve_bot_settings(const erhe::scene::Node& node) -> Bot_settings
{
    return Bot_settings{
        .speed_scale = node.get_value(Character::bot_speed_scale_property)
    };
}

auto make_character_node(const std::string_view name, const Character_kind kind) -> std::shared_ptr<erhe::scene::Node>
{
    std::shared_ptr<erhe::scene::Xform> node = std::make_shared<erhe::scene::Xform>(name);
    node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    node->set_value(Character::kind_property, kind);
    return node;
}

} // namespace editor
