#include "erhe_gltf/gltf_item_flags.hpp"
#include "erhe_gltf/gltf_log.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/instance_override.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_property/property_string.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdio>

namespace erhe::gltf {

namespace {

class Serialized_item_flag
{
public:
    uint64_t         bit;
    std::string_view name;
};

// The library bits; the application's persistent bits come from
// erhe::Item_flags::get_application_flags() (Item_flag_info::persistent_name),
// listed after these.
constexpr Serialized_item_flag c_persistent_item_flags[] = {
    { erhe::Item_flags::no_message,                "no_message"                },
    { erhe::Item_flags::no_transform_update,       "no_transform_update"       },
    { erhe::Item_flags::transform_world_normative, "transform_world_normative" },
    { erhe::Item_flags::show_in_ui,                "show_in_ui"                },
    { erhe::Item_flags::shadow_cast,               "shadow_cast"               },
    { erhe::Item_flags::visible,                   "visible"                   },
    { erhe::Item_flags::content,                   "content"                   },
    { erhe::Item_flags::id,                        "id"                        },
    { erhe::Item_flags::lock_edit,                 "lock_edit"                 },
    { erhe::Item_flags::exclude_from_prefab,       "exclude_from_prefab"       },
    { erhe::Item_flags::lightmapped,               "lightmapped"               },
    { erhe::Item_flags::ik_lock,                   "ik_lock"                   },
    { erhe::Item_flags::bone,                      "bone"                      },
    { erhe::Item_flags::lock_translation_x,        "lock_translation_x"        },
    { erhe::Item_flags::lock_translation_y,        "lock_translation_y"        },
    { erhe::Item_flags::lock_translation_z,        "lock_translation_z"        },
    { erhe::Item_flags::lock_rotation_x,           "lock_rotation_x"           },
    { erhe::Item_flags::lock_rotation_y,           "lock_rotation_y"           },
    { erhe::Item_flags::lock_rotation_z,           "lock_rotation_z"           },
    { erhe::Item_flags::lock_scale_x,              "lock_scale_x"              },
    { erhe::Item_flags::lock_scale_y,              "lock_scale_y"              },
    { erhe::Item_flags::lock_scale_z,              "lock_scale_z"              }
};

// Calls f(bit, name) for every persistent flag: the library table, then the
// registered application flags that carry a persistent name.
template <typename F>
void for_each_persistent_flag(F&& f)
{
    for (const Serialized_item_flag& flag : c_persistent_item_flags) {
        f(flag.bit, flag.name);
    }
    for (const erhe::Item_flag_info& flag : erhe::Item_flags::get_application_flags()) {
        if (flag.persistent_name != nullptr) {
            f(flag.bit, std::string_view{flag.persistent_name});
        }
    }
}

} // anonymous namespace

auto is_transparent_import_root(const uint64_t flag_bits) -> bool
{
    return
        ((flag_bits & erhe::Item_flags::import_root) != 0) &&
        ((flag_bits & erhe::Item_flags::world_space) != 0);
}

auto persistent_item_flags_to_json(const uint64_t flag_bits) -> std::string
{
    std::string out{"["};
    const char* separator = "";
    for_each_persistent_flag([&](const uint64_t bit, const std::string_view name) {
        if ((bit & erhe::Item_flags::derived) != 0u) {
            return; // properties (item_local_properties_to_json)
        }
        if ((flag_bits & bit) != 0) {
            out += separator;
            out += '"';
            out += name;
            out += '"';
            separator = ",";
        }
    });
    out += "]";
    return out;
}

auto persistent_item_flag_from_name(const std::string_view name) -> uint64_t
{
    uint64_t result = 0;
    for_each_persistent_flag([&](const uint64_t bit, const std::string_view flag_name) {
        if (name == flag_name) {
            result = bit;
        }
    });
    return result;
}

void apply_persistent_item_flags(erhe::Item_base& item, const uint64_t listed_bits)
{
    for_each_persistent_flag([&](const uint64_t bit, const std::string_view) {
        if ((bit & erhe::Item_flags::derived) != 0u) {
            return;
        }
        if ((listed_bits & bit) != 0) {
            item.enable_flag_bits(bit);
        } else {
            item.disable_flag_bits(bit);
        }
    });
}

auto get_item_user_flags(const erhe::Item_base& item) -> std::vector<std::string>
{
    const erhe::property::Owner_type owner_type = item.get_property_owner_type();
    std::vector<std::string>         names;
    item.for_each_local_value(
        [owner_type, &names](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
            if (erhe::property::Property_flags::is_user_flag(property.get_metadata(owner_type).flags) && std::get<bool>(value)) {
                names.emplace_back(property.get_name());
            }
        }
    );
    return names;
}

void apply_item_user_flags(erhe::Item_base& item, const std::vector<std::string>& names)
{
    const erhe::property::Sealed_write_scope load_scope; // lock_edit can come before the others
    const erhe::property::Owner_type         owner_type = item.get_property_owner_type();
    for (const std::string& name : names) {
        const erhe::property::Dependency_property* const property = erhe::property::Property_registry::get().find_for_object(item, name);
        if ((property == nullptr) || !erhe::property::Property_flags::is_user_flag(property->get_metadata(owner_type).flags)) {
            log_gltf->warn("'{}': '{}' is no user flag of {} - ignored", item.get_name(), name, item.get_type_name());
            continue;
        }
        static_cast<void>(item.set_value(*property, erhe::property::Property_value{true}));
    }
}

namespace {

void append_json_string(std::string& out, const std::string_view text)
{
    out += '"';
    for (const char c : text) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default: {
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(c)));
                    out += buffer;
                } else {
                    out += c;
                }
                break;
            }
        }
    }
    out += '"';
}

} // anonymous namespace

