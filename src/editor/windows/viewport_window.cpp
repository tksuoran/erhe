#include "windows/viewport_window.hpp"
#include "renderers/shader_analytics.hpp"
#include "scene/viewport_render_state.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "asset_browser/asset_browser.hpp"
#include "parsers/gltf.hpp"
#include "parsers/usd.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_tool.hpp"
#include "level/foliage_paint_tool.hpp"
#include "level/kit_item_payload.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "game/game_play.hpp"
#include "operations/operation_stack.hpp"
#include "prefabs/prefab_library.hpp"
#include "scene/scene_root.hpp"
#include "time.hpp"
#include "tools/fly_camera_tool.hpp"

#include "erhe_file/file.hpp"
#include "erhe_math/math_util.hpp"

#define IMVIEWGUIZMO_IMPLEMENTATION
#include "ImViewGuizmo.h"

#include "rendergraph/post_processing.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/material_paint_tool.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/selection_tool.hpp"
#include "windows/active_scene_highlight.hpp"
#include "windows/viewport_context_menu.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <imgui/imgui_internal.h>

namespace editor {

using erhe::graphics::Render_pass;
using erhe::graphics::Texture;

Viewport_window::Viewport_window(
    erhe::imgui::Imgui_renderer&                                imgui_renderer,
    erhe::imgui::Imgui_windows&                                 imgui_windows,
    const std::shared_ptr<erhe::rendergraph::Rendergraph_node>& rendergraph_output_node,
    App_context&                                                app_context,
    const std::string_view                                      name,
    const std::string_view                                      ini_label,
    const int                                                   window_slot,
    const std::shared_ptr<Viewport_scene_view>&                 viewport_scene_view
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, name, ini_label}
    , m_app_context            {app_context}
    , m_viewport_scene_view    {viewport_scene_view}
    , m_rendergraph_output_node{rendergraph_output_node}
    , m_window_slot            {window_slot}
{
    show_window();
}

Viewport_window::~Viewport_window() noexcept = default;

void Viewport_window::draw_overdraw_legend(const Viewport_scene_view& viewport_scene_view, const ImVec2 rect_min, const ImVec2 rect_max)
{
    // The color ramp of res/editor/shaders/overdraw_visualize.frag (sRGB)
    // and the newest retired frame's mean count over the covered pixels
    // (doc/plans/overdraw_visualization.md O4).
    static constexpr std::array<ImU32, 6> c_ramp{
        IM_COL32(  0,   0,   0, 255),
        IM_COL32( 13,  26, 140, 255),
        IM_COL32( 26, 179,  38, 255),
        IM_COL32(242, 230,  26, 255),
        IM_COL32(255, 140,  13, 255),
        IM_COL32(230,  20,  13, 255)
    };
    const uint32_t max_count = viewport_scene_view.get_overdraw_max_count();
    const erhe::scene_renderer::Overdraw_statistics statistics = viewport_scene_view.get_overdraw_statistics();
    // The cost mode (doc/plans/shader_cost.md B2): a continuous ramp in the
    // metric's units; the 32-bit total overflows, so no mean.
    const Shader_analytics* const analytics = m_app_context.shader_analytics;
    const bool   cost   = (viewport_scene_view.get_overdraw_mode() == Overdraw_mode::cost) && (analytics != nullptr);
    const double scale  = cost ? Shader_analytics::get_weight_scale(analytics->get_selected_metric()) : 1.0;

    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const float  font_size = ImGui::GetFontSize();
    const float  swatch    = font_size;
    const float  padding   = 0.5f * font_size;
    const float  cell      = swatch + (1.5f * font_size);
    const float  width     = (padding * 2.0f) + (cell * 7.0f);
    const float  height    = (padding * 3.0f) + swatch + font_size + (cost ? font_size : 0.0f);
    const ImVec2 origin{rect_min.x + padding, rect_max.y - padding - height};
    draw_list->AddRectFilled(origin, ImVec2{origin.x + width, origin.y + height}, IM_COL32(0, 0, 0, 160), 0.25f * font_size);

    char label[32];
    for (std::size_t i = 0; i < 7; ++i) {
        const ImVec2 swatch_min{origin.x + padding + (static_cast<float>(i) * cell), origin.y + padding};
        const ImU32  color = (i < c_ramp.size()) ? c_ramp[i] : IM_COL32(255, 255, 255, 255);
        draw_list->AddRectFilled(swatch_min, ImVec2{swatch_min.x + swatch, swatch_min.y + swatch}, color);
        draw_list->AddRect(swatch_min, ImVec2{swatch_min.x + swatch, swatch_min.y + swatch}, IM_COL32(128, 128, 128, 255));
        if (cost) {
            std::snprintf(label, sizeof(label), (i < c_ramp.size()) ? "%.0f" : "%.0f+", (static_cast<double>(i) / 6.0) * static_cast<double>(max_count) * scale);
        } else if (i < c_ramp.size()) {
            std::snprintf(label, sizeof(label), "%zu", i);
        } else {
            std::snprintf(label, sizeof(label), "%u+", static_cast<unsigned int>(max_count));
        }
        draw_list->AddText(ImVec2{swatch_min.x + swatch + (0.2f * font_size), swatch_min.y}, IM_COL32(255, 255, 255, 255), label);
    }
    char summary[160];
    if (cost) {
        const std::string title = analytics->get_metric_title(analytics->get_selected_metric());
        if (statistics.valid && (statistics.covered_pixel_count > 0)) {
            std::snprintf(summary, sizeof(summary), "%s per pixel, max %.0f", title.c_str(), static_cast<double>(statistics.max_count) * scale);
        } else {
            std::snprintf(summary, sizeof(summary), "%s per pixel: no counts yet", title.c_str());
        }
        if (analytics->get_missing_variant_count() > 0) {
            draw_list->AddText(
                ImVec2{origin.x + padding, origin.y + (padding * 2.0f) + swatch + font_size}, IM_COL32(255, 160, 160, 255),
                fmt::format("{} variant(s) without analytics count 0", analytics->get_missing_variant_count()).c_str()
            );
        }
    } else if (statistics.valid && (statistics.covered_pixel_count > 0)) {
        const double mean = static_cast<double>(statistics.invocation_total) / static_cast<double>(statistics.covered_pixel_count);
        std::snprintf(summary, sizeof(summary), "mean %.2f per covered pixel, max %u", mean, static_cast<unsigned int>(statistics.max_count));
    } else {
        std::snprintf(summary, sizeof(summary), "no counts yet");
    }
    draw_list->AddText(ImVec2{origin.x + padding, origin.y + (padding * 2.0f) + swatch}, IM_COL32(255, 255, 255, 255), summary);
}

void Viewport_window::set_rendergraph_output_node(const std::shared_ptr<erhe::rendergraph::Rendergraph_node>& rendergraph_output_node)
{
    m_rendergraph_output_node = rendergraph_output_node;
}

auto Viewport_window::viewport_scene_view() const -> std::shared_ptr<Viewport_scene_view>
{
    return m_viewport_scene_view.lock();
}

void Viewport_window::on_mouse_move(glm::vec2 mouse_position_in_window)
{
    SPDLOG_LOGGER_TRACE(log_scene_view, "{} on_mouse_move({}, {})", get_name(), mouse_position_in_window.x, mouse_position_in_window.y);
    auto viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return;
    }
    const auto mouse_position_in_viewport = viewport_scene_view->get_viewport_from_window(mouse_position_in_window);
    viewport_scene_view->update_pointer_2d_position(mouse_position_in_viewport);
}

