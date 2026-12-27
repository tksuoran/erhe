#include "erhe_scene_renderer/render_pipeline_batch.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"
#include "erhe_utility/thread_roles.hpp"

#include <algorithm>
#include <chrono>

namespace erhe::scene_renderer {

IRender_pipeline_requester::~IRender_pipeline_requester() noexcept = default;

Render_pipeline_batch::Render_pipeline_batch(Pipeline_build_executor executor)
    : m_executor{std::move(executor)}
{
}

void Render_pipeline_batch::add_requester(IRender_pipeline_requester& requester)
{
    m_requesters.push_back(&requester);
}

void Render_pipeline_batch::add(erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Render_pipeline_variant_arguments& arguments)
{
    if (base.find_pipeline_for(arguments) != nullptr) {
        return;
    }
    // By variant: the arguments of two render passes of one format make one variant, which two threads would race to create.
    const uint64_t variant_key = base.get_variant_key(arguments);
    const auto same = [&base, variant_key](const Request& request) -> bool {
        return (request.base == &base) && (request.variant_key == variant_key);
    };
    if (std::find_if(m_requests.begin(), m_requests.end(), same) == m_requests.end()) {
        m_requests.push_back(Request{.base = &base, .variant_key = variant_key, .arguments = arguments});
    }
}

auto Render_pipeline_batch::size() const -> std::size_t
{
    return m_requests.size();
}

auto Render_pipeline_batch::create() -> Render_pipeline_batch_result
{
    ERHE_PROFILE_FUNCTION();
    const std::size_t count = m_requests.size();
    if (count == 0) {
        return {};
    }
    tf::Executor* const executor = ((count > 1) && m_executor) ? m_executor() : nullptr;
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const auto create_one = [this](const std::size_t index) -> void {
        const Request& request = m_requests[index];
        static_cast<void>(request.base->get_pipeline_for(request.arguments));
    };
    if (executor != nullptr) {
        erhe::task::for_each_index(*executor, count, create_one);
    } else {
        for (std::size_t index = 0; index < count; ++index) {
            create_one(index);
        }
    }
    m_requests.clear();
    return Render_pipeline_batch_result{
        .count    = count,
        .ms       = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(),
        .together = (executor != nullptr)
    };
}

void Render_pipeline_batch::create_frame_pipelines()
{
    ERHE_PROFILE_FUNCTION();
    for (IRender_pipeline_requester* const requester : m_requesters) {
        requester->request_render_pipelines(*this);
    }
    m_requesters.clear();
    const Render_pipeline_batch_result result = create();
    if (result.count > 0) {
        log_draw_list->info(
            "{} render pipeline(s) of a frame created {} in {:.1f} ms",
            result.count,
            result.together ? "together" : "in turn",
            result.ms
        );
    }
}

} // namespace erhe::scene_renderer
