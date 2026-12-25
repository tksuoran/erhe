#pragma once

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_renderer/debug_renderer_bucket.hpp"
#include "erhe_renderer/view.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/compute_pipeline_state.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"

#include <etl/vector.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stack>
#include <vector>

namespace erhe::graphics {
    class Buffer;
    class Compute_pipeline_state;
    class Render_command_encoder;
    class Render_pass;
    class Shader_stages;
}
namespace erhe::scene {
    class Camera;
    class Transform;
}

namespace erhe::renderer {

class Debug_renderer_program_interface
{
public:
    // view_count: size N of the cameras[N] array inside the view UBO.
    // 1 = single-view (default). >= 2 = stereo / OpenXR multiview.
    // Single-view callers populate cameras[0] only and set view_count
    // = 1 at runtime; multiview callers populate all N entries.
    // Mirrors Content_wide_line_renderer; see
    // doc/erhe/debug_renderer_multiview.md for the full layout.
    explicit Debug_renderer_program_interface(
        erhe::graphics::Device& graphics_device,
        int                     view_count = 1
    );

    int                                              view_count{1};

    erhe::graphics::Fragment_outputs                 fragment_outputs;

    // Compute path (wide lines): SSBO line vertices -> compute shader -> triangle vertices
    erhe::dataformat::Vertex_format                  triangle_vertex_format;
    std::unique_ptr<erhe::graphics::Shader_resource> line_vertex_struct;
    std::unique_ptr<erhe::graphics::Shader_resource> line_vertex_buffer_block;
    std::unique_ptr<erhe::graphics::Shader_resource> triangle_vertex_struct;
    std::unique_ptr<erhe::graphics::Shader_resource> triangle_vertex_buffer_block;

    // Read-only declaration of the same triangle SSBO binding for the
    // multiview vertex shader (which fetches its triangle data from
    // here instead of via the input assembler). Different .name to
    // avoid duplicate-symbol errors but mapped to the same descriptor
    // set binding so a single buffer bind serves both the writeonly
    // compute output declaration and this readonly input declaration.
    std::unique_ptr<erhe::graphics::Shader_resource> triangle_vertex_buffer_read_block;

    std::unique_ptr<erhe::graphics::Shader_stages>   compute_shader_stages;

    // line_after_compute.{vert,frag} variants, indexed by
    // [pass][draw][view mode] through get_line_stages(). The visible pass
    // outputs the coverage-scaled premultiplied color; the hidden pass
    // (ERHE_DEBUG_LINE_HIDDEN) additionally scales it by view.hidden_dim, so
    // both blend with color_blend_visible and the dim factor follows the
    // anti-aliased coverage. The core draw keeps the fully covered fragments
    // and the fringe draw (ERHE_DEBUG_LINE_FRINGE) the partial ones
    // (doc/erhe/renderer.md "Line anti-aliasing"). The multiview variants
    // (ERHE_MULTIVIEW: c_view_index resolves to gl_ViewIndex instead of 0)
    // are built only when view_count >= 2; all variants read pre-transformed
    // triangles from the triangle SSBO + per-eye viewport from the view UBO
    // and differ only in the defines and the multiview render pass's viewMask.
    //
    // No multiview compute stage: compute_before_line.comp is already
    // view-count agnostic (loops over view.view_count, indexes
    // view.cameras[v]) so a single compiled compute program serves
    // both paths; the C++ side just writes view_count = 1 vs N.
    enum class Line_pass : unsigned int { visible = 0, hidden = 1 };
    enum class Line_draw : unsigned int { core = 0, fringe = 1 };
    enum class Line_view : unsigned int { single = 0, multiview = 1, multiview_clip_by_quads = 2 };
    std::unique_ptr<erhe::graphics::Shader_stages>   line_shader_stage_variants[2][2][3];
    [[nodiscard]] auto get_line_stages(Line_pass pass, Line_draw draw, Line_view view) const -> erhe::graphics::Shader_stages*
    {
        return line_shader_stage_variants[static_cast<unsigned int>(pass)][static_cast<unsigned int>(draw)][static_cast<unsigned int>(view)].get();
    }

