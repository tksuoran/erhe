#pragma once

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace erhe::graphics {
    class Buffer;
    class Command_buffer;
    class Device;
    class Shader_stages;
    class Texture;
}
namespace erhe::primitive { class Material; }
namespace erhe::scene_renderer { class Mesh_memory; }
namespace erhe::sdf { class Sdf_function; }
namespace tf { class Executor; }

namespace editor {

class Render_context;
class Sdf_raymarch_draw;

// The GPU copy of one buffer data list (Sdf_glsl_program::buffer_key), shared by every input with that
// list; the Buffer goes when the last holder does (doc/editor/geometry_nodes.md "Node previews").
class Sdf_raymarch_buffer
{
public:
    Sdf_raymarch_buffer(erhe::graphics::Device& device, const erhe::sdf::Sdf_glsl_program& program);
    ~Sdf_raymarch_buffer() noexcept;
    Sdf_raymarch_buffer(const Sdf_raymarch_buffer&) = delete;
    void operator=     (const Sdf_raymarch_buffer&) = delete;

    std::unique_ptr<erhe::graphics::Buffer> buffer;
    std::size_t                             byte_count{0};
    std::uint64_t                           key       {0};
};

// The material pins of sdf_raymarch; a function's id selects one (doc/editor/geometry_nodes.md "Viewport preview").
constexpr std::size_t sdf_raymarch_material_count = 8;

// What the raymarcher needs of one function; built on the evaluation worker (doc/editor/geometry_nodes.md "Node previews").
class Sdf_raymarch_input
{
public:
    erhe::sdf::Sdf_glsl_program program;
    erhe::math::Aabb            box;            // marched region in the function's space
    float                       step_scale{1.0f}; // 1 / L, L the largest finite Lipschitz bound over the box
    // The viewport pass marches max(f, distance to the box shrunk by this), as sdf_rasterize samples it.
    float                       box_shrink{0.0f};
    int                         max_steps {96}; // march step budget (doc/editor/geometry_nodes.md "Node previews")
};

// An input and the buffer prepare() / prepare_viewport() gave it (null when its program reads none);
// each holder of the input holds the buffer with it (doc/editor/geometry_nodes.md "Grid trees in the previews").
class Sdf_raymarch_source
{
public:
    std::shared_ptr<const Sdf_raymarch_input>  input;
    std::shared_ptr<const Sdf_raymarch_buffer> buffer;
    // By material id; null takes the scene's default material where the mesh system applies the source.
    std::array<std::shared_ptr<erhe::primitive::Material>, sdf_raymarch_material_count> materials;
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
    unsupported,         // the function has no GLSL form (Sdf_glsl_program::unsupported)
    over_buffer_capacity // the buffer data exceeds erhe::sdf::sdf_glsl_buffer_capacity_bytes
};

// The warning shown in place of the preview; for unsupported, the program's reason.
[[nodiscard]] auto get_sdf_raymarch_status_text(Sdf_raymarch_status status, const Sdf_raymarch_input& input) -> const char*;

// One compiled form (thumbnail or viewport) of one emitted source: an Sdf_raymarch_renderer cache entry,
// never written after it is inserted and never evicted. A failed build is an entry too (valid false).
class Sdf_raymarch_program
{
public:
    std::unique_ptr<erhe::graphics::Shader_stages>        shader_stages;
    std::unique_ptr<erhe::graphics::Render_pipeline>      pipeline;          // the thumbnail form (render())
    std::unique_ptr<erhe::graphics::Base_render_pipeline> viewport_pipeline; // the viewport form: a pipeline per render pass format
    bool                                                  has_buffer{false}; // reads sdf_buffer; the source decides it
    bool                                                  valid     {false};
};

// Raymarches emitted SDF functions into node thumbnails and the viewports (doc/editor/geometry_nodes.md "Viewport preview").
class Sdf_raymarch_renderer
{
public:
    // executor runs the viewport pipeline variants a draw requests (doc/editor/geometry_nodes.md "Viewport preview").
    Sdf_raymarch_renderer(erhe::graphics::Device& device, erhe::scene_renderer::Mesh_memory& mesh_memory, tf::Executor& executor);
    ~Sdf_raymarch_renderer() noexcept;

