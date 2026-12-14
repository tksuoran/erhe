#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/generated/graph_evaluation.hpp"
#include "scene/generated/scene_settings.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"

#include <algorithm>

namespace editor {

namespace {

// True when a node follows the scene's choice.
auto mark_scene_evaluated_dirty(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes) -> bool
{
    bool any = false;
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        if (node->follows_scene_evaluation()) {
            node->mark_dirty();
            any = true;
        }
        if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node.get()); group != nullptr) {
            if (const std::shared_ptr<Graph_texture>& subgraph = group->get_subgraph(); subgraph) {
                any = mark_scene_evaluated_dirty(subgraph->nodes()) || any;
            }
        }
    }
    return any;
}

void mark_time_readers_dirty(const std::vector<std::shared_ptr<Texture_graph_node>>& nodes)
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        if (node->reads_time()) {
            node->mark_dirty();
        }
        // An inner buffer renders on its own; the group's preview reads time through it or itself.
        if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node.get()); group != nullptr) {
            if (const std::shared_ptr<Graph_texture>& subgraph = group->get_subgraph(); subgraph) {
                mark_time_readers_dirty(subgraph->nodes());
            }
        }
    }
}

} // anonymous namespace

const erhe::property::Property<float> Graph_texture::time_property = erhe::property::Property<float>::register_member(
    "time", Graph_texture::property_owner_type(), &Graph_texture::m_time,
    erhe::property::Property_metadata{
        .default_value = 0.0f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = erhe::property::Property_ui{.step = 0.01f, .group = "Texture Graph", .tooltip = "The value $time reads in this graph's nodes", .label = "Time"}
    },
    [](Graph_texture& graph_texture) {
        graph_texture.on_time_changed();
    }
);

Graph_texture::Graph_texture()
    : Graph_asset{"Graph Texture"}
{
}

Graph_texture::Graph_texture(const std::string_view name)
    : Graph_asset{name}
{
}

Graph_texture::~Graph_texture() noexcept = default;

auto Graph_texture::get_referenced_texture() const -> const erhe::graphics::Texture*
{
    // The graph's output is whatever its (first) output node has baked. Material
    // and other multi-texture sinks are not exposed as a single reference.
    for (const std::shared_ptr<Texture_graph_node>& node : m_nodes) {
        const Texture_output_node* output_node = dynamic_cast<const Texture_output_node*>(node.get());
        if (output_node != nullptr) {
            const erhe::graphics::Texture* texture = output_node->get_baked_texture();
            if (texture != nullptr) {
                return texture;
            }
        }
    }
    return nullptr;
}

void Graph_texture::add_user(erhe::graphics::Texture_reference_user& user)
{
    // A material that binds the same graph into two slots registers twice and
    // unregisters twice, so the list holds one entry per binding.
    const std::lock_guard<std::mutex> lock{m_users_mutex};
    m_users.push_back(&user);
    m_users_changed = true;
}

void Graph_texture::remove_user(erhe::graphics::Texture_reference_user& user)
{
    const std::lock_guard<std::mutex> lock{m_users_mutex};
    const std::vector<erhe::graphics::Texture_reference_user*>::iterator i = std::find(m_users.begin(), m_users.end(), &user);
    if (i != m_users.end()) {
        m_users.erase(i);
    }
    m_users_changed = true;
}

auto Graph_texture::take_users_changed() -> bool
{
    const std::lock_guard<std::mutex> lock{m_users_mutex};
    const bool changed = m_users_changed;
    m_users_changed = false;
    return changed;
}

auto Graph_texture::has_pending_bake() const -> bool
{
    if (m_bake_running || graph().is_evaluation_needed()) {
        return true;
    }
    for (const std::shared_ptr<Texture_graph_node>& node : nodes()) {
        if (node->has_run_in_progress()) {
            return true; // an iteration run renders the outputs again when it completes
        }
        if (node->is_bake_output() && (node->preview_needs_render() || node->is_waiting_for_program())) {
            return true;
        }
    }
    return false;
}

