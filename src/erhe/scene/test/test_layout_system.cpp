// The Layout node system (doc/erhe/scene.md "Node systems"): a Scene owns one
// Layout_system, which keeps one record per layout node of the scene and is
// driven by the key property Layout.type and by the node entering or leaving
// the scene.

#include "erhe_scene/layout.hpp"
#include "erhe_scene/layout_system.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace {

using erhe::scene::Layout;
using erhe::scene::Layout_data;
using erhe::scene::Layout_type;
using erhe::scene::Xform;

class Test_scene_host : public erhe::scene::Scene_host
{
public:
    Test_scene_host() : scene{"test scene", this} {}

    auto get_host_name   () const -> const char*         override { return "Test_scene_host"; }
    auto get_hosted_scene()       -> erhe::scene::Scene* override { return &scene; }

    void register_node    (const std::shared_ptr<erhe::scene::Node>&   node)   override { scene.register_node  (node); }
    void unregister_node  (const std::shared_ptr<erhe::scene::Node>&   node)   override { scene.unregister_node(node); }
    void register_camera  (const std::shared_ptr<erhe::scene::Camera>&)        override {}
    void unregister_camera(const std::shared_ptr<erhe::scene::Camera>&)        override {}
    void register_mesh    (const std::shared_ptr<erhe::scene::Mesh>&)          override {}
    void unregister_mesh  (const std::shared_ptr<erhe::scene::Mesh>&)          override {}
    void register_skin    (const std::shared_ptr<erhe::scene::Skin>&)          override {}
    void unregister_skin  (const std::shared_ptr<erhe::scene::Skin>&)          override {}
    void register_light   (const std::shared_ptr<erhe::scene::Light>&)         override {}
    void unregister_light (const std::shared_ptr<erhe::scene::Light>&)         override {}