void Viewport_window::update_hover_info()
{
    auto viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return;
    }
    viewport_scene_view->update_hover();
}

void Viewport_window::clear_hover_info()
{
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (viewport_scene_view) {
        viewport_scene_view->clear_hover();
    }
}

void Viewport_window::on_begin()
{
    update_title_from_scene();
    {
        const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
        const std::shared_ptr<Scene_root> scene_root = viewport_scene_view ? viewport_scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
        m_active_scene_tint_count = push_active_scene_window_tint(m_app_context, scene_root.get());
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.0, 0.0, 0.0, 0.0});
}

void Viewport_window::update_title_from_scene()
{
    // Show the name of the Scene item this viewport is looking at; an
    // unbound viewport (no scene) is titled "Viewport". The
    // "###Viewport_window N" suffix (composed by Scene_views::create_viewport_window)
    // keeps the ImGui window identity stable while the visible part changes;
    // a title without that suffix is left alone, since retitling it would
    // change the window identity. Reformats only when the name changes, so
    // steady-state frames do not allocate.
    static const std::string c_unbound_title{"Viewport"};
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    const std::shared_ptr<Scene_root> scene_root = viewport_scene_view ? viewport_scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
    const std::string& shown_name = (scene_root && !scene_root->get_name().empty())
        ? scene_root->get_name()
        : c_unbound_title;
    if (shown_name == m_shown_scene_name) {
        return;
    }
    const std::size_t id_part = m_title.find("###");
    if (id_part == std::string::npos) {
        return;
    }
    m_shown_scene_name = shown_name;
    m_title = shown_name + m_title.substr(id_part);
}

