// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "scene/scene_view.hpp"
#include "scene/analytic_hover_provider.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_item_bits.hpp"
#include "editor_log.hpp"
#include "editor_settings_store.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "grid/grid.hpp"
#include "grid/grid_tool.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "scene/scene_play_controls.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_render_state.hpp"
#include "terrain/terrain_system.hpp"
#include "renderers/id_renderer.hpp"
#include "renderers/shader_analytics.hpp"
#if defined(ERHE_SPIRV)
#include "renderers/shader_analytics_service.hpp"
#endif
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/tools.hpp"
#include "windows/scene_view_config_window.hpp"
#include "windows/viewport_config_window.hpp"

#include "erhe_imgui/flow_toolbar.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_raytrace/ray.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_scene_renderer/overdraw_counter.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <imgui/imgui.h>

#include <glm/gtx/matrix_operation.hpp>

#include <algorithm>
#include <array>

using erhe::geometry::mesh_facet_normalf;
using erhe::geometry::to_glm_vec3;

// #include "IconsMaterialDesignIcons.h"
#define ICON_MDI_AXIS_ARROW                               "\xf3\xb0\xb5\x89" // U+F0D49
#define ICON_MDI_CAMERA                                   "\xf3\xb0\x84\x80" // U+F0100
#define ICON_MDI_DOTS_TRIANGLE                            "\xf3\xb1\x97\xbe" // U+F15FE
#define ICON_MDI_EYE                                      "\xf3\xb0\x88\x88" // U+F0208
#define ICON_MDI_PALETTE                                  "\xf3\xb0\x8f\x98" // U+F03D8
#define ICON_MDI_EYE_SETTINGS_OUTLINE                     "\xf3\xb0\xa1\xae" // U+F086E

