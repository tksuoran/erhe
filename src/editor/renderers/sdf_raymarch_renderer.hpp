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
#include <string>
#include <unordered_map>

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Render_pipeline;
    class Shader_stages;
    class Texture;
}
namespace erhe::sdf { class Sdf_function; }

namespace editor {

// What the raymarcher needs of one function; built on the evaluation worker (doc/editor/geometry_nodes.md "Node previews").
class Sdf_raymarch_input
{
public:
    erhe::sdf::Sdf_glsl_program program;
    erhe::math::Aabb            box;            // marched region in the function's space
    float                       step_scale{1.0f}; // 1 / L, L the largest finite Lipschitz bound over the box
};

[[nodiscard]] auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function) -> std::shared_ptr<const Sdf_raymarch_input>;

enum class Sdf_raymarch_status : unsigned int
{
    pending = 0,    // not prepared yet
    ready,
    over_capacity,
    compile_failed
};

[[nodiscard]] auto get_sdf_raymarch_status_text(Sdf_raymarch_status status) -> const char*;

// Sphere-traces the sdf_map of an emitted function into a color texture
// (res/editor/shaders/sdf_raymarch.frag). Compiled programs are cached by
// source hash; prepare() compiles, render() only uploads values and draws.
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

    // Renders a thumbnail into level 0 of target (format_8_vec4_unorm) and rebuilds its mipmaps;
    // false when the program is not prepared and valid.
    [[nodiscard]] auto render(
        erhe::graphics::Command_buffer&                 command_buffer,
        const std::shared_ptr<erhe::graphics::Texture>& target,
        const Sdf_raymarch_input&                       input,
        const glm::quat&                                orientation
    ) -> bool;

private:
    class Compiled
    {
    public:
        std::unique_ptr<erhe::graphics::Shader_stages>   shader_stages;
        std::unique_ptr<erhe::graphics::Render_pipeline> pipeline;
        bool                                             valid{false};
    };

    static constexpr unsigned int parameters_binding_point{0};
    static constexpr unsigned int view_binding_point      {1};

    erhe::graphics::Device&                        m_device;
    std::string                                    m_fragment_text; // sdf_raymarch.frag, appended to the emitted source
    erhe::graphics::Shader_resource                m_parameters_block;
    erhe::graphics::Shader_resource                m_view_block;
    erhe::graphics::Bind_group_layout              m_bind_group_layout;
    erhe::graphics::Fragment_outputs               m_fragment_outputs;
    erhe::graphics::Ring_buffer_client             m_parameters_buffer;
    erhe::graphics::Ring_buffer_client             m_view_buffer;
    std::size_t                                    m_local_from_view_offset{0};
    std::size_t                                    m_box_min_offset        {0};
    std::size_t                                    m_box_max_offset        {0};
    std::unordered_map<std::uint64_t, Compiled>    m_cache;
};

}
