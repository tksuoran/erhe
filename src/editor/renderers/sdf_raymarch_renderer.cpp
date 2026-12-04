#include "renderers/sdf_raymarch_renderer.hpp"
#include "editor_log.hpp"

#include "app_context.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_view.hpp"

#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_task/task.hpp"
#include "erhe_utility/thread_roles.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <thread>

namespace editor {

namespace {

[[nodiscard]] auto get_shader_path() -> std::filesystem::path
{
    return std::filesystem::path{"res"} / std::filesystem::path{"editor"} / std::filesystem::path{"shaders"};
}

constexpr erhe::dataformat::Format c_color_format    = erhe::dataformat::Format::format_8_vec4_unorm;
constexpr float                    c_half_fov_y       = 0.3f; // radians
// Region shown for an unbounded function (D4: Material Maker shapes fit the unit cube).
constexpr float                    c_unbounded_extent = 1.0f;

} // anonymous namespace

namespace {

constexpr int c_step_cells_per_axis = 4;

[[nodiscard]] auto is_same_format(const erhe::graphics::Render_pass_format& lhs, const erhe::graphics::Render_pass_format& rhs) -> bool
{
    return
        (lhs.color_attachment_count    == rhs.color_attachment_count   ) &&
        (lhs.color_attachment_formats  == rhs.color_attachment_formats ) &&
        (lhs.depth_attachment_format   == rhs.depth_attachment_format  ) &&
        (lhs.stencil_attachment_format == rhs.stencil_attachment_format) &&
        (lhs.sample_count              == rhs.sample_count             ) &&
        (lhs.view_mask                 == rhs.view_mask                ) &&
        (lhs.fragment_density_map      == rhs.fragment_density_map     );
}

// 1 / L, L the largest finite bound of D2 over the bounding spheres of 4^3 cells of the box; 1 when none is finite.
[[nodiscard]] auto get_step_scale(const erhe::sdf::Sdf_function& function, const erhe::math::Aabb& box) -> float
{
    constexpr std::size_t cell_count = static_cast<std::size_t>(c_step_cells_per_axis * c_step_cells_per_axis * c_step_cells_per_axis);
    std::array<glm::vec3, cell_count> centers{};
    std::array<float, cell_count>     radii{};
    std::array<float, cell_count>     bounds{};
    const glm::vec3 cell_size = box.diagonal() / static_cast<float>(c_step_cells_per_axis);
    const float     radius    = 0.5f * glm::length(cell_size);
    std::size_t     index     = 0;
    for (int x = 0; x < c_step_cells_per_axis; ++x) {
        for (int y = 0; y < c_step_cells_per_axis; ++y) {
            for (int z = 0; z < c_step_cells_per_axis; ++z) {
                const glm::vec3 cell{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f};
                centers[index] = box.min + (cell * cell_size);
                radii  [index] = radius;
                ++index;
            }
        }
    }
    erhe::sdf::Sdf_scratch scratch;
    function.get_lipschitz(centers, radii, bounds, scratch);
    float lipschitz = 0.0f;
    for (const float bound : bounds) {
        if (std::isfinite(bound)) {
            lipschitz = std::max(lipschitz, bound);
        }
    }
    return (lipschitz > 0.0f) ? (1.0f / lipschitz) : 1.0f;
}

// A program with buffer entries also declares sdf_buffer and includes erhe_pnanovdb.glsl from res/shaders.
[[nodiscard]] auto get_interface_blocks(
    const bool                             has_buffer,
    const erhe::graphics::Shader_resource& parameters_block,
    const erhe::graphics::Shader_resource& view_block,
    const erhe::graphics::Shader_resource& buffer_block
) -> std::vector<const erhe::graphics::Shader_resource*>
{
    if (has_buffer) {
        return { &parameters_block, &view_block, &buffer_block };
    }
    return { &parameters_block, &view_block };
}

[[nodiscard]] auto get_include_paths(const bool has_buffer) -> std::vector<std::filesystem::path>
{
    if (has_buffer) {
        return { get_shader_path(), std::filesystem::path{"res"} / std::filesystem::path{"shaders"} };
    }
    return { get_shader_path() };
}

constexpr int c_base_max_steps = 96;
constexpr int c_cap_max_steps  = 768;

// D16 of doc/plans/geometry_graph/nanovdb_preview.md: on the plateau of a trusted band T a step is
// T * step_scale long, so crossing the box takes diagonal / (T * step_scale) steps.
[[nodiscard]] auto get_max_steps(const erhe::sdf::Sdf_function& function, const erhe::math::Aabb& box, const float step_scale) -> int
{
    const float band = function.get_clamp_distance();
    if (band >= erhe::sdf::sdf_infinity) {
        return c_base_max_steps;
    }
    const float step_length = band * step_scale;
    if (!(step_length > 0.0f)) {
        return c_cap_max_steps;
    }
    const float crossing = std::ceil(glm::length(box.diagonal()) / step_length);
    if (!std::isfinite(crossing) || (crossing >= static_cast<float>(c_cap_max_steps))) {
        return c_cap_max_steps;
    }
    return std::min(c_base_max_steps + static_cast<int>(crossing), c_cap_max_steps);
}

} // anonymous namespace

auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function) -> std::shared_ptr<const Sdf_raymarch_input>
{
    std::shared_ptr<Sdf_raymarch_input> input = std::make_shared<Sdf_raymarch_input>();
    erhe::sdf::Sdf_glsl_emitter emitter;
    input->program = emitter.emit(function);

    const erhe::math::Aabb bounds = function.get_bounds();
    erhe::math::Aabb box = erhe::sdf::is_unbounded(bounds)
        ? erhe::math::Aabb{.min = glm::vec3{-c_unbounded_extent}, .max = glm::vec3{c_unbounded_extent}}
        : bounds;
    // A small margin keeps a surface off the box faces where the march starts.
    const float margin = (0.01f * glm::length(box.diagonal())) + 1.0e-3f;
    box = erhe::sdf::bounds_grown(box, margin);
    input->box        = box;
    input->step_scale = get_step_scale(function, box);
    input->max_steps  = get_max_steps(function, box, input->step_scale);
    return input;
}

