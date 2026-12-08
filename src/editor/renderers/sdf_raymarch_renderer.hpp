#pragma once

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/coordinate_conventions.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shadow_extra_casters.hpp"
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

namespace erhe { class Item_base; }
namespace erhe::graphics {
    class Buffer;
    class Command_buffer;
    class Device;
    class Render_command_encoder;
    class Render_pass;
    class Render_pipeline;
    class Shader_stages;
    class Texture;
}
namespace erhe::primitive { class Material; }
namespace erhe::scene { class Camera_snapshot; }
namespace erhe::scene_renderer {
    class Base_render_parameters;
    class Mesh_memory;
    class Program_interface;
    class Scene_pass_resources;
}
namespace erhe::sdf {
    class Sdf_function;
    class Sdf_scratch;
}
namespace tf { class Executor; }

namespace editor {

class App_message_bus;
class Render_context;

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
    std::shared_ptr<const erhe::sdf::Sdf_function> function; // the CPU form of program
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
    std::shared_ptr<const Sdf_raymarch_input>  input{};
    std::shared_ptr<const Sdf_raymarch_buffer> buffer{};
    // By material id; null takes the scene's default material where the mesh system applies the source.
    std::array<std::shared_ptr<erhe::primitive::Material>, sdf_raymarch_material_count> materials{};
};

// A thumbnail input: the box is the function's bounds plus a margin, [-1, 1]^3 when unbounded.
[[nodiscard]] auto make_sdf_raymarch_input(const std::shared_ptr<const erhe::sdf::Sdf_function>& function) -> std::shared_ptr<const Sdf_raymarch_input>;

// A viewport input (the sdf_raymarch node): the given box, clipped as sdf_rasterize clips it.
[[nodiscard]] auto make_sdf_raymarch_input(const std::shared_ptr<const erhe::sdf::Sdf_function>& function, const erhe::math::Aabb& box, float box_shrink) -> std::shared_ptr<const Sdf_raymarch_input>;

// The marched function, max(f, distance to the shrunk box), at a local point and its gradient as
// erhe_sdf_gradient() takes it (erhe_sdf_raymarch.glsl); the CPU twin of the passes' surface.
class Sdf_raymarch_sample
{
public:
    float     value   {0.0f};
    glm::vec3 gradient{0.0f}; // not normalized; zero where the function is flat
};
[[nodiscard]] auto sample_sdf_raymarch_input(const Sdf_raymarch_input& input, glm::vec3 local_position, erhe::sdf::Sdf_scratch& scratch) -> Sdf_raymarch_sample;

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

// One compiled form (thumbnail, or lit viewport for one shader key) of one emitted source: an
// Sdf_raymarch_renderer cache entry, never written after it is inserted and never evicted. A failed
// build is an entry too (valid false).
class Sdf_raymarch_program
{
public:
    std::unique_ptr<erhe::graphics::Shader_stages>        shader_stages;
    std::unique_ptr<erhe::graphics::Render_pipeline>      pipeline;          // the thumbnail form (render())
    std::unique_ptr<erhe::graphics::Base_render_pipeline> viewport_pipeline; // the lit viewport form: a pipeline per render pass format
    bool                                                  has_buffer{false}; // reads sdf_buffer; the source decides it
    bool                                                  valid     {false};
};

// One function the SDF raymarch pass draws in a view (Sdf_raymarch_renderer::render_viewport()), or the id pass
// (Sdf_raymarch_renderer::render_id(); the material members unset).
class Sdf_raymarch_draw
{
public:
    glm::mat4                                         world_from_local{1.0f};
    // The entry's source; shared, as the mesh system may replace it while the render phase draws.
    std::shared_ptr<const Sdf_raymarch_source>        source;
    // Forward Material_set slots by id, the default material in place of a null one.
    std::array<uint32_t, sdf_raymarch_material_count> material_slots{};
    // make_sdf_raymarch_key() of the materials over an empty environment, taken in the prepare
    // phase; the render phase adds the view's environment axes.
    erhe::scene_renderer::Shader_key                  material_key{};
    // The bound node, which the id pass names (doc/editor/geometry_nodes.md "Viewport preview").
    std::weak_ptr<erhe::Item_base>                    node;
};

// What the id pass gives render_id(): its open render pass, with the camera block, viewport and scissor bound.
class Sdf_id_pass
{
public:
    erhe::graphics::Render_command_encoder& encoder;
    const erhe::graphics::Render_pass&      render_pass;
    const erhe::scene::Camera_snapshot&     camera;
    erhe::math::Viewport                    viewport;
    bool                                    reverse_depth{true};
    erhe::math::Depth_range                 depth_range{erhe::math::Depth_range::zero_to_one};
    erhe::math::Coordinate_conventions      conventions;
};