namespace editor {

static const std::string empty_string{};

void Hover_entry::reset()
{
    *this = Hover_entry{};
}

auto Hover_entry::get_name() const -> const std::string&
{
    if (analytic_provider != nullptr) {
        return analytic_provider->get_analytic_hover_name();
    }
    std::shared_ptr<erhe::scene::Mesh> scene_mesh = scene_mesh_weak.lock();
    if (scene_mesh) {
        return scene_mesh->get_name();
    }
    std::shared_ptr<const Grid> grid = grid_weak.lock();
    if (grid) {
        return grid->get_name();
    }
    return empty_string;
}

auto Scene_view::get_serial_id() const -> uint64_t
{
    return static_cast<uint64_t>(m_serial_id.get_id());
}

Scene_view::Scene_view(
    App_context&           context,
    Editor_settings_store* editor_settings_store,
    std::string_view       settings_key,
    Viewport_config        viewport_config
)
    : m_context              {context}
    , m_editor_settings_store{editor_settings_store}
    , m_settings_key         {settings_key}
    , m_viewport_config      {viewport_config}
{
    if ((m_editor_settings_store == nullptr) || m_settings_key.empty()) {
        return;
    }

    const User_state_config& user_state = m_editor_settings_store->get_user_state();
    const auto i = std::find_if(
        user_state.scene_views.begin(),
        user_state.scene_views.end(),
        [this](const Scene_view_settings& entry) {
            return entry.name == m_settings_key;
        }
    );
    if (i != user_state.scene_views.end()) {
        m_debug_visualizations.read_config(i->debug_visualizations);
        // Per-view Visual Style overrides the make_viewport_config() default.
        // (On the first run after upgrading a pre-v2 entry that has no saved
        // viewport_config, this adopts the codegen defaults once; the choice
        // then persists per view.)
        m_viewport_config = i->viewport_config;
        // Stage the persisted scene/camera selection; it is applied by name on
        // a later frame (see tick_scene_and_camera_restore) once the scene is
        // loaded, because resolving it needs App_scenes which a constructor
        // must not touch.
        m_pending_scene_and_camera         = i->scene_and_camera;
        m_scene_and_camera_restore_pending = true;
    }
    // No saved entry for this view yet: m_debug_visualizations keeps the
    // Debug_visualizations_settings struct defaults (there is no editor-global
    // defaults slot for the per-view debug-visualization toggles), and we keep
    // the make_viewport_config() Visual Style default plus the
    // constructor-provided scene/camera (nothing pending).

    m_collect_callback_id = m_editor_settings_store->register_collect_callback(
        [this](Editor_settings_config&, User_state_config& user_state_out) {
            write_settings(user_state_out);
        }
    );

    // A view whose settings entry does not exist yet adds one via the collect
    // callback above - that is a settings change, so schedule a save.
    if (i == user_state.scene_views.end()) {
        m_editor_settings_store->touch();
    }
}

void Scene_view::write_settings(User_state_config& user_state) const
{
    auto i = std::find_if(
        user_state.scene_views.begin(),
        user_state.scene_views.end(),
        [this](const Scene_view_settings& entry) {
            return entry.name == m_settings_key;
        }
    );
    if (i == user_state.scene_views.end()) {
        Scene_view_settings new_entry{};
        new_entry.name = m_settings_key;
        user_state.scene_views.push_back(std::move(new_entry));
        i = std::prev(user_state.scene_views.end());
    }
    m_debug_visualizations.write_config(i->debug_visualizations);
    i->viewport_config = m_viewport_config;
    // Virtual: dispatches to Viewport_scene_view to add camera /
    // shader_debug / renderer_choice. Safe here because this runs long
    // after construction.
    write_scene_and_camera_settings(i->scene_and_camera);
}

void Scene_view::close_settings()
{
    if (!m_collect_callback_id.has_value()) {
        return;
    }
    write_settings(m_editor_settings_store->get_user_state());
    m_editor_settings_store->unregister_collect_callback(m_collect_callback_id.value());
    m_collect_callback_id.reset();
    for (Scene_view_settings& entry : m_editor_settings_store->get_user_state().scene_views) {
        if (entry.name == m_settings_key) {
            entry.scene_and_camera = Scene_and_camera_settings{};
        }
    }
    m_editor_settings_store->touch();
}

Scene_view::~Scene_view() noexcept
{
    if (m_collect_callback_id.has_value()) {
        m_editor_settings_store->unregister_collect_callback(m_collect_callback_id.value());
    }
}

void Scene_view::set_scene_root(const std::shared_ptr<Scene_root>& scene_root)
{
    m_scene_root = scene_root;
    update_terrain_walkability_view();
    touch_settings();
}

void Scene_view::update_terrain_walkability_view()
{
    const std::shared_ptr<Scene_root> wanted = (!m_terrain_walkability_closed && (get_shader_debug() == erhe::scene_renderer::Shader_debug::terrain_walkability))
        ? get_scene_root()
        : std::shared_ptr<Scene_root>{};
    const std::shared_ptr<Scene_root> counted = m_terrain_walkability_scene.lock();
    if (wanted == counted) {
        return;
    }
    // Set before the calls: each rebuilds chunk meshes.
    m_terrain_walkability_scene = wanted;
    if (counted) {
        counted->get_terrain_system().remove_walkability_view(m_context);
    }
    if (wanted) {
        wanted->get_terrain_system().add_walkability_view(m_context);
    }
}

void Scene_view::close_terrain_walkability_view()
{
    m_terrain_walkability_closed = true;
    update_terrain_walkability_view();
}

void Scene_view::touch_settings() const
{
    // The scene / camera / visual-style selections of a persisted view are
    // saved in editor_settings.json (see the collect callback registered in
    // the constructor); notify the store from each change site. Calls during
    // scene/camera restore just re-produce the saved state - the store's
    // compare then finds no change.
    if ((m_editor_settings_store != nullptr) && !m_settings_key.empty()) {
        m_editor_settings_store->touch();
    }
}

auto Scene_view::get_scene_root() const -> std::shared_ptr<Scene_root>
{
    return m_scene_root.lock();
}

void Scene_view::render_debug_visualizations(const Render_context& context)
{
    m_debug_visualizations.render(context);
}

auto Scene_view::get_debug_visualizations_settings() const -> const Debug_visualizations_settings&
{
    return m_debug_visualizations.get_settings();
}

void Scene_view::set_shadow_fit_override_camera(const std::weak_ptr<erhe::scene::Camera>& camera)
{
    m_shadow_fit_override_camera = camera;
    touch_settings();
}

auto Scene_view::get_shadow_fit_override_camera() const -> std::weak_ptr<erhe::scene::Camera>
{
    return m_shadow_fit_override_camera;
}

auto Scene_view::get_reverse_depth() const -> bool
{
    // Single source of truth: the device derives the effective reverse-Z
    // choice from Graphics_config::force_disable_reverse_depth and API support.
    return m_context.graphics_device->get_reverse_depth();
}

auto Scene_view::get_depth_range() const -> erhe::math::Depth_range
{
    return m_context.graphics_device->get_info().coordinate_conventions.native_depth_range;
}

auto Scene_view::get_framebuffer_origin() const -> erhe::math::Framebuffer_origin
{
    return m_context.graphics_device->get_info().coordinate_conventions.framebuffer_origin;
}

auto Scene_view::get_conventions() const -> erhe::math::Coordinate_conventions
{
    return m_context.graphics_device->get_info().coordinate_conventions;
}

void Scene_view::set_hover(const std::size_t slot, const Hover_entry& entry)
{
    std::shared_ptr<erhe::scene::Mesh> hover_scene_mesh = m_hover_entries[slot].scene_mesh_weak.lock();
    std::shared_ptr<Grid>              hover_grid       = m_hover_entries[slot].grid_weak.lock();
    std::shared_ptr<erhe::scene::Mesh> entry_scene_mesh = entry.scene_mesh_weak.lock();
    std::shared_ptr<Grid>              entry_grid       = entry.grid_weak.lock();
    const bool mesh_changed = (hover_scene_mesh != entry_scene_mesh);
    const bool grid_changed = (hover_grid       != entry_grid);
    m_hover_entries[slot]      = entry;
    m_hover_entries[slot].slot = slot;
    // The slot's Hover_entry bit is stamped here, canonically, because the
    // two producers disagree: the raytrace path fills mask with
    // Raytrace_node_mask values (which match the Hover_entry bit only for
    // content, both bit 0) and the ID-render path (deformed meshes) does not
    // fill it at all. Consumers (Paint_tool / Weight_paint_tool try_ready,
    // Headset_view) all test Hover_entry bits.
    m_hover_entries[slot].mask = uint32_t{1} << slot;
    if (mesh_changed || grid_changed) {
        m_hover_update_pending = true;
    }
}

void Scene_view::merge_hover(const std::size_t slot, const Hover_entry& candidate)
{
    // Invalid candidates never override what is already in the slot --
    // an empty Hover_entry from the path that did not hit must not erase
    // a valid hit from the path that did.
    if (!candidate.valid || !candidate.position.has_value()) {
        return;
    }

    const Hover_entry& current = m_hover_entries[slot];
    if (!current.valid || !current.position.has_value()) {
        // Slot is empty (or was just cleared): take the candidate.
        set_hover(slot, candidate);
        return;
    }

    // Both have a hit -- keep whichever is closer along the picking ray.
    // ray.direction is unit-length (set_world_from_control normalizes
    // far - near), so the dot product yields a signed metric distance.
    const std::optional<glm::vec3> ray_origin_opt    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction_opt = get_control_ray_direction_in_world();
    if (!ray_origin_opt.has_value() || !ray_direction_opt.has_value()) {
        return;
    }
    const glm::vec3 ray_origin    = ray_origin_opt.value();
    const glm::vec3 ray_direction = ray_direction_opt.value();
    const float current_t   = glm::dot(current.position.value()   - ray_origin, ray_direction);
    const float candidate_t = glm::dot(candidate.position.value() - ray_origin, ray_direction);
    if (candidate_t < current_t) {
        set_hover(slot, candidate);
    }
}

auto Scene_view::get_config() -> Viewport_config&
{
    return m_viewport_config;
}

void Scene_view::capture_render_view(const erhe::scene::Camera* camera, Render_view& out) const
{
    out.scene_root   = get_scene_root();
    out.camera_valid = (camera != nullptr);
    if (camera != nullptr) {
        out.camera.capture(*camera);
    }
    out.shadow_fit_camera_valid = false;
    const std::shared_ptr<erhe::scene::Camera> override_camera = m_shadow_fit_override_camera.lock();
    if (override_camera) {
        const erhe::scene::Node* const override_camera_node = override_camera.get();
        if (out.scene_root && (override_camera_node->get_scene() == out.scene_root->get_hosted_scene())) {
            out.shadow_fit_camera.capture(*override_camera);
            out.shadow_fit_camera_valid = true;
        }
    }
    out.viewport_config = m_viewport_config;
    out.camera_viewport = get_camera_viewport();
}

void Scene_view::snapshot_render_view(const erhe::scene::Camera* camera)
{
    const erhe::graphics::Device& device           = *m_context.graphics_device;
    const uint64_t                frame_index      = device.get_frame_index();
    const std::size_t             frames_in_flight = device.get_number_of_frames_in_flight();
    ERHE_VERIFY(frames_in_flight > 0);
    if (m_render_views.size() != frames_in_flight) {
        m_render_views.resize(frames_in_flight);
    }
    Render_view& slot = m_render_views[frame_index % frames_in_flight];
    capture_render_view(camera, slot);
    slot.frame_index = frame_index;
}

void Scene_view::publish_render_view(const Render_view& view)
{
    const erhe::graphics::Device& device           = *m_context.graphics_device;
    const uint64_t                frame_index      = device.get_frame_index();
    const std::size_t             frames_in_flight = device.get_number_of_frames_in_flight();
    ERHE_VERIFY(frames_in_flight > 0);
    if (m_render_views.size() != frames_in_flight) {
        m_render_views.resize(frames_in_flight);
    }
    Render_view& slot = m_render_views[frame_index % frames_in_flight];
    slot             = view;
    slot.frame_index = frame_index;
}

auto Scene_view::get_render_view() const -> const Render_view&
{
    ERHE_VERIFY(!m_render_views.empty());
    const uint64_t     frame_index = m_context.graphics_device->get_frame_index();
    const Render_view& slot        = m_render_views[frame_index % m_render_views.size()];
    // The calling role's frame copied this view, and no later frame has
    // reused the slot yet.
    ERHE_VERIFY(slot.frame_index == frame_index);
    return slot;
}

auto Scene_view::get_render_view() -> Render_view&
{
    ERHE_VERIFY(!m_render_views.empty());
    const uint64_t frame_index = m_context.graphics_device->get_frame_index();
    Render_view&   slot        = m_render_views[frame_index % m_render_views.size()];
    ERHE_VERIFY(slot.frame_index == frame_index);
    return slot;
}

auto Scene_view::get_render_scene_root() const -> std::shared_ptr<Scene_root>
{
    return get_render_view().scene_root;
}

auto Scene_view::get_render_camera() const -> const erhe::scene::Camera_snapshot*
{
    const Render_view& view = get_render_view();
    return view.camera_valid ? &view.camera : nullptr;
}

auto Scene_view::get_render_shadow_fit_camera() const -> const erhe::scene::Camera_snapshot*
{
    const Render_view& view = get_render_view();
    return view.shadow_fit_camera_valid ? &view.shadow_fit_camera : nullptr;
}

auto Scene_view::get_render_config() const -> const Viewport_config&
{
    return get_render_view().viewport_config;
}

auto Scene_view::get_render_camera_viewport() const -> erhe::math::Viewport
{
    return get_render_view().camera_viewport;
}

auto Scene_view::get_render_mesh_form() const -> Mesh_form
{
    return get_render_view().mesh_form;
}

auto Scene_view::get_light_projections() const -> const erhe::scene_renderer::Light_projections*
{
    auto* shadow_render_node = get_shadow_render_node();
    if (shadow_render_node == nullptr) {
        return nullptr;
    }
    return &shadow_render_node->get_light_projections(m_context.graphics_device->get_frame_index());
}

auto Scene_view::get_shadow_texture() const -> erhe::graphics::Texture*
{
    const auto* shadow_render_node = get_shadow_render_node();
    if (shadow_render_node == nullptr) {
        return nullptr;
    }
    return shadow_render_node->get_texture().get();
}

auto Scene_view::get_world_from_control() const -> std::optional<glm::mat4>
{
    return m_world_from_control;
}

auto Scene_view::get_control_ray_origin_in_world() const -> std::optional<glm::vec3>
{
    if (!m_world_from_control.has_value()) {
        return {};
    }
    return glm::vec3{m_world_from_control.value() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
}

auto Scene_view::get_control_ray_direction_in_world() const -> std::optional<glm::vec3>
{
    if (!m_world_from_control.has_value()) {
        return {};
    }
    return glm::vec3{m_world_from_control.value() * glm::vec4{0.0f, 0.0f, -1.0f, 0.0f}};
}

auto Scene_view::get_control_position_in_world_at_distance(const float distance) const -> std::optional<glm::vec3>
{
    if (!m_world_from_control.has_value()) {
        return {};
    }

    const glm::vec3 origin    = get_control_ray_origin_in_world().value();
    const glm::vec3 direction = get_control_ray_direction_in_world().value();
    return origin + distance * direction;
}

auto Scene_view::get_hover(size_t slot) const -> const Hover_entry&
{
    return m_hover_entries.at(slot);
}

auto Scene_view::get_pickable_slot_mask(const uint32_t slot_mask) const -> uint32_t
{
    if ((slot_mask & Hover_entry::content_bit) == 0) {
        return slot_mask;
    }
    if (
        (m_context.mesh_component_selection == nullptr) ||
        (m_context.mesh_component_selection->get_mode() != Mesh_component_mode::bone)
    ) {
        return slot_mask;
    }
    return (slot_mask & ~Hover_entry::content_bit) | Hover_entry::bone_bit;
}

auto Scene_view::get_nearest_hover(uint32_t slot_mask) const -> const Hover_entry*
{
    std::optional<std::size_t> nearest_slot;
    if (m_world_from_control.has_value()) {
        float nearest_distance = std::numeric_limits<float>::max();
        for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot){
            const uint32_t slot_bit = (1 << slot);
            if ((slot_mask & slot_bit) == 0) {
                continue;
            }

            const Hover_entry& entry = m_hover_entries[slot];
            if (!entry.valid || !entry.position.has_value()) {
                continue;
            }
            const float distance = glm::distance(
                get_control_ray_origin_in_world().value(),
                entry.position.value()
            );
            if (distance < nearest_distance) {
                nearest_distance = distance;
                nearest_slot = slot;
            }
        }
    }
    if (!nearest_slot.has_value()) {
        return nullptr;
    }
    return &m_hover_entries.at(nearest_slot.value());
}

auto Scene_view::is_pointer_on_hotbar() const -> bool
{
    if (m_context.OpenXR) {
        return false; // the quad is depth tested there
    }
    const Hover_entry& entry = m_hover_entries[Hover_entry::rendertarget_slot];
    const std::shared_ptr<erhe::scene::Mesh> mesh = entry.scene_mesh_weak.lock();
    constexpr uint64_t required = erhe::Item_flags::visible | Editor_item_flags::view_anchored;
    return entry.valid && mesh && ((mesh->get_flag_bits() & required) == required);
}

auto Scene_view::is_behind_ui_quad(const glm::vec3& position) const -> bool
{
    if (!m_context.OpenXR) {
        return is_pointer_on_hotbar();
    }
    const std::optional<float> quad_distance = get_ui_quad_distance();
    const std::optional<float> distance      = get_front_distance(Hover_entry{.valid = true, .position = position});
    return quad_distance.has_value() && distance.has_value() && (quad_distance.value() < distance.value());
}

auto Scene_view::get_ui_quad_distance() const -> std::optional<float>
{
    return m_context.OpenXR ? get_front_distance(m_hover_entries[Hover_entry::rendertarget_slot]) : std::nullopt;
}

auto Scene_view::get_front_distance(const Hover_entry& entry) const -> std::optional<float>
{
    const std::optional<glm::vec3> origin    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> direction = get_control_ray_direction_in_world();
    if (!entry.valid || !entry.position.has_value() || !origin.has_value() || !direction.has_value()) {
        return std::nullopt;
    }
    return entry.front_distance.has_value()
        ? entry.front_distance
        : std::optional<float>{glm::dot(entry.position.value() - origin.value(), direction.value())};
}

auto Scene_view::is_analytic_drag_held() const -> bool
{
    return std::any_of(
        m_context.analytic_hover_providers.begin(),
        m_context.analytic_hover_providers.end(),
        [this](const Analytic_hover_provider* const provider) -> bool { return provider->is_analytic_drag_held(*this); }
    );
}

auto Scene_view::get_camera_viewport() const -> erhe::math::Viewport
{
    return erhe::math::Viewport{};
}

auto Scene_view::as_viewport_scene_view() -> Viewport_scene_view*
{
    return nullptr;
}

auto Scene_view::as_viewport_scene_view() const -> const Viewport_scene_view*
{
    return nullptr;
}

void Scene_view::set_world_from_control(glm::vec3 near_position_in_world, glm::vec3 far_position_in_world)
{
    const auto camera = get_camera();
    if (!camera) {
        return;
    }
    const auto* camera_node = camera.get();
    if (camera_node == nullptr) {
        return;
    }
    const glm::mat4 camera_world_from_node = camera_node->world_from_node();
    const glm::vec3 camera_up_in_world     = glm::vec3{camera_world_from_node * glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}};
    const glm::mat4 transform = erhe::math::create_look_at(
        near_position_in_world,
        far_position_in_world,
        camera_up_in_world
    );
    set_world_from_control(transform);
}

