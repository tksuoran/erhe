#include "windows/attached_property_listing.hpp"
#include "prefabs/instance_structure.hpp"

#include "erhe_item/item.hpp"

#include "erhe_property/attached_group.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_metadata.hpp"

namespace editor {

auto is_extra_property_listed(
    const erhe::property::Dependency_object&   object,
    const erhe::property::Dependency_property& property
) -> bool
{
    if (!property.is_attached()) {
        return
            erhe::property::Property_registry::get().is_secondary_property(object, property) &&
            object.has_own_value(property);
    }
    return erhe::property::is_attached_property_listed(object, property);
}

void collect_addable_properties(
    const erhe::property::Dependency_object&                 object,
    const Developer_mode                                     developer_mode,
    std::vector<const erhe::property::Dependency_property*>& out
)
{
    const erhe::property::Owner_type owner_type = object.get_property_owner_type();
    const auto consider = [&object, owner_type, developer_mode, &out](const erhe::property::Dependency_property& property) {
        if ((developer_mode == Developer_mode::hidden) && property.get_metadata(owner_type).ui.developer_only) {
            return;
        }
        if (is_extra_property_listed(object, property)) {
            return;
        }
        const erhe::Item_base* const item = dynamic_cast<const erhe::Item_base*>(&object);
        if ((item != nullptr) && attached_property_refusal(*item, property).has_value()) {
            return;
        }
        out.push_back(&property);
    };
    const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
    const erhe::property::Property_list attached  = registry.get_attached_properties_of(owner_type);
    const erhe::property::Property_list secondary = registry.get_secondary_properties(object);
    for (const erhe::property::Dependency_property* const property : *attached) {
        consider(*property);
    }
    for (const erhe::property::Dependency_property* const property : *secondary) {
        consider(*property);
    }
}

}