auto make_sdf_raymarch_input(const erhe::sdf::Sdf_function& function, const erhe::math::Aabb& box, const float box_shrink) -> std::shared_ptr<const Sdf_raymarch_input>
{
    std::shared_ptr<Sdf_raymarch_input> input = std::make_shared<Sdf_raymarch_input>();
    erhe::sdf::Sdf_glsl_emitter emitter;
    input->program    = emitter.emit(function);
    input->box        = box;
    input->box_shrink = box_shrink;
    // max(f, box distance) has the larger of the two bounds; the box distance has 1.
    input->step_scale = std::min(get_step_scale(function, box), 1.0f);
    input->max_steps  = get_max_steps(function, box, input->step_scale);
    return input;
}

auto get_sdf_raymarch_status_text(const Sdf_raymarch_status status, const Sdf_raymarch_input& input) -> const char*
{
    switch (status) {
        case Sdf_raymarch_status::unsupported:    return input.program.unsupported.c_str();
        case Sdf_raymarch_status::pending:        return "Preview pending";
        case Sdf_raymarch_status::ready:          return "";
        case Sdf_raymarch_status::over_capacity:  return "Too many parameters for the preview";
        case Sdf_raymarch_status::compile_failed: return "Preview shader failed to compile";
        case Sdf_raymarch_status::over_buffer_capacity: return "Grid too large for the preview";
        default:                                  return "";
    }
}