    // Direct path (triangles / thin lines): vertex buffer -> GL_LINES / GL_TRIANGLES
    erhe::dataformat::Vertex_format                  line_vertex_format;
    std::unique_ptr<erhe::graphics::Shader_stages>   line_shader_stages;
    // Multiview compile of line_simple (built when view_count >= 2): same
    // vertex-buffer direct path, but c_view_index resolves to gl_ViewIndex
    // so one draw inside a multiview render pass transforms per eye. Serves
    // the direct-path buckets (triangles, thin lines) in the
    // headset pass.
    std::unique_ptr<erhe::graphics::Shader_stages>   multiview_line_shader_stages;
    std::unique_ptr<erhe::graphics::Shader_stages>   multiview_clip_line_shader_stages; // for Debug_renderer_config::clip_by_quads

    // Strength of the hidden (occluded) pass: 0.1 dims it, an xray bucket
    // draws it at 1.0. The compute tier applies it in the fragment shader
    // (view.hidden_dim); the direct tier through color_blend_hidden.
    static constexpr float                           c_hidden_dim{0.1f};

    erhe::graphics::Color_blend_state                color_blend_visible;
    // Dim constant-factor blend for the hidden pass of the direct tier
    // (triangles, thin lines); buckets with Debug_renderer_config::xray use
    // color_blend_visible for that pass instead.
    erhe::graphics::Color_blend_state                color_blend_hidden;

    // View UBO. Layout:
    //   ViewCamera cameras[view_count];   // per-eye camera
    //   uint   view_count;                    // 1 single-view, N multiview
    //   uint   stride_per_view;               // triangle vertices per eye
    //   float  vp_y_sign;
    //   float  _padding0;
    std::unique_ptr<erhe::graphics::Shader_resource>   view_camera_struct;
    std::unique_ptr<erhe::graphics::Shader_resource>   view_block;
    std::unique_ptr<erhe::graphics::Bind_group_layout> bind_group_layout;

    // Graphics-pipeline layout used by both single-view and multiview
    // compute-path render. Triangle SSBO bound here read-only (vertex
    // stage indexes it via gl_VertexID + c_view_index * stride_per_view).
    // View UBO bound at binding 3 for both vertex (stride_per_view) and
    // fragment (per-eye viewport.xy) reads. This layout omits the
    // line-input SSBO at binding 0 because the vertex shader reads
    // pre-transformed triangles directly from binding 1, never touching
    // the original line vertices.
    std::unique_ptr<erhe::graphics::Bind_group_layout> graphics_bind_group_layout;

    // Offsets inside one ViewCamera entry (repeated view_count times
    // at the start of view_block).
    std::size_t                                      view_camera_clip_from_world_offset       {0};
    std::size_t                                      view_camera_viewport_offset              {0};
    std::size_t                                      view_camera_fov_offset                   {0};
    std::size_t                                      view_camera_view_position_in_world_offset{0};
    std::size_t                                      view_camera_pixel_scale_offset           {0};
    std::size_t                                      view_camera_clip_quads_offset           {0};
    std::size_t                                      view_camera_stride                       {0};

    // Offsets in view_block, after the cameras[] array.
    std::size_t                                      view_count_offset          {0};
    std::size_t                                      stride_per_view_offset     {0};
    std::size_t                                      vp_y_sign_offset           {0};
    // +1.0 forward depth, -1.0 reverse depth; used by the line shaders to push
    // a surface-aligned line toward the viewer (normal-derived bias).
    std::size_t                                      clip_depth_direction_offset{0};
    // Surface-line bias headroom in depth resolvable units (ULPs).
    std::size_t                                      line_bias_margin_offset    {0};
    // d(window)/d(ndc) factor for the depth-range convention: 1.0 for
    // zero_to_one, 2.0 for minus_one_to_one. Lets the line shaders map an
    // NDC-space bias to/from the window-depth space the ULP is measured in.
    std::size_t                                      window_to_ndc_scale_offset {0};
    // Lines in the dispatched draw. dispatch_compute() rounds the thread count
    // up to whole workgroups, so the tail invocations of the last group have no
    // line; compute_before_line.comp uses this to drop them before writing.
    std::size_t                                      line_count_offset          {0};
    // Anti-aliasing controls (Debug_renderer::set_anti_aliasing). fringe is
    // the ribbon extension in pixels beyond the geometric half width (0.5 on,
    // 0.0 off); binary_edge (0.0 on, 1.0 off) selects the fragment shader's
    // edge rule: analytic coverage, or the ribbon's rasterized edge with
    // round caps by distance.
    std::size_t                                      fringe_offset              {0};
    std::size_t                                      binary_edge_offset         {0};
    // Strength of the hidden pass for this bucket (c_hidden_dim, or 1.0 for
    // an xray bucket), applied by the ERHE_DEBUG_LINE_HIDDEN fragment variant.
    std::size_t                                      hidden_dim_offset          {0};
};

class Primitive_renderer;
class Debug_renderer_bucket;
class Debug_renderer_config;

// Wide-line edge treatment (doc/erhe/renderer.md "Line widths"). on: analytic
// coverage with a one-pixel fringe and a sub-pixel fade. off: binary edge at
// 50 % coverage.
enum class Anti_aliasing : unsigned int
{
    off,
    on
};

class Debug_renderer
{
public:
    // view_count threads through to Debug_renderer_program_interface.
    // Default 1 keeps single-view callers unchanged; pass >= 2 for
    // stereo / OpenXR multiview. See doc/erhe/debug_renderer_multiview.md.
    explicit Debug_renderer(
        erhe::graphics::Device& graphics_device,
        int                     view_count = 1
    );
    ~Debug_renderer() noexcept;