void Scene_view::set_world_from_control(const glm::mat4& world_from_control)
{
    // The control ray is a hover input in its own right, beyond the hovered
    // mesh: Hover_mesh_message consumers may read positions along the ray
    // (not only the mesh), so a ray change re-triggers them even when the
    // hovered mesh stays the same.
    if (!m_world_from_control.has_value() || (m_world_from_control.value() != world_from_control)) {
        m_hover_update_pending = true;
    }
    m_world_from_control = world_from_control;
}

void Scene_view::reset_control_transform()
{
    reset_hover();
    m_world_from_control.reset();
}

void Scene_view::reset_hover_slots()
{
    for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot) {
        set_hover(slot, Hover_entry{});
    }
}

void Scene_view::reset_hover()
{
    reset_hover_slots();
    for (Analytic_hover_provider* provider : m_context.analytic_hover_providers) {
        provider->clear_analytic_hover(*this);
    }
}

auto Analytic_hover_provider::get_analytic_hover_slot() const -> uint32_t
{
    return Hover_entry::tool_slot;
}

void Scene_view::update_hover_with_analytic_tools()
{
    const std::optional<glm::vec3> origin_opt    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> direction_opt = get_control_ray_direction_in_world();
    const bool is_drag_held = is_analytic_drag_held();
    const bool is_covered   = is_pointer_on_hotbar() && !is_drag_held;
    if (!origin_opt.has_value() || !direction_opt.has_value() || is_covered) {
        for (Analytic_hover_provider* provider : m_context.analytic_hover_providers) {
            provider->clear_analytic_hover(*this);
        }
        return;
    }
    const std::optional<float> quad_distance = is_drag_held ? std::nullopt : get_ui_quad_distance();
    for (Analytic_hover_provider* provider : m_context.analytic_hover_providers) {
        std::optional<Hover_entry> entry = provider->pick_analytic_hover(*this, origin_opt.value(), direction_opt.value());
        if (!entry.has_value()) {
            continue;
        }
        if (quad_distance.has_value() && (quad_distance.value() < get_front_distance(entry.value()).value_or(0.0f))) {
            provider->clear_analytic_hover(*this);
            continue;
        }
        entry->analytic_provider = provider;
        const uint32_t slot = provider->get_analytic_hover_slot();
        if (provider->get_analytic_hover_merge() == Analytic_hover_merge::replace) {
            set_hover(slot, entry.value());
        } else {
            merge_hover(slot, entry.value());
        }
    }
}

