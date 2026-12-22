#pragma once

#include "schematic/schematic_properties.hpp"
#include "schematic/schematic_shown_system.hpp"
#include "editor_item_bits.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"

#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene/xform.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// A scene with the Schematic_shown_system, for editor_level_tests and editor_geometry_graph_tests.
namespace editor::schematic_test {

using erhe::property::Dependency_property;
using erhe::scene::Mesh;
using erhe::scene::Node;
using erhe::scene::Xform;

// What a system that follows the scene hears, with the effective value of Schematic.shown at that moment.
class Report
{
public:
    const Node*                node    {nullptr};
    const Dependency_property* property{nullptr};
    bool                       shown   {false};
};

class Recording_system : public erhe::scene::INode_system
{
public:
    void on_node_registered    (Node&) override {}
    void on_node_unregistered  (Node&) override {}
    void on_node_active_changed(Node&) override {}
    void on_values_changed(Node& node, const Dependency_property& property) override
    {
        reports.push_back(Report{.node = &node, .property = &property, .shown = node.get_value(Schematic::shown_property)});
    }

    [[nodiscard]] auto count(const Dependency_property& property) const -> std::size_t
    {
        return static_cast<std::size_t>(std::count_if(reports.begin(), reports.end(), [&property](const Report& report) { return report.property == &property; }));
    }

    std::vector<Report> reports;
};

// Forwards the foliage flag and a move within the scene as Scene_root does.
class Schematic_test_host : public erhe::scene::Scene_host
{
public:
    Schematic_test_host()
        : scene{"schematic test scene", this}
    {
        scene.add_node_system(system);
        scene.add_node_system(recorder);
    }
    ~Schematic_test_host() noexcept override
    {
        scene.remove_node_system(recorder);
        scene.remove_node_system(system);
    }

    auto get_host_name   () const -> const char*         override { return "Schematic_test_host"; }
    auto get_hosted_scene()       -> erhe::scene::Scene* override { return &scene; }

    void register_node    (const std::shared_ptr<Node>& node)           override { scene.register_node  (node); }
    void unregister_node  (const std::shared_ptr<Node>& node)           override { scene.unregister_node(node); }
    void register_camera  (const std::shared_ptr<erhe::scene::Camera>&) override {}
    void unregister_camera(const std::shared_ptr<erhe::scene::Camera>&) override {}
    void register_mesh    (const std::shared_ptr<Mesh>&)                override {}
    void unregister_mesh  (const std::shared_ptr<Mesh>&)                override {}
    void register_skin    (const std::shared_ptr<erhe::scene::Skin>&)   override {}
    void unregister_skin  (const std::shared_ptr<erhe::scene::Skin>&)   override {}
    void register_light   (const std::shared_ptr<erhe::scene::Light>&)  override {}
    void unregister_light (const std::shared_ptr<erhe::scene::Light>&)  override {}

    void on_prim_moved(erhe::Typed& prim) override
    {
        Node* const node = dynamic_cast<Node*>(&prim);
        if (node != nullptr) {
            system.refresh(*node);
        }
    }
    void on_mesh_flags_changed(const std::shared_ptr<Mesh>& mesh, const uint64_t old_flag_bits, const uint64_t new_flag_bits) override
    {
        if (mesh && (((old_flag_bits ^ new_flag_bits) & Editor_item_flags::foliage) != 0)) {
            system.refresh(*mesh);
        }
    }
    void on_mesh_primitives_changed    (const std::shared_ptr<Mesh>&) override {}
    void on_mesh_material_changed      (const std::shared_ptr<Mesh>&) override {}
    void on_mesh_transform_changed     (const std::shared_ptr<Mesh>&) override {}
    void on_mesh_primitive_data_changed(const std::shared_ptr<Mesh>&) override {}
    void on_mesh_display_color_changed (const std::shared_ptr<Mesh>&) override {}
    void on_mesh_lod_changed           (const std::shared_ptr<Mesh>&, const erhe::scene::Lod_data&) override {}
    void on_mesh_bounds_changed        (const std::shared_ptr<Mesh>&) override {}
    void on_light_changed              (const std::shared_ptr<erhe::scene::Light>&) override {}

    erhe::scene::Scene     scene;
    Schematic_shown_system system;
    Recording_system       recorder;
};

[[nodiscard]] inline auto make_piece(const char* name) -> std::shared_ptr<Mesh>
{
    std::shared_ptr<Mesh> piece = std::make_shared<Mesh>(name);
    editor::write_kit_piece(*piece, editor::Kit_piece_data{.shape = "block", .parameters = "{}"});
    return piece;
}

[[nodiscard]] inline auto make_layout(Schematic_test_host& host) -> std::shared_ptr<Xform>
{
    std::shared_ptr<Xform> layout = std::make_shared<Xform>("layout");
    layout->set_value(Kit_layout::pattern_property, std::string{"{}"});
    layout->set_parent(host.scene.get_root_node());
    return layout;
}

} // namespace editor::schematic_test