Sdf_raymarch_renderer::Sdf_raymarch_renderer(erhe::graphics::Device& device, erhe::scene_renderer::Mesh_memory& mesh_memory, tf::Executor& executor)
    : m_device     {device}
    , m_mesh_memory{mesh_memory}
    , m_executor   {executor}
    , m_parameters_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = erhe::sdf::c_sdf_glsl_parameter_block,
            .binding_point = static_cast<int>(parameters_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    }
    , m_view_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "sdf_host_view",
            .binding_point = static_cast<int>(view_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    }
    , m_viewport_view_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = "sdf_host_viewport_view",
            .binding_point = static_cast<int>(view_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::uniform_block
        }
    }
    , m_buffer_block{
        device,
        erhe::graphics::Shader_resource::Block_create_info{
            .name          = erhe::sdf::c_sdf_glsl_buffer_block,
            .binding_point = static_cast<int>(buffer_binding_point),
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , m_bind_group_layout{
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                { .binding_point = parameters_binding_point, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = view_binding_point,       .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment }
            },
            .debug_label       = "Sdf_raymarch_renderer",
            .uses_texture_heap = false
        }
    }
    , m_viewport_bind_group_layout{
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                { .binding_point = parameters_binding_point, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = view_binding_point,       .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment }
            },
            .debug_label       = "Sdf_raymarch_renderer viewport",
            .uses_texture_heap = false
        }
    }
    , m_buffer_bind_group_layout{
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                { .binding_point = parameters_binding_point, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = view_binding_point,       .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = buffer_binding_point,     .type = erhe::graphics::Binding_type::storage_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment }
            },
            .debug_label       = "Sdf_raymarch_renderer buffer",
            .uses_texture_heap = false
        }
    }
    , m_viewport_buffer_bind_group_layout{
        device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                { .binding_point = parameters_binding_point, .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = view_binding_point,       .type = erhe::graphics::Binding_type::uniform_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment },
                { .binding_point = buffer_binding_point,     .type = erhe::graphics::Binding_type::storage_buffer, .stage_flags = erhe::graphics::Shader_stage_flags::fragment }
            },
            .debug_label       = "Sdf_raymarch_renderer viewport buffer",
            .uses_texture_heap = false
        }
    }
    , m_fragment_outputs{erhe::graphics::Fragment_output{.name = "sdf_host_out_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0}}
    , m_parameters_buffer{device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer parameters", parameters_binding_point}
    , m_view_buffer      {device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer view",       view_binding_point}
    , m_viewport_view_buffer{device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer viewport view", view_binding_point}
{
    // Read once; a Shader_stage takes a path or a source, and the emitted sdf_map has to precede this text.
    const std::filesystem::path fragment_path = get_shader_path() / std::filesystem::path{"sdf_raymarch.frag"};
    const std::optional<std::string> fragment_text = erhe::file::read("Sdf_raymarch_renderer", fragment_path);
    if (fragment_text.has_value()) {
        m_fragment_text = fragment_text.value();
    } else {
        log_graph_editor->error("Sdf_raymarch_renderer: could not read {}", fragment_path.string());
    }
    const std::filesystem::path viewport_fragment_path = get_shader_path() / std::filesystem::path{"sdf_raymarch_viewport.frag"};
    const std::optional<std::string> viewport_fragment_text = erhe::file::read("Sdf_raymarch_renderer", viewport_fragment_path);
    if (viewport_fragment_text.has_value()) {
        m_viewport_fragment_text = viewport_fragment_text.value();
    } else {
        log_graph_editor->error("Sdf_raymarch_renderer: could not read {}", viewport_fragment_path.string());
    }

    m_parameters_block.add_vec4(erhe::sdf::c_sdf_glsl_parameter_member, erhe::sdf::sdf_glsl_parameter_capacity);
    m_buffer_block.add_uint(erhe::sdf::c_sdf_glsl_buffer_member, erhe::graphics::Shader_resource::unsized_array);
    // std140: mat4 at 0, three vec4 at 64, 80 and 96; 112 bytes.
    m_local_from_view_offset = m_view_block.add_mat4("local_from_view")->get_offset_in_parent();
    m_box_min_offset         = m_view_block.add_vec4("box_min_step"   )->get_offset_in_parent(); // w: step scale
    m_box_max_offset         = m_view_block.add_vec4("box_max_fov"    )->get_offset_in_parent(); // w: tan of half fov
    m_march_offset           = m_view_block.add_vec4("march"          )->get_offset_in_parent(); // x: max steps

    // std140: mat4 at 0, four vec4 at 64 - 112; 128 bytes.
    m_viewport_clip_from_local_offset = m_viewport_view_block.add_mat4("clip_from_local")->get_offset_in_parent();
    m_viewport_camera_offset          = m_viewport_view_block.add_vec4("camera_local"   )->get_offset_in_parent(); // w 1: position, w 0: direction toward the camera
    m_viewport_box_min_offset         = m_viewport_view_block.add_vec4("box_min_step"   )->get_offset_in_parent(); // w: step scale
    m_viewport_box_max_offset         = m_viewport_view_block.add_vec4("box_max_shrink" )->get_offset_in_parent(); // w: box shrink
    m_viewport_depth_offset           = m_viewport_view_block.add_vec4("depth_mode"     )->get_offset_in_parent(); // x 1: clip z in [-w, w]; y 1: reverse depth; z: max steps
}

Sdf_raymarch_renderer::~Sdf_raymarch_renderer() noexcept = default;

void Sdf_raymarch_renderer::compile_thumbnail(const Sdf_raymarch_input& input)
{
    compile(input, Program_form::thumbnail);
}

void Sdf_raymarch_renderer::compile_viewport(const Sdf_raymarch_input& input)
{
    compile(input, Program_form::viewport);
}

void Sdf_raymarch_renderer::compile(const Sdf_raymarch_input& input, const Program_form form)
{
    ERHE_PROFILE_FUNCTION();

    if (get_refusal(input) != Sdf_raymarch_status::ready) {
        return;
    }
    const std::uint64_t source_hash = input.program.source_hash;
    std::unordered_map<std::uint64_t, Sdf_raymarch_program>& programs = (form == Program_form::thumbnail) ? m_thumbnail_programs : m_viewport_programs;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        if (programs.contains(source_hash)) {
            return;
        }
    }

    // Built outside the lock; the first entry of a hash stays, a second build is destroyed (the backend defers the free).
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    Sdf_raymarch_program program = (form == Program_form::thumbnail) ? build_thumbnail(input) : build_viewport(input);
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    const bool valid = program.valid;
    bool inserted = false;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        inserted = programs.try_emplace(source_hash, std::move(program)).second;
    }
    const long long milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
    const bool on_main_thread = (std::this_thread::get_id() == erhe::utility::Thread_roles::get_main_thread());
    log_graph_editor->info(
        "Sdf_raymarch_renderer: built {} program {:016x} in {} ms on {}{}{}",
        (form == Program_form::thumbnail) ? "thumbnail" : "viewport",
        source_hash,
        milliseconds,
        on_main_thread ? "the main thread" : "a worker thread",
        valid ? "" : ", failed",
        inserted ? "" : ", discarded (built twice)"
    );
}

auto Sdf_raymarch_renderer::build_thumbnail(const Sdf_raymarch_input& input) -> Sdf_raymarch_program
{
    Sdf_raymarch_program compiled{};
    compiled.has_buffer = !input.program.buffer_entries.empty();

    const erhe::graphics::Bind_group_layout* const bind_group_layout = compiled.has_buffer ? &m_buffer_bind_group_layout : &m_bind_group_layout;
    const std::string fragment_source = input.program.source + m_fragment_text;
    erhe::graphics::Shader_stages_create_info create_info{
        .name                = "sdf_raymarch",
        .interface_blocks    = get_interface_blocks(compiled.has_buffer, m_parameters_block, m_view_block, m_buffer_block),
        .fragment_outputs    = &m_fragment_outputs,
        .no_vertex_input     = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader, get_shader_path() / std::filesystem::path{"sdf_raymarch.vert"} },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
        },
        .extra_include_paths = get_include_paths(compiled.has_buffer),
        .bind_group_layout   = bind_group_layout
    };
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_device, std::move(create_info));
    if (!prototype.is_valid()) {
        log_graph_editor->warn("Sdf_raymarch_renderer: shader failed to compile (source hash {:016x})", input.program.source_hash);
        return compiled;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));

    erhe::graphics::Render_pipeline_create_info pipeline_create_info;
    pipeline_create_info.base.debug_label                       = erhe::utility::Debug_label{"Sdf_raymarch_renderer"};
    pipeline_create_info.base.input_assembly                    = erhe::graphics::Input_assembly_state::triangle;
    pipeline_create_info.base.rasterization                     = erhe::graphics::Rasterization_state::cull_mode_none;
    pipeline_create_info.base.depth_stencil.depth_test_enable   = false;
    pipeline_create_info.base.depth_stencil.depth_write_enable  = false;
    pipeline_create_info.base.depth_stencil.stencil_test_enable = false;
    pipeline_create_info.base.bind_group_layout                 = bind_group_layout;
    pipeline_create_info.base.color_blend                       = &erhe::graphics::Color_blend_state::color_blend_disabled;
    pipeline_create_info.shader_stages                          = compiled.shader_stages.get();
    pipeline_create_info.vertex_input                           = nullptr;
    pipeline_create_info.color_attachment_count                 = 1;
    pipeline_create_info.color_attachment_formats[0]            = c_color_format;
    pipeline_create_info.sample_count                           = 1;
    compiled.pipeline = std::make_unique<erhe::graphics::Render_pipeline>(m_device, pipeline_create_info);
    compiled.valid    = compiled.pipeline->is_valid();
    if (!compiled.valid) {
        log_graph_editor->warn("Sdf_raymarch_renderer: render pipeline is not valid (source hash {:016x})", input.program.source_hash);
    }
    return compiled;
}