// One function the shadow passes draw (Sdf_raymarch_renderer::render_shadow_casters()).
class Sdf_shadow_caster
{
public:
    glm::mat4                                  world_from_local{1.0f};
    std::shared_ptr<const Sdf_raymarch_source> source;
};

// The SDF shadow casters of one frame, captured in the prepare phase
// (Geometry_graph_mesh_system::collect_sdf_shadow_casters()) for the render phase.
class Sdf_shadow_caster_snapshot
{
public:
    std::vector<Sdf_shadow_caster> casters;
    std::vector<erhe::math::Aabb>  bounds; // world bounds of the casters' boxes
    std::uint64_t                  serial{0}; // Geometry_graph_mesh_system::get_sdf_shadow_serial()
};

class Sdf_raymarch_renderer;

// The editor's extra shadow casters (doc/erhe/shadows.md "Extra shadow casters"): one frame's
// snapshot, drawn with the renderer's caster forms. Render thread.
class Sdf_shadow_casters : public erhe::scene_renderer::IShadow_extra_casters
{
public:
    // Before Shadow_renderer::fit(); null renderer or snapshot: no casters.
    void set_frame(Sdf_raymarch_renderer* renderer, const Sdf_shadow_caster_snapshot* snapshot);

    // Implements IShadow_extra_casters
    [[nodiscard]] auto get_serial() const -> uint64_t override;
    void get_world_bounds(std::vector<erhe::math::Aabb>& out) const override;
    [[nodiscard]] auto draw(const erhe::scene_renderer::Shadow_extra_caster_pass& pass) -> erhe::scene_renderer::Shadow_extra_caster_result override;

private:
    Sdf_raymarch_renderer*            m_renderer{nullptr};
    const Sdf_shadow_caster_snapshot* m_snapshot{nullptr};
};

// Raymarches emitted SDF functions into node thumbnails and, lit by the scene as a variant of the standard
// shader, into the viewports, by its caster forms, into the shadow maps and, by its id form, into the id pass (doc/editor/geometry_nodes.md "Viewport preview").
class Sdf_raymarch_renderer
{
public:
    // executor builds the lit programs and pipeline variants a draw requests; pass_resources is the
    // prologue of the scene's color passes, which the viewport pass shares; app_message_bus takes
    // Sdf_raymarch_draw_failed_message.
    Sdf_raymarch_renderer(
        erhe::graphics::Device&                     device,
        erhe::scene_renderer::Mesh_memory&          mesh_memory,
        erhe::scene_renderer::Program_interface&    program_interface,
        erhe::scene_renderer::Scene_pass_resources& pass_resources,
        tf::Executor&                               executor,
        App_message_bus&                            app_message_bus
    );
    ~Sdf_raymarch_renderer() noexcept;

    Sdf_raymarch_renderer(const Sdf_raymarch_renderer&) = delete;
    void operator=       (const Sdf_raymarch_renderer&) = delete;
    Sdf_raymarch_renderer(Sdf_raymarch_renderer&&)      = delete;
    void operator=       (Sdf_raymarch_renderer&&)      = delete;

    // Any thread (the evaluation run): builds the thumbnail program of the input unless its source hash
    // is cached or the input is refused; logs form, hash, milliseconds and the thread.
    void compile_thumbnail(const Sdf_raymarch_input& input);

    // Any thread (the evaluation run): builds the lit program (or caster form) of the input for each shader
    // key the viewport and shadow passes drew the source drawn_source_hash with in their latest frame that
    // drew any SDF, unless cached or refused; false when one of those programs failed.
    [[nodiscard]] auto compile_viewport(const Sdf_raymarch_input& input, std::uint64_t drawn_source_hash) -> bool;

    // Main thread, outside the render phase: the status of the cached thumbnail program (pending when
    // there is none) and, when it is valid and reads one, gives the source its buffer, uploaded unless a
    // live one has its buffer_key.
    [[nodiscard]] auto prepare(Sdf_raymarch_source& source) -> Sdf_raymarch_status;

    // Main thread, when a run publishes the input: the refusal, else ready with the buffer given as
    // prepare() gives it.
    [[nodiscard]] auto prepare_viewport(Sdf_raymarch_source& source) -> Sdf_raymarch_status;

    // Main thread (the composition prepare): the input is not refused and holds the buffer its program reads.
    [[nodiscard]] auto is_viewport_drawable(const Sdf_raymarch_source& source) const -> bool;

