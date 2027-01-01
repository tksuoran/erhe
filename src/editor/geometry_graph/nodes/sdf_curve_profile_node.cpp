#include "geometry_graph/nodes/sdf_curve_profile_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_math/curve_path.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>

#include <bit>
#include <cstdint>

namespace editor {

namespace {

constexpr const char* c_descriptor_name = "sdf2d_from_curve";
constexpr const char* c_points_name     = "points";

}

Sdf_curve_profile_node::Sdf_curve_profile_node(App_context& context)
    : Curve_outline_node{context, "SDF Function from Curve (2D)", "graph sdf2d_from_curve node", "profile"}
    , m_descriptor      {erhe::sdf::find_sdf_function_descriptor(c_descriptor_name)}
{
    ERHE_VERIFY(m_descriptor != nullptr);
    make_output_pin(Geometry_pin_key::sdf_function, "function");
}

void Sdf_curve_profile_node::clear_outline()
{
    m_polyline.clear();
}

void Sdf_curve_profile_node::take_outline(const erhe::scene::Curve& curve, const std::span<const glm::vec3> points)
{
    if (points.size() <= erhe::sdf::sdf_polyline_max_points) {
        for (const glm::vec3& point : points) {
            m_polyline.emplace_back(point);
        }
        return;
    }
    // Equal arc length samples; the last one stops a step short of the start.
    const erhe::math::Curve_path_table& table  = curve.get_table();
    const float                         length = table.get_length();
    const std::size_t                   n      = erhe::sdf::sdf_polyline_max_points;
    m_polyline.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const float distance = (length * static_cast<float>(i)) / static_cast<float>(n);
        m_polyline.emplace_back(table.sample_at_distance(distance).position);
    }
}

void Sdf_curve_profile_node::append_outline(erhe::asset_store::Key_builder& builder) const
{
    builder.add_uint_setting("point_count", m_polyline.size());
    for (const glm::vec2& point : m_polyline) {
        builder.add_uint_setting("x", std::bit_cast<std::uint32_t>(point.x));
        builder.add_uint_setting("y", std::bit_cast<std::uint32_t>(point.y));
    }
}

void Sdf_curve_profile_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    Curve_outline_node::capture_evaluation_state(live_node);
    m_polyline = static_cast<const Sdf_curve_profile_node&>(live_node).m_polyline;
}

void Sdf_curve_profile_node::evaluate(Geometry_graph&)
{
    if (!has_outline()) {
        set_output(0, Geometry_payload{});
        return;
    }
    erhe::sdf::Sdf_parameter_values parameters{*m_descriptor};
    parameters.set_value(c_points_name, erhe::sdf::Sdf_parameter_value{.polyline_value = m_polyline});
    set_output(0, Geometry_payload{.value = m_descriptor->make({}, parameters)});
}

void Sdf_curve_profile_node::imgui()
{
    curve_imgui();
    if (!m_polyline.empty()) {
        graph_text_line();
        ImGui::Text("Points: %zu", m_polyline.size());
    }
    capture_warning_imgui();
}

}