auto Sdf_raymarch_renderer::build_viewport(const Sdf_raymarch_input& input) -> Sdf_raymarch_program
{
    Sdf_raymarch_program compiled{};
    compiled.has_buffer = !input.program.buffer_entries.empty();

    const erhe::graphics::Bind_group_layout* const bind_group_layout = compiled.has_buffer ? &m_viewport_buffer_bind_group_layout : &m_viewport_bind_group_layout;
    const std::string fragment_source = input.program.source + m_viewport_fragment_text;
    erhe::graphics::Shader_stages_create_info create_info{
        .name                = "sdf_raymarch_viewport",
        .interface_blocks    = get_interface_blocks(compiled.has_buffer, m_parameters_block, m_viewport_view_block, m_buffer_block),
        .fragment_outputs    = &m_fragment_outputs,
        .no_vertex_input     = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader, get_shader_path() / std::filesystem::path{"sdf_raymarch_viewport.vert"} },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
        },
        .extra_include_paths = get_include_paths(compiled.has_buffer),
        .bind_group_layout   = bind_group_layout
    };
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_device, std::move(create_info));
    if (!prototype.is_valid()) {
        log_graph_editor->warn("Sdf_raymarch_renderer: viewport shader failed to compile (source hash {:016x})", input.program.source_hash);
        return compiled;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));

    // Back faces of the box, so a camera inside it still draws; the fragment writes the hit depth.
    // Depth clamp keeps back faces past the far plane, so a box larger than the view range still draws.
    const bool reverse_depth = m_device.get_reverse_depth();
    const bool y_flip        = (m_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled);
    const erhe::graphics::Rasterization_state& rasterization = m_device.get_info().use_depth_clamp
        ? erhe::graphics::Rasterization_state::cull_mode_front_ccw_depth_clamp
        : erhe::graphics::Rasterization_state::cull_mode_front_ccw;
    compiled.viewport_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
        m_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label       = erhe::utility::Debug_label{"Sdf_raymarch_renderer viewport"},
            .input_assembly    = erhe::graphics::Input_assembly_state::triangle,
            .rasterization     = rasterization.with_winding_flip_if(y_flip),
            .depth_stencil     = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            .bind_group_layout = bind_group_layout,
            .color_blend       = &erhe::graphics::Color_blend_state::color_blend_disabled
        }
    );
    compiled.valid = true;

    // The unflipped variant of every format the viewport pass met, so a known format draws at once.
    std::vector<erhe::graphics::Render_pass_format> formats;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        formats = m_viewport_formats;
    }
    for (const erhe::graphics::Render_pass_format& format : formats) {
        if (create_variant(compiled, format, erhe::graphics::Front_face_flip::disabled) == nullptr) {
            log_graph_editor->warn("Sdf_raymarch_renderer: viewport pipeline variant is not valid (source hash {:016x})", input.program.source_hash);
        }
    }
    return compiled;
}

auto Sdf_raymarch_renderer::find_variant(
    const Sdf_raymarch_program&               program,
    const erhe::graphics::Render_pass_format& format,
    const erhe::graphics::Front_face_flip     front_face_flip
) -> erhe::graphics::Render_pipeline*
{
    const erhe::scene_renderer::Vertex_input_entry& empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
    return program.viewport_pipeline->find_pipeline_for(
        format, program.shader_stages.get(), empty_vertex_input.vertex_input.get(), &empty_vertex_input.vertex_format, front_face_flip
    );
}