void Scene_view::merge_id_hover(const Id_query_result& id_query, const std::optional<glm::vec3>& position)
{
    if (id_query.node) {
        // A raymarched SDF: a content entry naming its node, its normal from the CPU form of the function; no mesh or facet.
        Hover_entry sdf_entry{
            .valid     = true,
            .item_weak = id_query.node,
            .position  = position
        };
        Geometry_graph_mesh_system* const mesh_system = find_geometry_graph_mesh_system(*id_query.node);
        if ((mesh_system != nullptr) && sdf_entry.position.has_value()) {
            sdf_entry.normal = mesh_system->get_sdf_hit_normal(*id_query.node, sdf_entry.position.value());
        }
        merge_hover(Hover_entry::content_slot, sdf_entry);
        return;
    }

    Hover_entry entry{
        .valid                      = id_query.valid,
        .scene_mesh_weak            = id_query.mesh,
        .scene_mesh_primitive_index = id_query.index_of_gltf_primitive_in_mesh,
        .position                   = position
        // The GPU id pass yields a GEO facet id (not a triangle); entry.triangle is
        // left at its sentinel and entry.facet is set from id_query.facet_id below.
    };

    std::shared_ptr<erhe::scene::Mesh> scene_mesh = entry.scene_mesh_weak.lock();
    if (scene_mesh) {
        const erhe::scene::Node* node = scene_mesh.get();
        ERHE_VERIFY(node != nullptr);
        const erhe::scene::Mesh_primitive& mesh_primitive = scene_mesh->get_primitives()[entry.scene_mesh_primitive_index];
        const erhe::primitive::Primitive&  primitive      = *mesh_primitive.primitive.get();
        const std::shared_ptr<erhe::primitive::Primitive_shape> shape = primitive.get_shape_for_raytrace();
        if (shape) {
            // Non-blocking, see doc/erhe/primitive_shape_locking.md.
            entry.geometry = shape->get_geometry_const();
            if (entry.geometry) {
                const GEO::Mesh& geo_mesh = entry.geometry->get_mesh();
                // The id pass emits the GEO facet index per vertex, so id_query.facet_id
                // is the facet directly (same index space as geo_mesh.facets). Guard
                // against an out-of-range value (identity-only meshes write facet id 0).
                const GEO::index_t facet_count   = static_cast<GEO::index_t>(geo_mesh.facets.nb());
                const GEO::index_t hovered_facet = static_cast<GEO::index_t>(id_query.facet_id);
                entry.facet = (hovered_facet < facet_count) ? hovered_facet : GEO::NO_INDEX;
                if (entry.facet != GEO::NO_INDEX) {
                    const bool       negative_determinant   = (node->get_flag_bits() & erhe::Item_flags::negative_determinant) == erhe::Item_flags::negative_determinant;
                    const GEO::vec3f facet_normal           = mesh_facet_normalf(geo_mesh, entry.facet);
                    const glm::vec3  local_normal           = to_glm_vec3(facet_normal);
                    const glm::mat4  world_from_node        = node->world_from_node();
                    const glm::mat4  normal_world_from_node = glm::transpose(glm::adjugate(world_from_node));
                    const glm::vec3  normal_in_world        = glm::vec3{normal_world_from_node * glm::vec4{local_normal, 0.0f}};
                    const glm::vec3  unit_normal            = glm::normalize(normal_in_world);
                    entry.normal = negative_determinant ? -unit_normal : unit_normal;
                }
            }
        }
        if (!entry.normal.has_value()) {
            // No facet to read (a raytrace without Geometry, such as a terrain chunk): the normal of the mesh's raytrace hit.
            entry.normal = get_raytrace_normal(*scene_mesh);
        }
    }

    using namespace erhe::utility;

    const uint64_t flags = (id_query.mesh != nullptr) && scene_mesh ? scene_mesh->get_flag_bits() : 0;

    const bool hover_content      = id_query.mesh && test_bit_set(flags, erhe::Item_flags::content     );
    const bool hover_tool         = id_query.mesh && test_bit_set(flags, Editor_item_flags::tool        );
    const bool hover_brush        = id_query.mesh && test_bit_set(flags, Editor_item_flags::brush       );
    const bool hover_rendertarget = id_query.mesh && test_bit_set(flags, Editor_item_flags::rendertarget);
    // Bone pick proxy. Its own slot, so a bone hit never displaces the content
    // hit behind it - the bone selection path reads the bone slot and the object
    // path keeps reading content, whichever is nearer.
    const bool hover_bone         = id_query.mesh && test_bit_set(flags, Editor_item_flags::bone_proxy);

    // Merge into the slot the mesh's role flag matches. The raytrace
    // path ran first and may have populated other slots; merge_hover
    // only overrides them when the candidate is closer along the
    // picking ray. Slots where the candidate role does not match are
    // intentionally left alone so the raytrace result stands.
    if (hover_content     ) { merge_hover(Hover_entry::content_slot     , entry); }
    if (hover_tool        ) { merge_hover(Hover_entry::tool_slot        , entry); }
    if (hover_brush       ) { merge_hover(Hover_entry::brush_slot       , entry); }
    if (hover_rendertarget) { merge_hover(Hover_entry::rendertarget_slot, entry); }
    if (hover_bone        ) { merge_hover(Hover_entry::bone_slot        , entry); }
}

