#include "preview/brush_preview.hpp"
#include "editor_item_bits.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "brushes/brush.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/mesh_component_style.hpp"
#include "content_library/content_library.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "renderers/programs.hpp"
#include "renderers/render_context.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/viewport_config.hpp"
#include "scene/scene_root.hpp"
#include "time.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <fmt/format.h>

#include <array>

namespace editor {

Brush_preview::Brush_preview(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    App_context&                    app_context,
    App_message_bus&                app_message_bus
)
    : Scene_preview{graphics_device, init_command_buffer, app_context}
    , m_solid_wireframe_supported{graphics_device.get_info().use_solid_wireframe}
    , m_wireframe_pipeline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Brush Preview Solid Wireframe"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            // Depth less-or-equal overlay over the fill (same expanded
            // positions -> equal depth -> passes), no depth write - mirrors
            // Pipeline_renderpasses::solid_wireframe.
            .depth_stencil  = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, graphics_device.get_reverse_depth()),
                .stencil_test_enable = false
            }
        }
    }
{
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<erhe::Item_host*>(message.scene_root.get()));
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
    make_preview_scene();
}

Brush_preview::~Brush_preview() noexcept
{
}

void Brush_preview::make_preview_scene()
{
    ERHE_PROFILE_FUNCTION();

    m_node = std::make_shared<erhe::scene::Xform>("Brush Preview Node");
    m_node->enable_flag_bits(
        editor::Editor_item_flags::brush   |
        erhe::Item_flags::no_message
    );
    const auto paremt = m_scene_root_shared->get_hosted_scene()->get_root_node();
    m_node->set_parent(paremt);

    m_material = std::make_shared<erhe::primitive::Material>(
        erhe::primitive::Material_create_info{
            .name = "Brush preview material",
            .values = {
                .base_color = glm::vec3{1.0f, 0.2f, 0.1f},
                .roughness  = glm::vec2{0.5f, 0.4f},
                .metallic   = 0.5f
            }
        }
    );

    // Neutral diffuse white for headlight_shading (geometry graph node
    // previews): with the key light at the camera, Lambert diffuse dims
    // with dot(N, V), reading surface curvature without material color.
    m_headlight_material = std::make_shared<erhe::primitive::Material>(
        erhe::primitive::Material_create_info{
            .name = "Headlight preview material",
            .values = {
                .base_color = glm::vec3{0.85f, 0.85f, 0.85f},
                .roughness  = glm::vec2{0.9f, 0.9f},
                .metallic   = 0.0f
            }
        }
    );

    // The color of selected mesh components, the same from every side.
    m_highlight_material = std::make_shared<erhe::primitive::Material>(
        erhe::primitive::Material_create_info{
            .name = "Highlight preview material",
            .values = {
                .base_color = glm::vec3{0.0f},
                .roughness  = glm::vec2{1.0f, 1.0f},
                .metallic   = 0.0f,
                .emissive   = glm::vec3{Mesh_component_style{}.edge_color}
            }
        }
    );

    {
        // R5.2b explicit definition registration: the preview scene's
        // library owns the preview materials (this Scene_root is part-owned
        // and never closes). Without this, the preview mesh registering
        // would find unhosted, unlisted materials (loud register_mesh
        // warning) instead of definitions.
        const std::shared_ptr<Content_library> content_library = m_scene_root_shared->get_content_library();
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        content_library->add(m_material);
        content_library->add(m_headlight_material);
        content_library->add(m_highlight_material);
    }

    // A Camera is a prim (doc/erhe/usd_compatibility_design.md C5): it carries its
    // own transform, so the preview needs no node to hold it.
    m_camera = std::make_shared<erhe::scene::Camera>("Camera");
    m_camera->set_fov_y             (0.3f);
    m_camera->set_perspective_z_near(4.0f);
    m_camera->set_perspective_z_far (12.0f);
    m_camera->set_parent            (paremt);

    m_scene_root_shared->get_scene().set_ambient_light(glm::vec3{0.1f, 0.1f, 0.1f});
    
    m_key_light      = std::make_shared<erhe::scene::Light>("Key Light");
    m_key_light->enable_flag_bits(erhe::Item_flags::content);
    m_key_light->layer_id  = m_scene_root_shared->layers().light()->id;
    m_key_light->set_intensity(2.0f);
    m_key_light->set_parent(paremt);
    m_key_light->set_parent_from_node(
        erhe::math::create_look_at(
            glm::vec3{8.0f, 8.0f, 8.0f},  // eye
            glm::vec3{0.0f, 0.0f, 0.0f},  // center
            glm::vec3{0.0f, 1.0f, 0.0f}   // up
        )
    );

    m_fill_light = std::make_shared<erhe::scene::Light>("Fill Light");
    m_fill_light->enable_flag_bits(erhe::Item_flags::content);
    m_fill_light->layer_id  = m_scene_root_shared->layers().light()->id;
    m_fill_light->set_intensity(0.5f);
    m_fill_light->set_parent(paremt);
    m_fill_light->set_parent_from_node(
        erhe::math::create_look_at(
            glm::vec3{-8.0f, 8.0f, 8.0f},  // eye
            glm::vec3{ 0.0f, 0.0f, 0.0f},  // center
            glm::vec3{ 0.0f, 1.0f, 0.0f}   // up
        )
    );


    auto composition_pass = std::make_shared<Composition_pass>("Brush preview Composition_pass");
    composition_pass->data.mesh_layers           = {Mesh_layer_id::brush};
    composition_pass->data.primitive_mode        = erhe::primitive::Primitive_mode::polygon_fill;
    composition_pass->data.filter                = erhe::Item_filter{};
    composition_pass->data.base_render_pipelines = m_render_pipelines;
    composition_pass->data.blending_mode_policy  = erhe::scene_renderer::Blending_mode_policy::allow_all;

    // Edge-line overlay: the expanded fill soup redrawn depth less-or-equal
    // with the SOLID_WIREFRAME variant, painting real polygon edges inside
    // the fill shader (no z-fight). Enabled / colored per render_preview call
    // from Preview_edge_lines_config; meshes without an expanded fill range
    // are skipped by the bucket walk (fill-only look). Not created where the
    // device cannot link the variant; no wide-line fallback for previews.
    if (m_solid_wireframe_supported) {
        auto wireframe_pass = std::make_shared<Composition_pass>("Brush preview solid wireframe");
        wireframe_pass->data.enabled                      = false; // per-call state (render_preview)
        wireframe_pass->data.mesh_layers                  = {Mesh_layer_id::brush};
        wireframe_pass->data.primitive_mode               = erhe::primitive::Primitive_mode::solid_wireframe;
        wireframe_pass->data.filter                       = erhe::Item_filter{};
        wireframe_pass->data.base_render_pipelines        = {&m_wireframe_pipeline};
        wireframe_pass->data.blending_mode_policy         = erhe::scene_renderer::Blending_mode_policy::allow_all;
        wireframe_pass->data.shader_key_force_enable_mask = erhe::scene_renderer::make_shader_bool_mask(erhe::scene_renderer::Shader_bool::SOLID_WIREFRAME);
        m_wireframe_pass = wireframe_pass;
    }

    {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_composer.mutex};
        m_composer.composition_passes.push_back(composition_pass);
        if (m_wireframe_pass) {
            m_composer.composition_passes.push_back(m_wireframe_pass);
        }
    }
}