void Viewport_window::on_end()
{
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (m_active_scene_tint_count > 0) {
        ImGui::PopStyleColor(m_active_scene_tint_count);
        m_active_scene_tint_count = 0;
    }
}

void Viewport_window::set_imgui_host(erhe::imgui::Imgui_host* imgui_host)
{
    Imgui_window::set_imgui_host(imgui_host);
    // A Rendertarget_imgui_host target is 8-bit sRGB: tonemap to SDR white there.
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (viewport_scene_view) {
        const bool window_host = (dynamic_cast<erhe::imgui::Window_imgui_host*>(imgui_host) != nullptr);
        viewport_scene_view->set_post_processing_output(window_host ? Post_processing_output::window : Post_processing_output::image);
    }
}

void Viewport_window::draw_toolbar()
{
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return;
    }

    if (ImGui::BeginMenuBar()) {
        viewport_scene_view->viewport_toolbar();
        ImGui::EndMenuBar();
    }
}

void Viewport_window::hidden()
{
    // A window not drawn (e.g. an unselected dock tab) is not hovered: imgui_viewport() does not run to say so.
    m_viewport_input_requested      = false;
    m_viewport_child_window_hovered = false;
    m_viewport_child_window_focused = false;
    // hidden() runs every frame a window is not drawn and no hide notification is reachable: act on the edge.
    const bool just_hidden = m_drawn_last_frame;
    m_drawn_last_frame = false;
    std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return;
    }
    viewport_scene_view->set_is_scene_view_hovered(false);
    viewport_scene_view->set_enabled(false);
    if (!just_hidden) {
        return;
    }
    // A stroke made in this view ends with it, Active drag or not.
    if (m_app_context.foliage_paint_tool != nullptr) {
        m_app_context.foliage_paint_tool->on_stroke_view_gone(viewport_scene_view.get());
    }
    // A hidden viewport passes on no more input: the mouse gesture it started (its release cannot arrive) ends here.
    erhe::commands::Commands* const commands = m_app_context.commands;
    if ((commands != nullptr) && (m_app_context.scene_views != nullptr) && m_app_context.scene_views->owns_pointer_capture(viewport_scene_view.get())) {
        erhe::commands::Command* const active = commands->get_active_mouse_command();
        if (active != nullptr) {
            active->set_inactive();
        }
    }
}

auto Viewport_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_MenuBar;
}

void Viewport_window::cancel_brush_drag_and_drop()
{
    m_brush_drag_and_drop_active = false;
    m_app_context.brush_tool->preview_drag_and_drop({});
}

namespace {

// Draw a world-space AABB as a wireframe box into the current ImGui window
// draw list, projecting through the viewport camera. Edges with an endpoint
// outside the depth range (behind the camera) are skipped.
void draw_world_aabb_overlay(const Viewport_scene_view& viewport_scene_view, const erhe::math::Aabb& aabb, const bool bottom_left_origin)
{
    const erhe::math::Viewport& window_viewport     = viewport_scene_view.get_window_viewport();
    const erhe::math::Viewport& projection_viewport = viewport_scene_view.get_projection_viewport();
    if ((projection_viewport.width < 1) || (projection_viewport.height < 1)) {
        return;
    }
    const float scale_x = static_cast<float>(window_viewport.width)  / static_cast<float>(projection_viewport.width);
    const float scale_y = static_cast<float>(window_viewport.height) / static_cast<float>(projection_viewport.height);

    const glm::vec3 corners[8] = {
        { aabb.min.x, aabb.min.y, aabb.min.z },
        { aabb.max.x, aabb.min.y, aabb.min.z },
        { aabb.max.x, aabb.max.y, aabb.min.z },
        { aabb.min.x, aabb.max.y, aabb.min.z },
        { aabb.min.x, aabb.min.y, aabb.max.z },
        { aabb.max.x, aabb.min.y, aabb.max.z },
        { aabb.max.x, aabb.max.y, aabb.max.z },
        { aabb.min.x, aabb.max.y, aabb.max.z }
    };
    ImVec2 screen_points[8];
    bool   point_ok[8];
    for (int i = 0; i < 8; ++i) {
        const std::optional<glm::vec3> projected = viewport_scene_view.project_to_viewport(corners[i]);
        point_ok[i] = projected.has_value() && (projected->z >= 0.0f) && (projected->z <= 1.0f);
        if (!point_ok[i]) {
            continue;
        }
        // Inverse of Viewport_scene_view::get_viewport_from_window: viewport
        // coordinates back to ImGui screen coordinates, flipping Y for
        // bottom-left-origin (OpenGL) framebuffers.
        const float viewport_x = (projected->x - static_cast<float>(projection_viewport.x)) * scale_x;
        const float viewport_y = (projected->y - static_cast<float>(projection_viewport.y)) * scale_y;
        const float content_y  = bottom_left_origin ? (static_cast<float>(window_viewport.height) - viewport_y) : viewport_y;
        screen_points[i] = ImVec2{
            static_cast<float>(window_viewport.x) + viewport_x,
            static_cast<float>(window_viewport.y) + content_y
        };
    }

    constexpr int edges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, // near face
        {4, 5}, {5, 6}, {6, 7}, {7, 4}, // far face
        {0, 4}, {1, 5}, {2, 6}, {3, 7}  // connecting edges
    };
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    constexpr ImU32 edge_color = IM_COL32(255, 210, 80, 255);
    for (const auto& edge : edges) {
        if (point_ok[edge[0]] && point_ok[edge[1]]) {
            draw_list->AddLine(screen_points[edge[0]], screen_points[edge[1]], edge_color, 2.0f);
        }
    }
}

} // namespace

