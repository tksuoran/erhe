#pragma once

#include "game/bot_types.hpp"
#include "game/character_settings.hpp"

#include "erhe_property/dependency_property.hpp"

#include <array>
#include <memory>
#include <string_view>
#include <vector>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

// Who drives a character (doc/editor/character_controller.md "Scene").
enum class Character_kind : unsigned int {
    none = 0,
    player,
    bot
};

extern const erhe::property::Enum_info c_character_kind_enum_info;

[[nodiscard]] auto c_str(Character_kind kind) -> const char*;

// One Character_settings field as a value of the Character group.
class Character_setting_property
{
public:
    const char*                            name;     // the Character_settings member, also the property name
    float Character_settings::*            member;
    const erhe::property::Property<float>* property;
};

// A game character as an attached value group of the node (doc/erhe/property_system.md section 4.30);
// a registration holder with static members only.
class Character
{
public:
    Character() = delete;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;

    // The KEY property, per instance: the node is a character exactly while its kind is not none.
    static const erhe::property::Property<Character_kind> kind_property;

    // The Character_settings overrides; radius .. max_climb default to the scene's navigation agent values.
    static const erhe::property::Property<float> radius_property;
    static const erhe::property::Property<float> height_property;
    static const erhe::property::Property<float> max_slope_property;
    static const erhe::property::Property<float> max_climb_property;
    static const erhe::property::Property<float> mass_property;
    static const erhe::property::Property<float> max_push_force_property;
    static const erhe::property::Property<float> walk_speed_property;
    static const erhe::property::Property<float> max_speed_scale_property;
    static const erhe::property::Property<float> ground_acceleration_property;
    static const erhe::property::Property<float> ground_braking_property;
    static const erhe::property::Property<float> air_control_property;
    static const erhe::property::Property<float> jump_height_property;
    static const erhe::property::Property<float> coyote_time_property;
    static const erhe::property::Property<float> jump_buffer_time_property;
    static const erhe::property::Property<float> turn_rate_property;
    static const erhe::property::Property<float> terminal_fall_speed_property;

    static constexpr std::size_t setting_count = 16;

    // The bot's behaviour values (Bot_settings), shown for a bot only.
    static const erhe::property::Property<float> bot_speed_scale_property;

    // Every settings property with its Character_settings member, in the member order.
    [[nodiscard]] static auto get_setting_properties() -> const std::array<Character_setting_property, setting_count>&;

    // Every Character.* property, registration order, for generic walks.
    [[nodiscard]] static auto all_properties() -> const std::vector<const erhe::property::Dependency_property*>&;
};

// True while the node carries the group: its effective kind is not none.
[[nodiscard]] auto carries_character(const erhe::scene::Node& node) -> bool;

[[nodiscard]] auto get_character_kind(const erhe::scene::Node& node) -> Character_kind;

// The node's effective settings: a local value where the node holds one, the
// scene's navigation agent value for the four capsule and walk limit fields, else the Character_settings default.
[[nodiscard]] auto resolve_character_settings(const erhe::scene::Node& node) -> Character_settings;

// The node's bot behaviour values: a local value where the node holds one, else the Bot_settings default.
[[nodiscard]] auto resolve_bot_settings(const erhe::scene::Node& node) -> Bot_settings;

// A new content Xform outside any scene carrying the character of `kind`; the caller inserts it with an undoable operation.
[[nodiscard]] auto make_character_node(std::string_view name, Character_kind kind) -> std::shared_ptr<erhe::scene::Node>;

} // namespace editor
