#pragma once

#include "texture_graph/texture_graph_node.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace editor {

class Embedded_descriptor;
class Texture_node_generic_info;

// Deterministic reseed value for a node id (monotonic counter mixed with the
// id; no C++ RNG, per the environment's determinism rule). Shared by the
// per-node Reseed button and the window's graph-level "Reseed all".
[[nodiscard]] auto texture_graph_next_reseed_value(std::size_t node_id) -> float;

// The canvas-safe widget of one descriptor parameter; returns whether the value changed.
auto texture_parameter_widget(
    const erhe::texgen::Parameter_descriptor& parameter,
    erhe::texgen::Parameter_value&            value,
    float                                     content_scale
) -> bool;

// JSON of the point-list parameters (doc/editor/texture_graph.md "Point-list parameters").
[[nodiscard]] auto texture_points_json (const std::vector<erhe::texgen::Point_2d>& points) -> nlohmann::json;
[[nodiscard]] auto texture_splines_json(const std::vector<erhe::texgen::Spline_point>& points) -> nlohmann::json;
[[nodiscard]] auto texture_lattice_json(int size_x, int size_y, const std::vector<erhe::texgen::Point_2d>& points) -> nlohmann::json;

// Generic texture graph node driven entirely by an erhe::texgen::Node_descriptor.
//
// Decision 4 in doc/editor/texture_graph.md: "Nodes are data - one generic node
// class". Every MVP node type (uniform color, perlin, voronoi, bricks, shape,
// blend, colorize, transform, brightness/contrast, normal map) is an instance
// of this class holding a reference to its immutable descriptor plus the live
// parameter values. The descriptors are the only thing that differ, so there is
// no per-type C++ subclass (mirrors Geometry_unary_operation_node).
//
// - pins are built from the descriptor (build_pins_from_descriptor), so they
//   cannot drift from the descriptor's inputs / outputs.
// - m_parameter_values is parallel to descriptor.parameters and stores the
//   typed value for each parameter (float / color / enum index / bool / size
//   exponent) in erhe::texgen::Parameter_value.
// - imgui() renders one canvas-safe widget per parameter (steppers for enums,
//   drag fields for floats / colors, a checkbox for bools; no popups).
// - configure() copies the live values into a Compose_node; descriptor()
//   exposes the descriptor. Step 3 uses both to assemble the compose DAG.
class Texture_descriptor_node : public Texture_graph_node
{
public:
    explicit Texture_descriptor_node(const erhe::texgen::Node_descriptor& descriptor);
    // A node of a descriptor its graph owns; the node keeps the descriptor alive (undo, clipboard).
    explicit Texture_descriptor_node(const std::shared_ptr<const Embedded_descriptor>& embedded);

    // Null for a node of a registered descriptor.
    [[nodiscard]] auto get_embedded_descriptor() const -> const std::shared_ptr<const Embedded_descriptor>&;

    // Ports that grow (doc/editor/texture_graph.md): a generic node repeats its template's ports and
    // parameters arity times. get_max_arity() is 1 for a node that is not generic.
    [[nodiscard]] auto get_arity    () const -> std::size_t;
    [[nodiscard]] auto get_max_arity() const -> std::size_t;
    // The repeated runs of the template, which map a pin slot from one arity to another.
    [[nodiscard]] auto get_generic_layout() const -> const erhe::texgen::Generic_layout&;
    // Rebuilds the pins and parameters for arity (1 to get_max_arity()); a kept parameter keeps
    // its value. The pins must have no links: Texture_graph_arity_operation removes and restores them.
    void set_arity(std::size_t arity);

    // Implements Texture_graph_node
    void evaluate (Texture_graph& graph) override;
    void imgui    () override;
    [[nodiscard]] auto descriptor() const -> const erhe::texgen::Node_descriptor* override;
    void configure(erhe::texgen::Compose_node& compose_node) const override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    // Node Properties: the widgets of the parameters that are no properties (gradient, curve, point lists).
    [[nodiscard]] auto has_unregistered_parameters() const -> bool override;
    void unregistered_parameters_imgui(App_context& context) override;

    // True when this node's descriptor uses a per-node seed (a Reseed button is
    // shown and the graph-level "Reseed all" targets it).
    [[nodiscard]] auto is_seeded() const -> bool;

    // Registered parameter properties (property-system D27 / section 4.5):
    // one subtype per descriptor, allocated by
    // register_texture_graph_properties() at startup; the bridges reach the
    // live values through these accessors (registration is descriptor-driven,
    // not a static class member, so it has no class access).
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    [[nodiscard]] auto parameter_value(std::size_t index) -> erhe::texgen::Parameter_value&;
    [[nodiscard]] auto parameter_value(std::size_t index) const -> const erhe::texgen::Parameter_value&;
    [[nodiscard]] auto get_seed() const -> float { return m_seed; }
    void set_seed(const float seed) { m_seed = seed; }

    // Parameter expressions (doc/editor/texture_graph.md "Parameter expressions"): the registered
    // property of a parameter or of "seed", null for one without (an embedded descriptor's, a gradient).
    [[nodiscard]] auto find_parameter_property(std::string_view name) const -> const erhe::property::Dependency_property*;
    [[nodiscard]] auto has_parameter_expression(std::string_view name) const -> bool override;

private:
    void init_parameter_values();
    void update_parameter_properties();
    void write_expressions(nlohmann::json& out) const;
    void apply_expressions(const nlohmann::json& in);
    [[nodiscard]] auto refuse_expressions(const nlohmann::json& in) const -> std::string;
    // A value write that keeps the bridged storage: the parameter is no longer driven.
    void clear_parameter_expressions();
    void begin_driven_widget(const erhe::property::Dependency_property* property) const;
    void end_driven_widget  (const erhe::property::Dependency_property* property) const;

    std::shared_ptr<const Embedded_descriptor>           m_embedded;          // owns m_descriptor at arity 1 when set
    std::shared_ptr<const erhe::texgen::Node_descriptor> m_embedded_expansion; // owns m_descriptor for an embedded node above arity 1
    const Texture_node_generic_info*                     m_generic_info{nullptr}; // a registered generic type
    erhe::texgen::Generic_layout                         m_generic_layout;
    const erhe::texgen::Node_descriptor*                 m_descriptor;
    std::size_t                                          m_arity    {1};
    std::size_t                                          m_max_arity{1};
    std::vector<erhe::texgen::Parameter_value>           m_parameter_values; // parallel to m_descriptor->parameters
    float                                                m_seed{0.0f};        // feeds $seed when the descriptor is seeded
    std::vector<const erhe::property::Dependency_property*> m_parameter_properties; // parallel to m_descriptor->parameters
    const erhe::property::Dependency_property*           m_seed_property{nullptr};
};

} // namespace editor