void Scene_view::update_grid_hover()
{
    const auto origin_opt    = get_control_ray_origin_in_world();
    const auto direction_opt = get_control_ray_direction_in_world();
    if (!origin_opt.has_value() || !direction_opt.has_value()) {
        return;
    }
    const glm::vec3 ray_origin    = origin_opt.value();
    const glm::vec3 ray_direction = direction_opt.value();

    const std::shared_ptr<Scene_root> scene_root = get_scene_root();
    const Grid_config& grid_config = scene_root ? scene_root->get_scene_settings().grid : m_context.editor_settings->grid;
    const Grid_hover_position hover_position = m_context.grid_tool->update_hover(grid_config, get_camera().get(), ray_origin, ray_direction);
    Hover_entry entry;
    entry.valid = (hover_position.grid != nullptr);
    if (entry.valid) {
        entry.position   = hover_position.position;
        entry.normal     = hover_position.frame.normal_in_world();
        entry.grid_weak  = hover_position.grid;
        entry.grid_frame = hover_position.frame;
    }

    set_hover(Hover_entry::grid_slot, entry);
}

auto Scene_view::get_raytrace_normal(const erhe::scene::Mesh& mesh) const -> std::optional<glm::vec3>
{
    const std::shared_ptr<Scene_root> scene_root = get_scene_root();
    const std::optional<glm::vec3> ray_origin    = get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = get_control_ray_direction_in_world();
    if (!scene_root || !ray_origin.has_value() || !ray_direction.has_value() || m_hover_gated_by_load) {
        return {};
    }
    erhe::raytrace::Ray ray{
        .origin    = ray_origin.value(),
        .t_near    = 0.0f,
        .direction = ray_direction.value(),
        .time      = 0.0f,
        .t_far     = 9999.0f,
        .mask      = Hover_entry::raytrace_slot_masks[Hover_entry::content_slot],
        .id        = 0,
        .flags     = 0
    };
    erhe::raytrace::Hit hit;
    scene_root->get_raytrace_scene().intersect(ray, hit);
    if (hit.instance == nullptr) {
        return {};
    }
    const erhe::scene::Raytrace_primitive* const raytrace_primitive = static_cast<const erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data());
    if ((raytrace_primitive == nullptr) || (raytrace_primitive->mesh != &mesh) || !(glm::length(hit.normal) > 0.0f)) {
        return {};
    }
    return glm::normalize(hit.normal);
}

void Scene_view::update_hover_with_raytrace(const uint32_t slot_bits)
{
    const auto& scene_root = get_scene_root();
    if (!scene_root) {
        reset_hover_slots();
        return;
    }

    // While a scene load is in flight the raytrace scene is mutated by every
    // mesh that finalizes, so the commit below would rebuild the top level
    // acceleration structure on nearly every frame and never get to reuse it.
    // Nothing under the pointer is stable enough to hover during a load
    // either: a hover entry names a mesh and a primitive index, and the load
    // swaps primitives underneath both. So clear the slots and trace nothing
    // until the scene has settled; the first hover after that commits once.
    // The MCP raycast / pick_at tools keep their own commit, which is an
    // explicit request made at a time of the caller's choosing.
    const bool load_in_flight = m_context.is_scene_load_in_flight();
    if (load_in_flight != m_hover_gated_by_load) {
        m_hover_gated_by_load = load_in_flight;
        if (load_in_flight) {
            log_controller_ray->info("hover raytrace gated (scene load in flight)");
        } else {
            log_controller_ray->info("hover raytrace resumed (scene load settled)");
        }
    }
    if (load_in_flight) {
        reset_hover_slots();
        return;
    }

    auto& rt_scene = scene_root->get_raytrace_scene();
    rt_scene.commit();

    ERHE_PROFILE_SCOPE("raytrace inner");

    const glm::vec3 ray_origin    = get_control_ray_origin_in_world   ().value();
    const glm::vec3 ray_direction = get_control_ray_direction_in_world().value();

    // Optimization: Check if there are any hits. This helps to avoid doing
    // multiple masked raycasts later in case there are no hits at all.
    // Skips deformed meshes (mask bit Raytrace_node_mask::deformed) because
    // their BVH is rest-pose only -- they are picked by the ID renderer.
    // With some slots left out, only the traced slots' instances count.
    uint32_t any_hit_mask = Raytrace_node_mask::pickable_static;
    if (slot_bits != Hover_entry::all_bits) {
        any_hit_mask = 0;
        for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot) {
            if ((slot != Hover_entry::tool_slot) && ((slot_bits & (1u << slot)) != 0)) {
                any_hit_mask |= Hover_entry::raytrace_slot_masks[slot];
            }
        }
    }
    const bool any_hit = (any_hit_mask != 0) && [&]() {
        erhe::raytrace::Ray ray{
            .origin    = ray_origin,
            .t_near    = 0.0f,
            .direction = ray_direction,
            .time      = 0.0f,
            .t_far     = 9999.0f,
            .mask      = any_hit_mask,
            .id        = 0,
            .flags     = 0
        };
        erhe::raytrace::Hit hit;
        rt_scene.intersect(ray, hit);
        if (hit.instance != nullptr) {
            return true;
        }
        return false;
    }();
    if (!any_hit) {
        reset_hover_slots();
        return;
    }

    for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot) {
        const uint32_t slot_mask = Hover_entry::raytrace_slot_masks[slot];
        Hover_entry entry {
            .slot = slot,
            .mask = slot_mask
        };
        erhe::raytrace::Ray ray{
            .origin    = ray_origin,
            .t_near    = 0.0f,
            .direction = ray_direction,
            .time      = 0.0f,
            .t_far     = 9999.0f,
            .mask      = slot_mask,
            .id        = 0,
            .flags     = 0
        };
        erhe::raytrace::Hit hit;
        // Nothing puts a mesh in the tool layer: tool_slot is filled by the
        // analytic hover source (update_hover_with_analytic_tools), which runs
        // after this and merges into the slot this clears.
        if ((slot != Hover_entry::tool_slot) && ((slot_bits & (1u << slot)) != 0)) {
            rt_scene.intersect(ray, hit);
        }
        entry.valid = (hit.instance != nullptr);
        if (entry.valid && (ray.t_far > 0.0f)) {
            void* node_instance_user_data = hit.instance->get_user_data();
            auto* raytrace_primitive      = static_cast<erhe::scene::Raytrace_primitive*>(node_instance_user_data);
            ERHE_VERIFY(raytrace_primitive != nullptr);
            entry.uv                         = hit.uv;
            entry.position                   = ray.origin + ray.t_far * ray.direction;
            // The raytrace hit normal is an untransformed triangle cross
            // product, so its length carries the triangle's area and the
            // instance scale. Hover_entry::normal is a unit direction - the
            // facet override below normalizes too - so consumers can scale it
            // by a world-space length of their own.
            entry.normal                     = (glm::length(hit.normal) > 0.0f) ? glm::normalize(hit.normal) : hit.normal;
            entry.triangle                   = std::numeric_limits<uint32_t>::max();
            SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit position: {}", Hover_entry::slot_names[slot], entry.position.value());
            SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit normal: {}", Hover_entry::slot_names[slot], hit.normal);
            std::shared_ptr scene_mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(raytrace_primitive->mesh->shared_from_this());
            ERHE_VERIFY(scene_mesh);
            entry.scene_mesh_weak            = scene_mesh;
            entry.scene_mesh_primitive_index = raytrace_primitive->primitive_index;
            auto* const node = scene_mesh.get();
            ERHE_VERIFY(node != nullptr);
            const std::vector<erhe::scene::Mesh_primitive>& scene_mesh_primitives = scene_mesh->get_primitives();
            ERHE_VERIFY(raytrace_primitive->primitive_index < scene_mesh_primitives.size());
            const erhe::scene::Mesh_primitive& scene_mesh_primitive = scene_mesh_primitives[raytrace_primitive->primitive_index];
            const erhe::primitive::Primitive&  primitive            = *scene_mesh_primitive.primitive.get();
            SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit node: {}", Hover_entry::slot_names[slot], node->get_name());
            ERHE_VERIFY(raytrace_primitive->rt_instance);
            SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: RT instance {}", Hover_entry::slot_names[slot], raytrace_primitive->rt_instance->is_enabled());
            const std::shared_ptr<erhe::primitive::Primitive_shape> shape = primitive.get_shape_for_raytrace();
            ERHE_VERIFY(shape);
            // Non-blocking: get_geometry() would build the Geometry on the
            // main thread, or wait seconds for a loader worker building this
            // same shape. A hit on a still-proxy raytrace simply has no facet
            // detail this frame. See doc/erhe/primitive_shape_locking.md.
            entry.geometry = shape->get_geometry_const();
            if (entry.geometry) {
                GEO::Mesh& geo_mesh = entry.geometry->get_mesh();
                SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit geometry: {}", Hover_entry::slot_names[slot], entry.geometry->get_name());
                SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit triangle: {}", Hover_entry::slot_names[slot], hit.triangle_id);
                const GEO::index_t facet = shape->get_mesh_facet_from_triangle(hit.geometry, hit.triangle_id);
                if (facet != GEO::NO_INDEX) {
                    ERHE_VERIFY(facet < geo_mesh.facets.nb());
                    SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit facet: {}", Hover_entry::slot_names[slot], facet);
                    entry.facet = facet;
                    const bool       negative_determinant   = (node->get_flag_bits() & erhe::Item_flags::negative_determinant) == erhe::Item_flags::negative_determinant;
                    const GEO::vec3f facet_normal           = mesh_facet_normalf(geo_mesh, facet);
                    const glm::vec3  local_normal           = to_glm_vec3(facet_normal);
                    const glm::mat4  world_from_node        = node->world_from_node();
                    const glm::mat4  normal_world_from_node = glm::transpose(glm::adjugate(world_from_node));
                    const glm::vec3  normal_in_world        = glm::vec3{normal_world_from_node * glm::vec4{local_normal, 0.0f}};
                    const glm::vec3  unit_normal_in_world   = glm::normalize(normal_in_world);
                    entry.normal = negative_determinant ? -unit_normal_in_world : unit_normal_in_world;
                    SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: Hit normal: {} ***", Hover_entry::slot_names[slot], unit_normal_in_world);
                }
            }
        } else {
            SPDLOG_LOGGER_TRACE(log_controller_ray, "{}: no hit", Hover_entry::slot_names[slot]);
        }
        // Raytrace is the primary path: it fully owns the slot it writes
        // to, overwriting whatever the previous frame left. The ID
        // renderer runs after this and merges its (possibly closer)
        // candidate via merge_hover. Headset_view also calls
        // update_hover_with_raytrace as its only picker and relies on
        // the overwrite semantic.
        set_hover(slot, entry);
    }
}

