#include "renderers/programs.hpp"
#include "init_status_display.hpp"

#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"

#include <fmt/format.h>

#include <optional>
#include <vector>

namespace editor {

Programs::Programs(erhe::graphics::Device& graphics_device, erhe::scene_renderer::Program_interface& /*program_interface*/)
    : shader_paths{
        erhe::file::get_resource_path("res/shaders"),
        erhe::file::get_resource_path("res/editor/shaders"),
    }
    //, error                  {graphics_device, "error-not_loaded"}
    , brdf_slice             {graphics_device, "brdf_slice-not_loaded"}
    //, brush                  {graphics_device, "brush-not_loaded"}
    //, textured               {graphics_device, "textured-not_loaded"}
    , sky                    {graphics_device, "sky-not_loaded"}
    , grid                   {graphics_device, "grid-not_loaded"}
    , shadow_debug           {graphics_device, "shadow_debug-not_loaded"}
    , depth_to_color         {graphics_device, "depth_to_color-not_loaded"}
    //, id                     {graphics_device, "id-not_loaded"}
    , tool                   {graphics_device, "tool-not_loaded"}
{
}

void Programs::load_programs(
    tf::Executor&                            executor,
    erhe::graphics::Device&                  graphics_device,
    erhe::scene_renderer::Mesh_memory&       mesh_memory,
    erhe::scene_renderer::Program_interface& program_interface,
    Init_status_display&                     init_status_display
)
{
    using CI = erhe::graphics::Shader_stages_create_info;

    std::vector<erhe::graphics::Reloadable_shader_stages*> programs;
    auto add_shader = [&programs](
        erhe::graphics::Reloadable_shader_stages&   reloadable_shader_stages,
        erhe::graphics::Shader_stages_create_info&& create_info
    ) {
        reloadable_shader_stages.create_info = std::move(create_info);
        programs.push_back(&reloadable_shader_stages);
    };

    // Sky and grid are fullscreen / composition-pass shaders run inside
    // the same render pass as the rest of the scene. On the OpenXR
    // multiview path that render pass has viewMask = (1 << view_count)
    // - 1; the shaders read camera.cameras[c_view_index] in their
    // vertex stage. Compile with view_count = the session view count so
    // ERHE_MULTIVIEW is defined and c_view_index = uint(gl_ViewIndex)
    // (per-eye projection). Single-view sessions keep view_count = 1
    // and c_view_index = 0u (no behaviour change).
    add_shader(sky           , CI{ .name = "sky" , .view_count = static_cast<uint32_t>(program_interface.config.view_count) } );
    add_shader(grid          , CI{ .name = "grid", .view_count = static_cast<uint32_t>(program_interface.config.view_count) } );
    // shadow_debug reads camera.cameras[c_view_index] in its vertex stage, so it
    // is compiled with the session view_count exactly like sky/grid above.
    add_shader(shadow_debug  , CI{ .name = "shadow_debug", .view_count = static_cast<uint32_t>(program_interface.config.view_count) } );
    add_shader(brdf_slice    , CI{ .name = "brdf_slice"    } );
    add_shader(depth_to_color, CI{ .name = "depth_to_color"} );
    add_shader(tool          , CI{ .name = "tool", .vertex_format = &mesh_memory.vertex_format_not_skinned } );

    // Each program makes its prototype, compiles and links on its own task (doc/editor/prewarm.md "Startup programs").
    init_status_display.set_line(2, fmt::format("Building {} programs", programs.size()));
    init_status_display.pump();
    std::vector<std::optional<erhe::graphics::Shader_stages_prototype>> prototypes(programs.size());
    {
        ERHE_PROFILE_SCOPE("build programs");
        const auto build = [&programs, &prototypes, &program_interface](const std::size_t index) -> void {
            erhe::graphics::Shader_stages_prototype& prototype = prototypes[index].emplace(
                program_interface.make_prototype(programs[index]->create_info)
            );
            prototype.compile_shaders();
            static_cast<void>(prototype.link_program());
        };
#if defined(ERHE_GRAPHICS_API_OPENGL)
        static_cast<void>(executor); // the GL driver compiles on the thread with the current context
        for (std::size_t index = 0, end = programs.size(); index < end; ++index) {
            build(index);
        }
#else
        erhe::task::for_each_index(executor, programs.size(), build);
#endif
    }

    {
        ERHE_PROFILE_SCOPE("post link");
        for (std::size_t index = 0, end = programs.size(); index < end; ++index) {
            programs[index]->shader_stages.reload(std::move(prototypes[index].value()));
            graphics_device.get_shader_monitor().add(*programs[index]);
        }
    }

    init_status_display.set_line(2, "");
}

}