void Graph_texture::set_bake_running(const bool running)
{
    m_bake_running = running;
}

void Graph_texture::on_users_changed()
{
    // The compressed copy is in the layout of the holders it was made for (doc/editor/graph_texture.md
    // "Compressed bakes"), and the bake format follows the slot kind.
    for (const std::shared_ptr<Texture_graph_node>& node : nodes()) {
        Texture_output_node* const output_node = dynamic_cast<Texture_output_node*>(node.get());
        if (output_node != nullptr) {
            output_node->on_users_changed();
        }
    }
}

void Graph_texture::notify_referenced_texture_changed()
{
    const std::lock_guard<std::mutex> lock{m_users_mutex};
    for (erhe::graphics::Texture_reference_user* user : m_users) {
        user->on_referenced_texture_changed();
    }
}

void Graph_texture::get_users(std::vector<erhe::graphics::Texture_reference_user*>& out_users) const
{
    const std::lock_guard<std::mutex> lock{m_users_mutex};
    out_users = m_users;
}

void Graph_texture::on_loaded()
{
    m_store_after_load   = true;
    m_wants_stored_bakes = true;
}

auto Graph_texture::wants_stored_bakes() const -> bool
{
    return m_wants_stored_bakes;
}

void Graph_texture::clear_stored_bake_request()
{
    m_wants_stored_bakes = false;
}

auto Graph_texture::is_waiting_for_source() const -> bool
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes()) {
        if (node->is_waiting_for_source()) {
            return true;
        }
        const Texture_group_node* const group = dynamic_cast<const Texture_group_node*>(node.get());
        if ((group != nullptr) && group->get_subgraph() && group->get_subgraph()->is_waiting_for_source()) {
            return true;
        }
    }
    return false;
}

auto Graph_texture::wants_store_after_load() const -> bool
{
    return m_store_after_load;
}

void Graph_texture::clear_store_after_load()
{
    m_store_after_load = false;
}

auto Graph_texture::is_compressed_by_command() const -> bool
{
    return m_compressed_by_command;
}

void Graph_texture::set_compressed_by_command()
{
    m_compressed_by_command = true;
}

void Graph_texture::clear_compressed_by_command()
{
    m_compressed_by_command = false;
}

auto Graph_texture::get_evaluation() const -> Graph_evaluation
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    return scene_root ? scene_root->get_scene_settings().graph_evaluation : Graph_evaluation::faster;
}

void Graph_texture::on_evaluation_changed()
{
    if (mark_scene_evaluated_dirty(nodes())) {
        graph().request_target_sizes();
    }
}

auto Graph_texture::get_bake_encoder() const -> Graph_bake_encoder
{
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(this);
    return scene_root ? scene_root->get_scene_settings().graph_bake_encoder : Graph_bake_encoder::gpu;
}

auto Graph_texture::missed_format_update() const -> bool
{
    return m_missed_format_update;
}

void Graph_texture::set_missed_format_update()
{
    m_missed_format_update = true;
}

void Graph_texture::clear_missed_format_update()
{
    m_missed_format_update = false;
}

auto Graph_texture::get_attribution() const -> const Graph_attribution&
{
    return m_attribution;
}

void Graph_texture::set_attribution(const Graph_attribution& attribution)
{
    m_attribution = attribution;
}

auto Graph_texture::get_time() const -> float
{
    return m_time;
}

void Graph_texture::set_time(const float time)
{
    set_value(time_property, time);
}

void Graph_texture::on_time_changed()
{
    mark_time_readers_dirty(nodes());
}

auto Graph_texture::get_embedded_descriptors() const -> const Embedded_descriptor_table&
{
    return m_embedded_descriptors;
}

void Graph_texture::set_embedded_descriptors(Embedded_descriptor_table&& table)
{
    m_embedded_descriptors = std::move(table);
}

auto Graph_texture::get_embedded_groups() const -> const Embedded_group_table&
{
    return m_embedded_groups;
}

void Graph_texture::set_embedded_groups(Embedded_group_table&& table)
{
    m_embedded_groups = std::move(table);
}

} // namespace editor