auto Scene_view::get_closest_point_on_line(const glm::vec3 P0, const glm::vec3 P1) -> std::optional<glm::vec3>
{
    ERHE_PROFILE_FUNCTION();

    const auto Q_origin_opt    = get_control_ray_origin_in_world();
    const auto Q_direction_opt = get_control_ray_direction_in_world();
    if (Q_origin_opt.has_value() && Q_direction_opt.has_value()) {
        const auto Q0 = Q_origin_opt.value();
        const auto Q1 = Q0 + Q_direction_opt.value();
        const auto closest_points_q = erhe::math::closest_points<float>(P0, P1, Q0, Q1);
        if (closest_points_q.has_value()) {
            return closest_points_q.value().P;
        }
    }
    return {};
}

auto Scene_view::get_closest_point_on_plane(const glm::vec3 N, const glm::vec3 P) -> std::optional<glm::vec3>
{
    using vec3 = glm::vec3;
    const auto Q_origin_opt    = get_control_ray_origin_in_world();
    const auto Q_direction_opt = get_control_ray_direction_in_world();
    if (!Q_origin_opt.has_value() || !Q_direction_opt.has_value()) {
        return {};
    }

    const vec3 Q0 = Q_origin_opt.value();
    const vec3 Q1 = Q0 + Q_direction_opt.value();
    const vec3 v  = normalize(Q1 - Q0);

    const auto intersection = erhe::math::intersect_plane<float>(N, P, Q0, v);
    if (!intersection.has_value()) {
        return {};
    }

    const vec3 drag_point_new_position_in_world = Q0 + intersection.value() * v;
    return drag_point_new_position_in_world;
}

void Scene_view::update_transforms()
{
    // Apply any persisted scene/camera selection now that scenes are loaded.
    // Runs before the early-out below so a view that needs its scene restored
    // is not skipped while it still has no scene_root.
    tick_scene_and_camera_restore();

    std::shared_ptr<Scene_root> scene_root = get_scene_root();
    if (!scene_root) {
        return;
    }

    erhe::scene::Scene& scene = scene_root->get_scene();
    scene.update_node_transforms();
}

void Scene_view::tick_scene_and_camera_restore()
{
    if (!m_scene_and_camera_restore_pending) {
        return;
    }
    if (resolve_pending_scene_and_camera()) {
        m_scene_and_camera_restore_pending = false;
    }
}

auto Scene_view::find_camera_in_scene(
    const Scene_root&  scene_root,
    const std::string& name
) -> std::shared_ptr<erhe::scene::Camera>
{
    if (name.empty()) {
        return {};
    }
    // Search the selectable set so that a persisted name shared by an
    // authoring camera and a copy inside a prefab instance resolves to the
    // authoring camera.
    const std::vector<std::shared_ptr<erhe::scene::Camera>> cameras = get_selectable_cameras(scene_root.get_scene());
    for (const std::shared_ptr<erhe::scene::Camera>& camera : cameras) {
        if (camera->get_name() == name) {
            return camera;
        }
    }
    return {};
}

void Scene_view::write_scene_and_camera_settings(Scene_and_camera_settings& out) const
{
    if (m_scene_and_camera_restore_pending) {
        // Not yet restored: preserve the persisted selection verbatim so the
        // baseline collect cannot clobber it before resolution completes.
        out.scene_name                      = m_pending_scene_and_camera.scene_name;
        out.shadow_fit_override_camera_name = m_pending_scene_and_camera.shadow_fit_override_camera_name;
        return;
    }
    std::shared_ptr<Scene_root> scene_root = get_scene_root();
    out.scene_name = scene_root ? scene_root->get_name() : std::string{};
    std::shared_ptr<erhe::scene::Camera> shadow_camera = m_shadow_fit_override_camera.lock();
    out.shadow_fit_override_camera_name = shadow_camera ? shadow_camera->get_name() : std::string{};
}

