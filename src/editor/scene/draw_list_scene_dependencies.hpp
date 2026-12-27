#pragma once

#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/pvs_page_streamer.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace erhe::graphics {
    class Device;
}
namespace erhe::scene_renderer {
    class Cull_frame_registry;
    class Gpu_cull_classifier;
    class Mesh_memory;
    class Primitive_interface;
    class Shader_variant_cache;
}

namespace editor {

class App_context;

// What Scene_root needs to own a Draw_list_scene
// (doc/erhe/draw_list_renderer.md R1b). Scene roots constructed
// without these (nullptr) get no Draw_list_scene and their passes render
// through the Forward_renderer / Shadow_renderer fallback.
class Draw_list_scene_dependencies
{
public:
    erhe::scene_renderer::Mesh_memory*          mesh_memory         {nullptr};
    // The device the scene's ray-tracing view (Ray_trace_scene) is built for;
    // the root gets one when this is set and the device supports ray queries.
    erhe::graphics::Device*                     graphics_device     {nullptr};
    erhe::scene_renderer::Shader_variant_cache* shader_variant_cache{nullptr};
    // Layout of the per-entry primitive records
    // (Program_interface::primitive_interface, shared by every renderer).
    erhe::scene_renderer::Primitive_interface*  primitive_interface {nullptr};
    // Multiview view counts to resolve up front (R19): 0 = single view,
    // plus the XR view count when a multiview headset session is active.
    std::vector<uint32_t>                       multiview_view_counts{};
    // What the draw list's own Material_set is built from
    // (doc/erhe/draw_list_material_set.md D3). Independent of the forward set
    // the owning Scene_root carries: the two reconcile the same content
    // library separately and issue their own slots.
    erhe::scene_renderer::Material_set_create_info material_set_create_info{};
    // Editor setting exclude_unlit_primitives at creation; later edits are
    // pushed by App_scenes::set_exclude_unlit_from_shadows().
    bool                                        exclude_unlit_from_shadows{false};
    // get_shadow_tint() of the active graphics preset at creation; later
    // changes are pushed by App_scenes::set_shadow_tint().
    bool                                        shadow_tint{false};
    // The device's GPU culling classifier (doc/plans/culling.md phase 5);
    // null: the scene's draw lists classify on the CPU only.
    erhe::scene_renderer::Gpu_cull_classifier*  gpu_cull_classifier{nullptr};
    erhe::scene_renderer::Cull_frame_registry*  cull_frame_registry{nullptr};
    // Returns the executor of each PVS page read task (App_context::get_streaming_executor()).
    erhe::scene_renderer::Pvs_page_read_executor pvs_read_executor {};
    // Returns the executor a draw's missing render pipelines are created on together.
    std::function<tf::Executor*()>               pipeline_executor {};
    // Render thread: the scene's draw lists added or found color pipelines (Library_prewarm).
    std::function<void()>                        content_pipelines_callback{};

    [[nodiscard]] auto is_valid() const -> bool
    {
        return (mesh_memory != nullptr) && (shader_variant_cache != nullptr) && (primitive_interface != nullptr) && (cull_frame_registry != nullptr);
    }
};

// Collects the dependencies from the running editor. Valid only after
// Editor::fill_app_context() (mesh_memory / shader_variant_cache pointers
// set); returns an invalid (all-null) instance before that.
[[nodiscard]] auto make_draw_list_scene_dependencies(App_context& context) -> Draw_list_scene_dependencies;

// What a Scene_root's FORWARD Material_set is built from. Separate from the
// bundle above because every scene root has a forward set, including the ones
// that get no draw list at all (the previews). Returns a membership-only
// create info (no device) before Material_set_factory exists.
[[nodiscard]] auto make_scene_root_material_set_create_info(
    App_context& context,
    const char*  debug_label
) -> erhe::scene_renderer::Material_set_create_info;

} // namespace editor