    // Render phase, single-view pass: draws each function's box into the open render pass with the lit
    // program of its key (the draw's material key with environment_key's axes), inside a pass of the
    // scene pass resources begun with base. A draw whose program or pipeline variant does not exist yet
    // is skipped and requested from a task; a draw whose program or variant failed is skipped and its
    // source hash added to the failed draw sink, when one is set.
    void render_viewport(
        const erhe::scene_renderer::Base_render_parameters& base,
        const erhe::scene_renderer::Shader_key&             environment_key,
        std::span<const Sdf_raymarch_draw>                  draws
    );

    // Render phase, inside a shadow pass of Shadow_renderer::draw(): draws each caster with the caster form
    // of its program (make_sdf_raymarch_caster_key()); pending when a form is still to be built, which a
    // task then builds as render_viewport() requests its variants.
    [[nodiscard]] auto render_shadow_casters(
        const erhe::scene_renderer::Shadow_extra_caster_pass& pass,
        std::span<const Sdf_shadow_caster>                    casters
    ) -> erhe::scene_renderer::Shadow_extra_caster_result;

    // Render phase, inside the id pass after its meshes: draws draws[i] with the id form of its program
    // (make_sdf_raymarch_id_key()), writing first_id + i. A draw whose form is still to be built is
    // skipped and requested from a task, as render_shadow_casters() does.
    void render_id(const Sdf_id_pass& pass, std::span<const Sdf_raymarch_draw> draws, std::uint32_t first_id);

    // Any thread: the requested lit programs and pipeline variants not built yet.
    [[nodiscard]] auto get_pending_variant_count() const -> std::size_t;

    // Render phase: counts the draws render_viewport() skipped for a program or variant still to be built.
    [[nodiscard]] auto get_skipped_draw_count() const -> std::uint64_t;

    // Render phase: render_viewport() adds the source hash of each draw it skips for a failed program or
    // variant to sink, once per hash, until it is set to null (render_scene_image's view).
    void set_failed_draw_sink(std::vector<std::uint64_t>* sink);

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

    class Lit_key
    {
    public:
        std::uint64_t                    source_hash{0};
        erhe::scene_renderer::Shader_key shader_key{};

        [[nodiscard]] auto operator==(const Lit_key& other) const -> bool = default;
    };
    class Lit_key_hash
    {
    public:
        [[nodiscard]] auto operator()(const Lit_key& key) const noexcept -> std::size_t;
    };

    // A shader key the viewport or shadow passes drew a source with.
    class Drawn_key
    {
    public:
        std::uint64_t                    source_hash{0};
        erhe::scene_renderer::Shader_key shader_key{};

        [[nodiscard]] auto operator==(const Drawn_key& other) const -> bool = default;
    };

    // A draw's pipeline, or why it has none.
    class Resolved_draw
    {
    public:
        erhe::graphics::Render_pipeline* pipeline{nullptr};
        bool                             failed  {false}; // the program or the variant failed to build
    };

    class Variant_key
    {
    public:
        Lit_key                            program;
        erhe::graphics::Render_pass_format format;
        erhe::graphics::Front_face_flip    front_face_flip{erhe::graphics::Front_face_flip::disabled};

        [[nodiscard]] auto is_same(const Variant_key& other) const -> bool;
    };

    enum class Caster_program_state : unsigned int
    {
        ready,
        pending,
        failed
    };

    void write_parameters(std::span<std::byte> span, std::size_t byte_count, const Sdf_raymarch_input& input) const;
    // A caster form's or the id form's key: its program alone is requested, its variants made at the draw.
    [[nodiscard]] auto is_caster_key  (const erhe::scene_renderer::Shader_key& shader_key) const -> bool;
    // Under m_cache_mutex: notes the key as drawn in frame_index and looks its program up.
    [[nodiscard]] auto find_drawn_program(const Lit_key& key, std::uint64_t frame_index) -> const Sdf_raymarch_program*;
    [[nodiscard]] auto request_caster_program(const std::shared_ptr<const Sdf_raymarch_input>& input, const Lit_key& key) -> Caster_program_state;
    [[nodiscard]] auto get_refusal    (const Sdf_raymarch_input& input) const -> Sdf_raymarch_status; // ready: none
    [[nodiscard]] auto build_thumbnail(const Sdf_raymarch_input& input) -> Sdf_raymarch_program;
    [[nodiscard]] auto build_lit      (const Sdf_raymarch_input& input, const erhe::scene_renderer::Shader_key& shader_key) -> Sdf_raymarch_program;
    [[nodiscard]] auto compile_lit    (const Sdf_raymarch_input& input, const erhe::scene_renderer::Shader_key& shader_key) -> const Sdf_raymarch_program*;
    [[nodiscard]] auto find_thumbnail (const Sdf_raymarch_input& input) const -> const Sdf_raymarch_program*;
    void find_or_upload_buffer        (const Sdf_raymarch_input& input, std::shared_ptr<const Sdf_raymarch_buffer>& buffer);
    [[nodiscard]] auto find_variant   (const Sdf_raymarch_program& program, const erhe::graphics::Render_pass_format& format, erhe::graphics::Front_face_flip front_face_flip) -> erhe::graphics::Render_pipeline*;
    [[nodiscard]] auto create_variant (const Sdf_raymarch_program& program, const erhe::graphics::Render_pass_format& format, erhe::graphics::Front_face_flip front_face_flip) -> erhe::graphics::Render_pipeline*;
    [[nodiscard]] auto resolve_draw   (const std::shared_ptr<const Sdf_raymarch_input>& input, const Variant_key& key, std::uint64_t frame_index) -> Resolved_draw;
    [[nodiscard]] auto request_variant(const std::shared_ptr<const Sdf_raymarch_input>& input, const Variant_key& key) -> Resolved_draw;
    // Any thread: a build a draw requested failed; the node that publishes the source shows it.
    void report_draw_failure(std::uint64_t source_hash);
    void build_variant                (const Sdf_raymarch_input& input, const Variant_key& key);