void Viewport_window::gltf_drag_preview_and_drop(Asset_file_gltf& gltf, const bool preview, const bool delivery)
{
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return;
    }
    const std::filesystem::path* source_path = gltf.get_source_path();
    if ((source_path == nullptr) || (m_app_context.prefab_library == nullptr)) {
        return;
    }

    // JSON-level scan (cheap, cached on the asset node) providing the AABB
    // for the preview box and bottom-snap placement.
    // Drag-and-drop must decide right now (the drop target needs the bounding
    // box for the preview box this frame), so this one stays blocking.
    ensure_scanned_blocking(gltf);

    // Anchor at the hovered surface point (scene content or grid); when the
    // cursor misses both, fall back to a point in front of the camera.
    glm::vec3 anchor{0.0f};
    const Hover_entry* hover = viewport_scene_view->get_nearest_hover(Hover_entry::content_bit | Hover_entry::grid_bit);
    if ((hover != nullptr) && hover->valid && hover->position.has_value()) {
        anchor = hover->position.value();
    } else {
        const std::optional<glm::vec3> in_front = viewport_scene_view->get_control_position_in_world_at_distance(5.0f);
        if (!in_front.has_value()) {
            return;
        }
        anchor = in_front.value();
    }

    // Snap the asset so its AABB rests bottom-centered on the anchor.
    glm::vec3 translation = anchor;
    const bool has_bounds = gltf.bounding_box.has_value() && gltf.bounding_box->is_valid_3d();
    if (has_bounds) {
        const erhe::math::Aabb& aabb  = gltf.bounding_box.value();
        const glm::vec3         center = aabb.center();
        translation = anchor - glm::vec3{center.x, aabb.min.y, center.z};
    }

    if (preview && has_bounds) {
        const erhe::math::Aabb world_aabb{
            .min = gltf.bounding_box->min + translation,
            .max = gltf.bounding_box->max + translation
        };
        const bool bottom_left_origin =
            m_app_context.graphics_device->get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::bottom_left;
        draw_world_aabb_overlay(*viewport_scene_view, world_aabb, bottom_left_origin);
    }

    if (delivery) {
        const std::shared_ptr<Scene_root> scene_root = viewport_scene_view->get_scene_root();
        if (!scene_root || m_app_context.operation_stack->refuse_during_play("Instantiate prefab")) { // the load could end after the play
            return;
        }
        // Asynchronous prefab load (doc/editor/async_asset_loading_design.md step 7):
        // the drop returns immediately and the instance appears once the
        // template is ready. on_ready runs on the main thread, and inline
        // when the prefab is already cached.
        const std::weak_ptr<Scene_root> weak_scene_root = scene_root;
        const std::filesystem::path     path            = *source_path;
        const glm::mat4                 world_from_node = erhe::math::create_translation<float>(translation);
        App_context&                    context         = m_app_context;
        m_app_context.prefab_library->get_or_load_async(
            path,
            [&context, weak_scene_root, path, world_from_node](const std::shared_ptr<Prefab>& prefab) {
                if (!prefab) {
                    log_scene->warn("Dropped glTF could not be loaded as a prefab: {}", path.string());
                    return;
                }
                const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
                if (!target) {
                    return; // destination scene closed while the template loaded
                }
                instantiate_prefab(context, prefab, *target, world_from_node);
            }
        );
    }
}

