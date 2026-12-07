#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"

#include <algorithm>

namespace editor {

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
    if (graph().is_evaluation_needed()) {
        return true;
    }
    for (const std::shared_ptr<Texture_graph_node>& node : nodes()) {
        if (node->has_run_in_progress()) {
            return true; // an iteration run renders the outputs again when it completes
        }
        const bool output = (dynamic_cast<const Texture_output_node*>(node.get()) != nullptr) || (dynamic_cast<const Texture_material_output_node*>(node.get()) != nullptr);
        if (output && (node->preview_needs_render() || node->is_waiting_for_program())) {
            return true;
        }
    }
    return false;
}

void Graph_texture::drop_output_compression()
{
    // The compressed copy is in the layout of the holders it was made for (doc/editor/graph_texture.md "Compressed bakes").
    for (const std::shared_ptr<Texture_graph_node>& node : nodes()) {
        Texture_output_node* const output_node = dynamic_cast<Texture_output_node*>(node.get());
        if (output_node != nullptr) {
            output_node->drop_compression();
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

void Graph_texture::request_compression_after_next_bake()
{
    m_compress_after_next_bake = true;
}

auto Graph_texture::has_compression_request() const -> bool
{
    return m_compress_after_next_bake;
}

void Graph_texture::clear_compression_request()
{
    m_compress_after_next_bake = false;
}

auto Graph_texture::get_attribution() const -> const Graph_attribution&
{
    return m_attribution;
}

void Graph_texture::set_attribution(const Graph_attribution& attribution)
{
    m_attribution = attribution;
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
