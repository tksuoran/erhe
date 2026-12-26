#include "erhe_scene_renderer/startup_builds.hpp"

#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_task/parallel_batch.hpp"

#include <utility>

namespace erhe::scene_renderer {

void add_shader_stages_build(
    erhe::task::Parallel_batch&                                batch,
    erhe::graphics::Device&                                    device,
    erhe::graphics::Shader_stages_create_info&&                create_info,
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages>& out_stages,
    std::function<void()>                                      finish
)
{
    batch.add(
        [&device, &out_stages, create_info = std::move(create_info)]() {
            out_stages = std::make_unique<erhe::graphics::Reloadable_shader_stages>(device, create_info);
        },
        [&device, &out_stages, finish = std::move(finish)]() {
            device.get_shader_monitor().add(*out_stages);
            if (finish) {
                finish();
            }
        }
    );
}

void add_compute_pipeline_build(
    erhe::task::Parallel_batch&                                batch,
    erhe::graphics::Device&                                    device,
    erhe::graphics::Shader_stages_create_info&&                create_info,
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages>& out_stages,
    std::unique_ptr<erhe::graphics::Compute_pipeline>&         out_pipeline,
    std::function<void()>                                      finish
)
{
    batch.add(
        [&device, &out_stages, &out_pipeline, create_info = std::move(create_info)]() {
            out_stages = std::make_unique<erhe::graphics::Reloadable_shader_stages>(device, create_info);
            if (!out_stages->shader_stages.is_valid()) {
                return;
            }
            out_pipeline = std::make_unique<erhe::graphics::Compute_pipeline>(
                device,
                erhe::graphics::Compute_pipeline_data{
                    .name              = out_stages->create_info.name.c_str(),
                    .shader_stages     = &out_stages->shader_stages,
                    .bind_group_layout = out_stages->create_info.bind_group_layout
                }
            );
        },
        [&device, &out_stages, finish = std::move(finish)]() {
            device.get_shader_monitor().add(*out_stages);
            if (finish) {
                finish();
            }
        }
    );
}

} // namespace erhe::scene_renderer
