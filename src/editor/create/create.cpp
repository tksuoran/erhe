#include "create/create.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "assets/asset_manager.hpp"
#include "items.hpp"
#include "brushes/brush.hpp"
#include "create/create_preview_settings.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "renderers/render_context.hpp"
#include "game/character_properties.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_create_operation.hpp"
#include "terrain/terrain_ui.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "editor_log.hpp"
#include "operations/play_gate_scope.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_profile/profile.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

namespace editor {

using Transform = erhe::scene::Transform;
using Trs_transform = erhe::scene::Trs_transform;

Create::Create(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 context,
    Tools&                       tools
)
    : Tool    {context, tools, Tool_flags::background}
    , m_window{imgui_renderer, imgui_windows, "Create", "create", [this]() { window_imgui(); }}
{
    set_base_priority(c_priority);
    set_description  ("Create");

    // The created brush is a raw shared_ptr held across frames; drop it when
    // the brush leaves the editor (doc/editor/import_undo_reference_clearing.md).
    if (context.app_message_bus != nullptr) {
        m_items_removed_subscription = context.app_message_bus->items_removed.subscribe(
            [this](Items_removed_message& message) {
                on_items_removed(*message.removed.get());
            }
        );
    }
}

auto Create::get_brush() const -> const std::shared_ptr<Brush>&
{
    return m_brush;
}

void Create::on_items_removed(const Removed_items& removed)
{
    if (m_brush && removed.lookup.contains(m_brush.get())) {
        m_brush.reset();
        m_brush_name.clear();
    }
}


auto Create::get_button_size() -> ImVec2
{
    const float ui_scale = m_context.app_settings->get_ui_scale();
    return ImVec2{110.0f * ui_scale, 0.0f};
}

void Create::brush_create_button(const char* label, Create_shape* create_shape)
{
    if (ImGui::Button(label, get_button_size())) {
        if (m_create_shape == create_shape) {
            m_create_shape = nullptr;
        } else {
            m_create_shape = create_shape;
            m_brush_name = label;
        }
    }
}

auto Create::find_parent() -> std::shared_ptr<erhe::scene::Node>
{
    Selection& selection = *m_context.selection;
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_selected_items();

    // doc/editor/active_item.md D6: the parent is the active node, else the
    // first selected node.
    std::shared_ptr<erhe::scene::Node> selected_node = selection.get_active_item_as<erhe::scene::Node>();
    if (!selected_node) {
        selected_node = get<erhe::scene::Node>(selected_items);
    }
    const auto viewport_scene_view = m_context.scene_views->last_scene_view();

    Scene_view* scene_view = get_hover_scene_view();
    erhe::Item_host* item_host = selected_node
        ? selected_node->get_item_host()
        : viewport_scene_view
            ? viewport_scene_view->get_scene_root().get()
            : (scene_view != nullptr)
                ? scene_view->get_scene_root().get()
                : nullptr;
    if (item_host == nullptr) {
        // Nothing selected and no viewport hovered yet: when exactly one
        // scene exists, use it as the target.
        item_host = m_context.app_scenes->get_single_scene_root().get();
    }
    if (item_host == nullptr) {
        return {};
    }
    Scene_root* scene_root = static_cast<Scene_root*>(item_host);
    ERHE_VERIFY(scene_root != nullptr);
    const auto parent = selected_node
        ? selected_node
        : scene_root->get_hosted_scene()->get_root_node();

    return parent;
}

void Create::terrain_form_imgui(Scene_root& scene_root)
{
    ImGui::PushID("terrain");
    terrain_create_settings_imgui(m_terrain_settings);
    if (gated_button("Create Terrain", *m_context.operation_stack, m_context.operation_stack->get_play_hold(), "Create Terrain", get_button_size())) {
        // A terrain is made under the scene root, beside MCP terrain_create.
        const std::shared_ptr<erhe::scene::Node> root = scene_root.get_hosted_scene()->get_root_node();
        std::optional<std::string> refusal = terrain_scene_refusal(scene_root);
        if (!refusal.has_value()) {
            refusal = terrain_create_refusal(m_terrain_settings);
        }
        if (!refusal.has_value()) {
            refusal = terrain_name_refusal(*root, m_terrain_settings.name);
        }
        if (refusal.has_value()) {
            log_terrain->info("Create Terrain refused: {}", refusal.value());
            m_terrain_message = refusal.value();
        } else {
            m_terrain_message.clear();
            // Out of the ImGui iteration: the first execute builds and uploads the chunk meshes.
            m_context.imgui_windows->queue(
                [this, root, settings = m_terrain_settings]() {
                    if ((root->get_item_host() == nullptr) || terrain_name_refusal(*root, settings.name).has_value()) {
                        log_terrain->info("Create Terrain '{}' given up: the scene closed or has a child of that name", settings.name);
                        return;
                    }
                    const std::shared_ptr<Terrain> terrain = make_filled_terrain(settings);
                    static_cast<void>(m_context.operation_stack->execute_now(std::make_shared<Terrain_create_operation>(m_context, terrain, root)));
                }
            );
        }
    }
    if (!m_terrain_message.empty()) {
        ImGui::TextWrapped("%s", m_terrain_message.c_str());
    }
    ImGui::PopID();
}

void Create::window_imgui()
{
    ERHE_PROFILE_FUNCTION();

    const auto parent = find_parent();
    if (!parent) {
        return;
    }

    Scene_root* scene_root = static_cast<Scene_root*>(parent->get_item_host());
    auto content_library = scene_root->get_content_library();

    const glm::mat4 world_from_node = parent->world_from_node();

    const Operation_stack& operation_stack = *m_context.operation_stack;
    const Play_hold        play_hold       = operation_stack.get_play_hold(); // asked once per frame

    ImGui::Text("Nodes");
    const auto button_size = get_button_size();
    if (gated_button("Xform", operation_stack, play_hold, "Create Xform", button_size)) {
        m_context.scene_commands->create_new_xform(parent.get());
    }
    if (gated_button("Camera", operation_stack, play_hold, "Create Camera", button_size)) {
        m_context.scene_commands->create_new_camera(parent.get());
    }
    if (gated_button("Light", operation_stack, play_hold, "Create Light", button_size)) {
        m_context.scene_commands->create_new_light(parent.get());
    }
    if (gated_button("Curve", operation_stack, play_hold, "Create Curve", button_size)) {
        m_context.scene_commands->create_new_curve(parent.get());
    }
    if (gated_button("Player", operation_stack, play_hold, "Create Player", button_size)) {
        m_context.scene_commands->create_new_character(parent.get(), Character_kind::player);
    }
    if (gated_button("Bot", operation_stack, play_hold, "Create Bot", button_size)) {
        m_context.scene_commands->create_new_character(parent.get(), Character_kind::bot);
    }
    if (gated_button("Rendertarget", operation_stack, play_hold, "Create Rendertarget", button_size)) {
        // Out of the ImGui iteration: records the texture and mesh uploads
        // and creates a viewport.
        m_context.imgui_windows->queue(
            [this, parent]() {
                static_cast<void>(m_context.scene_commands->create_new_rendertarget(parent.get()));
            }
        );
    }

    if (ImGui::Button("Terrain", button_size)) {
        m_terrain_form_open = !m_terrain_form_open;
        m_terrain_message.clear();
    }
    if (m_terrain_form_open) {
        terrain_form_imgui(*scene_root);
    }

    ImGui::Separator();
    ImGui::Text("Meshes");
    ImGui::Checkbox("Preview Ideal Shape", &m_preview_ideal_shape);
    ImGui::Checkbox("Preview Shape",       &m_preview_shape);
    ImGui::Checkbox("Preview Hidden Lines", &m_preview_hidden_lines);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Draw the parts of the preview occluded by scene geometry as dimmed hidden lines; off draws only the unoccluded parts");
    }
    ImGui::Checkbox("Preview Self-occluded Lines", &m_preview_self_occluded_lines);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Draw the parts of the preview behind the shape's own silhouette (thin lines); off draws only the self-visible parts");
    }
    brush_create_button("UV Sphere", &m_create_uv_sphere);
    brush_create_button("Cone",      &m_create_cone);
    brush_create_button("Capsule",   &m_create_capsule);
    brush_create_button("Torus",     &m_create_torus);
    brush_create_button("Box",       &m_create_box);

    auto material = get_material();

    if ((m_create_shape != nullptr) && material) {
        m_create_shape->imgui();
        erhe::imgui::make_combo(
            "Normal Style",
            m_normal_style,
            erhe::primitive::c_normal_style_strings,
            IM_ARRAYSIZE(erhe::primitive::c_normal_style_strings)
        );
        const bool create_instance = gated_button("Create Instance", operation_stack, play_hold, "Create Instance", button_size);
        ImGui::InputText("Brush Name", &m_brush_name);
        const bool create_brush    = gated_button("Create Brush", operation_stack, play_hold, "Create Brush", button_size);
        if ((create_instance || create_brush) && !m_context.operation_stack->refuse_during_play(create_brush ? "Create Brush" : "Create Instance")) {
            Brush_data brush_create_info{
                .context      = m_context,
                .app_settings = *m_context.app_settings,
                .name         = m_brush_name,
                .build_info   = erhe::primitive::Build_info{
                    .primitive_types = {
                        .fill_triangles  = true,
                        .fill_triangles_expanded = true,
                        .edge_lines      = true,
                        .corner_points   = true,
                        .centroid_points = true
                    },
                    .buffer_info     = m_context.mesh_memory->make_primitive_buffer_info()
                },
                .normal_style = m_normal_style,
                .density      = m_density,
            };

            m_brush = m_create_shape->create(brush_create_info);
            if (m_brush && create_instance) {
                using Item_flags = erhe::Item_flags;
                const uint64_t node_flags =
                    Item_flags::content     |
                    Item_flags::show_in_ui;
                const uint64_t mesh_flags =
                    Item_flags::content     |
                    Item_flags::id          |
                    Item_flags::show_in_ui;

                const Instance_create_info brush_instance_create_info{
                    .node_flags      = node_flags,
                    .mesh_flags      = mesh_flags,
                    .scene_root      = scene_root,
                    .world_from_node = world_from_node,
                    .material        = material,
                    .scale           = 1.0
                };
                const auto instance_node = m_brush->make_instance(brush_instance_create_info);
                // A brush whose geometry preparation failed has no instance;
                // make_instance() has already named it in the log.
                if (instance_node) {
                    auto op = std::make_shared<Item_insert_remove_operation>(
                        Item_insert_remove_operation::Parameters{
                            .context = m_context,
                            .item    = instance_node,
                            .parent  = parent,
                            .mode    = Item_insert_remove_operation::Mode::insert
                        }
                    );
                    m_context.operation_stack->queue(op);
                }
            }
            m_create_shape = nullptr;
        }
        if (m_brush && create_brush && !m_context.operation_stack->refuse_during_play("Create Brush")) {
            content_library->add(m_brush);
            m_brush.reset();
        }
    }

    {
        Selection& selection = *m_context.selection;
        const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_selected_items();

        if (selected_items.empty()) {
            return;
        }
        std::shared_ptr<erhe::geometry::Geometry> source_geometry;
        for (const auto& item : selected_items) {
            const auto& mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(item);
            if (!mesh) {
                continue;
            }
            for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
                if (!primitive.render_shape) {
                    continue;
                }
                source_geometry = primitive.render_shape->get_geometry();
                if (source_geometry) {
                    break;
                }
            }
        }
        if (!source_geometry) {
            return;
        }
        if (m_create_shape == nullptr) {
            erhe::imgui::make_combo(
                "Normal Style",
                m_normal_style,
                erhe::primitive::c_normal_style_strings,
                IM_ARRAYSIZE(erhe::primitive::c_normal_style_strings)
            );
            ImGui::InputText("Brush Name", &m_brush_name);
        }

        //// ImGui::Text("Selected Primitive: %s", source_geo_mesh->name.c_str());
        if (gated_button("Selected Mesh to Brush", operation_stack, play_hold, "Selected Mesh to Brush") && !m_context.operation_stack->refuse_during_play("Selected Mesh to Brush")) {
            Brush_data brush_create_info{
                .context      = m_context,
                .app_settings = *m_context.app_settings,
                .name         = m_brush_name,
                .build_info   = erhe::primitive::Build_info{
                    .primitive_types = {
                        .fill_triangles  = true,
                        .fill_triangles_expanded = true,
                        .edge_lines      = true,
                        .corner_points   = true,
                        .centroid_points = true
                    },
                    .buffer_info     = m_context.mesh_memory->make_primitive_buffer_info()
                },
                .normal_style = m_normal_style,
                .geometry     = source_geometry,
                .density      = m_density
            };
            //// source_geometry->build_edges();
            //// source_geometry->compute_polygon_normals();
            //// source_geometry->compute_tangents();
            //// source_geometry->compute_polygon_centroids();
            //// source_geometry->compute_point_normals(erhe::geometry::c_point_normals_smooth);
            std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
            content_library->add(m_context.asset_manager->create<Brush>(*scene_root, brush_create_info));
        }
    }
}