void Brush_preview::add_material(const std::shared_ptr<erhe::primitive::Material>& material)
{
    const std::shared_ptr<Content_library> content_library = m_scene_root_shared->get_content_library();
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
    content_library->add(material);
}

void Brush_preview::release_preview_mesh()
{
    if (!m_mesh) {
        return;
    }
    erhe::scene::set_mesh_parent(m_mesh, {});
    m_mesh.reset();
    // The unparenting only enqueued the mesh's membership release; apply it,
    // or the set keeps the material (see Scene_preview::flush_material_membership).
    flush_material_membership();
}

auto Brush_preview::get_preview_material() const -> const erhe::primitive::Material*
{
    if (!m_mesh || m_mesh->get_primitives().empty()) {
        return nullptr;
    }
    return m_mesh->get_primitives().front().material.get();
}

void Brush_preview::on_close_scene(erhe::Item_host* const closing_host)
{
    // R5.6: materials are not hosted; the manager knows whether the closing
    // scene's container record defines the one bound to the preview mesh
    // (same rule as Material_preview::on_close_scene).
    const erhe::primitive::Material* material = get_preview_material();
    if ((material == nullptr) ||
        (m_context.asset_manager == nullptr) ||
        !m_context.asset_manager->is_hosted_or_defined_by(*material, closing_host))
    {
        return;
    }
    release_preview_mesh();
}