auto instance_overrides_to_json(
    const std::vector<erhe::scene::Instance_override>&                                   overrides,
    const std::function<std::optional<std::size_t>(const erhe::primitive::Material&)>& material_index
) -> std::string
{
    if (overrides.empty()) {
        return std::string{};
    }
    std::string out{"["};
    const char* entry_separator = "";
    for (const erhe::scene::Instance_override& entry : overrides) {
        out += entry_separator;
        out += "{\"path\":";
        append_json_string(out, entry.relative_path);
        if (entry.clone_index.value_or(0) != 0) {
            out += fmt::format(",\"target\":{}", entry.clone_index.value());
        }
        out += ",\"properties\":{";
        const char* value_separator = "";
        for (const erhe::scene::Instance_override_value& value : entry.values) {
            out += value_separator;
            append_json_string(out, value.name);
            out += ':';
            append_json_string(out, value.text);
            value_separator = ",";
        }
        out += "}";
        if (!entry.material_path.empty()) {
            out += ",\"material\":";
            append_json_string(out, entry.material_path);
        }
        const std::optional<std::size_t> index = entry.material ? material_index(*entry.material) : std::optional<std::size_t>{};
        if (index.has_value()) {
            out += fmt::format(",\"material_index\":{}", index.value());
        }
        if (entry.transform_overridden) {
            out += ",\"transform\":[";
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 4; ++row) {
                    if ((column != 0) || (row != 0)) {
                        out += ',';
                    }
                    out += fmt::format("{}", entry.transform[column][row]);
                }
            }
            out += "]";
        }
        out += "}";
        entry_separator = ",";
    }
    out += "]";
    return out;
}

auto item_local_properties_to_json(const erhe::Item_base& item) -> std::string
{
    std::string out{"{"};
    const char* separator = "";
    const erhe::property::Owner_type owner_type = item.get_property_owner_type();
    item.for_each_local_value(
        [&](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
            const erhe::property::Property_metadata& metadata = property.get_metadata(owner_type);
            if ((metadata.flags & erhe::property::Property_flags::serialize) == 0u) {
                return;
            }
            if (metadata.bridge.is_bound()) {
                return; // native glTF field
            }
            if (item.get_expression(property).has_value()) {
                return; // formulas are session state (D14)
            }
            out += separator;
            append_json_string(out, erhe::property::Property_registry::get().qualified_name(item, property));
            out += ':';
            append_json_string(out, erhe::property::to_string(property, value));
            separator = ",";
        }
    );
    out += "}";
    return out;
}

auto apply_item_local_property(erhe::Item_base& item, const std::string_view name, const std::string_view value) -> bool
{
    const erhe::property::Dependency_property* property = erhe::property::Property_registry::get().find_for_object(item, name);
    if (property == nullptr) {
        log_gltf->warn("'{}': no property '{}' on {}", item.get_name(), name, item.get_type_name());
        return false;
    }
    const std::optional<erhe::property::Property_value> parsed = erhe::property::parse_value(item, *property, value);
    if (!parsed.has_value()) {
        log_gltf->warn("'{}': property '{}' value '{}' does not parse", item.get_name(), name, value);
        return false;
    }
    item.set_value(*property, parsed.value());
    return true;
}

