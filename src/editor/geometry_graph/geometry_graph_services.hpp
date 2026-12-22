#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::primitive { class Material; }

namespace editor {

class App_context;
class Geometry_graph_node;
class Graph_mesh;
class Group_node;
class Operation;
enum class Geometry_group_action : unsigned int;
enum class Operation_outcome : unsigned int;

// What the nodes of a geometry graph ask of the editor around them. Null in App_context where there is no editor:
// a graph is built and evaluated without one.
class IGeometry_graph_services
{
public:
    virtual ~IGeometry_graph_services() noexcept = default;

    // The node types whose code reaches the scene or the renderer; null for every other name.
    [[nodiscard]] virtual auto make_node(std::string_view type_name) -> std::shared_ptr<Geometry_graph_node> = 0;
    // The materials of the scene that hosts the node; null without a scene.
    [[nodiscard]] virtual auto get_materials(const Geometry_graph_node& node) -> const std::vector<std::shared_ptr<erhe::primitive::Material>>* = 0;
    [[nodiscard]] virtual auto is_shown(const Graph_mesh& graph_mesh) -> bool = 0;

    // Puts an operation whose change is made already on the undo stack; a refused one (a live edit is open) is undone.
    virtual auto record_applied    (const std::shared_ptr<Operation>& operation) -> Operation_outcome = 0;
    // Of the Graph Mesh that owns the node.
    virtual void record_designation(const Geometry_graph_node& node, std::size_t display_id, std::size_t ghost_id) = 0;

    virtual void run_group_action   (const std::shared_ptr<Group_node>& node, Geometry_group_action action) = 0;
    virtual void close_group        (Group_node& node) = 0;
    virtual void note_groups_changed() = 0;
};

class Geometry_graph_services final : public IGeometry_graph_services
{
public:
    explicit Geometry_graph_services(App_context& context);

    // Implements IGeometry_graph_services
    [[nodiscard]] auto make_node    (std::string_view type_name) -> std::shared_ptr<Geometry_graph_node> override;
    [[nodiscard]] auto get_materials(const Geometry_graph_node& node) -> const std::vector<std::shared_ptr<erhe::primitive::Material>>* override;
    [[nodiscard]] auto is_shown     (const Graph_mesh& graph_mesh) -> bool override;
    auto record_applied     (const std::shared_ptr<Operation>& operation) -> Operation_outcome override;
    void record_designation (const Geometry_graph_node& node, std::size_t display_id, std::size_t ghost_id) override;
    void run_group_action   (const std::shared_ptr<Group_node>& node, Geometry_group_action action) override;
    void close_group        (Group_node& node) override;
    void note_groups_changed() override;

private:
    App_context& m_context;
};

} // namespace editor