auto Sdf_raymarch_renderer::create_variant(
    const Sdf_raymarch_program&               program,
    const erhe::graphics::Render_pass_format& format,
    const erhe::graphics::Front_face_flip     front_face_flip
) -> erhe::graphics::Render_pipeline*
{
    const erhe::scene_renderer::Vertex_input_entry& empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
    return program.viewport_pipeline->get_pipeline_for(
        format, program.shader_stages.get(), empty_vertex_input.vertex_input.get(), &empty_vertex_input.vertex_format, front_face_flip
    );
}

auto Sdf_raymarch_renderer::Variant_key::is_same(const Variant_key& other) const -> bool
{
    return (source_hash == other.source_hash) && (front_face_flip == other.front_face_flip) && is_same_format(format, other.format);
}

auto Sdf_raymarch_renderer::request_variant(const Sdf_raymarch_program& program, const Variant_key& key) -> erhe::graphics::Render_pipeline*
{
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        const bool known_format = std::any_of(
            m_viewport_formats.begin(), m_viewport_formats.end(),
            [&key](const erhe::graphics::Render_pass_format& format) -> bool { return is_same_format(format, key.format); }
        );
        if (!known_format) {
            m_viewport_formats.push_back(key.format);
        }
        if (std::any_of(m_failed_variants.begin(), m_failed_variants.end(), [&key](const Variant_key& entry) -> bool { return entry.is_same(key); })) {
            return nullptr;
        }
        if (m_device.supports_worker_contexts()) {
            ++m_skipped_draw_count;
            if (std::any_of(m_pending_variants.begin(), m_pending_variants.end(), [&key](const Variant_key& entry) -> bool { return entry.is_same(key); })) {
                return nullptr;
            }
            m_pending_variants.push_back(key);
        }
    }
    if (!m_device.supports_worker_contexts()) {
        // No worker to hand it to (OpenGL without a window), where a variant creates no GL object.
        erhe::graphics::Render_pipeline* const pipeline = create_variant(program, key.format, key.front_face_flip);
        if (pipeline == nullptr) {
            log_graph_editor->warn("Sdf_raymarch_renderer: viewport pipeline variant is not valid (source hash {:016x})", key.source_hash);
            const std::lock_guard<std::mutex> lock{m_cache_mutex};
            m_failed_variants.push_back(key);
        }
        return pipeline;
    }
    // The executor is drained at shutdown before the renderer and its program entries are destroyed.
    erhe::task::spawn(m_executor, [this, &program, key]() { build_variant(program, key); });
    return nullptr;
}

void Sdf_raymarch_renderer::build_variant(const Sdf_raymarch_program& program, const Variant_key& key)
{
    ERHE_PROFILE_FUNCTION();

    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    const erhe::graphics::Render_pipeline* const pipeline = create_variant(program, key.format, key.front_face_flip);
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    log_graph_editor->info(
        "Sdf_raymarch_renderer: built viewport variant {:016x}{} in {} ms{}",
        key.source_hash,
        (key.front_face_flip == erhe::graphics::Front_face_flip::enabled) ? " (flipped)" : "",
        std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count(),
        (pipeline != nullptr) ? "" : ", failed"
    );
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    std::erase_if(
        m_pending_variants,
        [&key](const Variant_key& entry) -> bool {
            return entry.is_same(key);
        }
    );
    if (pipeline == nullptr) {
        m_failed_variants.push_back(key);
    }
}

auto Sdf_raymarch_renderer::get_pending_variant_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    return m_pending_variants.size();
}

auto Sdf_raymarch_renderer::get_skipped_draw_count() const -> std::uint64_t
{
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    return m_skipped_draw_count;
}

auto Sdf_raymarch_renderer::find_program(const Sdf_raymarch_input& input, const Program_form form) const -> const Sdf_raymarch_program*
{
    const std::unordered_map<std::uint64_t, Sdf_raymarch_program>& programs = (form == Program_form::thumbnail) ? m_thumbnail_programs : m_viewport_programs;
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    const std::unordered_map<std::uint64_t, Sdf_raymarch_program>::const_iterator it = programs.find(input.program.source_hash);
    return (it != programs.end()) ? &it->second : nullptr;
}

auto Sdf_raymarch_renderer::prepare_form(Sdf_raymarch_source& source, const Program_form form) -> Sdf_raymarch_status
{
    ERHE_PROFILE_FUNCTION();

    const Sdf_raymarch_input& input = *source.input;
    const Sdf_raymarch_status refusal = get_refusal(input);
    if (refusal != Sdf_raymarch_status::ready) {
        return refusal;
    }
    const Sdf_raymarch_program* const program = find_program(input, form);
    if (program == nullptr) {
        return Sdf_raymarch_status::pending;
    }
    if (!program->valid) {
        return Sdf_raymarch_status::compile_failed;
    }
    find_or_upload_buffer(input, source.buffer);
    return Sdf_raymarch_status::ready;
}

auto Sdf_raymarch_renderer::prepare(Sdf_raymarch_source& source) -> Sdf_raymarch_status
{
    return prepare_form(source, Program_form::thumbnail);
}