void Brush_preview::on_items_removed(const Removed_items& removed)
{
    const erhe::primitive::Material* material = get_preview_material();
    if ((material == nullptr) || !removed.lookup.contains(material)) {
        return;
    }
    release_preview_mesh();
}

void Brush_preview::render_preview(
    erhe::graphics::Command_buffer&                 command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>& texture,
    unsigned int                                    texture_layer,
    const std::shared_ptr<Brush>&                   brush,
    int64_t                                         time
)
{
    // Breadcrumb names the brush whose preview primitive is being (lazily)
    // built, so the watchdog can identify the culprit if build_polygon_fill
    // spins on a corrupt mesh. See doc/erhe/geogram.md.
    erhe::log::set_breadcrumb(fmt::format("thumbnail: brush '{}'", brush->get_name()));
    const Brush::Scaled* brush_scaled_pointer = brush->get_scaled(1.0);
    if (brush_scaled_pointer == nullptr) {
        // get_scaled() has already named the brush in the log: a brush whose
        // geometry preparation failed has no preview.
        return;
    }
    const Brush::Scaled& brush_scaled = *brush_scaled_pointer;
    const float time_s = static_cast<float>(static_cast<double>(time) / 1'000'000'000.0);
    const Preview_edge_lines_config* edge_lines = (m_context.editor_settings != nullptr)
        ? &m_context.editor_settings->brush_preview_edge_lines
        : nullptr;
    const glm::quat orientation = glm::angleAxis(2.0f * time_s, glm::vec3{0.0f, 1.0f, 0.0f});
    render_preview(command_buffer, texture, texture_layer, brush_scaled.primitive, brush->get_material(), orientation, false, edge_lines);
}

void Brush_preview::render_preview(
    erhe::graphics::Command_buffer&                    command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>&    texture,
    unsigned int                                       texture_layer,
    const std::shared_ptr<erhe::primitive::Primitive>& primitive,
    const std::shared_ptr<erhe::primitive::Material>&  material,
    const glm::quat&                                   orientation,
    const bool                                         headlight_shading,
    const Preview_edge_lines_config*                   edge_lines
)
{
    const std::shared_ptr<erhe::primitive::Material>& render_material =
        material ? material : (headlight_shading ? m_headlight_material : m_material);
    render_primitives(
        command_buffer, texture, texture_layer,
        std::span<const std::shared_ptr<erhe::primitive::Primitive>>{&primitive, 1},
        std::span<const std::shared_ptr<erhe::primitive::Material>>{&render_material, 1},
        orientation, headlight_shading ? Preview_lighting::headlight : Preview_lighting::key_and_fill, edge_lines
    );
}

void Brush_preview::render_node_preview(
    erhe::graphics::Command_buffer&                    command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>&    texture,
    const std::shared_ptr<erhe::primitive::Primitive>& primitive,
    const std::shared_ptr<erhe::primitive::Primitive>& highlight,
    const glm::quat&                                   orientation,
    const Preview_edge_lines_config*                   edge_lines
)
{
    const std::array<std::shared_ptr<erhe::primitive::Primitive>, 2> primitives{primitive, highlight};
    const std::array<std::shared_ptr<erhe::primitive::Material>, 2>  materials {m_headlight_material, m_highlight_material};
    const std::size_t                                                count = highlight ? 2 : 1;
    render_primitives(
        command_buffer, texture, 0,
        std::span<const std::shared_ptr<erhe::primitive::Primitive>>{primitives}.first(count),
        std::span<const std::shared_ptr<erhe::primitive::Material>>{materials}.first(count),
        orientation, Preview_lighting::headlight, edge_lines
    );
}

void Brush_preview::render_parts_preview(
    erhe::graphics::Command_buffer&                                    command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>&                    texture,
    unsigned int                                                       texture_layer,
    const std::span<const std::shared_ptr<erhe::primitive::Primitive>> primitives,
    const std::span<const std::shared_ptr<erhe::primitive::Material>>  materials,
    const glm::quat&                                                   orientation,
    const Preview_edge_lines_config*                                   edge_lines
)
{
    render_primitives(command_buffer, texture, texture_layer, primitives, materials, orientation, Preview_lighting::key_and_fill, edge_lines);
}

void Brush_preview::render_primitives(
    erhe::graphics::Command_buffer&                                    command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>&                    texture,
    unsigned int                                                       texture_layer,
    const std::span<const std::shared_ptr<erhe::primitive::Primitive>> primitives,
    const std::span<const std::shared_ptr<erhe::primitive::Material>>  materials,
    const glm::quat&                                                   orientation,
    const Preview_lighting                                             lighting,
    const Preview_edge_lines_config*                                   edge_lines
)
{
    ERHE_VERIFY(!primitives.empty());
    // Edge-line overlay is per-call state (the preview scene is shared by
    // brush thumbnails and graph node previews, each with its own settings
    // group), so enable / color the pass here rather than at construction.
    if (m_wireframe_pass) {
        const bool edge_lines_enabled = (edge_lines != nullptr) && edge_lines->enabled;
        m_wireframe_pass->data.enabled = edge_lines_enabled;
        if (edge_lines_enabled) {
            m_wireframe_pass->data.primitive_settings = erhe::scene_renderer::Primitive_interface_settings{
                .color_source    = erhe::scene_renderer::Primitive_color_source::constant_color,
                .constant_color0 = edge_lines->color,
                .constant_color1 = edge_lines->color,
                .size_source     = erhe::scene_renderer::Primitive_size_source::constant_size,
                .constant_size   = edge_lines->width,
                .hovered_flag_bits = editor::Editor_item_flags::hovered,
                .active_item_flag_bits = editor::Editor_item_flags::active_item
            };
        }
    }

    set_color_texture(texture);
    set_color_texture_layer(texture_layer);
    resize(texture->get_width(), texture->get_height());
    set_clear_color(glm::vec4{0.0f, 0.0f, 0.0f, 0.0f});
    update_rendertarget(*m_context.graphics_device);

    if (m_mesh) {
        erhe::scene::set_mesh_parent(m_mesh, {});
        m_mesh.reset();
    }

    m_context.mesh_memory->flush(command_buffer);

    if (m_mesh) {
        m_mesh->clear_primitives();
    } else {
        m_mesh = std::make_shared<erhe::scene::Mesh>("Brush Preview Mesh");
        m_mesh->enable_flag_bits(
            editor::Editor_item_flags::brush       |
            erhe::Item_flags::no_message  |
            editor::Editor_item_flags::show_in_developer_ui
        );
        m_mesh->layer_id = { Mesh_layer_id::brush };
    }

    for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
        const bool has_material = (i < materials.size()) && materials[i];
        m_mesh->add_primitive(primitives[i], has_material ? materials[i] : m_material);
    }
    erhe::scene::set_mesh_parent(m_mesh, m_node);

    // After the persistent mesh's primitives have been re-added, which is
    // where this thumbnail's material reference is enqueued (D6).
    update_material_set(command_buffer);

    // Before the camera fit reads world_from_node: the node holds the orientation of the previous preview.
    const erhe::scene::Trs_transform node_transform{orientation};
    m_node->set_parent_from_node(node_transform);

    erhe::math::Sphere primitive_local_bounding_sphere{};
    for (std::size_t i = 0, end = primitives.size(); i < end; ++i) {
        const erhe::primitive::Buffer_mesh* renderable_mesh = primitives[i]->get_renderable_mesh(erhe::primitive::Mesh_variant::original);
        ERHE_VERIFY(renderable_mesh != nullptr);
        if (i == 0) {
            primitive_local_bounding_sphere = renderable_mesh->bounding_sphere;
        } else {
            primitive_local_bounding_sphere.enclose(renderable_mesh->bounding_sphere);
        }
    }
    const erhe::math::Sphere world_sphere    = primitive_local_bounding_sphere.transformed_by(m_node->world_from_node());
    const glm::vec3          target_position = world_sphere.center;
    const float              size            = world_sphere.radius;

    const erhe::math::Viewport viewport{
        .x      = 0,
        .y      = 0,
        .width  = m_width,
        .height = m_height
    };

    m_camera->set_parent_from_node(
        erhe::math::create_look_at(
            glm::vec3{0.0f, 4.0f, 8.0f},  // eye
            glm::vec3{0.0f, 0.0f, 0.0f},  // center
            glm::vec3{0.0f, 1.0f, 0.0f}   // up
        )
    );

    // Frame bounding volume into camera view
    glm::vec3   camera_position      = glm::vec3{m_camera->position_in_world()};
    glm::vec3   direction_normalized = glm::normalize(target_position - camera_position);
    const       erhe::scene::Projection::Fov_sides fov_sides = m_camera->projection()->get_fov_sides(viewport);
    float min_fov_side = std::numeric_limits<float>::max();
    for (float fov_side : { fov_sides.left, fov_sides.right, fov_sides.up, fov_sides.down }) {
        min_fov_side = std::min(std::abs(fov_side), min_fov_side);
    }
    ////float tan_fov_side = std::tanf(min_fov_side);
    const float     tan_fov_side        = tanf(min_fov_side);
    const float     fit_distance        = size / tan_fov_side;
    const glm::vec3 new_position        = target_position - fit_distance * direction_normalized;
    const glm::mat4 new_world_from_node = erhe::math::create_look_at(new_position, target_position, glm::vec3{0.0f, 1.0f, 0.0});
    m_camera->set_world_from_node(new_world_from_node);

    // Light setup is per-call state (the preview scene is shared by brush
    // thumbnails and headlight-shaded graph node previews), so both modes
    // set it fully instead of relying on the constructor pose.
    if (lighting == Preview_lighting::headlight) {
        // Key light co-located with the fitted camera: Lambert diffuse
        // then falls off with dot(N, V) (the N.V-dimmed look).
        m_key_light->set_intensity(2.5f);
        m_fill_light->set_intensity(0.0f);
        m_key_light->set_world_from_node(new_world_from_node);
    } else {
        m_key_light->set_intensity(2.0f);
        m_fill_light->set_intensity(0.5f);
        m_key_light->set_world_from_node(
            erhe::math::create_look_at(
                glm::vec3{8.0f, 8.0f, 8.0f},  // eye
                glm::vec3{0.0f, 0.0f, 0.0f},  // center
                glm::vec3{0.0f, 1.0f, 0.0f}   // up
            )
        );
    }

    //
    // TODO Compute good near and far planes
    m_camera->set_perspective_z_near(0.1f);
    m_camera->set_perspective_z_far (80.0f);

    m_scene_root_shared->get_hosted_scene()->update_node_transforms();

    // The preview root is not prepared by the frame loop: its render
    // settings copy (read by the composition pass) and its light set for
    // this frame are made here, on the main thread.
    const erhe::scene_renderer::Light_set& light_set = m_scene_root_shared->snapshot_preview_render_settings(
        *m_context.editor_settings,
        get_light_count_limits(),
        m_context.program_interface->light_interface.max_light_count,
        m_context.graphics_device->get_frame_index(),
        m_context.graphics_device->get_number_of_frames_in_flight()
    );
    // The preview camera as the copy the renderers read (main thread).
    const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
    m_light_projections.apply(
        light_set,
        &camera_snapshot,
        viewport,
        erhe::math::Viewport{},
        m_shadow_texture,
        get_reverse_depth(),
        get_depth_range()
    );

    {
        erhe::graphics::Render_command_encoder render_encoder = m_context.graphics_device->make_render_command_encoder(command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{*m_render_pass.get(), command_buffer};
        const erhe::scene_renderer::Camera_view_input single_view_input{
            .camera     = &camera_snapshot,
            .viewport   = viewport
        };
        const Render_context context{
            .command_buffer      = &command_buffer,
            .encoder             = &render_encoder,
            .render_pass         = m_render_pass.get(),
            .app_context         = m_context,
            .scene_view          = *this,
            .viewport_config     = m_viewport_config,
            .camera              = m_camera.get(),
            .camera_snapshot     = &camera_snapshot,
            .viewport_scene_view = nullptr,
            .scene_root          = m_scene_root_shared,
            .host_system_time_ns = m_context.time->get_host_system_time_ns(),
            .viewport            = viewport,
            .views               = std::span<const erhe::scene_renderer::Camera_view_input>(&single_view_input, 1)
        };
        // No post-processing for the preview: render content + overlay phases in
        // one pass (issue #230). The preview composer has no overlay passes.
        m_composer.render(context, true, true);
    }

    {
        erhe::graphics::Blit_command_encoder blit_encoder = m_context.graphics_device->make_blit_command_encoder(command_buffer);
        blit_encoder.generate_mipmaps(texture.get());
    }
}

}  // namespace editor