    void on_mesh_primitives_changed    (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_material_changed      (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_flags_changed         (const std::shared_ptr<erhe::scene::Mesh>&, uint64_t, uint64_t) override {}
    void on_mesh_transform_changed     (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_primitive_data_changed(const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_display_color_changed (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_lod_changed           (const std::shared_ptr<erhe::scene::Mesh>&, const erhe::scene::Lod_data&) override {}
    void on_mesh_bounds_changed        (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_light_changed              (const std::shared_ptr<erhe::scene::Light>&) override {}

    erhe::scene::Scene scene;
};

[[nodiscard]] auto make_hosted_node(Test_scene_host& host, const char* name) -> std::shared_ptr<Xform>
{
    std::shared_ptr<Xform> node = std::make_shared<Xform>(name);
    node->set_parent(host.scene.get_root_node());
    return node;
}

} // anonymous namespace

TEST(Layout_system, the_key_property_creates_and_destroys_the_record)
{
    Test_scene_host host;
    const erhe::scene::Layout_system& system = host.scene.get_layout_system();

    const std::shared_ptr<Xform> node = make_hosted_node(host, "node");
    EXPECT_EQ(system.get_records().size(), std::size_t{0});

    node->set_value(Layout::type_property, Layout_type::stack);
    ASSERT_NE(system.find(*node), nullptr);
    EXPECT_EQ(system.find(*node)->type, Layout_type::stack);

    // A non-key value of the group refreshes the record.
    node->set_value(Layout::gap_property, glm::vec3{0.25f});
    ASSERT_NE(system.find(*node), nullptr);
    EXPECT_EQ(system.find(*node)->gap, glm::vec3{0.25f});

    node->clear_value(Layout::type_property);
    EXPECT_EQ(system.find(*node), nullptr);
    EXPECT_EQ(system.get_records().size(), std::size_t{0});
}

TEST(Layout_system, a_node_that_already_carries_a_layout_gets_its_record_on_entry)
{
    Test_scene_host host;
    const erhe::scene::Layout_system& system = host.scene.get_layout_system();

    std::shared_ptr<Xform> node = std::make_shared<Xform>("node");
    node->set_value(Layout::type_property, Layout_type::grid);
    EXPECT_EQ(system.get_records().size(), std::size_t{0});

    node->set_parent(host.scene.get_root_node());
    ASSERT_NE(system.find(*node), nullptr);
    EXPECT_EQ(system.find(*node)->type, Layout_type::grid);

    node->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_EQ(system.find(*node), nullptr);
    EXPECT_EQ(system.get_records().size(), std::size_t{0});
}

TEST(Layout_system, update_arranges_the_children_of_a_stack_layout_node)
{
    Test_scene_host host;

    const std::shared_ptr<Xform> layout_node = make_hosted_node(host, "layout");
    layout_node->set_value(Layout::type_property, Layout_type::stack);
    layout_node->set_value(Layout::volume_min_property, glm::vec3{0.0f, 0.0f, 0.0f});
    layout_node->set_value(Layout::volume_max_property, glm::vec3{10.0f, 1.0f, 1.0f});
    layout_node->set_value(Layout::gap_property, glm::vec3{1.0f, 0.0f, 0.0f});

    // Content-less children have a zero-extent box, so each one lands on the
    // gap boundary ahead of the previous.
    std::shared_ptr<Xform> a = std::make_shared<Xform>("a");
    std::shared_ptr<Xform> b = std::make_shared<Xform>("b");
    a->set_parent(layout_node);
    b->set_parent(layout_node);

    host.scene.update_layouts();
    EXPECT_EQ(a->parent_from_node_transform().get_translation().x, 0.0f);
    EXPECT_EQ(b->parent_from_node_transform().get_translation().x, 1.0f);

    // A node that is no longer a layout node arranges nothing.
    layout_node->clear_value(Layout::type_property);
    b->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{5.0f, 0.0f, 0.0f}});
    host.scene.update_layouts();
    EXPECT_EQ(b->parent_from_node_transform().get_translation().x, 5.0f);
}

namespace {

// Solves until nothing is left to solve; returns how many layouts solved.
auto settle(Test_scene_host& host) -> std::uint64_t
{
    const std::uint64_t before = host.scene.get_layout_system().get_solve_count();
    host.scene.update_layouts();
    host.scene.update_node_transforms();
    const std::uint64_t after = host.scene.get_layout_system().get_solve_count();
    host.scene.update_layouts();
    EXPECT_EQ(host.scene.get_layout_system().get_solve_count(), after) << "a solve makes no further solve";
    return after - before;
}

[[nodiscard]] auto make_child(const std::shared_ptr<Xform>& parent, const char* name) -> std::shared_ptr<Xform>
{
    std::shared_ptr<Xform> node = std::make_shared<Xform>(name);
    node->set_parent(parent);
    return node;
}

void make_stack(const std::shared_ptr<Xform>& node)
{
    node->set_value(Layout::type_property, Layout_type::stack);
    node->set_value(Layout::volume_min_property, glm::vec3{0.0f, 0.0f, 0.0f});
    node->set_value(Layout::volume_max_property, glm::vec3{10.0f, 1.0f, 1.0f});
    node->set_value(Layout::gap_property, glm::vec3{1.0f, 0.0f, 0.0f});
}

[[nodiscard]] auto x_of(const std::shared_ptr<Xform>& node) -> float
{
    return node->parent_from_node_transform().get_translation().x;
}

} // anonymous namespace

TEST(Layout_system, a_layout_solves_only_after_a_change_of_what_it_reads)
{
    Test_scene_host host;
    const std::shared_ptr<Xform> layout    = make_hosted_node(host, "layout");
    const std::shared_ptr<Xform> unrelated = make_hosted_node(host, "unrelated");
    make_stack(layout);
    const std::shared_ptr<Xform> a = make_child(layout, "a");
    const std::shared_ptr<Xform> b = make_child(layout, "b");
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(b), 1.0f);
    EXPECT_EQ(settle(host), 0u);

    unrelated->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{5.0f, 0.0f, 0.0f}});
    layout   ->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{7.0f, 0.0f, 0.0f}});
    EXPECT_EQ(settle(host), 0u) << "the layout node's own place changes nothing below it";

    // A value of the layout node.
    layout->set_value(Layout::gap_property, glm::vec3{2.0f, 0.0f, 0.0f});
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(b), 2.0f);

    // A hint of a child.
    b->set_value(Layout::margin_min_property, glm::vec3{0.0f, 0.25f, 0.0f});
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(b->parent_from_node_transform().get_translation().y, 0.25f);

    // The child list.
    const std::shared_ptr<Xform> c = make_child(layout, "c");
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(c), 4.0f);
    a->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(b), 0.0f);
    EXPECT_EQ(x_of(c), 2.0f);

    // A child moved by something else goes back to its place.
    c->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{9.0f, 0.0f, 0.0f}});
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(c), 2.0f);

    // Content below a child.
    const std::shared_ptr<Xform> below = make_child(b, "below");
    EXPECT_EQ(settle(host), 1u);
    below->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{0.0f, 3.0f, 0.0f}});
    EXPECT_EQ(settle(host), 1u);
}

TEST(Layout_system, a_nested_layout_is_content_by_its_volume_alone)
{
    Test_scene_host host;
    const std::shared_ptr<Xform> outer = make_hosted_node(host, "outer");
    make_stack(outer);
    const std::shared_ptr<Xform> inner = make_child(outer, "inner");
    const std::shared_ptr<Xform> last  = make_child(outer, "last");
    make_stack(inner);
    const std::shared_ptr<Xform> leaf = make_child(inner, "leaf");
    EXPECT_EQ(settle(host), 2u);
    EXPECT_EQ(x_of(last), 11.0f);

    // What the inner layout arranges is its own business ...
    leaf->set_value(Layout::margin_min_property, glm::vec3{0.0f, 0.5f, 0.0f});
    EXPECT_EQ(settle(host), 1u);

    // ... its volume is the outer one's too.
    inner->set_value(Layout::volume_max_property, glm::vec3{4.0f, 1.0f, 1.0f});
    EXPECT_EQ(settle(host), 2u);
    EXPECT_EQ(x_of(last), 5.0f);

    // No layout any more: an empty node.
    inner->clear_value(Layout::type_property);
    EXPECT_EQ(settle(host), 1u);
    EXPECT_EQ(x_of(last), 1.0f);
}