    erhe::graphics::Device&                                 m_device;
    erhe::scene_renderer::Mesh_memory&                      m_mesh_memory;
    erhe::scene_renderer::Program_interface&                m_program_interface;
    erhe::scene_renderer::Scene_pass_resources&             m_pass_resources;
    tf::Executor&                                           m_executor;
    App_message_bus&                                        m_app_message_bus;
    std::string                                             m_fragment_text; // sdf_raymarch.frag, appended to the emitted source
    erhe::graphics::Shader_resource                         m_parameters_block;
    erhe::graphics::Shader_resource                         m_view_block;
    erhe::graphics::Shader_resource                         m_buffer_block;
    erhe::graphics::Bind_group_layout                       m_bind_group_layout;
    erhe::graphics::Bind_group_layout                       m_buffer_bind_group_layout; // + sdf_buffer
    erhe::graphics::Fragment_outputs                        m_fragment_outputs;
    erhe::graphics::Ring_buffer_client                      m_parameters_buffer;
    erhe::graphics::Ring_buffer_client                      m_view_buffer;
    erhe::graphics::Ring_buffer_client                      m_lit_parameters_buffer; // sdf_parameters of the lit form
    erhe::graphics::Ring_buffer_client                      m_lit_draw_buffer;       // sdf_draw of the lit form
    std::size_t                                             m_local_from_view_offset{0};
    std::size_t                                             m_box_min_offset        {0};
    std::size_t                                             m_box_max_offset        {0};
    std::size_t                                             m_march_offset          {0};
    // make_sdf_raymarch_caster_key() of map_2d and cube_face.
    std::array<erhe::scene_renderer::Shader_key, 2>         m_caster_keys{};
    erhe::scene_renderer::Shader_key                        m_id_key{}; // make_sdf_raymarch_id_key()
    // Filled by compiles on any thread, looked up by the render phase and the main thread, all under
    // m_cache_mutex; unordered_map nodes stay put and entries are immutable, so a pointer to one stays valid.
    mutable std::mutex                                      m_cache_mutex;
    std::unordered_map<std::uint64_t, Sdf_raymarch_program> m_thumbnail_programs; // keyed by source hash
    std::unordered_map<Lit_key, Sdf_raymarch_program, Lit_key_hash> m_lit_programs;
    // Under m_cache_mutex: the render pass formats the viewport pass met (a compile builds their unflipped
    // variants), the keys the viewport and shadow passes drew SDFs with in frame m_drawn_keys_frame
    // (their latest frame that drew any; compile_viewport() prebuilds a source's), the variants a task builds (a
    // caster form's request is its program alone, with a default format), the variants that failed (never
    // requested again), and the draws skipped for a variant still to come.
    std::vector<erhe::graphics::Render_pass_format>         m_viewport_formats;
    std::vector<Drawn_key>                                  m_drawn_keys;
    std::uint64_t                                           m_drawn_keys_frame{0};
    std::vector<Variant_key>                                m_pending_variants;
    std::vector<Variant_key>                                m_failed_variants;
    std::uint64_t                                           m_skipped_draw_count{0};
    std::vector<std::uint64_t>*                             m_failed_draw_sink{nullptr}; // render thread only
    // Keyed by buffer_key; main thread only. An entry expires with its last holder; expired ones are
    // pruned when a key is added.
    std::unordered_map<std::uint64_t, std::weak_ptr<const Sdf_raymarch_buffer>> m_buffers;
};

}
