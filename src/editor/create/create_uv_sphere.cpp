#include "create/create_uv_sphere.hpp"

#include "brushes/brush.hpp"
#include "create/create_preview_settings.hpp"
#include "renderers/render_context.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene/node.hpp"

#include <imgui/imgui.h>

namespace editor {

Create_uv_sphere::~Create_uv_sphere() noexcept = default;

void Create_uv_sphere::render_preview(const Create_preview_settings& preview_settings)
{
    const Render_context& render_context = preview_settings.render_context;
    const auto* camera_node = render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }

    erhe::renderer::Primitive_renderer line_renderer = get_line_renderer(preview_settings);
    if (preview_settings.ideal_shape) {
        line_renderer.add_sphere(
            preview_settings.transform,
            preview_settings.major_color,
            preview_settings.minor_color,
            preview_settings.major_thickness,
            preview_settings.minor_thickness,
            glm::vec3{0.0f, 0.0f, 0.0f},
            m_parameters.radius,
            &camera_node->world_from_node_transform(),
            std::max(80, m_parameters.slice_count)
        );
    } else {
        line_renderer.add_uv_sphere(
            preview_settings.transform,
            preview_settings.major_color,
            preview_settings.minor_color,
            preview_settings.major_thickness,
            preview_settings.minor_thickness,
            m_parameters.radius,
            glm::vec3{camera_node->position_in_world()},
            m_parameters.slice_count,
            m_parameters.stack_count
        );
    }
}

void Create_uv_sphere::imgui()
{
    ImGui::Text("Sphere Parameters");

    ImGui::SliderFloat("Radius", &m_parameters.radius,      0.0f, 4.0f);
    ImGui::SliderInt  ("Slices", &m_parameters.slice_count, erhe::geometry::shapes::sphere_min_slice_count, 100);
    ImGui::SliderInt  ("Stacks", &m_parameters.stack_count, erhe::geometry::shapes::sphere_min_stack_count, 100);
    ImGui::DragFloat2 ("UV Scale", &m_parameters.texcoord_scale.x, 0.05f, 0.0f, 64.0f);
}

auto Create_uv_sphere::create(Brush_data& brush_create_info) const -> std::shared_ptr<Brush>
{
    return create_brush(brush_create_info, m_parameters);
}

auto Create_uv_sphere::create_brush(Brush_data& brush_create_info, const Uv_sphere_parameters& parameters) -> std::shared_ptr<Brush>
{
    auto geometry = std::make_shared<erhe::geometry::Geometry>("sphere");
    erhe::geometry::shapes::make_sphere(
        geometry->get_mesh(),
        parameters.radius,
        static_cast<unsigned int>(std::max(erhe::geometry::shapes::sphere_min_slice_count, parameters.slice_count)),
        static_cast<unsigned int>(std::max(erhe::geometry::shapes::sphere_min_stack_count, parameters.stack_count))
    );
    if (parameters.texcoord_scale != glm::vec2{1.0f, 1.0f}) {
        erhe::geometry::Mesh_attributes attributes{geometry->get_mesh()};
        erhe::geometry::scale_mesh_texture_coordinates(geometry->get_mesh(), attributes, 0, parameters.texcoord_scale);
    }
    brush_create_info.geometry = geometry;

    geometry->process(
        {
            .flags =
                erhe::geometry::Geometry::process_flag_connect |
                erhe::geometry::Geometry::process_flag_build_edges
        }
    );

    brush_create_info.collision_shape = erhe::physics::ICollision_shape::create_sphere_shape_shared(parameters.radius);

    brush_create_info.normal_style = erhe::primitive::Normal_style::point_normals;
    std::shared_ptr<Brush> brush = std::make_shared<Brush>(brush_create_info);
    return brush;
}

}
