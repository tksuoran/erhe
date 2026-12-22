#include "operations/scene_builder_viewport_resources_operation.hpp"

#include "app_context.hpp"
#include "app_rendering.hpp"
#include "app_settings.hpp"
#include "rendergraph/post_processing.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "windows/viewport_window.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_rendergraph/rendergraph_node.hpp"

namespace editor {

Scene_builder_viewport_resources_operation::Scene_builder_viewport_resources_operation(Parameters parameters)
    : m_parameters{std::move(parameters)}
{
    set_description("Scene_builder viewport resources");
}

Scene_builder_viewport_resources_operation::~Scene_builder_viewport_resources_operation() noexcept = default;

void Scene_builder_viewport_resources_operation::execute(App_context& context)
{
    if (!m_parameters.scene_root || !m_parameters.camera) {
        return;
    }

    Scene_views&  scene_views  = *context.scene_views;
    App_settings& app_settings = *context.app_settings;
    const int     msaa_sample_count = app_settings.graphics.current_graphics_preset.msaa_sample_count;

    std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node{};
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = scene_views.create_viewport_scene_view(
        scene_views.get_viewport_config_data(),
        *context.graphics_device,
        *context.rendergraph,
        *context.imgui_windows,
        app_settings,
        *context.post_processing,
        m_parameters.name,
        m_parameters.scene_root,
        m_parameters.camera,
        msaa_sample_count,
        rendergraph_output_node,
        m_parameters.enable_post_processing
    );

    m_viewport_scene_view = viewport_scene_view;
    m_viewport_window = scene_views.create_viewport_window(
        *context.imgui_renderer,
        *context.imgui_windows,
        viewport_scene_view,
        rendergraph_output_node,
        m_parameters.name
    );
}

void Scene_builder_viewport_resources_operation::undo(App_context& context)
{
    // Expired: the window was closed meanwhile (Scene_views::close_viewports_of_scene()).
    context.scene_views->destroy_viewport_window(m_viewport_window.lock());
    context.scene_views->destroy_viewport_scene_view(m_viewport_scene_view.lock());
}

} // namespace editor