    // Surface-line depth bias headroom in depth-buffer resolvable units
    // (ULPs). The line shaders push a surface-aligned line toward the viewer
    // by margin * ulp(depth) * tilt, where ulp(depth) is the float depth
    // buffer's resolvable step at the fragment (so the bias is derived from
    // the depth precision and reverse-Z distribution, not a magic length) and
    // tilt is a clamped surface-slope factor. This margin is the only knob,
    // unitless; written to the view UBO each frame and tunable live.
    //
    // Frames in flight: the setters write the live value (main thread); the
    // first begin_frame() of a device frame copies the live values into that
    // frame's recording state, and the getters return the copy of the calling
    // role's device frame, which the buckets write to the view UBO. A change
    // takes effect from the next device frame whose recording starts after
    // it.
    void               set_line_bias_margin(float margin) { m_line_bias_margin = margin; }
    [[nodiscard]] auto get_line_bias_margin() const -> float;

    // Wide-line anti-aliasing (default on). Written to the view UBO of every
    // bucket draw; same frame copy rule as set_line_bias_margin().
    void               set_anti_aliasing(Anti_aliasing anti_aliasing) { m_anti_aliasing = anti_aliasing; }
    [[nodiscard]] auto get_anti_aliasing() const -> Anti_aliasing;

    // Public API
    auto get        (const Debug_renderer_config& config) -> Primitive_renderer;
    // Frame slots: one device frame draws several views (every viewport,
    // the headset eyes), and the lines of a view may be recorded on the
    // main thread before the render phase draws them. begin_frame() opens
    // a slot for one view set and returns its id; get() records into the
    // open slot; compute() expands every recorded draw not yet expanded;
    // render(..., frame_slot) draws one slot; release_frames() releases
    // every slot's buffers once per device frame, after the last render.
    //
    // Frames in flight: the recording state (the slots, their views, the
    // buckets' draws) is kept once per device frame in flight
    // (Device::get_number_of_frames_in_flight()) and every entry point
    // works on the frame of the role-keyed Device::get_frame_index(): the
    // main thread records into the frame it prepares while the render
    // thread expands, draws and releases the frame it renders. Slot ids
    // count from 0 within each device frame.
    //
    // Begin a slot. `views` size must equal view_count from construction;
    // single-view callers pass a 1-element span built via
    // view_from_camera(). The shared `viewport` matches the (multiview)
    // swapchain extent (same (w, h) for every eye); per-eye projection
    // differences are captured in each View's clip_from_world.
    [[nodiscard]] auto begin_frame(
        erhe::math::Viewport  viewport,
        std::span<const View> views
    ) -> std::size_t;

    // Replaces the views a slot was begun with, before compute(): the headset
    // locates its eyes after the main thread has recorded the slot.
    void set_slot_views(std::size_t frame_slot, std::span<const View> views);