auto Scene_view::resolve_pending_scene_and_camera() -> bool
{
    const std::string& scene_name = m_pending_scene_and_camera.scene_name;
    std::shared_ptr<Scene_root> scene_root = get_scene_root();
    if (!scene_name.empty()) {
        std::shared_ptr<Scene_root> found;
        for (const std::shared_ptr<Scene_root>& root : m_context.app_scenes->get_scene_roots()) {
            if (root->get_name() == scene_name) {
                found = root;
                break;
            }
        }
        if (!found) {
            return false; // named scene not loaded yet; retry on a later frame
        }
        set_scene_root(found);
        scene_root = found;
    }
    const std::string& shadow_name = m_pending_scene_and_camera.shadow_fit_override_camera_name;
    if (!shadow_name.empty() && scene_root) {
        set_shadow_fit_override_camera(find_camera_in_scene(*scene_root, shadow_name));
    }
    return true;
}

auto Scene_view::icon_button(ImFont* icon_font, float font_size, const char* icon, const char* fallback_text, const char* tooltip, bool& toggle) -> bool
{
    bool pressed;
    erhe::imgui::Item_mode mode = toggle ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
    erhe::imgui::begin_button_style(mode);
    if (icon_font != nullptr) {
        ImGui::PushFont(icon_font, font_size);
        pressed = ImGui::Button(icon);
        ImGui::PopFont();
    } else {
        pressed = ImGui::Button(fallback_text);
    }
    erhe::imgui::end_button_style(mode);
    if ((tooltip != nullptr) && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", tooltip);
    }
    if (pressed) {
        toggle = !toggle;
    }
    return pressed;
}

void Scene_view::popup_button(
    ImFont*                      icon_font,
    float                        font_size,
    const char*                  icon,
    const char*                  title,
    ImGuiID                      popup_id,
    bool&                        is_open,
    const std::function<void()>& content_fn
)
{
    const erhe::imgui::Flow_item flow_item{title};
    ImGui::PushFont(icon_font, font_size);
    const bool pressed = ImGui::Button(icon);
    ImGui::PopFont();
    ImGui::SetItemTooltip("%s", title);
    if (pressed) {
        is_open = true;
        ImGui::OpenPopup(popup_id, ImGuiPopupFlags_None);
    }
    if (erhe::imgui::begin_popup_with_title_and_open(popup_id, title, &is_open, ImGuiWindowFlags_AlwaysAutoResize)) {
        // The toolbar popups (Visual Style, Scene and Camera, Debug
        // Visualization) edit per-view state persisted by this view's collect
        // callback; a widget edit inside the popup schedules the settings
        // autosave (see any_item_edited_this_frame for false-positive
        // caveats - a spurious touch is harmless).
        const bool item_edited_before_popup = erhe::imgui::any_item_edited_this_frame();
        content_fn();
        if (!item_edited_before_popup && erhe::imgui::any_item_edited_this_frame()) {
            touch_settings();
        }
        ImGui::EndPopup();
    }
}

void Scene_view::viewport_toolbar()
{
    ImGui::PushID("Viewport_scene_view::viewport_toolbar()");
    ERHE_DEFER( ImGui::PopID(); );

    ImFont* icon_font = m_context.imgui_renderer->material_design_font();
    const float font_size =
        m_context.imgui_renderer->get_imgui_settings().scale_factor *
        m_context.imgui_renderer->get_imgui_settings().material_design_font_size;

    popup_button(
        icon_font,
        font_size,
        ICON_MDI_EYE "##ViewportVisualStyle",                      // icon
        "Visual Style",                                            // title
        ImGui::GetID("ViewportVisualStylePopup"),                  // popup_id
        m_show_visual_style_popup,                                 // is_open
        [this]() { Viewport_config_window::imgui(m_context, get_config()); }  // content_fn
    );
    popup_button(
        icon_font,
        font_size,
        ICON_MDI_DOTS_TRIANGLE "##ViewportSceneAndCamera",              // icon
        "Scene and Camera",                                             // title
        ImGui::GetID("ViewportSceneAndCameraPopup"),                    // popup_id
        m_show_scene_and_camera_popup,                                  // is_open
        [this]() { Scene_view_config_window::imgui(m_context, *this); } // content_fn
    );
    popup_button(
        icon_font,
        font_size,
        ICON_MDI_EYE_SETTINGS_OUTLINE "##ViewportDebugVisualizations", // icon
        "Debug Visualization",                                         // title
        ImGui::GetID("ViewportDebugVisualizations"),                   // popup_id
        m_show_debug_visualizations_popup,                             // is_open
        [this]() { m_debug_visualizations.imgui(*this, m_context); }   // content_fn
    );

    shader_debug_toolbar_combo();

    m_context.selection_tool->viewport_toolbar();
    m_context.transform_tool->viewport_toolbar();
    if (m_context.mesh_component_selection_tool != nullptr) {
        m_context.mesh_component_selection_tool->viewport_toolbar();
    }
    //// m_context.grid_tool->viewport_toolbar(hovered);
    if (m_context.scene_play_controls != nullptr) {
        m_context.scene_play_controls->imgui(get_scene_root(), Play_controls_style::icons);
    }
}

namespace {

// The shader debug combo's entries: every Shader_debug, then the overdraw
// visualization modes (doc/plans/overdraw_visualization.md O4). Selecting an
// overdraw entry turns the view's overdraw mode on and its shader debug off;
// selecting a shader debug entry turns overdraw off.
constexpr int c_shader_debug_count = IM_ARRAYSIZE(erhe::scene_renderer::c_shader_debug_strings);
constexpr std::array<const char*, 2> c_overdraw_entry_strings{ "Overdraw: Shaded", "Overdraw: Rasterized" };
constexpr std::array<Overdraw_mode, 2> c_overdraw_entry_modes{ Overdraw_mode::shaded, Overdraw_mode::rasterized };

} // anonymous namespace

void Scene_view::queue_shader_cost(const Shader_cost_metric metric)
{
    Shader_analytics* const analytics = m_context.shader_analytics;
    if ((analytics == nullptr) || !analytics->has_metric(metric)) {
        return;
    }
    // Queued before the mode, so the cost variants resolve with this metric's weights.
    m_context.imgui_windows->queue([analytics, metric]() { analytics->select_metric(metric); });
    queue_overdraw_mode(Overdraw_mode::cost);
    set_overdraw_max_count(get_default_shader_cost_max(*analytics, metric));
}

