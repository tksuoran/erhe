#include "texture_graph/texture_embedded_group.hpp"

#include <fmt/format.h>

namespace editor {

using json = nlohmann::json;

auto make_embedded_group_name(const json& asset) -> std::string
{
    return make_embedded_group_name(Embedded_descriptor_table::group_name_prefix, asset);
}

auto to_embedded_descriptor(const std::shared_ptr<const Embedded_group_descriptor>& descriptor) -> std::shared_ptr<const Embedded_descriptor>
{
    return std::static_pointer_cast<const Embedded_descriptor>(descriptor);
}

auto read_embedded_tables(
    const json&                root,
    const Embedded_group*      embedded_asset,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string
{
    out_descriptors = Embedded_descriptor_table{};
    out_groups      = Embedded_group_table{};
    if (!root.is_object()) {
        return {}; // the graph load names the error
    }
    if (root.contains("descriptors")) {
        if (std::string refusal = out_descriptors.read_json(root["descriptors"]); !refusal.empty()) {
            return refusal;
        }
    }
    if (embedded_asset != nullptr) {
        if (root.contains("groups")) {
            return fmt::format("embedded group '{}' holds 'groups'; the groups it nests are entries of the graph's table", embedded_asset->name);
        }
        // The asset's own descriptors win over the graph's of the same name, which its nodes then do not name.
        std::string refusal;
        for (const std::shared_ptr<const Embedded_group_descriptor>& entry : embedded_asset->descriptors) {
            const std::shared_ptr<const Embedded_descriptor> descriptor = to_embedded_descriptor(entry);
            if (!out_descriptors.find(descriptor->name) && !out_descriptors.add(descriptor, refusal)) {
                return refusal;
            }
        }
        for (const std::shared_ptr<const Embedded_group>& nested : embedded_asset->groups) {
            if (!out_groups.add(nested, refusal)) {
                return refusal;
            }
        }
        return {};
    }
    if (root.contains("groups")) {
        return out_groups.read_json(root["groups"], out_descriptors);
    }
    return {};
}

} // namespace editor