auto Sdf_raymarch_renderer::prepare_viewport(Sdf_raymarch_source& source) -> Sdf_raymarch_status
{
    return prepare_form(source, Program_form::viewport);
}

auto Sdf_raymarch_renderer::find_viewport_program(const Sdf_raymarch_source& source) const -> const Sdf_raymarch_program*
{
    const Sdf_raymarch_input& input = *source.input;
    if (get_refusal(input) != Sdf_raymarch_status::ready) {
        return nullptr;
    }
    const Sdf_raymarch_program* const program = find_program(input, Program_form::viewport);
    if ((program == nullptr) || !program->valid) {
        return nullptr;
    }
    if (program->has_buffer && !source.buffer) {
        return nullptr;
    }
    return program;
}

auto Sdf_raymarch_renderer::get_refusal(const Sdf_raymarch_input& input) const -> Sdf_raymarch_status
{
    if (!input.program.unsupported.empty()) {
        return Sdf_raymarch_status::unsupported;
    }
    if (input.program.over_capacity) {
        return Sdf_raymarch_status::over_capacity;
    }
    if (input.program.over_buffer_capacity) {
        return Sdf_raymarch_status::over_buffer_capacity;
    }
    return Sdf_raymarch_status::ready;
}

void Sdf_raymarch_renderer::find_or_upload_buffer(const Sdf_raymarch_input& input, std::shared_ptr<const Sdf_raymarch_buffer>& buffer)
{
    const erhe::sdf::Sdf_glsl_program& program = input.program;
    if (program.buffer_entries.empty() || (buffer && (buffer->key == program.buffer_key))) {
        return;
    }
    const std::unordered_map<std::uint64_t, std::weak_ptr<const Sdf_raymarch_buffer>>::iterator it = m_buffers.find(program.buffer_key);
    if (it != m_buffers.end()) {
        buffer = it->second.lock();
        if (buffer) {
            return;
        }
    }
    std::erase_if(
        m_buffers,
        [](const std::pair<const std::uint64_t, std::weak_ptr<const Sdf_raymarch_buffer>>& entry) -> bool { return entry.second.expired(); }
    );
    buffer = std::make_shared<const Sdf_raymarch_buffer>(m_device, program);
    m_buffers[program.buffer_key] = buffer;
}

Sdf_raymarch_buffer::Sdf_raymarch_buffer(erhe::graphics::Device& device, const erhe::sdf::Sdf_glsl_program& program)
    : byte_count{program.buffer_word_count * sizeof(std::uint32_t)}
    , key       {program.buffer_key}
{
    // Once per data list, when a run finishes; the list is immutable, so the buffer is never written again.
    std::vector<std::uint32_t> words(program.buffer_word_count, 0u);
    for (const erhe::sdf::Sdf_glsl_buffer_entry& entry : program.buffer_entries) {
        const std::vector<std::uint32_t>& data_words = entry.data->words;
        std::copy(data_words.begin(), data_words.end(), words.begin() + static_cast<std::ptrdiff_t>(entry.word_offset));
    }
    buffer = std::make_unique<erhe::graphics::Buffer>(
        device,
        erhe::graphics::Buffer_create_info{
            .capacity_byte_count                    = byte_count,
            .memory_allocation_create_flag_bit_mask = erhe::graphics::Memory_allocation_create_flag_bit_mask::none,
            .usage                                  = erhe::graphics::Buffer_usage::storage,
            .required_memory_property_bit_mask      = erhe::graphics::Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     = erhe::graphics::Memory_property_flag_bit_mask::device_local,
            .init_data                              = words.data(),
            .debug_label                            = erhe::utility::Debug_label{"Sdf_raymarch_renderer sdf_buffer"}
        }
    );
    log_graph_editor->info("Sdf_raymarch_renderer: uploaded sdf_buffer {:016x}, {} bytes", key, byte_count);
}

// The backend defers freeing the memory past the frames in flight.
Sdf_raymarch_buffer::~Sdf_raymarch_buffer() noexcept
{
    log_graph_editor->info("Sdf_raymarch_renderer: released sdf_buffer {:016x}, {} bytes", key, byte_count);
}

void Sdf_raymarch_renderer::write_parameters(const std::span<std::byte> span, const Sdf_raymarch_input& input) const
{
    const std::size_t parameter_bytes = m_parameters_block.get_size_bytes();
    const std::size_t slot_bytes      = std::min(input.program.parameter_slots.size() * sizeof(glm::vec4), parameter_bytes);
    std::memset(span.data(), 0, parameter_bytes);
    if (slot_bytes > 0) {
        std::memcpy(span.data(), input.program.parameter_slots.data(), slot_bytes);
    }
}

