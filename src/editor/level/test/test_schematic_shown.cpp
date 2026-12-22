#include "schematic/schematic_properties.hpp"
#include "schematic/schematic_shown_system.hpp"
#include "editor_item_bits.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"

#include "erhe_property/attached_group.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

using editor::Editor_item_flags;
using editor::Kit_layout;
using editor::Kit_piece;
using editor::Schematic;
using editor::Schematic_shown_system;
using erhe::property::Dependency_property;
using erhe::property::Value_source;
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

[[nodiscard]] auto make_piece(const char* name) -> std::shared_ptr<Mesh>
{
    std::shared_ptr<Mesh> piece = std::make_shared<Mesh>(name);
    editor::write_kit_piece(*piece, editor::Kit_piece_data{.shape = "block", .parameters = "{}"});
    return piece;
}

[[nodiscard]] auto make_layout(Schematic_test_host& host) -> std::shared_ptr<Xform>
{
    std::shared_ptr<Xform> layout = std::make_shared<Xform>("layout");
    layout->set_value(Kit_layout::pattern_property, std::string{"{}"});
    layout->set_parent(host.scene.get_root_node());
    return layout;
}

[[nodiscard]] auto is_shown(const Node& node) -> bool
{
    return node.get_value(Schematic::shown_property);
}

// One report of Schematic.shown for the node, made when the effective value was already the new one; clears the reports.
void expect_one_report(Schematic_test_host& host, const Node& node, const bool shown)
{
    EXPECT_EQ(is_shown(node), shown);
    ASSERT_EQ(host.recorder.count(Schematic::shown_property.get()), std::size_t{1});
    for (const Report& report : host.recorder.reports) {
        if (report.property == &Schematic::shown_property.get()) {
            EXPECT_EQ(report.node, &node);
            EXPECT_EQ(report.shown, shown);
        }
    }
    host.recorder.reports.clear();
}

} // anonymous namespace

TEST(Schematic_shown, the_default_is_true_for_a_kit_piece_alone)
{
    Schematic_test_host host;
    const std::shared_ptr<Mesh>  piece   = make_piece("piece");
    const std::shared_ptr<Mesh>  foliage = make_piece("foliage");
    const std::shared_ptr<Mesh>  element = make_piece("element");
    const std::shared_ptr<Mesh>  on_top  = make_piece("on top of the element");
    const std::shared_ptr<Mesh>  cube    = std::make_shared<Mesh>("cube");
    const std::shared_ptr<Xform> empty   = std::make_shared<Xform>("empty");
    const std::shared_ptr<Xform> layout  = make_layout(host);
    foliage->enable_flag_bits(Editor_item_flags::foliage);
    piece  ->set_parent(host.scene.get_root_node());
    foliage->set_parent(host.scene.get_root_node());
    cube   ->set_parent(host.scene.get_root_node());
    empty  ->set_parent(host.scene.get_root_node());
    element->set_parent(layout);
    on_top ->set_parent(element);

    EXPECT_TRUE (is_shown(*piece));
    EXPECT_TRUE (is_shown(*on_top));
    EXPECT_FALSE(is_shown(*foliage));
    EXPECT_FALSE(is_shown(*element));
    EXPECT_FALSE(is_shown(*layout));
    EXPECT_FALSE(is_shown(*cube));
    EXPECT_FALSE(is_shown(*empty));
    EXPECT_EQ(piece->get_value_source(Schematic::shown_property), Value_source::default_value);
    EXPECT_FALSE(piece->has_local_value(Schematic::shown_property.get()));
}

TEST(Schematic_shown, an_authored_value_wins_and_clearing_it_gives_the_default_back)
{
    Schematic_test_host host;
    const std::shared_ptr<Mesh> piece = make_piece("piece");
    piece->set_parent(host.scene.get_root_node());
    host.recorder.reports.clear();

    piece->set_value(Schematic::shown_property, false);
    expect_one_report(host, *piece, false);
    piece->enable_flag_bits(Editor_item_flags::foliage); // the default moves below the authored value
    EXPECT_EQ(host.recorder.count(Schematic::shown_property.get()), std::size_t{0});
    piece->disable_flag_bits(Editor_item_flags::foliage);
    EXPECT_EQ(host.recorder.count(Schematic::shown_property.get()), std::size_t{0});
    piece->clear_value(Schematic::shown_property);
    expect_one_report(host, *piece, true);
}

