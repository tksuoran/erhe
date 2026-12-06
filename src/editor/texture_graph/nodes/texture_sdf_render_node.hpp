#pragma once

#include "texture_graph/texture_graph_node.hpp"
#include "app_message.hpp"

#include "erhe_message_bus/message_bus.hpp"
#include "erhe_texgen/compose_node.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace erhe::sdf { class Sdf_function; }

namespace editor {

class App_context;
class Graph_mesh;
class Sdf_render_program;

// Entries of the color index table (doc/plans/material_maker_import.md R9).
constexpr std::size_t sdf_render_color_index_count = 8;

enum class Sdf_render_state : unsigned int
{
    rendering = 0, // the function is emitted into the node's descriptor
    missing   = 1, // no Graph Mesh, or it publishes no function under the output name
    failed    = 2  // the function has no texture program form (doc/plans/material_maker_import.md D13)
};

[[nodiscard]] auto c_str(Sdf_render_state state) -> const char*;

// Renders a function a Graph Mesh publishes, as raymarching.mmg does
// (doc/editor/texture_graph.md "SDF render node").
class Texture_sdf_render_node : public Texture_graph_node
{
public:
    explicit Texture_sdf_render_node(App_context& context);
    ~Texture_sdf_render_node() noexcept override;

    // Implements Texture_graph_node
    void evaluate             (Texture_graph& graph) override;
    void imgui                () override;
    void on_removed_from_graph() override;
    void write_parameters     (nlohmann::json& out) const override;
    void read_parameters      (const nlohmann::json& in) override;
    [[nodiscard]] auto descriptor() const -> const erhe::texgen::Node_descriptor* override;
    void configure(erhe::texgen::Compose_node& compose_node) const override;

    [[nodiscard]] auto get_state           () const -> Sdf_render_state;
    [[nodiscard]] auto get_error           () const -> const std::string&;
    [[nodiscard]] auto is_graph_mesh_resolved() const -> bool;
    [[nodiscard]] auto get_source_hash     () const -> std::uint64_t;
    [[nodiscard]] auto get_slot_count      () const -> std::size_t;
    [[nodiscard]] auto get_name_suffix     () const -> const std::string&;

private:
    void subscribe();
    // The held Graph Mesh, else the named one of the hosting scene's library; main thread.
    [[nodiscard]] auto resolve() -> std::shared_ptr<Graph_mesh>;
    // Emits m_function; a new source builds a new descriptor, the same source keeps it.
    void update_program();
    // Drops the Graph Mesh (keeping its current name), the function and the program.
    void release();
    void set_missing(std::string&& error);
    void on_sdf_function(Graph_mesh_sdf_function_message& message);
    void on_items_removed(Items_removed_message& message);

    App_context&                                                     m_context;
    std::string                                                      m_graph_mesh_name;
    std::string                                                      m_output_name{"output"};
    std::vector<erhe::texgen::Parameter_value>                       m_parameter_values; // parallel to sdf_render_parameters()
    std::string                                                      m_name_suffix;
    std::string                                                      m_slot_uniform_name;
    std::weak_ptr<Graph_mesh>                                        m_graph_mesh; // weak: its output material may sample this graph
    std::shared_ptr<const erhe::sdf::Sdf_function>                   m_function;
    std::shared_ptr<const Sdf_render_program>                        m_program;
    std::vector<std::array<float, 4>>                                m_slots;
    std::uint64_t                                                    m_source_hash{0};
    Sdf_render_state                                                 m_state{Sdf_render_state::missing};
    std::string                                                      m_error;
    erhe::message_bus::Subscription<Graph_mesh_sdf_function_message> m_sdf_function_subscription;
    erhe::message_bus::Subscription<Items_removed_message>           m_items_removed_subscription;
    bool                                                             m_subscribed{false};
};

} // namespace editor