auto Sdf_raymarch_renderer::render(
    erhe::graphics::Command_buffer&                 command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Sdf_raymarch_source&                      source,
    const glm::quat&                                orientation
) -> bool
{
    ERHE_PROFILE_FUNCTION();

    const Sdf_raymarch_input&  input  = *source.input;
    const Sdf_raymarch_buffer* buffer = source.buffer.get();
    if (!target || !command_buffer.is_recording() || (get_refusal(input) != Sdf_raymarch_status::ready)) {
        return false;
    }
    const Sdf_raymarch_program* const program = find_program(input, Program_form::thumbnail);
    if ((program == nullptr) || !program->valid) {
        return false;
    }
    const Sdf_raymarch_program& compiled = *program;
    if (compiled.has_buffer && (buffer == nullptr)) {
        return false;
    }

    // Camera as in the mesh thumbnails (Brush_preview): from above-front, fitted to
    // the box's bounding sphere; the function turns by the node's orientation.
    const glm::vec3 center         = input.box.center();
    const float     radius         = std::max(0.5f * glm::length(input.box.diagonal()), 1.0e-4f);
    const float     distance       = radius / std::sin(c_half_fov_y);
    const glm::vec3 eye            = distance * glm::normalize(glm::vec3{0.0f, 4.0f, 8.0f});
    const glm::vec3 forward        = glm::normalize(-eye);
    const glm::vec3 right          = glm::normalize(glm::cross(forward, glm::vec3{0.0f, 1.0f, 0.0f}));
    const glm::vec3 up             = glm::cross(right, forward);
    const glm::mat4 world_from_view{
        glm::vec4{right,    0.0f},
        glm::vec4{up,       0.0f},
        glm::vec4{-forward, 0.0f},
        glm::vec4{eye,      1.0f}
    };
    const glm::mat4 local_from_world = glm::translate(glm::mat4{1.0f}, center) * glm::mat4_cast(glm::conjugate(orientation));
    const glm::mat4 local_from_view  = local_from_world * world_from_view;
    const glm::vec4 box_min_step{input.box.min, input.step_scale};
    const glm::vec4 box_max_fov {input.box.max, std::tan(c_half_fov_y)};
    const glm::vec4 march       {static_cast<float>(input.max_steps), 0.0f, 0.0f, 0.0f};

    const std::size_t parameter_bytes = m_parameters_block.get_size_bytes();
    const std::size_t view_bytes      = m_view_block.get_size_bytes();

    erhe::graphics::Ring_buffer_range parameters_range = m_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
    write_parameters(parameters_range.get_span(), input);
    parameters_range.bytes_written(parameter_bytes);
    parameters_range.close();

    erhe::graphics::Ring_buffer_range view_range = m_view_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, view_bytes);
    {
        const std::span<std::byte> span = view_range.get_span();
        std::memset(span.data(), 0, view_bytes);
        std::memcpy(span.data() + m_local_from_view_offset, glm::value_ptr(local_from_view), sizeof(glm::mat4));
        std::memcpy(span.data() + m_box_min_offset,         glm::value_ptr(box_min_step),    sizeof(glm::vec4));
        std::memcpy(span.data() + m_box_max_offset,         glm::value_ptr(box_max_fov),     sizeof(glm::vec4));
        std::memcpy(span.data() + m_march_offset,           glm::value_ptr(march),           sizeof(glm::vec4));
    }
    view_range.bytes_written(view_bytes);
    view_range.close();

    const int width  = target->get_width();
    const int height = target->get_height();
    // A fresh target is still undefined; the pass expects shader_read_only_optimal.
    command_buffer.transition_texture_layout(*target, erhe::graphics::Image_layout::shader_read_only_optimal);

    erhe::graphics::Render_pass_descriptor descriptor{};
    descriptor.color_attachments[0].texture       = target.get();
    descriptor.color_attachments[0].clear_value   = std::array<double, 4>{0.0, 0.0, 0.0, 0.0};
    descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
    descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
    descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::sampled;
    descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::shader_read_only_optimal;
    descriptor.render_target_width  = width;
    descriptor.render_target_height = height;
    descriptor.debug_label          = erhe::utility::Debug_label{"Sdf_raymarch_renderer"};

    {
        erhe::graphics::Render_pass              render_pass{m_device, descriptor};
        erhe::graphics::Render_command_encoder   encoder = m_device.make_render_command_encoder(command_buffer);
        const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
        encoder.set_viewport_rect(0, 0, width, height);
        encoder.set_scissor_rect (0, 0, width, height);
        encoder.set_bind_group_layout(compiled.has_buffer ? &m_buffer_bind_group_layout : &m_bind_group_layout);
        encoder.set_render_pipeline(*compiled.pipeline);
        if (compiled.has_buffer) {
            encoder.set_buffer(erhe::graphics::Buffer_target::storage, buffer->buffer.get(), 0, buffer->byte_count, buffer_binding_point);
        }
        m_parameters_buffer.bind(encoder, parameters_range);
        m_view_buffer.bind(encoder, view_range);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 3);
    }
    parameters_range.release();
    view_range.release();

    {
        erhe::graphics::Blit_command_encoder blit_encoder = m_device.make_blit_command_encoder(command_buffer);
        blit_encoder.generate_mipmaps(target.get());
    }
    return true;
}


