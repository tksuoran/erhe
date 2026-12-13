#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/embedded_group.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_group_library.hpp"
#include "texture_graph/nodes/texture_buffer_node.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_image_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"
#include "texture_graph/nodes/texture_sdf_render_node.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace editor {

namespace {

enum class Node_defaults : unsigned int
{
    new_node    = 0,
    saved_graph = 1
};

[[nodiscard]] auto make_node(
    App_context&                     context,
    const Embedded_descriptor_table& embedded,
    const Embedded_group_table&      groups,
    const std::string&               type_name,
    const Node_defaults              defaults
) -> std::shared_ptr<Texture_graph_node>
{
    // The graph's own descriptor comes first: a saved graph keeps its node if a later erhe adds a type of that name.
    if (const std::shared_ptr<const Embedded_descriptor> embedded_descriptor = embedded.find(type_name); embedded_descriptor) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_descriptor_node>(embedded_descriptor);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (const std::shared_ptr<const Embedded_group> embedded_group = groups.find(type_name); embedded_group) {
        std::shared_ptr<Texture_group_node> group = std::make_shared<Texture_group_node>(context);
        group->set_factory_type_name(type_name);
        group->set_embedded_group(embedded_group);
        return group;
    }
    // The output nodes are bespoke sinks (no descriptor of their own); every
    // other node type is a descriptor-driven Texture_descriptor_node.
    if (type_name == "output") {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_output_node>(context);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == "material_output") {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_material_output_node>(context);
        node->set_factory_type_name(type_name);
        return node;
    }
    // A saved target without a size key rendered at the 512 the absolute choice starts with.
    const Target_size_mode size_mode = (defaults == Node_defaults::saved_graph) ? Target_size_mode::absolute : Target_size_mode::relative;
    if (type_name == "buffer") {
        // A saved buffer without the format key was rendered 8-bit.
        const Texture_target_format format = (defaults == Node_defaults::saved_graph) ? Texture_target_format::unorm8 : Texture_target_format::float16;
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_buffer_node>(context, format, size_mode);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == texture_iterate_begin_type) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_iterate_begin_node>();
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == texture_iterate_end_type) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_iterate_end_node>(size_mode);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == texture_group_type) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_group_node>(context);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == texture_group_input_type) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_group_input_node>();
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == texture_group_output_type) {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_group_output_node>();
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == "image") {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_image_node>(context);
        node->set_factory_type_name(type_name);
        return node;
    }
    if (type_name == "sdf_render") {
        std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_sdf_render_node>(context);
        node->set_factory_type_name(type_name);
        return node;
    }

    const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(type_name);
    if (descriptor == nullptr) {
        const Texture_group_library_entry* library_entry = find_texture_group_library_entry(type_name);
        if (library_entry == nullptr) {
            return {};
        }
        std::shared_ptr<Texture_group_node> group = std::make_shared<Texture_group_node>(context);
        group->set_factory_type_name(type_name);
        group->set_library_entry(*library_entry);
        return group;
    }
    std::shared_ptr<Texture_graph_node> node = std::make_shared<Texture_descriptor_node>(*descriptor);
    node->set_factory_type_name(type_name); // used by graph serialization to recreate the node
    return node;
}

[[nodiscard]] auto no_embedded_descriptors() -> const Embedded_descriptor_table&
{
    static const Embedded_descriptor_table empty{};
    return empty;
}

[[nodiscard]] auto no_embedded_groups() -> const Embedded_group_table&
{
    static const Embedded_group_table empty{};
    return empty;
}

} // namespace

auto make_texture_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Texture_graph_node>
{
    return make_node(context, no_embedded_descriptors(), no_embedded_groups(), type_name, Node_defaults::new_node);
}

auto make_texture_graph_node(
    App_context&                     context,
    const Embedded_descriptor_table& embedded,
    const Embedded_group_table&      groups,
    const std::string&               type_name
) -> std::shared_ptr<Texture_graph_node>
{
    return make_node(context, embedded, groups, type_name, Node_defaults::new_node);
}

auto make_saved_texture_graph_node(
    App_context&                     context,
    const Embedded_descriptor_table& embedded,
    const Embedded_group_table&      groups,
    const std::string&               type_name,
    const nlohmann::json&            saved_parameters
) -> std::shared_ptr<Texture_graph_node>
{
    // A library group writes its interface and no path (doc/editor/texture_graph.md "Library groups"), as an embedded group does.
    const bool saved_library_group =
        (type_name != texture_group_type) &&
        !embedded.find(type_name) &&
        !groups.find(type_name) &&
        saved_parameters.is_object() &&
        saved_parameters.contains("interface") &&
        !saved_parameters.contains("path");
    if (saved_library_group && (find_texture_group_library_entry(type_name) == nullptr)) {
        std::shared_ptr<Texture_group_node> group = std::make_shared<Texture_group_node>(context);
        group->set_factory_type_name(type_name);
        group->set_missing_library_type(
            is_texture_group_reserved_type_name(type_name)
                ? fmt::format("'{}' is a built-in node type, no longer a library group", type_name)
                : fmt::format("the library has no group '{}'", type_name)
        );
        return group;
    }
    return make_node(context, embedded, groups, type_name, Node_defaults::saved_graph);
}

} // namespace editor