TEST(Schematic_shown, a_change_of_what_the_default_is_computed_from_is_reported_once)
{
    Schematic_test_host host;
    const std::shared_ptr<Xform> layout = make_layout(host);
    const std::shared_ptr<Mesh>  node   = std::make_shared<Mesh>("node");
    node->set_parent(host.scene.get_root_node());
    host.recorder.reports.clear();

    // The record
    editor::write_kit_piece(*node, editor::Kit_piece_data{.shape = "block", .parameters = "{}"});
    expect_one_report(host, *node, true);
    node->set_value(Kit_piece::shape_property, std::string{"cylinder"}); // another shape is still a piece
    EXPECT_EQ(host.recorder.count(Schematic::shown_property.get()), std::size_t{0});
    // The flag
    node->enable_flag_bits(Editor_item_flags::foliage);
    expect_one_report(host, *node, false);
    node->disable_flag_bits(Editor_item_flags::foliage);
    expect_one_report(host, *node, true);
    // The parent
    node->set_parent(layout);
    expect_one_report(host, *node, false);
    node->set_parent(host.scene.get_root_node());
    expect_one_report(host, *node, true);
    // The parent's values
    node->set_parent(layout);
    expect_one_report(host, *node, false);
    layout->clear_value(Kit_layout::pattern_property);
    expect_one_report(host, *node, true);
    layout->set_value(Kit_layout::pattern_property, std::string{"{}"});
    expect_one_report(host, *node, false);
}

TEST(Schematic_shown, a_node_that_left_and_changed_is_right_when_it_returns)
{
    Schematic_test_host host;
    const std::shared_ptr<Mesh> piece = make_piece("piece");
    piece->set_parent(host.scene.get_root_node());
    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    host.recorder.reports.clear();
    piece->enable_flag_bits(Editor_item_flags::foliage);
    EXPECT_FALSE(is_shown(*piece));
    piece->set_parent(host.scene.get_root_node());
    EXPECT_FALSE(is_shown(*piece));
    EXPECT_TRUE(host.recorder.reports.empty()); // registration is what a system hears
    piece->disable_flag_bits(Editor_item_flags::foliage);
    expect_one_report(host, *piece, true);
}

TEST(Schematic_shown, a_write_of_the_kit_record_reaches_the_node_systems)
{
    Schematic_test_host host;
    const std::shared_ptr<Mesh> piece = make_piece("piece");
    piece->set_parent(host.scene.get_root_node());
    host.recorder.reports.clear();

    editor::write_kit_piece(*piece, editor::Kit_piece_data{.shape = "cylinder", .parameters = "{\"a\":1}"});
    piece->set_value(Kit_piece::connectors_enabled_property, false);
    piece->set_value(Kit_piece::disabled_connectors_property, std::string{"top"});
    EXPECT_EQ(host.recorder.count(Kit_piece::shape_property              .get()), std::size_t{1});
    EXPECT_EQ(host.recorder.count(Kit_piece::parameters_property         .get()), std::size_t{1});
    EXPECT_EQ(host.recorder.count(Kit_piece::connectors_enabled_property .get()), std::size_t{1});
    EXPECT_EQ(host.recorder.count(Kit_piece::disabled_connectors_property.get()), std::size_t{1});
    EXPECT_EQ(host.recorder.count(Schematic::shown_property              .get()), std::size_t{0});
}

TEST(Schematic_shown, properties_lists_the_row_on_pieces_layouts_and_authored_nodes)
{
    Schematic_test_host host;
    const Dependency_property& shown = Schematic::shown_property.get();
    const std::shared_ptr<Mesh>  piece  = make_piece("piece");
    const std::shared_ptr<Mesh>  cube   = std::make_shared<Mesh>("cube");
    const std::shared_ptr<Xform> layout = make_layout(host);
    EXPECT_TRUE (erhe::property::is_attached_property_listed(*piece,  shown));
    EXPECT_TRUE (erhe::property::is_attached_property_listed(*layout, shown));
    EXPECT_FALSE(erhe::property::is_attached_property_listed(*cube,   shown));
    piece->enable_flag_bits(Editor_item_flags::foliage);
    EXPECT_FALSE(erhe::property::is_attached_property_listed(*piece,  shown));
    cube->set_value(Schematic::shown_property, true);
    EXPECT_TRUE (erhe::property::is_attached_property_listed(*cube,   shown));
}