    Sdf_raymarch_renderer(const Sdf_raymarch_renderer&) = delete;
    void operator=       (const Sdf_raymarch_renderer&) = delete;
    Sdf_raymarch_renderer(Sdf_raymarch_renderer&&)      = delete;
    void operator=       (Sdf_raymarch_renderer&&)      = delete;

    // Any thread (the evaluation run): builds the thumbnail / viewport program of the input unless its
    // source hash is cached or the input is refused; logs form, hash, milliseconds and the thread.
    void compile_thumbnail(const Sdf_raymarch_input& input);
    void compile_viewport (const Sdf_raymarch_input& input);

    // Main thread, outside the render phase: the status of the cached thumbnail program (pending when
    // there is none) and, when it is valid and reads one, gives the source its buffer, uploaded unless a
    // live one has its buffer_key.
    [[nodiscard]] auto prepare(Sdf_raymarch_source& source) -> Sdf_raymarch_status;

    // Main thread, when a run publishes the input: as prepare(), for the viewport program.
    [[nodiscard]] auto prepare_viewport(Sdf_raymarch_source& source) -> Sdf_raymarch_status;

    // Main thread (the composition prepare): the compiled viewport program of the source's input, or null;
    // null too when the program reads a buffer the source does not hold.
    [[nodiscard]] auto find_viewport_program(const Sdf_raymarch_source& source) const -> const Sdf_raymarch_program*;

    // Render phase: draws each function's box into the view's current render pass (D11 of
    // doc/plans/geometry_graph/sdf3d.md); a single-view context only. A draw whose pipeline variant
    // does not exist yet is skipped and the variant requested from a task.
    void render_viewport(const Render_context& context, std::span<const Sdf_raymarch_draw> draws);

    // Any thread: the requested viewport pipeline variants not built yet.
    [[nodiscard]] auto get_pending_variant_count() const -> std::size_t;

    // Render phase: counts the draws render_viewport() skipped for a variant still to be built.
    [[nodiscard]] auto get_skipped_draw_count() const -> std::uint64_t;

    // Renders a thumbnail into level 0 of target (format_8_vec4_unorm) and rebuilds its mipmaps;
    // false when the program is not prepared and valid.
    [[nodiscard]] auto render(
        erhe::graphics::Command_buffer&                 command_buffer,
        const std::shared_ptr<erhe::graphics::Texture>& target,
        const Sdf_raymarch_source&                      source,
        const glm::quat&                                orientation
    ) -> bool;

private:
    static constexpr unsigned int parameters_binding_point{0};
    static constexpr unsigned int view_binding_point      {1};
    static constexpr unsigned int buffer_binding_point    {2};

    enum class Program_form : unsigned int { thumbnail = 0, viewport };

    class Variant_key
    {
    public:
        std::uint64_t                          source_hash{0};
        erhe::graphics::Render_pass_format     format;
        erhe::graphics::Front_face_flip        front_face_flip{erhe::graphics::Front_face_flip::disabled};

        [[nodiscard]] auto is_same(const Variant_key& other) const -> bool;
    };