void Sdf_raymarch_renderer::render_viewport(const Render_context& context, const std::span<const Sdf_raymarch_draw> draws)
{
    ERHE_PROFILE_FUNCTION();

    // The shaders have no view index; a multiview (headset) pass is left out.
    if (draws.empty() || (context.encoder == nullptr) || (context.render_pass == nullptr) || (context.views.size() != 1)) {
        return;
    }
    const erhe::scene_renderer::Camera_view_input& view = context.views.front();
    if (view.camera == nullptr) {
        return;
    }
    const erhe::scene::Camera_snapshot& camera        = *view.camera;
    const bool                          reverse_depth = context.scene_view.get_reverse_depth();
    const erhe::math::Depth_range       depth_range   = context.scene_view.get_depth_range();
    const erhe::scene::Camera_projection_transforms projection_transforms = camera.projection_transforms(
        view.viewport, reverse_depth, depth_range, context.scene_view.get_conventions()
    );
    const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();
    const bool      orthographic    = camera.projection().is_orthographic();
    // Toward the camera: its position, or for an orthographic camera its +Z axis at infinity.
    const glm::vec4 camera_world    = orthographic
        ? (camera.world_from_node() * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f})
        : camera.position_in_world();
    const glm::vec4 depth_mode{
        (depth_range == erhe::math::Depth_range::negative_one_to_one) ? 1.0f : 0.0f,
        reverse_depth ? 1.0f : 0.0f,
        0.0f,
        0.0f
    };

    const erhe::graphics::Render_pass_format format = erhe::graphics::make_render_pass_format(context.render_pass->get_descriptor());
    const std::size_t parameter_bytes = m_parameters_block.get_size_bytes();
    const std::size_t view_bytes      = m_viewport_view_block.get_size_bytes();
    erhe::graphics::Render_command_encoder& encoder = *context.encoder;
    erhe::graphics::Scoped_debug_group scope{*context.command_buffer, "Sdf raymarch"};

    for (const Sdf_raymarch_draw& draw : draws) {
        if (!draw.source.input || (draw.program == nullptr) || !draw.program->viewport_pipeline) {
            continue;
        }
        const Sdf_raymarch_buffer* buffer = draw.source.buffer.get();
        if (draw.program->has_buffer && (buffer == nullptr)) {
            continue;
        }
        // A zero scale has no inverse; nothing to draw either.
        const float determinant = glm::determinant(glm::mat3{draw.world_from_local});
        if (!std::isfinite(determinant) || (determinant == 0.0f)) {
            continue;
        }
        const Sdf_raymarch_input& input = *draw.source.input;
        const erhe::graphics::Front_face_flip front_face_flip = (determinant < 0.0f)
            ? erhe::graphics::Front_face_flip::enabled
            : erhe::graphics::Front_face_flip::disabled;
        erhe::graphics::Render_pipeline* pipeline = find_variant(*draw.program, format, front_face_flip);
        if (pipeline == nullptr) {
            pipeline = request_variant(
                *draw.program,
                Variant_key{.source_hash = input.program.source_hash, .format = format, .front_face_flip = front_face_flip}
            );
            if (pipeline == nullptr) {
                continue;
            }
        }

        const glm::mat4 local_from_world = glm::inverse(draw.world_from_local);
        const glm::mat4 clip_from_local  = clip_from_world * draw.world_from_local;
        const glm::vec4 camera_local     = local_from_world * camera_world;
        const glm::vec4 box_min_step  {input.box.min, input.step_scale};
        const glm::vec4 box_max_shrink{input.box.max, input.box_shrink};
        const glm::vec4 depth_mode_steps{depth_mode.x, depth_mode.y, static_cast<float>(input.max_steps), 0.0f};

        erhe::graphics::Ring_buffer_range parameters_range = m_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
        write_parameters(parameters_range.get_span(), input);
        parameters_range.bytes_written(parameter_bytes);
        parameters_range.close();

        erhe::graphics::Ring_buffer_range view_range = m_viewport_view_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, view_bytes);
        {
            const std::span<std::byte> span = view_range.get_span();
            std::memset(span.data(), 0, view_bytes);
            std::memcpy(span.data() + m_viewport_clip_from_local_offset, glm::value_ptr(clip_from_local), sizeof(glm::mat4));
            std::memcpy(span.data() + m_viewport_camera_offset,          glm::value_ptr(camera_local),    sizeof(glm::vec4));
            std::memcpy(span.data() + m_viewport_box_min_offset,         glm::value_ptr(box_min_step),    sizeof(glm::vec4));
            std::memcpy(span.data() + m_viewport_box_max_offset,         glm::value_ptr(box_max_shrink),  sizeof(glm::vec4));
            std::memcpy(span.data() + m_viewport_depth_offset,           glm::value_ptr(depth_mode_steps), sizeof(glm::vec4));
        }
        view_range.bytes_written(view_bytes);
        view_range.close();

        encoder.set_bind_group_layout(draw.program->has_buffer ? &m_viewport_buffer_bind_group_layout : &m_viewport_bind_group_layout);
        encoder.set_render_pipeline(*pipeline);
        if (draw.program->has_buffer) {
            encoder.set_buffer(erhe::graphics::Buffer_target::storage, buffer->buffer.get(), 0, buffer->byte_count, buffer_binding_point);
        }
        m_parameters_buffer.bind(encoder, parameters_range);
        m_viewport_view_buffer.bind(encoder, view_range);
        encoder.set_viewport_rect(context.viewport.x, context.viewport.y, context.viewport.width, context.viewport.height);
        encoder.set_scissor_rect (context.viewport.x, context.viewport.y, context.viewport.width, context.viewport.height);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);

        parameters_range.release();
        view_range.release();
    }
}

}