auto Viewport_window::kit_item_drag_and_drop(const ImGuiPayload& payload) -> bool
{
    Kit_item_payload kit_item{};
    std::memcpy(&kit_item, payload.Data, sizeof(kit_item)); // ImGui's payload buffer has no alignment guarantee
    Brush_tool* const      brush_tool = m_app_context.brush_tool;
    const void* const      viewport   = static_cast<const void*>(this);
    if (payload.Delivery) {
        // The queued drop runs before the next ImGui frame, so the preview still holds the pose shown at the release.
        m_kit_item_token = 0;
        m_app_context.imgui_windows->queue([brush_tool, viewport]() { brush_tool->drop_kit_item(viewport); });
        return true;
    }
    if (kit_item.token != m_kit_item_token) {
        m_kit_item_token = kit_item.token;
        m_app_context.imgui_windows->queue([brush_tool, viewport, kit_item]() { brush_tool->begin_kit_item_preview(kit_item, viewport); });
    }
    return true;
}

void Viewport_window::end_kit_item_drag_and_drop()
{
    if (m_kit_item_token == 0) {
        return;
    }
    m_kit_item_token = 0;
    Brush_tool* const brush_tool = m_app_context.brush_tool;
    const void* const viewport   = static_cast<const void*>(this);
    m_app_context.imgui_windows->queue([brush_tool, viewport]() { brush_tool->end_kit_item_preview(viewport); });
}

// On delivery. The hover is this frame's when the viewport was hovered the frame before;
// a drop on the first hovered frame finds no hover and imports unassigned.
void Viewport_window::material_maker_drop(const ImGuiPayload& payload)
{
    erhe::Item_base* const     item_base      = *(static_cast<erhe::Item_base**>(payload.Data)); // pinned by the source Item_tree
    Asset_file_material_maker* material_maker = dynamic_cast<Asset_file_material_maker*>(item_base);
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    const std::shared_ptr<Scene_root>          scene_root          = viewport_scene_view ? viewport_scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
    if ((material_maker == nullptr) || (material_maker->get_source_path() == nullptr)) {
        log_scene->warn("Dropped Material Maker row has no source file");
        return;
    }
    if (!scene_root) {
        log_scene->warn("Material Maker drop on a viewport without a scene: '{}' not imported", erhe::file::to_string(*material_maker->get_source_path()));
        return;
    }
    Material_maker_import_message message{
        .path       = *material_maker->get_source_path(),
        .scene_root = scene_root,
        .material   = Material_maker_import_material::create
    };
    const Hover_entry* const hover_entry = Material_paint_tool::get_hover_mesh(*viewport_scene_view);
    std::shared_ptr<erhe::scene::Mesh> mesh = (hover_entry != nullptr) ? hover_entry->scene_mesh_weak.lock() : std::shared_ptr<erhe::scene::Mesh>{};
    if (mesh) {
        message.assign_mesh      = std::move(mesh);
        message.assign_primitive = hover_entry->scene_mesh_primitive_index;
    }
    m_app_context.app_message_bus->material_maker_import.queue_message(std::move(message));
}