    void write_parameters(std::span<std::byte> span, const Sdf_raymarch_input& input) const;
    [[nodiscard]] auto get_refusal   (const Sdf_raymarch_input& input) const -> Sdf_raymarch_status; // ready: none
    [[nodiscard]] auto build_thumbnail(const Sdf_raymarch_input& input) -> Sdf_raymarch_program;
    [[nodiscard]] auto build_viewport (const Sdf_raymarch_input& input) -> Sdf_raymarch_program;
    void compile                     (const Sdf_raymarch_input& input, Program_form form);
    [[nodiscard]] auto find_program  (const Sdf_raymarch_input& input, Program_form form) const -> const Sdf_raymarch_program*;
    [[nodiscard]] auto prepare_form  (Sdf_raymarch_source& source, Program_form form) -> Sdf_raymarch_status;
    void find_or_upload_buffer       (const Sdf_raymarch_input& input, std::shared_ptr<const Sdf_raymarch_buffer>& buffer);
    [[nodiscard]] auto find_variant  (const Sdf_raymarch_program& program, const erhe::graphics::Render_pass_format& format, erhe::graphics::Front_face_flip front_face_flip) -> erhe::graphics::Render_pipeline*;
    [[nodiscard]] auto create_variant(const Sdf_raymarch_program& program, const erhe::graphics::Render_pass_format& format, erhe::graphics::Front_face_flip front_face_flip) -> erhe::graphics::Render_pipeline*;
    [[nodiscard]] auto request_variant(const Sdf_raymarch_program& program, const Variant_key& key) -> erhe::graphics::Render_pipeline*;
    void build_variant               (const Sdf_raymarch_program& program, const Variant_key& key);

    erhe::graphics::Device&                                 m_device;
    erhe::scene_renderer::Mesh_memory&                      m_mesh_memory;
    tf::Executor&                                           m_executor;
    std::string                                             m_fragment_text;          // sdf_raymarch.frag, appended to the emitted source
    std::string                                             m_viewport_fragment_text; // sdf_raymarch_viewport.frag, likewise
    erhe::graphics::Shader_resource                         m_parameters_block;
    erhe::graphics::Shader_resource                         m_view_block;
    erhe::graphics::Shader_resource                         m_viewport_view_block;
    erhe::graphics::Shader_resource                         m_buffer_block;
    erhe::graphics::Bind_group_layout                       m_bind_group_layout;
    erhe::graphics::Bind_group_layout                       m_viewport_bind_group_layout;
    erhe::graphics::Bind_group_layout                       m_buffer_bind_group_layout;          // + sdf_buffer
    erhe::graphics::Bind_group_layout                       m_viewport_buffer_bind_group_layout; // + sdf_buffer
    erhe::graphics::Fragment_outputs                        m_fragment_outputs;
    erhe::graphics::Ring_buffer_client                      m_parameters_buffer;
    erhe::graphics::Ring_buffer_client                      m_view_buffer;
    erhe::graphics::Ring_buffer_client                      m_viewport_view_buffer;
    std::size_t                                             m_local_from_view_offset{0};
    std::size_t                                             m_box_min_offset        {0};
    std::size_t                                             m_box_max_offset        {0};
    std::size_t                                             m_march_offset          {0};
    std::size_t                                             m_viewport_clip_from_local_offset{0};
    std::size_t                                             m_viewport_camera_offset         {0};
    std::size_t                                             m_viewport_box_min_offset        {0};
    std::size_t                                             m_viewport_box_max_offset        {0};
    std::size_t                                             m_viewport_depth_offset          {0};
    // Keyed by source hash. Filled by compiles on any thread, looked up on the main thread, both under
    // m_cache_mutex; the render phase reaches entries only through the pointers the composition prepare
    // stored (unordered_map nodes stay put, entries are immutable).
    mutable std::mutex                                      m_cache_mutex;
    std::unordered_map<std::uint64_t, Sdf_raymarch_program> m_thumbnail_programs;
    std::unordered_map<std::uint64_t, Sdf_raymarch_program> m_viewport_programs;
    // Under m_cache_mutex: the render pass formats the viewport pass met (a compile builds their unflipped
    // variants), the variants a task builds, the variants that failed (never requested again), and the
    // draws skipped for a variant still to come.
    std::vector<erhe::graphics::Render_pass_format>         m_viewport_formats;
    std::vector<Variant_key>                                m_pending_variants;
    std::vector<Variant_key>                                m_failed_variants;
    std::uint64_t                                           m_skipped_draw_count{0};
    // Keyed by buffer_key; main thread only. An entry expires with its last holder; expired ones are
    // pruned when a key is added.
    std::unordered_map<std::uint64_t, std::weak_ptr<const Sdf_raymarch_buffer>> m_buffers;
};

}
