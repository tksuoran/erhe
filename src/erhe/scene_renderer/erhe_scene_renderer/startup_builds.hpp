#pragma once

#include <functional>
#include <memory>

namespace erhe::graphics {
    class Compute_pipeline;
    class Device;
    class Reloadable_shader_stages;
    class Shader_stages_create_info;
}
namespace erhe::task {
    class Parallel_batch;
}

namespace erhe::scene_renderer {

// Builds of a renderer's own programs in the init batch (doc/erhe/scene_renderer.md "Startup builds").
// The build makes out_stages from create_info; the finish registers them with the shader monitor, then calls finish.
void add_shader_stages_build(
    erhe::task::Parallel_batch&                                batch,
    erhe::graphics::Device&                                    device,
    erhe::graphics::Shader_stages_create_info&&                create_info,
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages>& out_stages,
    std::function<void()>                                      finish = {}
);

// As add_shader_stages_build(), and the build then makes out_pipeline on valid stages, named and laid out as they are.
void add_compute_pipeline_build(
    erhe::task::Parallel_batch&                                batch,
    erhe::graphics::Device&                                    device,
    erhe::graphics::Shader_stages_create_info&&                create_info,
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages>& out_stages,
    std::unique_ptr<erhe::graphics::Compute_pipeline>&         out_pipeline,
    std::function<void()>                                      finish = {}
);

} // namespace erhe::scene_renderer
