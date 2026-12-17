#pragma once

#include "app_message.hpp"
#include "assets/asset_reference.hpp"
#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace erhe::scene { class Curve; }
namespace erhe::sdf   { class Sdf_function_descriptor; }

namespace editor {

class App_context;

// sdf2d_from_curve: the closed path of a scene curve as a 2D profile (doc/editor/geometry_nodes.md "SDF").
// The polyline is captured on the main thread at bind and on each path change (curve_changed).
class Sdf_curve_profile_node : public Geometry_graph_node
{
public:
    explicit Sdf_curve_profile_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void prepare_for_evaluation() override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    [[nodiscard]] auto append_external_bake_inputs(erhe::asset_store::Key_builder& builder) const -> bool override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    [[nodiscard]] auto get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node> override;

    // Binds the curve and captures its profile (main thread; null clears).
    void set_curve(const std::shared_ptr<erhe::scene::Curve>& curve);

private:
    enum class Capture_state : unsigned int {
        no_curve = 0,   // no curve bound
        missing,        // the bound name resolves to no scene item
        not_a_curve,    // the bound name resolves to a prim that is not a curve
        open,
        too_few_points,
        out_of_plane,   // the polyline is the projection to the local xy plane
        ok
    };

    // Main thread, live node only: the shadow clones never resolve or subscribe.
    void resolve_reference();
    void capture_profile();
    void subscribe();
    void on_curve_changed(const Curve_changed_message& message);
    void on_items_removed(const Removed_items& removed);

    App_context&                                          m_context;
    const erhe::sdf::Sdf_function_descriptor*             m_descriptor;
    Asset_reference                                       m_curve_reference;
    std::vector<glm::vec2>                                m_polyline;
    Capture_state                                         m_capture_state  {Capture_state::no_curve};
    float                                                 m_plane_deviation{0.0f};
    bool                                                  m_subscribed     {false};
    erhe::message_bus::Subscription<Curve_changed_message> m_curve_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;
};

}