void Scene_view::shader_debug_toolbar_combo()
{
    const erhe::imgui::Flow_item flow_item{"shader_debug"};
    const Overdraw_mode     overdraw_mode      = get_overdraw_mode();
    const bool              overdraw_supported = is_overdraw_supported();
    const Shader_analytics* analytics          = m_context.shader_analytics;
    // The cost entries follow the overdraw entries, one per metric the loaded analytics have.
    const int c_cost_first = c_shader_debug_count + static_cast<int>(c_overdraw_entry_modes.size());
    int current = static_cast<int>(get_shader_debug());
    for (std::size_t i = 0; i < c_overdraw_entry_modes.size(); ++i) {
        if (overdraw_mode == c_overdraw_entry_modes[i]) {
            current = c_shader_debug_count + static_cast<int>(i);
        }
    }
    if ((overdraw_mode == Overdraw_mode::cost) && (analytics != nullptr)) {
        current = c_cost_first + static_cast<int>(analytics->get_selected_metric());
    }
    std::string cost_preview;
    if (current >= c_cost_first) {
        cost_preview = "Shader cost: " + analytics->get_metric_title(static_cast<Shader_cost_metric>(current - c_cost_first));
    }
    const char* const preview = (current < c_shader_debug_count)
        ? erhe::scene_renderer::c_shader_debug_strings[current]
        : (current < c_cost_first)
            ? c_overdraw_entry_strings[static_cast<std::size_t>(current - c_shader_debug_count)]
            : cost_preview.c_str();

    int selected = current;
    if (ImGui::BeginCombo("##ViewportShaderDebug", preview, ImGuiComboFlags_WidthFitPreview | ImGuiComboFlags_HeightLargest)) {
        for (int i = 0; i < c_shader_debug_count; ++i) {
            if (ImGui::Selectable(erhe::scene_renderer::c_shader_debug_strings[i], i == current)) {
                selected = i;
            }
            if (i == current) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::Separator();
        for (std::size_t i = 0; i < c_overdraw_entry_strings.size(); ++i) {
            const int index = c_shader_debug_count + static_cast<int>(i);
            const ImGuiSelectableFlags flags = overdraw_supported ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled;
            if (ImGui::Selectable(c_overdraw_entry_strings[i], index == current, flags)) {
                selected = index;
            }
            ImGui::SetItemTooltip(
                "%s",
                overdraw_supported
                    ? ((c_overdraw_entry_modes[i] == Overdraw_mode::shaded)
                        ? "Counts the fragment shader invocations per pixel of the content passes (after the early depth test)"
                        : "Counts every rasterized fragment per pixel of the content passes (ignoring the depth test)")
                    : "Not available in this view (needs fragment stage buffer atomics, and a desktop viewport)"
            );
        }
        if ((analytics != nullptr) && analytics->is_loaded()) {
            ImGui::Separator();
            for (std::size_t i = 0; i < c_shader_cost_metric_count; ++i) {
                const Shader_cost_metric metric = static_cast<Shader_cost_metric>(i);
                if (!analytics->has_metric(metric)) {
                    continue;
                }
                const int  index = c_cost_first + static_cast<int>(i);
                const std::string label = "Shader cost: " + analytics->get_metric_title(metric);
                const ImGuiSelectableFlags flags = overdraw_supported ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled;
                if (ImGui::Selectable(label.c_str(), index == current, flags)) {
                    selected = index;
                }
                ImGui::SetItemTooltip("Sums per pixel the static %s of the variant of every fragment the content passes shade", get_label(metric));
            }
        } else {
            shader_cost_unavailable_entry();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Shader Debug");

    if (selected != current) {
        if (selected < c_shader_debug_count) {
            set_shader_debug(static_cast<erhe::scene_renderer::Shader_debug>(selected));
            if (overdraw_mode != Overdraw_mode::off) {
                queue_overdraw_mode(Overdraw_mode::off);
            }
        } else if (selected < c_cost_first) {
            set_shader_debug(erhe::scene_renderer::Shader_debug::none);
            queue_overdraw_mode(c_overdraw_entry_modes[static_cast<std::size_t>(selected - c_shader_debug_count)]);
        } else {
            set_shader_debug(erhe::scene_renderer::Shader_debug::none);
            queue_shader_cost(static_cast<Shader_cost_metric>(selected - c_cost_first));
        }
    }

    if (overdraw_mode == Overdraw_mode::cost) {
        // In weight units (Shader_analytics::get_weight_scale()).
        int max_count = static_cast<int>(get_overdraw_max_count());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
        if (ImGui::DragInt("##ViewportShaderCostMax", &max_count, 1.0f, 1, 1 << 24)) {
            set_overdraw_max_count(static_cast<uint32_t>(max_count));
        }
        ImGui::SetItemTooltip("Shader cost per pixel shown white (weight units)");
    } else if (overdraw_mode != Overdraw_mode::off) {
        int max_count = static_cast<int>(get_overdraw_max_count());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
        if (ImGui::DragInt("##ViewportOverdrawMaxCount", &max_count, 0.1f, 1, 255)) {
            set_overdraw_max_count(static_cast<uint32_t>(max_count));
        }
        ImGui::SetItemTooltip("Overdraw count shown white");
    } else if (erhe::scene_renderer::uses_shader_debug_range(get_shader_debug())) {
        float range = get_shader_debug_range();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
        const bool edited = ImGui::DragFloat(
            "##ViewportShaderDebugRange",
            &range,
            0.01f * range,
            erhe::scene_renderer::c_shader_debug_range_min,
            erhe::scene_renderer::c_shader_debug_range_max,
            "%.4g",
            ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoRoundToFormat
        );
        if (edited) {
            set_shader_debug_range(range);
        }
        ImGui::SetItemTooltip("Mean curvature shown at full color (1 / world length); white is flat, red convex, blue concave");
    }
}

void Scene_view::shader_cost_unavailable_entry()
{
    // doc/editor/shader_analytics.md "Enabling"
    const char* label   = "Shader cost: analytics off";
    const char* tooltip = "Shader analytics are off (editor settings shader_analytics.enabled, --no-shader-analytics, or not available on this platform)";
#if defined(ERHE_SPIRV)
    const Shader_analytics_service* const service = m_context.shader_analytics_service;
    if (service != nullptr) {
        const Shader_analytics_service::Status status = service->get_status();
        if (status.mali_core.empty() && status.powervr_core.empty()) {
            label   = "Shader cost: no offline compiler found";
            tooltip = "Add the compiler location to editor settings shader_analytics.malioc_search_paths / powervr_search_paths, or to the ERHE_MALIOC / ERHE_POWERVR environment variables, or put malioc / ProfilingCompilerCLIWrapper on PATH; the log lists what was searched";
        } else {
            label   = "Shader cost: analyzing programs";
            tooltip = "The offline compilers are analyzing the shader programs; the cost entries appear when the first results land";
        }
    }
#endif
    ImGui::Separator();
    ImGui::Selectable(label, false, ImGuiSelectableFlags_Disabled);
    ImGui::SetItemTooltip("%s", tooltip);
}

auto Scene_view::get_shader_debug() const -> erhe::scene_renderer::Shader_debug
{
    return erhe::scene_renderer::Shader_debug::none;
}

void Scene_view::set_shader_debug(const erhe::scene_renderer::Shader_debug shader_debug)
{
    static_cast<void>(shader_debug);
}

auto Scene_view::get_shader_debug_range() const -> float
{
    return erhe::scene_renderer::c_shader_debug_range_default;
}

void Scene_view::set_shader_debug_range(const float range)
{
    static_cast<void>(range);
}

auto Scene_view::get_overdraw_mode() const -> Overdraw_mode
{
    return Overdraw_mode::off;
}

auto Scene_view::is_overdraw_supported() const -> bool
{
    return false;
}

void Scene_view::queue_overdraw_mode(const Overdraw_mode mode)
{
    static_cast<void>(mode);
}

auto Scene_view::get_overdraw_statistics() const -> erhe::scene_renderer::Overdraw_statistics
{
    return erhe::scene_renderer::Overdraw_statistics{};
}

auto Scene_view::get_overdraw_max_count() const -> uint32_t
{
    return 0;
}

void Scene_view::set_overdraw_max_count(const uint32_t max_count)
{
    static_cast<void>(max_count);
}

}
