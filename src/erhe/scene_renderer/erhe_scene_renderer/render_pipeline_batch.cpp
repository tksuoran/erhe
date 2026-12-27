#include "erhe_scene_renderer/render_pipeline_batch.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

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

void Render_pipeline_batch::set_shader_variant_cache(Shader_variant_cache* const shader_variant_cache)
{
    m_shader_variant_cache = shader_variant_cache;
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

auto Render_pipeline_batch::get_request_pass() const -> Pipeline_request_pass
{
    return m_request_pass;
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

auto Render_pipeline_batch::build_frame_shader_variants() -> bool
{
    ERHE_PROFILE_FUNCTION();
    if ((m_shader_variant_cache == nullptr) || m_requesters.empty() || !m_executor) {
        return false;
    }
    tf::Executor* const executor = m_executor();
    if (executor == nullptr) {
        return false; // the walk below builds its misses in turn, as a collect pass would
    }
    // A collect of another thread (a scene's prewarm walk) leaves the misses to the walk below.
    // specialized_keys: an edit's new generic key costs more as a generic pipeline than as the specialized variant.
    if (!m_shader_variant_cache->try_begin_collect(Shader_variant_collect_mode::specialized_keys)) {
        return false;
    }
    // The collect pass: the requesters' walks record their misses; their hits add pipelines, which the walk below keeps.
    m_request_pass = Pipeline_request_pass::collect;
    for (IRender_pipeline_requester* const requester : m_requesters) {
        requester->request_render_pipelines(*this);
    }
    m_request_pass = Pipeline_request_pass::walk;
    const std::vector<Shader_variant_request> requests = m_shader_variant_cache->end_collect();
    const std::size_t count = requests.size();
    if (count == 0) {
        return false;
    }
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const auto build_one = [this, &requests](const std::size_t index) -> void {
        m_shader_variant_cache->build_request(requests[index]);
    };
    if (count > 1) {
        erhe::task::for_each_index(*executor, count, build_one);
    } else {
        build_one(0);
    }
    log_draw_list->info(
        "{} shader variant(s) of a frame built {} in {:.1f} ms",
        count,
        (count > 1) ? "together" : "alone",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
    );
    // Before the walk below creates the pipelines, which the background generics record.
    m_shader_variant_cache->queue_background_generics(requests);
    return true;
}

void Render_pipeline_batch::create_frame_pipelines()
{
    ERHE_PROFILE_FUNCTION();
    const bool built_variants = build_frame_shader_variants();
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
    if (built_variants) {
        m_shader_variant_cache->start_background_generics();
    }
}

} // namespace erhe::scene_renderer
