
#pragma once

#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/multisample_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"
#include "erhe_graphics/state/scissor_state.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/state/viewport_state.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/gl/gl_shader_stages.hpp"
#include "erhe_graphics/gl/gl_vertex_input_state.hpp"
#include "erhe_profile/profile.hpp"

#include <mutex>

namespace erhe::graphics {

class Device;
class Gl_binding_state;
class Render_pipeline_state;
class Compute_pipeline_state;

static constexpr int MAX_ATTRIBUTE_COUNT { 16 }; // TODO(tksuoran@gmail.com): Get rid of this kind of constant?

class Color_blend_state_tracker
{
public:
    void reset  ();
    void execute(const Color_blend_state& state) noexcept;
    // state for every draw buffer, then the non-null attachments per buffer.
    void execute(const Color_blend_state& state, const Color_blend_attachments& attachments) noexcept;
    [[nodiscard]] auto get_cache() const -> const Color_blend_state& { return m_cache; }

private:
    Color_blend_state m_cache;
    bool              m_per_buffer{false}; // GL holds per-buffer state m_cache does not describe
};

class Depth_stencil_state_tracker
{
public:
    void reset  ();
    void execute(const Depth_stencil_state& state);
    [[nodiscard]] auto get_cache() const -> const Depth_stencil_state& { return m_cache; }

private:
    static void execute_component(
        Stencil_face_direction  face,
        const Stencil_op_state& state,
        Stencil_op_state&       cache
    );

    static void execute_shared(
        const Stencil_op_state& state,
        Depth_stencil_state&    cache
    );

private:
    Depth_stencil_state m_cache;
};

class Multisample_state_tracker
{
public:
    void reset();
    void execute(const Multisample_state& state);

private:
    Multisample_state m_cache;
};

class Rasterization_state_tracker
{
public:
    void reset  ();
    void execute(const Rasterization_state& state);
    [[nodiscard]] auto get_cache() const -> const Rasterization_state& { return m_cache; }

private:
    // The state of a fresh OpenGL context (GL_CULL_FACE disabled). Not
    // Rasterization_state{}, which defaults face_cull_enable to true: a cache
    // starting from it skips the first glEnable(GL_CULL_FACE).
    [[nodiscard]] static auto initial_gl_state() -> Rasterization_state;

    Rasterization_state m_cache{initial_gl_state()};
};

class Scissor_state_tracker
{
public:
    void reset();
    void execute(const Scissor_state& state);
    [[nodiscard]] auto get_cache() const -> const Scissor_state& { return m_cache; }

private:
    Scissor_state m_cache;
};

class Vertex_input_state_tracker
{
public:
    void reset  ();
    // resolved_gl_name is the VAO name the pipeline-bind site resolved
    // through Scoped_vertex_input_state (0 when state is nullptr - the
    // device's default state is substituted here and its own-context slot
    // is populated eagerly, so no adoption is needed for it). Adoption is
    // NOT folded in here: this runs per draw, and gl_name() is a getter,
    // never a creation point.
    void execute(const Vertex_input_state* state, unsigned int resolved_gl_name);

    void set_index_buffer (const Buffer* buffer) const;
    void set_vertex_buffer(std::uintptr_t binding, const Buffer* buffer, std::uintptr_t offset);

    void set_binding_state(Gl_binding_state* binding_state);
    void set_device       (Device* device);

private:
    std::vector<Vertex_input_attribute> m_attributes;
    std::vector<Vertex_input_binding>   m_bindings;
    const Vertex_input_state*           m_last_state    {nullptr};
    Device*                             m_device        {nullptr};
    Gl_binding_state*                   m_binding_state {nullptr};
};

class Viewport_rect_state_tracker
{
public:
    void reset();
    void execute(const Viewport_rect_state& state);
    [[nodiscard]] auto get_cache() const -> const Viewport_rect_state& { return m_cache; }

private:
    Viewport_rect_state m_cache;
};

class Viewport_depth_range_state_tracker
{
public:
    void reset();
    void execute(const Viewport_depth_range_state& state);
    [[nodiscard]] auto get_cache() const -> const Viewport_depth_range_state& { return m_cache; }

private:
    Viewport_depth_range_state m_cache;
};

class OpenGL_state_tracker
{
public:
    OpenGL_state_tracker();
    OpenGL_state_tracker(const OpenGL_state_tracker&) = delete;
    void operator=      (const OpenGL_state_tracker&) = delete;

    void reset            ();
    void execute_         (const Render_pipeline_state& pipeline, bool skip_shader_stages = false);
    void execute_         (const Compute_pipeline_state& pipeline);
    void set_binding_state(Gl_binding_state* binding_state);
    void set_device       (Device* device);
    auto dump_state       (const char* label, const Gl_binding_state& binding_state) const -> std::string;

    Shader_stages_tracker              shader_stages;
    Vertex_input_state_tracker         vertex_input;
    Device*                            m_device{nullptr};
    Input_assembly_state_tracker       input_assembly;
    Multisample_state_tracker          multisample;
    Viewport_rect_state_tracker        viewport_rect;
    Viewport_depth_range_state_tracker viewport_depth_range;
    Scissor_state_tracker              scissor;
    Rasterization_state_tracker        rasterization;
    Depth_stencil_state_tracker        depth_stencil;
    Color_blend_state_tracker          color_blend;

    // TODO Tessellation state
};

} // namespace erhe::graphics
