#pragma once

#include "erhe_graphics/render_pipeline.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace tf {
    class Executor;
}

namespace erhe::scene_renderer {

class Shader_variant_cache;

// Returns the executor a batch's render pipelines are created on together; a null result creates them on the calling thread.
using Pipeline_build_executor = std::function<tf::Executor*()>;

class Render_pipeline_batch;

// A rendergraph node whose draws of a frame hand their render pipelines over before the frame draws
// (doc/erhe/draw_list_renderer.md "One pipeline batch per frame").
class IRender_pipeline_requester
{
public:
    virtual ~IRender_pipeline_requester() noexcept;

    // Render phase, after the frame's culling classification: adds what the node's draws of the frame bind.
    virtual void request_render_pipelines(Render_pipeline_batch& batch) = 0;
};

// Which pass of create_frame_pipelines() calls the requesters.
enum class Pipeline_request_pass : unsigned int {
    walk,   // adds the pipelines of the frame
    collect // records the frame's missing shader variants (Shader_variant_cache::try_begin_collect())
};

class Render_pipeline_batch_result
{
public:
    std::size_t count   {0};
    double      ms      {0.0};
    bool        together{false};
};

// Missing render pipeline variants, created in one parallel batch. Render thread only.
class Render_pipeline_batch
{
public:
    explicit Render_pipeline_batch(Pipeline_build_executor executor);

    Render_pipeline_batch(const Render_pipeline_batch&) = delete;
    void operator=       (const Render_pipeline_batch&) = delete;

    // The frame's missing shader variants of this cache build in parallel before its pipelines
    // (doc/erhe/shader_variants.md "Edit frames").
    void set_shader_variant_cache(Shader_variant_cache* shader_variant_cache);

    // Pre-execute hook of the requester's node: request_frame_pipelines() calls it this frame.
    void add_requester(IRender_pipeline_requester& requester);

    // Adds the variant when it is missing and not added yet.
    void add(erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Render_pipeline_variant_arguments& arguments);

    [[nodiscard]] auto size() const -> std::size_t;
    [[nodiscard]] auto get_request_pass() const -> Pipeline_request_pass;

    // Creates every added variant (in parallel when there are several and an executor) and empties the batch.
    auto create() -> Render_pipeline_batch_result;

    // The frame's batch: calls the requesters added this frame, creates what they added, logs a non-empty batch.
    void create_frame_pipelines();

private:
    // Returns whether it built shader variants; their keys' missing generic shaders then follow in the background.
    [[nodiscard]] auto build_frame_shader_variants() -> bool;

    class Request
    {
    public:
        erhe::graphics::Base_render_pipeline*             base       {nullptr};
        uint64_t                                          variant_key{0};
        erhe::graphics::Render_pipeline_variant_arguments arguments  {};
    };

    Pipeline_build_executor                  m_executor;
    Shader_variant_cache*                    m_shader_variant_cache{nullptr};
    std::vector<IRender_pipeline_requester*> m_requesters;
    std::vector<Request>                     m_requests;
    Pipeline_request_pass                    m_request_pass{Pipeline_request_pass::walk};
};

} // namespace erhe::scene_renderer