void Viewport_window::drag_and_drop_target(float min_x, float min_y, float max_x, float max_y)
{
    const ImGuiID drag_target_id = ImGui::GetID(static_cast<const void*>(this));
    ImRect rect{min_x, min_y, max_x, max_y};
    bool kit_item_over = false;
    ERHE_DEFER(
        if (!kit_item_over) {
            end_kit_item_drag_and_drop();
        }
    );
    if (ImGui::BeginDragDropTargetCustom(rect, drag_target_id)) {
        ERHE_DEFER( ImGui::EndDragDropTarget(); );

        const ImGuiPayload* kit_item_payload = ImGui::AcceptDragDropPayload(
            c_kit_item_payload_type, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        );
        if (kit_item_payload != nullptr) {
            kit_item_over = kit_item_drag_and_drop(*kit_item_payload);
            return;
        }

        // Brush and material resource prims dragged out of the Hierarchy
        // window carry a payload named for their own class.
        const ImGuiDragDropFlags resource_flags = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(Brush::static_type_name.data(), resource_flags);
        if (payload == nullptr) {
            payload = ImGui::AcceptDragDropPayload(erhe::primitive::Material::static_type_name.data(), resource_flags);
        }
        if (payload == nullptr) {
            // glTF assets dragged from the Asset browser: AABB wireframe
            // preview while hovering, instantiate as a prefab on drop.
            const ImGuiPayload* gltf_payload = ImGui::AcceptDragDropPayload(
                Asset_file_gltf::static_type_name.data(),
                ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
            );
            if (gltf_payload != nullptr) {
                erhe::Item_base* item_base = *(static_cast<erhe::Item_base**>(gltf_payload->Data));
                Asset_file_gltf* gltf = dynamic_cast<Asset_file_gltf*>(item_base);
                if (gltf != nullptr) {
                    gltf_drag_preview_and_drop(*gltf, gltf_payload->Preview, gltf_payload->Delivery);
                }
            }
            // USD assets dragged from the Asset browser: imported into the
            // viewport's scene on drop. There is no hover preview - a USD
            // stage has no cheap scan giving bounds the way a glTF has - and
            // no prefab instantiation, which erhe::usd does not reach yet.
            const ImGuiPayload* usd_payload = ImGui::AcceptDragDropPayload(
                Asset_file_usd::static_type_name.data(),
                ImGuiDragDropFlags_AcceptNoDrawDefaultRect
            );
            if (usd_payload != nullptr) {
                erhe::Item_base* item_base = *(static_cast<erhe::Item_base**>(usd_payload->Data));
                Asset_file_usd*  usd       = dynamic_cast<Asset_file_usd*>(item_base);
                const std::shared_ptr<Viewport_scene_view> usd_scene_view = m_viewport_scene_view.lock();
                const std::shared_ptr<Scene_root> usd_scene_root = usd_scene_view ? usd_scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
                if ((usd != nullptr) && usd_scene_root && (usd->get_source_path() != nullptr)) {
                    import_usd(
                        m_app_context,
                        make_import_build_info(m_app_context),
                        usd_scene_root,
                        *usd->get_source_path()
                    );
                }
            }
            const ImGuiPayload* material_maker_payload = ImGui::AcceptDragDropPayload(
                Asset_file_material_maker::static_type_name.data(),
                ImGuiDragDropFlags_AcceptNoDrawDefaultRect
            );
            if (material_maker_payload != nullptr) {
                material_maker_drop(*material_maker_payload);
            }
            cancel_brush_drag_and_drop();
            return;
        }

        erhe::Item_base* const item_base = *(static_cast<erhe::Item_base**>(payload->Data));
        if (item_base == nullptr) {
            cancel_brush_drag_and_drop();
            return;
        }
        const std::shared_ptr<erhe::Item_base> item = item_base->shared_from_this();

        auto brush    = std::dynamic_pointer_cast<Brush>(item);
        auto material = std::dynamic_pointer_cast<erhe::primitive::Material>(item);
        if (brush) {
            if (payload->Preview) {
                m_app_context.brush_tool->preview_drag_and_drop(brush);
            }
            if (payload->Delivery) {
                m_app_context.brush_tool->try_insert(brush.get());
            }
        } else if (material) {
            // TODO payload->Preview
            if (payload->Delivery) {
                m_app_context.material_paint_tool->from_drag_and_drop(material);
            }
            cancel_brush_drag_and_drop();
        }
        //// const erhe::primitive::Material* material = dynamic_cast<const erhe::primitive::Material*>(item);
    } else {
        cancel_brush_drag_and_drop();
    }
}

