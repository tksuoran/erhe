#pragma once

#include "app_message.hpp"
#include "assets/asset_reference.hpp"
#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::scene { class Curve; }

namespace editor {

class App_context;

// Binds a scene curve by name and captures its closed path in its local xy plane (doc/editor/geometry_nodes.md "Regions"):
// on the main thread, at bind and on each path change (curve_changed).
class Curve_outline_node : public Geometry_graph_node
{
public:
    // result_name: what the node makes of the curve, for its messages.
    Curve_outline_node(App_context& context, const char* label, const char* user_label, const char* result_name);

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void prepare_for_evaluation() override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    [[nodiscard]] auto append_external_bake_inputs(Graph_mesh_bake_inputs& builder) const -> bool override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    [[nodiscard]] auto get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node> override;

    // Binds the curve and captures it (main thread; null clears).
    void set_curve(const std::shared_ptr<erhe::scene::Curve>& curve);

protected:
    // Main thread. The points are the draw points, each once.
    virtual void take_outline  (const erhe::scene::Curve& curve, std::span<const glm::vec3> points) = 0;
    virtual void clear_outline () = 0;
    virtual void append_outline(erhe::asset_store::Key_builder& builder) const = 0;

    [[nodiscard]] auto has_outline() const -> bool;
    void curve_imgui          (); // the row of the curve
    void capture_warning_imgui() const;

private:
    enum class Capture_state : unsigned int {
        no_curve = 0,   // no curve bound
        missing,        // the bound name resolves to no scene item
        not_a_curve,    // the bound name resolves to a prim that is not a curve
        open,
        too_few_points,
        out_of_plane,   // the outline is the projection to the local xy plane
        ok
    };

    // Main thread, live node only: the shadow clones never resolve or subscribe.
    void resolve_reference();
    void capture_curve();
    void set_capture_state(Capture_state state);
    void subscribe();
    void on_curve_changed(const Curve_changed_message& message);
    void on_items_removed(const Removed_items& removed);

    App_context&                                           m_context;
    const char*                                            m_result_name;
    Asset_reference                                        m_curve_reference;
    Capture_state                                          m_capture_state  {Capture_state::no_curve};
    std::string                                            m_capture_warning;
    float                                                  m_plane_deviation{0.0f};
    bool                                                   m_subscribed     {false};
    erhe::message_bus::Subscription<Curve_changed_message> m_curve_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;
};

}