    // Helper: derive a single View from a Camera, viewport, pixel scale
    // (View::pixel_scale) and depth conventions. Callers that drive
    // Debug_renderer with a Camera (no explicit per-eye View setup) use this
    // to build the 1-element span for begin_frame().
    [[nodiscard]] static auto view_from_camera(
        const erhe::scene::Camera&                camera,
        erhe::math::Viewport                      viewport,
        float                                     pixel_scale,
        const erhe::math::Coordinate_conventions& conventions = erhe::math::Coordinate_conventions{}
    ) -> View;
    void compute    (erhe::graphics::Compute_command_encoder& command_encoder);
    void render     (
        erhe::graphics::Render_command_encoder& encoder,
        const erhe::graphics::Render_pass&      render_pass,
        erhe::math::Viewport                    camera_viewport,
        bool                                    multiview,
        std::size_t                             frame_slot
    );
    void release_frames();
    // The slot the last begin_frame() of the calling role's device frame
    // opened.
    [[nodiscard]] auto get_frame_slot() const -> std::size_t;

    // View stack of the calling role's device frame; begin_frame() resets
    // it to the slot's representative view.
    void push_view(const View& view);
    void pop_view ();
    [[nodiscard]] auto get_view() const -> const View&;

    // API for Debug_renderer_bucket
    auto get_program_interface() const -> const Debug_renderer_program_interface& { return m_program_interface; }
    auto get_line_vertex_input() -> erhe::graphics::Vertex_input_state* { return &m_line_vertex_input; }
    // Empty (no attributes) vertex input state for SSBO-read triangle
    // draws. OpenGL core profile requires a non-default VAO bound for
    // the draw to fire, even when the vertex shader reads its data via
    // gl_VertexID instead of input attributes.
    auto get_empty_vertex_input() -> erhe::graphics::Vertex_input_state* { return &m_empty_vertex_input; }
    // True only when the open slot of the calling role's device frame has
    // at least two views; matches the >= 2 gate that
    // Debug_renderer_bucket::dispatch_compute uses to decide between
    // single-view and multiview pipelines. A single-view caller
    // (begin_frame with one View) appears as is_multiview_active() == false.
    [[nodiscard]] auto is_multiview_active() const -> bool;
    [[nodiscard]] auto get_multiview_views() const -> std::span<const View>;

private:
    // The recording state of one device frame in flight.
    class Frame
    {
    public:
        uint64_t          frame_index     {std::numeric_limits<uint64_t>::max()}; // device frame recorded into this entry
        std::size_t       frame_slot      {0}; // the open slot; next begin_frame() opens frame_slot + 1 until release_frames()
        std::size_t       frame_slot_count{0};
        std::stack<View>  view_stack      {};
        View              view            {};
        // Views of the open slot: one for single view, N for multiview.
        // Buckets copy them into their view spans at start_view().
        std::vector<View> multiview_views {};
        // The live settings as of the frame's first begin_frame().
        float             line_bias_margin{1024.0f};
        Anti_aliasing     anti_aliasing   {Anti_aliasing::on};
    };

    // The entry of the calling role's device frame. get_recording_frame()
    // claims the entry for that frame (verifying the frame that used it
    // before released it); get_frame() verifies the claim.
    [[nodiscard]] auto get_recording_frame() -> Frame&;
    [[nodiscard]] auto get_frame          () -> Frame&;
    [[nodiscard]] auto get_frame          () const -> const Frame&;

    erhe::graphics::Device&                         m_graphics_device;
    Debug_renderer_program_interface                m_program_interface;
    erhe::graphics::Vertex_input_state              m_line_vertex_input;  // direct (vertex-buffer) path
    erhe::graphics::Vertex_input_state              m_empty_vertex_input; // SSBO-read triangle path
    erhe::graphics::Compute_pipeline                m_lines_to_triangles_compute_pipeline;
    float                                           m_line_bias_margin{1024.0f};          // live, main thread
    Anti_aliasing                                   m_anti_aliasing{Anti_aliasing::on};   // live, main thread

    // One entry per device frame in flight, indexed by frame index % size;
    // sized at construction, never resized (the main thread and the render
    // thread each touch only their own frame's entry).
    std::vector<Frame>                              m_frames;

    // The bucket count the render role iterates: a bucket get() creates
    // while another thread renders has no draws of that thread's frame.
    [[nodiscard]] auto get_bucket_count() const -> std::size_t;

    // NOTE: Elements in m_buckets must be stable, etl::vector<> works, std::vector<> does not work.
    // m_buckets_mutex guards the vector (get() appends while the render role
    // iterates); each bucket keeps its draws per device frame in flight.
    mutable std::mutex                              m_buckets_mutex;
    etl::vector<Debug_renderer_bucket, 32>          m_buckets;
};

} // namespace erhe::renderer
