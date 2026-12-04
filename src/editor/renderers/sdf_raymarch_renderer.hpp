#pragma once

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace erhe::graphics {
    class Base_render_pipeline;
    class Command_buffer;
    class Device;
    class Render_pipeline;
    class Shader_stages;
    class Texture;
}
namespace erhe::sdf { class Sdf_function; }

namespace editor {

class Render_context;
class Sdf_raymarch_draw;

// What the raymarcher needs of one function; built on the evaluation worker (doc/editor/geometry_nodes.md "Node previews").
class Sdf_raymarch_input
{
public:
    erhe::sdf::Sdf_glsl_program program;
    erhe::math::Aabb            box;            // marched region in the function's space
    float                       step_scale{1.0f}; // 1 / L, L the largest finite Lipschitz bound over the box
    // The viewport pass marches max(f, distance to the box shrunk by this), as sdf_rasterize samples it.
    float                       box_shrink{0.0f};
};

// A thumbnail input: the box is the function's bounds plus a margin, [-1, 1]^3 when unbounded.
[[nodiscard]] auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function) -> std::shared_ptr<const Sdf_raymarch_input>;

// A viewport input (the sdf_raymarch node): the given box, clipped as sdf_rasterize clips it.
[[nodiscard]] auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function, const erhe::math::Aabb& box, float box_shrink) -> std::shared_ptr<const Sdf_raymarch_input>;

enum class Sdf_raymarch_status : unsigned int
{
    pending = 0,    // not prepared yet
    ready,
    over_capacity,
    compile_failed,
    unsupported     // the function has no GLSL form (Sdf_glsl_program::unsupported)
};

// The warning shown in place of the preview; for unsupported, the program's reason.
[[nodiscard]] auto get_sdf_raymarch_status_text(Sdf_raymarch_status status, const Sdf_raymarch_input& input) -> const char*;

// The compiled forms of one emitted source (one Sdf_raymarch_renderer cache entry).
class Sdf_raymarch_program
{
public:
    // The thumbnail (prepare(), render()).
    std::unique_ptr<erhe::graphics::Shader_stages>        shader_stages;
    std::unique_ptr<erhe::graphics::Render_pipeline>      pipeline;
    bool                                                  valid{false};
    bool                                                  thumbnail_compiled{false};
    // The viewport pass (prepare_viewport(), render_viewport()); a pipeline per render pass format.
    std::unique_ptr<erhe::graphics::Shader_stages>        viewport_shader_stages;
    std::unique_ptr<erhe::graphics::Base_render_pipeline> viewport_pipeline;
    bool                                                  viewport_valid{false};
    bool                                                  viewport_compiled{false};
};

// Sphere-traces the sdf_map of an emitted function into a color texture
// (res/editor/shaders/sdf_raymarch.frag) and into the scene viewports
// (res/editor/shaders/sdf_raymarch_viewport.{vert,frag}). Compiled programs are
// cached by source hash and never evicted; the prepare calls compile, the render
// calls only upload values and draw.
class Sdf_raymarch_renderer
{
public:
    explicit Sdf_raymarch_renderer(erhe::graphics::Device& device);
    ~Sdf_raymarch_renderer() noexcept;

    Sdf_raymarch_renderer(const Sdf_raymarch_renderer&) = delete;
    void operator=       (const Sdf_raymarch_renderer&) = delete;
    Sdf_raymarch_renderer(Sdf_raymarch_renderer&&)      = delete;
    void operator=       (Sdf_raymarch_renderer&&)      = delete;

    // Main thread, outside the render phase: compiles the program unless its hash is cached.
    [[nodiscard]] auto prepare(const Sdf_raymarch_input& input) -> Sdf_raymarch_status;

    // Main thread, when a run publishes the input: compiles its viewport program unless cached.
    [[nodiscard]] auto prepare_viewport(const Sdf_raymarch_input& input) -> Sdf_raymarch_status;

    // Main thread (the composition prepare): the compiled viewport program of input, or null.
    [[nodiscard]] auto find_viewport_program(const Sdf_raymarch_input& input) const -> const Sdf_raymarch_program*;

    // Render phase: draws each function's box into the view's current render pass (D11 of
    // doc/plans/geometry_graph/sdf3d.md); a single-view context only.
    void render_viewport(const Render_context& context, std::span<const Sdf_raymarch_draw> draws);

    // Renders a thumbnail into level 0 of target (format_8_vec4_unorm) and rebuilds its mipmaps;
    // false when the program is not prepared and valid.
    [[nodiscard]] auto render(
        erhe::graphics::Command_buffer&                 command_buffer,
        const std::shared_ptr<erhe::graphics::Texture>& target,
        const Sdf_raymarch_input&                       input,
        const glm::quat&                                orientation
    ) -> bool;

private:
    static constexpr unsigned int parameters_binding_point{0};
    static constexpr unsigned int view_binding_point      {1};

    void write_parameters(std::span<std::byte> span, const Sdf_raymarch_input& input) const;

    erhe::graphics::Device&                                 m_device;
    std::string                                             m_fragment_text;          // sdf_raymarch.frag, appended to the emitted source
    std::string                                             m_viewport_fragment_text; // sdf_raymarch_viewport.frag, likewise
    erhe::graphics::Shader_resource                         m_parameters_block;
    erhe::graphics::Shader_resource                         m_view_block;
    erhe::graphics::Shader_resource                         m_viewport_view_block;
    erhe::graphics::Bind_group_layout                       m_bind_group_layout;
    erhe::graphics::Bind_group_layout                       m_viewport_bind_group_layout;
    erhe::graphics::Fragment_outputs                        m_fragment_outputs;
    erhe::graphics::Ring_buffer_client                      m_parameters_buffer;
    erhe::graphics::Ring_buffer_client                      m_view_buffer;
    erhe::graphics::Ring_buffer_client                      m_viewport_view_buffer;
    std::size_t                                             m_local_from_view_offset{0};
    std::size_t                                             m_box_min_offset        {0};
    std::size_t                                             m_box_max_offset        {0};
    std::size_t                                             m_viewport_clip_from_local_offset{0};
    std::size_t                                             m_viewport_camera_offset         {0};
    std::size_t                                             m_viewport_box_min_offset        {0};
    std::size_t                                             m_viewport_box_max_offset        {0};
    std::size_t                                             m_viewport_depth_offset          {0};
    // Main thread writes; the render phase reaches entries only through the pointers the
    // composition prepare stored (unordered_map nodes stay put).
    std::unordered_map<std::uint64_t, Sdf_raymarch_program> m_cache;
};

}