void Viewport_window::imgui()
{
    m_drawn_last_frame = true;
    // Giving this viewport focus makes its scene the active scene
    // (edge-triggered: selection changes elsewhere may activate another
    // scene while this window stays focused, and must not be fought).
    {
        const bool focused        = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const bool focus_gained   = focused && !m_was_focused;
        // Update m_was_focused before set_active_scene_root: the activation
        // message is handled synchronously (Scene_views focuses a viewport
        // window of the newly active scene unless one is already focused),
        // so this window must already report itself focused or the handler
        // would redundantly focus another window showing the same scene.
        m_was_focused = focused;
        // A focused viewport holds the edit focus (doc/editor/selection.md "Edit focus").
        if (focused && (m_app_context.selection != nullptr) && (m_app_context.selection->get_edit_focus_graph_editor() != nullptr)) {
            m_app_context.selection->set_edit_focus_scene();
        }
        if (focus_gained) {
            const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
            const std::shared_ptr<Scene_root> scene_root = viewport_scene_view ? viewport_scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
            if (scene_root && (m_app_context.selection != nullptr)) {
                m_app_context.selection->set_active_scene_root(scene_root);
            }
        }
    }

    draw_toolbar();
    ImGui::BeginChildEx(
        "Viewport_window::imgui()", // name
        ImGuiID{1},                 // id
        ImVec2{0.0f, 0.0f},         // size_arg
        ImGuiChildFlags_None,       // child_flags

        // window_flags:
        ImGuiWindowFlags_NoTitleBar   | ImGuiWindowFlags_NoResize          | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar  | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings
    );
    ImVec2 viewport_start = ImGui::GetCursorPos();
    imgui_viewport();
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    std::shared_ptr<erhe::scene::Camera> camera = viewport_scene_view ? viewport_scene_view->get_camera() : nullptr;
    erhe::scene::Node* node = camera ? camera.get() : nullptr;
    if (viewport_scene_view && viewport_scene_view->get_show_navigation_gizmo() && (node != nullptr)) {
        ImGui::SetCursorPos(viewport_start);
        const ImVec2 after_toolbar_cursor_pos = ImGui::GetCursorPos();

        erhe::scene::Trs_transform transform = node->world_from_node_transform();
        glm::quat camera_rotation = transform.get_rotation();
        glm::vec3 camera_position = transform.get_translation();

        ImVec2 window_position = ImGui::GetWindowPos();
        ImVec2 window_size = ImGui::GetWindowSize();
        ImViewGuizmo::Style& style = ImViewGuizmo::GetStyle();
        style.snapAnimationDurationNs = 200'000'000;
        const float rotate_radius = style.bigCircleRadius * style.scale;
        const float button_radius = style.toolButtonRadius * style.scale;
        ImVec2 position = window_position + ImVec2{window_size.x - rotate_radius, after_toolbar_cursor_pos.y + rotate_radius};
        bool modified = false;
        const int64_t time_ns = m_app_context.time->get_host_system_time_ns();

        // Draw + hover only. Input (orbit/zoom/pan/snap) is driven through erhe::commands
        // by Navigation_gizmo_tool, which writes the camera directly. The only camera
        // change applied here is the snap animation advanced inside draw_rotate.
        ImViewGuizmo::Context& gizmo = viewport_scene_view->get_navigation_gizmo();
        gizmo.BeginFrame();
        if (gizmo.draw_rotate(time_ns, camera_position, camera_rotation, position)) {
            modified = true;
        }
        position.y += rotate_radius;
        position.x = window_position.x + window_size.x - 2.0f * button_radius;
        gizmo.draw_zoom(position);
        position.y += 2.0f * button_radius;
        gizmo.draw_pan(position);

        if (modified) {
            transform.set_translation(camera_position);
            transform.set_rotation(camera_rotation);
            if (m_app_context.fly_camera_tool != nullptr) {
                m_app_context.fly_camera_tool->hint_next_camera_write("Navigation gizmo snap animation (ImViewGuizmo::draw_rotate)");
            }
            node->set_world_from_node(transform);
            m_app_context.app_message_bus->node_touched.send_message(
                Node_touched_message{
                    .source = Node_touch_source::navigation_gizmo,
                    .node   = node
                }
            );
        }

        m_request_cursor_relative_hold = gizmo.IsUsing();
    }

    // Selection gesture overlay (box rubber-band / brush circle), drawn on top
    // of the viewport image in this child window's draw list.
    if ((m_app_context.mesh_component_selection_tool != nullptr) && viewport_scene_view) {
        m_app_context.mesh_component_selection_tool->draw_gesture_overlay(viewport_scene_view.get());
    }

    // The game round's HUD while a player plays this viewport's scene (doc/editor/game.md "HUD").
    if ((m_app_context.game_play != nullptr) && viewport_scene_view) {
        m_app_context.game_play->draw_hud(*viewport_scene_view.get());
    }

    ImGui::EndChild();

    if ((m_app_context.viewport_context_menu != nullptr) && viewport_scene_view) {
        m_app_context.viewport_context_menu->imgui(*viewport_scene_view);
    }
}