auto item_local_object_references(const erhe::Item_base& item) -> std::vector<Item_object_reference_value>
{
    std::vector<Item_object_reference_value> references;
    const erhe::property::Owner_type owner_type = item.get_property_owner_type();
    item.for_each_local_value(
        [&](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
            // The same filters item_local_properties_to_json applies: what
            // is not written has nothing to resolve.
            const erhe::property::Property_metadata& metadata = property.get_metadata(owner_type);
            if ((metadata.flags & erhe::property::Property_flags::serialize) == 0u) {
                return;
            }
            if (metadata.bridge.is_bound()) {
                return;
            }
            if (item.get_expression(property).has_value()) {
                return;
            }
            if (!erhe::property::is_object_reference_type(property.get_type())) {
                return;
            }
            const std::shared_ptr<erhe::property::Dependency_object> object = erhe::property::get_referenced_object(value);
            std::shared_ptr<erhe::Item_base> referenced_item = std::dynamic_pointer_cast<erhe::Item_base>(object);
            if (!referenced_item) {
                return;
            }
            references.push_back(
                Item_object_reference_value{
                    .name   = erhe::property::Property_registry::get().qualified_name(item, property),
                    .target = std::move(referenced_item)
                }
            );
        }
    );
    return references;
}

auto apply_item_node_reference_property(erhe::Item_base& item, const std::string_view name, const std::shared_ptr<erhe::Item_base>& target) -> bool
{
    const erhe::property::Dependency_property* property = erhe::property::Property_registry::get().find_for_object(item, name);
    if (property == nullptr) {
        log_gltf->warn("'{}': no property '{}' on {}", item.get_name(), name, item.get_type_name());
        return false;
    }
    if (!erhe::property::is_object_reference_type(property->get_type())) {
        log_gltf->warn("'{}': property '{}' is not an object reference", item.get_name(), name);
        return false;
    }
    if (!item.set_value(*property, erhe::property::make_object_reference(property->get_type(), target))) {
        log_gltf->warn("'{}': property '{}' does not accept '{}'", item.get_name(), name, target ? target->get_name() : std::string{});
        return false;
    }
    return true;
}

void drop_unresolved_object_properties(
    std::vector<Unresolved_object_property>& unresolved,
    const erhe::Item_base&                   item,
    const std::vector<std::string>&          names
)
{
    if (names.empty()) {
        return;
    }
    unresolved.erase(
        std::remove_if(
            unresolved.begin(),
            unresolved.end(),
            [&item, &names](const Unresolved_object_property& entry) {
                if (entry.item.get() != &item) {
                    return false;
                }
                return std::find(names.begin(), names.end(), entry.property_name) != names.end();
            }
        ),
        unresolved.end()
    );
}

auto apply_item_local_property(erhe::Item_base& item, const std::string_view name, const std::string_view value, std::vector<Unresolved_object_property>& unresolved) -> bool
{
    const erhe::property::Dependency_property* property = erhe::property::Property_registry::get().find_for_object(item, name);
    if ((property != nullptr) && erhe::property::is_object_reference_type(property->get_type()) && !value.empty()) {
        const std::optional<erhe::property::Property_value> parsed = erhe::property::parse_value(item, *property, value);
        if (!parsed.has_value()) {
            std::shared_ptr<erhe::Item_base> shared_item = std::dynamic_pointer_cast<erhe::Item_base>(item.get_shared_reference());
            if (shared_item) {
                unresolved.push_back(
                    Unresolved_object_property{
                        .item          = std::move(shared_item),
                        .property_name = std::string{name},
                        .text          = std::string{value},
                    }
                );
                return false;
            }
        }
    }
    return apply_item_local_property(item, name, value);
}

void clear_local_properties_not_listed(erhe::Item_base& item, const std::function<bool(const erhe::property::Dependency_property& property)>& is_listed)
{
    const erhe::property::Owner_type owner_type = item.get_property_owner_type();
    erhe::property::Property_registry::get().for_each_property_of_object(
        owner_type,
        [&item, &is_listed, owner_type](const erhe::property::Dependency_property& property) {
            const erhe::property::Property_metadata& metadata = property.get_metadata(owner_type);
            if (property.is_read_only() || metadata.bridge.is_bound() || metadata.is_computed() || !item.has_local_value(property)) {
                return;
            }
            if (is_listed(property)) {
                return;
            }
            static_cast<void>(item.clear_value(property));
        }
    );
}

void apply_legacy_derived_item_flags(erhe::Item_base& item, const uint64_t listed_bits)
{
    if ((listed_bits & erhe::Item_flags::visible) == 0u) {
        item.set_value(erhe::Item_base::visible_property, false);
    }
    // shadow_cast and lightmapped are Mesh properties; an old file's node
    // flags carried the bits without effect.
    erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(&item);
    if (mesh == nullptr) {
        return;
    }
    if ((listed_bits & erhe::Item_flags::shadow_cast) != 0u) {
        mesh->set_value(erhe::scene::Mesh::shadow_cast_property, true);
    }
    if ((listed_bits & erhe::Item_flags::lightmapped) != 0u) {
        mesh->set_value(erhe::scene::Mesh::lightmapped_property, true);
    }
}

}