void Create::tool_render(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const auto parent = find_parent();
    if (!parent) {
        return;
    }

    Scene_root* scene_root = static_cast<Scene_root*>(parent->get_item_host());
    if (context.get_scene() != scene_root->get_hosted_scene()) {
        return;
    }

    const Trs_transform transform = parent->world_from_node_transform();
    if (m_create_shape != nullptr) {
        if (m_preview_ideal_shape) {
            const Create_preview_settings preview_settings{
                .render_context = context,
                .transform      = transform,
                .major_color    = glm::vec4{1.0f, 0.5f, 0.0f, 1.0f},
                .minor_color    = glm::vec4{1.0f, 0.5f, 0.0f, 0.5f},
                .ideal_shape    = true,
                .draw_hidden    = m_preview_hidden_lines,
                .self_occluded_lines = m_preview_self_occluded_lines
            };
            m_create_shape->render_preview(preview_settings);
        }
        if (m_preview_shape) {
            const Create_preview_settings preview_settings{
                .render_context = context,
                .transform      = transform,
                .major_color    = glm::vec4{0.5f, 1.0f, 0.0f, 1.0f},
                .minor_color    = glm::vec4{0.5f, 1.0f, 0.0f, 0.5f},
                .ideal_shape    = false,
                .draw_hidden    = m_preview_hidden_lines,
                .self_occluded_lines = m_preview_self_occluded_lines
            };
            m_create_shape->render_preview(preview_settings);
        }
    }
}

}