void Viewport_window::imgui_viewport()
{
    ERHE_PROFILE_FUNCTION();

    // log_frame->trace("Viewport_window::imgui()");

    std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        log_frame->warn(" - no viewport_scene_view");
        return;
    }

    viewport_scene_view->set_enabled(true);

    // Single source of truth for the viewport size: the same width/height
    // ints are used for the ImGui image quad and for the scene view's window
    // viewport (which later drives the render target texture allocation).
    // Deriving the size a second time from the item rect would invite drift
    // between the texture size and the quad size, which shows up as a
    // stretched / never texel-aligned viewport image.
    const ImVec2 size   = ImGui::GetContentRegionAvail();
    const int    width  = static_cast<int>(size.x);
    const int    height = static_cast<int>(size.y);
    std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node = m_rendergraph_output_node.lock();
    // Without a scene and a camera nothing is rendered into the output
    // texture, so drawing it would show stale / missing-texture content
    // (e.g. the empty viewport window left behind after closing the last
    // scene). Fall through to the imageless branch instead.
    const bool has_scene_and_camera =
        static_cast<bool>(viewport_scene_view->get_scene_root()) &&
        static_cast<bool>(viewport_scene_view->get_camera());
    if (rendergraph_output_node && has_scene_and_camera) {
        SPDLOG_LOGGER_TRACE(
            log_render,
            "Viewport_window::imgui() rendering texture {} {}",
            color_texture->gl_name(),
            color_texture->debug_label()
        );
        m_app_context.imgui_renderer->image(
            erhe::imgui::Draw_texture_parameters{
                .texture_reference = rendergraph_output_node,
                .width             = width,
                .height            = height,
                .uv0               = m_app_context.imgui_renderer->get_rtt_uv0(),
                .uv1               = m_app_context.imgui_renderer->get_rtt_uv1(),
                .debug_label       = "Viewport_window::imgui()"
            }
        );

        const ImVec2 rect_min = ImGui::GetItemRectMin();
        const ImVec2 rect_max = ImGui::GetItemRectMax();
        if (viewport_scene_view->get_overdraw_mode() != Overdraw_mode::off) {
            draw_overdraw_legend(*viewport_scene_view, rect_min, rect_max);
        }
        viewport_scene_view->set_window_viewport(
            erhe::math::Viewport{
                static_cast<int>(rect_min.x),
                static_cast<int>(rect_min.y),
                width,
                height
            }
        );

        // The output texture's size follows this viewport: the prepare phase
        // copies the viewport set above into the frame's render state, and
        // the render phase sizes the texture from that copy and verifies it
        // (Viewport_scene_view::execute_rendergraph_node()). The texture is
        // not read here: the render phase replaces it while this ImGui phase
        // may run.

        // Active items are checked below, against this child window, rather
        // than by IsWindowHovered(): the check must tell an interaction that
        // started here (it keeps the input) from one that started elsewhere.
        // An open popup blocks hover: the click that closes it stays in ImGui.
        const bool imgui_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const bool input_owned_elsewhere = erhe::imgui::is_input_owned_elsewhere(ImGui::GetCurrentWindow());
        // Keep requesting input while this viewport holds the mouse-drag pointer capture,
        // so a drag that started here keeps tracking the cursor after it leaves the rect.
        const bool owns_pointer_capture =
            (m_app_context.scene_views != nullptr) &&
            m_app_context.scene_views->owns_pointer_capture(viewport_scene_view.get());
        m_viewport_input_requested = owns_pointer_capture || (imgui_hovered && !input_owned_elsewhere);
        // An ImGui drag and drop over the viewport owns the input (the release
        // is the drop), but the drop preview follows the hover position.
        const bool drag_and_drop_over = imgui_hovered && (ImGui::GetDragDropPayload() != nullptr);
        m_viewport_child_window_hovered = m_viewport_input_requested || drag_and_drop_over;
        m_viewport_child_window_focused = ImGui::IsWindowFocused();

        viewport_scene_view->set_is_scene_view_hovered(m_viewport_child_window_hovered);
        drag_and_drop_target(rect_min.x, rect_min.y, rect_max.x, rect_max.y);
    } else {
        ImGui::Dummy(ImVec2{static_cast<float>(width), static_cast<float>(height)});
        const ImVec2 rect_min = ImGui::GetItemRectMin();
        viewport_scene_view->set_window_viewport(
            erhe::math::Viewport{
                static_cast<int>(rect_min.x),
                static_cast<int>(rect_min.y),
                width,
                height
            }
        );
        m_viewport_child_window_focused = ImGui::IsWindowFocused();
        m_viewport_input_requested      = false;
        m_viewport_child_window_hovered = false;

        // log_frame->warn("{} no rendergraph output node", get_title());
        viewport_scene_view->set_is_scene_view_hovered(false);
    }
}

auto Viewport_window::want_mouse_events() const -> bool
{
    return m_viewport_input_requested;
}

auto Viewport_window::want_keyboard_events() const -> bool
{
    return m_viewport_input_requested;
}

auto Viewport_window::want_cursor_relative_hold() const -> bool
{
    // TODO Consider m_viewport_child_window_focused ?
    if (m_request_cursor_relative_hold) {
        return true;
    }
    std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_viewport_scene_view.lock();
    if (!viewport_scene_view) {
        return false;
    }
    return viewport_scene_view->get_cursor_relative_hold();
}

}
