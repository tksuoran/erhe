#include "renderers/sdf_raymarch_renderer.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "renderers/composition_pass.hpp"

#include "erhe_file/program_directories.hpp"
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
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_pass_resources.hpp"
#include "erhe_scene_renderer/sdf_raymarch_interface.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_task/task.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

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

static_assert(erhe::scene_renderer::Sdf_raymarch_interface::parameter_slot_count == erhe::sdf::sdf_glsl_parameter_capacity);

namespace {

[[nodiscard]] auto get_shader_path() -> std::filesystem::path
{
    return erhe::file::get_resource_path("res/editor/shaders");
}

constexpr erhe::dataformat::Format c_color_format    = erhe::dataformat::Format::format_8_vec4_unorm;
constexpr float                    c_half_fov_y       = 0.3f; // radians
// Region shown for an unbounded function (D4: Material Maker shapes fit the unit cube).
constexpr float                    c_unbounded_extent = 1.0f;

} // anonymous namespace

namespace {

constexpr int c_step_cells_per_axis = 4;

// Toward the camera: its position, or for an orthographic camera its +Z axis at infinity.
[[nodiscard]] auto get_camera_world(const erhe::scene::Camera_snapshot& camera) -> glm::vec4
{
    return camera.projection().is_orthographic()
        ? (camera.world_from_node() * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f})
        : camera.position_in_world();
}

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
        return { get_shader_path(), erhe::file::get_resource_path("res/shaders") };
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

// A draw's key: its material key with the view's environment axes, combined as the draw-list color
// resolution combines a primitive key with its pass environment (bools or-ed, non-zero ints taken).
[[nodiscard]] auto make_draw_key(
    const erhe::scene_renderer::Shader_key& material_key,
    const erhe::scene_renderer::Shader_key& environment_key
) -> erhe::scene_renderer::Shader_key
{
    using erhe::scene_renderer::Shader_bool;
    using erhe::scene_renderer::Shader_int;
    // The axes make_sdf_raymarch_key() forces off; the OR below would turn them back on.
    ERHE_VERIFY(environment_key.get(Shader_int::SPECULAR_ANTI_ALIASING) == 0u);
    ERHE_VERIFY(environment_key.get(Shader_int::OVERDRAW)               == 0u);
    ERHE_VERIFY(environment_key.get(Shader_int::SHADER_MULTIVIEW_COUNT) == 0u);
    ERHE_VERIFY(!environment_key.get(Shader_bool::FLAT_DRAW_COLOR));
    erhe::scene_renderer::Shader_key key = material_key;
    key.bool_mask |= environment_key.bool_mask;
    for (std::size_t i = 0, end = key.int_values.size(); i < end; ++i) {
        if (environment_key.int_values[i] != 0u) {
            key.int_values[i] = environment_key.int_values[i];
        }
    }
    // The fp16 paths reach only the lit color variants, as the key's final bits decide.
    erhe::scene_renderer::set_fp16_paths_axis(key, erhe::scene_renderer::get_fp16_paths(environment_key));
    return key;
}

[[nodiscard]] auto get_standard_vertex_path() -> std::filesystem::path
{
    return erhe::file::get_resource_path("res/shaders/standard.vert");
}

} // anonymous namespace

auto make_sdf_raymarch_input(const std::shared_ptr<const erhe::sdf::Sdf_function>& function_pointer) -> std::shared_ptr<const Sdf_raymarch_input>
{
    ERHE_VERIFY(function_pointer);
    const erhe::sdf::Sdf_function& function = *function_pointer;
    std::shared_ptr<Sdf_raymarch_input> input = std::make_shared<Sdf_raymarch_input>();
    erhe::sdf::Sdf_glsl_emitter emitter;
    input->function = function_pointer;
    input->program  = emitter.emit(function);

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

auto make_sdf_raymarch_input(const std::shared_ptr<const erhe::sdf::Sdf_function>& function_pointer, const erhe::math::Aabb& box, const float box_shrink) -> std::shared_ptr<const Sdf_raymarch_input>
{
    ERHE_VERIFY(function_pointer);
    const erhe::sdf::Sdf_function& function = *function_pointer;
    std::shared_ptr<Sdf_raymarch_input> input = std::make_shared<Sdf_raymarch_input>();
    erhe::sdf::Sdf_glsl_emitter emitter;
    input->function   = function_pointer;
    input->program    = emitter.emit(function);
    input->box        = box;
    input->box_shrink = box_shrink;
    // max(f, box distance) has the larger of the two bounds; the box distance has 1.
    input->step_scale = std::min(get_step_scale(function, box), 1.0f);
    input->max_steps  = get_max_steps(function, box, input->step_scale);
    return input;
}

auto sample_sdf_raymarch_input(const Sdf_raymarch_input& input, const glm::vec3 local_position, erhe::sdf::Sdf_scratch& scratch) -> Sdf_raymarch_sample
{
    ERHE_VERIFY(input.function);
    // As erhe_sdf_march() and erhe_sdf_gradient(): the box shrunk by the band, step 1e-3 of its diagonal.
    const glm::vec3 center       = 0.5f * (input.box.min + input.box.max);
    const glm::vec3 half_extents = (0.5f * (input.box.max - input.box.min)) - glm::vec3{input.box_shrink};
    const float     e            = 1.0e-3f * glm::length(input.box.max - input.box.min);

    // The point, then +x, -x, +y, -y, +z, -z.
    std::array<glm::vec3, 7> positions{};
    positions[0] = local_position;
    for (int i = 0; i < 6; ++i) {
        glm::vec3 offset{0.0f};
        offset[i >> 1] = ((i & 1) == 0) ? e : -e;
        positions[1 + i] = local_position + offset;
    }
    std::array<float, 7> distances{};
    input.function->evaluate(positions, distances, std::span<float>{}, scratch);

    for (std::size_t i = 0; i < positions.size(); ++i) {
        const glm::vec3 q   = glm::abs(positions[i] - center) - half_extents;
        const float     box = glm::length(glm::max(q, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
        distances[i] = std::max(distances[i], box);
    }
    return Sdf_raymarch_sample{
        .value    = distances[0],
        .gradient = glm::vec3{distances[1] - distances[2], distances[3] - distances[4], distances[5] - distances[6]}
    };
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

Sdf_raymarch_renderer::Sdf_raymarch_renderer(
    erhe::graphics::Device&                     device,
    erhe::scene_renderer::Mesh_memory&          mesh_memory,
    erhe::scene_renderer::Program_interface&    program_interface,
    erhe::scene_renderer::Scene_pass_resources& pass_resources,
    tf::Executor&                               executor,
    App_message_bus&                            app_message_bus
)
    : m_device           {device}
    , m_mesh_memory      {mesh_memory}
    , m_program_interface{program_interface}
    , m_pass_resources   {pass_resources}
    , m_executor         {executor}
    , m_app_message_bus  {app_message_bus}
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
    , m_fragment_outputs{erhe::graphics::Fragment_output{.name = "sdf_host_out_color", .type = erhe::graphics::Glsl_type::float_vec4, .location = 0}}
    , m_parameters_buffer    {device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer parameters",     parameters_binding_point}
    , m_view_buffer          {device, erhe::graphics::Buffer_target::uniform, "Sdf_raymarch_renderer view",           view_binding_point}
    , m_lit_parameters_buffer{device, erhe::graphics::Buffer_target::storage, "Sdf_raymarch_renderer sdf_parameters", sdf_parameters_buffer_binding_point}
    , m_lit_draw_buffer      {device, erhe::graphics::Buffer_target::storage, "Sdf_raymarch_renderer sdf_draw",       sdf_draw_buffer_binding_point}
{
    // Read once; a Shader_stage takes a path or a source, and the emitted sdf_map has to precede this text.
    const std::filesystem::path fragment_path = get_shader_path() / std::filesystem::path{"sdf_raymarch.frag"};
    const std::optional<std::string> fragment_text = erhe::file::read("Sdf_raymarch_renderer", fragment_path);
    if (fragment_text.has_value()) {
        m_fragment_text = fragment_text.value();
    } else {
        log_graph_editor->error("Sdf_raymarch_renderer: could not read {}", fragment_path.string());
    }

    m_parameters_block.add_vec4(erhe::sdf::c_sdf_glsl_parameter_member, erhe::sdf::sdf_glsl_parameter_capacity);
    m_buffer_block.add_uint(erhe::sdf::c_sdf_glsl_buffer_member, erhe::graphics::Shader_resource::unsized_array);
    // std140: mat4 at 0, three vec4 at 64, 80 and 96; 112 bytes.
    m_local_from_view_offset = m_view_block.add_mat4("local_from_view")->get_offset_in_parent();
    m_box_min_offset         = m_view_block.add_vec4("box_min_step"   )->get_offset_in_parent(); // w: step scale
    m_box_max_offset         = m_view_block.add_vec4("box_max_fov"    )->get_offset_in_parent(); // w: tan of half fov
    m_march_offset           = m_view_block.add_vec4("march"          )->get_offset_in_parent(); // x: max steps

    m_caster_keys[0] = erhe::scene_renderer::make_sdf_raymarch_caster_key(erhe::scene_renderer::Shadow_extra_caster_map::map_2d);
    m_caster_keys[1] = erhe::scene_renderer::make_sdf_raymarch_caster_key(erhe::scene_renderer::Shadow_extra_caster_map::cube_face);
    m_id_key         = erhe::scene_renderer::make_sdf_raymarch_id_key();
}

Sdf_raymarch_renderer::~Sdf_raymarch_renderer() noexcept = default;

void Sdf_raymarch_renderer::compile_thumbnail(const Sdf_raymarch_input& input)
{
    ERHE_PROFILE_FUNCTION();

    if (get_refusal(input) != Sdf_raymarch_status::ready) {
        return;
    }
    const std::uint64_t source_hash = input.program.source_hash;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        if (m_thumbnail_programs.contains(source_hash)) {
            return;
        }
    }

    // Built outside the lock; the first entry of a hash stays, a second build is destroyed (the backend defers the free).
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    Sdf_raymarch_program program = build_thumbnail(input);
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    const bool valid = program.valid;
    bool inserted = false;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        inserted = m_thumbnail_programs.try_emplace(source_hash, std::move(program)).second;
    }
    const long long milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
    const bool on_main_thread = (std::this_thread::get_id() == erhe::utility::Thread_roles::get_main_thread());
    log_graph_editor->info(
        "Sdf_raymarch_renderer: built thumbnail program {:016x} in {} ms on {}{}{}",
        source_hash,
        milliseconds,
        on_main_thread ? "the main thread" : "a worker thread",
        valid ? "" : ", failed",
        inserted ? "" : ", discarded (built twice)"
    );
}

auto Sdf_raymarch_renderer::compile_viewport(const Sdf_raymarch_input& input, const std::uint64_t drawn_source_hash) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (get_refusal(input) != Sdf_raymarch_status::ready) {
        return true;
    }
    std::vector<erhe::scene_renderer::Shader_key> shader_keys;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        for (const Drawn_key& drawn_key : m_drawn_keys) {
            if (drawn_key.source_hash == drawn_source_hash) {
                shader_keys.push_back(drawn_key.shader_key);
            }
        }
    }
    bool all_valid = true;
    for (const erhe::scene_renderer::Shader_key& shader_key : shader_keys) {
        all_valid = compile_lit(input, shader_key)->valid && all_valid;
    }
    return all_valid;
}

auto Sdf_raymarch_renderer::compile_lit(const Sdf_raymarch_input& input, const erhe::scene_renderer::Shader_key& shader_key) -> const Sdf_raymarch_program*
{
    ERHE_PROFILE_FUNCTION();

    const Lit_key lit_key{.source_hash = input.program.source_hash, .shader_key = shader_key};
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        const std::unordered_map<Lit_key, Sdf_raymarch_program, Lit_key_hash>::const_iterator it = m_lit_programs.find(lit_key);
        if (it != m_lit_programs.end()) {
            return &it->second;
        }
    }

    // Built outside the lock; the first entry of a key stays, a second build is destroyed (the backend defers the free).
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    Sdf_raymarch_program program = build_lit(input, shader_key);
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    const bool valid = program.valid;
    const Sdf_raymarch_program* entry = nullptr;
    bool inserted = false;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        const std::pair<std::unordered_map<Lit_key, Sdf_raymarch_program, Lit_key_hash>::iterator, bool> result = m_lit_programs.try_emplace(lit_key, std::move(program));
        entry    = &result.first->second;
        inserted = result.second;
    }
    const long long milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
    const bool on_main_thread = (std::this_thread::get_id() == erhe::utility::Thread_roles::get_main_thread());
    log_graph_editor->info(
        "Sdf_raymarch_renderer: built lit program {:016x} key {:016x} in {} ms on {}{}{}",
        lit_key.source_hash,
        shader_key.get_hash(),
        milliseconds,
        on_main_thread ? "the main thread" : "a worker thread",
        valid ? "" : ", failed",
        inserted ? "" : ", discarded (built twice)"
    );
    return entry;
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

auto Sdf_raymarch_renderer::build_lit(const Sdf_raymarch_input& input, const erhe::scene_renderer::Shader_key& shader_key) -> Sdf_raymarch_program
{
    Sdf_raymarch_program compiled{};
    compiled.has_buffer = !input.program.buffer_entries.empty();

    // The fragment stage is the emitted source, then standard.frag (doc/erhe/shader_variants.md "SDF raymarch").
    std::vector<std::pair<std::string, std::string>> defines = shader_key.get_defines();
    if (compiled.has_buffer) {
        defines.emplace_back(erhe::scene_renderer::Sdf_raymarch_interface::c_buffer_define, "1");
    }
    const std::string fragment_source = input.program.source + "\n#include \"standard.frag\"\n";
    erhe::graphics::Shader_stages_create_info create_info{
        .name             = "standard",
        .defines          = std::move(defines),
        .define_constants = shader_key.get_define_constants(),
        .no_vertex_input  = true,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader,   get_standard_vertex_path() },
            { erhe::graphics::Shader_type::fragment_shader, std::string_view{fragment_source} }
        }
    };
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_program_interface.make_prototype(std::move(create_info)));
    if (!prototype.is_valid()) {
        log_graph_editor->warn("Sdf_raymarch_renderer: lit shader failed to compile (source hash {:016x}, key {:016x})", input.program.source_hash, shader_key.get_hash());
        return compiled;
    }
    compiled.shader_stages = std::make_unique<erhe::graphics::Shader_stages>(m_device, std::move(prototype));

    // Back faces of the box, so a camera inside it still draws; the fragment writes the hit depth.
    // A caster form is the same, the light its camera; its draw gives the shadow pass's color blend.
    // Depth clamp keeps back faces past the far plane, so a box larger than the view range still draws.
    const bool reverse_depth = m_device.get_reverse_depth();
    const bool y_flip        = (m_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled);
    const erhe::graphics::Rasterization_state& rasterization = m_device.get_info().use_depth_clamp
        ? erhe::graphics::Rasterization_state::cull_mode_front_ccw_depth_clamp
        : erhe::graphics::Rasterization_state::cull_mode_front_ccw;
    compiled.viewport_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
        m_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label       = erhe::utility::Debug_label{"Sdf_raymarch_renderer lit"},
            .input_assembly    = erhe::graphics::Input_assembly_state::triangle,
            .rasterization     = rasterization.with_winding_flip_if(y_flip),
            .depth_stencil     = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            .bind_group_layout = m_program_interface.bind_group_layout.get(),
            .color_blend       = &erhe::graphics::Color_blend_state::color_blend_disabled
        }
    );
    compiled.valid = true;
    if (is_caster_key(shader_key)) {
        return compiled; // its variants take the pass's blend and format, made at the draw (render_shadow_casters(), render_id())
    }

    // The unflipped variant of every format the viewport pass met, so a known format draws at once.
    std::vector<erhe::graphics::Render_pass_format> formats;
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        formats = m_viewport_formats;
    }
    for (const erhe::graphics::Render_pass_format& format : formats) {
        if (create_variant(compiled, format, erhe::graphics::Front_face_flip::disabled) == nullptr) {
            log_graph_editor->warn("Sdf_raymarch_renderer: lit pipeline variant is not valid (source hash {:016x})", input.program.source_hash);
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

auto Sdf_raymarch_renderer::Lit_key_hash::operator()(const Lit_key& key) const noexcept -> std::size_t
{
    return static_cast<std::size_t>(key.source_hash ^ (key.shader_key.get_hash() * 0x9e3779b97f4a7c15ull));
}

auto Sdf_raymarch_renderer::Variant_key::is_same(const Variant_key& other) const -> bool
{
    return (program == other.program) && (front_face_flip == other.front_face_flip) && is_same_format(format, other.format);
}

auto Sdf_raymarch_renderer::resolve_draw(
    const std::shared_ptr<const Sdf_raymarch_input>& input,
    const Variant_key&                               key,
    const std::uint64_t                              frame_index
) -> Resolved_draw
{
    const Sdf_raymarch_program* const program = find_drawn_program(key.program, frame_index);
    if ((program != nullptr) && !program->valid) {
        return Resolved_draw{.pipeline = nullptr, .failed = true}; // never requested again
    }
    if (program != nullptr) {
        erhe::graphics::Render_pipeline* const pipeline = find_variant(*program, key.format, key.front_face_flip);
        if (pipeline != nullptr) {
            return Resolved_draw{.pipeline = pipeline, .failed = false};
        }
    }
    return request_variant(input, key);
}

void Sdf_raymarch_renderer::report_draw_failure(const std::uint64_t source_hash)
{
    m_app_message_bus.sdf_raymarch_draw_failed.queue_message(Sdf_raymarch_draw_failed_message{.source_hash = source_hash});
}

void Sdf_raymarch_renderer::set_failed_draw_sink(std::vector<std::uint64_t>* const sink)
{
    m_failed_draw_sink = sink;
}

auto Sdf_raymarch_renderer::find_drawn_program(const Lit_key& key, const std::uint64_t frame_index) -> const Sdf_raymarch_program*
{
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    // The keys of this frame's draws, for compile_viewport() to prebuild.
    if (frame_index != m_drawn_keys_frame) {
        m_drawn_keys.clear();
        m_drawn_keys_frame = frame_index;
    }
    const Drawn_key drawn_key{.source_hash = key.source_hash, .shader_key = key.shader_key};
    if (std::find(m_drawn_keys.begin(), m_drawn_keys.end(), drawn_key) == m_drawn_keys.end()) {
        m_drawn_keys.push_back(drawn_key);
    }
    const std::unordered_map<Lit_key, Sdf_raymarch_program, Lit_key_hash>::const_iterator it = m_lit_programs.find(key);
    return (it != m_lit_programs.end()) ? &it->second : nullptr;
}

auto Sdf_raymarch_renderer::is_caster_key(const erhe::scene_renderer::Shader_key& shader_key) const -> bool
{
    return (shader_key == m_caster_keys[0]) || (shader_key == m_caster_keys[1]) || (shader_key == m_id_key);
}

auto Sdf_raymarch_renderer::request_caster_program(
    const std::shared_ptr<const Sdf_raymarch_input>& input,
    const Lit_key&                                   key
) -> Caster_program_state
{
    if (!m_device.supports_worker_contexts()) {
        // No worker to hand it to (OpenGL without a window): built in place.
        const Sdf_raymarch_program* const program = compile_lit(*input, key.shader_key);
        if (!program->valid) {
            report_draw_failure(key.source_hash);
            return Caster_program_state::failed;
        }
        return Caster_program_state::ready;
    }
    const Variant_key variant_key{.program = key, .format = {}, .front_face_flip = erhe::graphics::Front_face_flip::disabled};
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        ++m_skipped_draw_count;
        if (std::any_of(m_pending_variants.begin(), m_pending_variants.end(), [&variant_key](const Variant_key& entry) -> bool { return entry.is_same(variant_key); })) {
            return Caster_program_state::pending;
        }
        m_pending_variants.push_back(variant_key);
    }
    // The executor is drained at shutdown before the renderer and its program entries are destroyed.
    erhe::task::spawn(m_executor, [this, input, variant_key]() { build_variant(*input, variant_key); });
    return Caster_program_state::pending;
}

auto Sdf_raymarch_renderer::request_variant(const std::shared_ptr<const Sdf_raymarch_input>& input, const Variant_key& key) -> Resolved_draw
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
            return Resolved_draw{.pipeline = nullptr, .failed = true};
        }
        if (m_device.supports_worker_contexts()) {
            ++m_skipped_draw_count;
            if (std::any_of(m_pending_variants.begin(), m_pending_variants.end(), [&key](const Variant_key& entry) -> bool { return entry.is_same(key); })) {
                return Resolved_draw{};
            }
            m_pending_variants.push_back(key);
        }
    }
    if (!m_device.supports_worker_contexts()) {
        // No worker to hand it to (OpenGL without a window): built in place.
        const Sdf_raymarch_program* const program = compile_lit(*input, key.program.shader_key);
        erhe::graphics::Render_pipeline* const pipeline = program->valid ? create_variant(*program, key.format, key.front_face_flip) : nullptr;
        if (pipeline == nullptr) {
            log_graph_editor->warn("Sdf_raymarch_renderer: lit pipeline variant is not valid (source hash {:016x})", key.program.source_hash);
            {
                const std::lock_guard<std::mutex> lock{m_cache_mutex};
                m_failed_variants.push_back(key);
            }
            report_draw_failure(key.program.source_hash);
        }
        return Resolved_draw{.pipeline = pipeline, .failed = (pipeline == nullptr)};
    }
    // The executor is drained at shutdown before the renderer and its program entries are destroyed.
    erhe::task::spawn(m_executor, [this, input, key]() { build_variant(*input, key); });
    return Resolved_draw{};
}

void Sdf_raymarch_renderer::build_variant(const Sdf_raymarch_input& input, const Variant_key& key)
{
    ERHE_PROFILE_FUNCTION();

    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
    // A caster form's request is its program; its variants are made at the draw.
    const bool caster = is_caster_key(key.program.shader_key);
    bool       failed = true;
    const std::optional<std::string> exception = erhe::task::run_caught([this, &input, &key, caster, &failed]() {
        const erhe::graphics::Scoped_worker_context worker_context{m_device};
        const Sdf_raymarch_program* const program = compile_lit(input, key.program.shader_key);
        failed = !program->valid || (!caster && (create_variant(*program, key.format, key.front_face_flip) == nullptr));
    });
    const std::chrono::steady_clock::time_point end_time = std::chrono::steady_clock::now();
    log_graph_editor->info(
        "Sdf_raymarch_renderer: built {} {:016x} key {:016x}{} in {} ms{}",
        caster ? "caster or id program" : "lit variant",
        key.program.source_hash,
        key.program.shader_key.get_hash(),
        (key.front_face_flip == erhe::graphics::Front_face_flip::enabled) ? " (flipped)" : "",
        std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count(),
        failed ? ", failed" : ""
    );
    {
        const std::lock_guard<std::mutex> lock{m_cache_mutex};
        std::erase_if(
            m_pending_variants,
            [&key](const Variant_key& entry) -> bool {
                return entry.is_same(key);
            }
        );
        if (failed) {
            m_failed_variants.push_back(key);
        }
        if (exception.has_value()) {
            static_cast<void>(m_lit_programs.try_emplace(key.program)); // not valid, so it is not requested again
        }
    }
    if (failed) {
        report_draw_failure(key.program.source_hash);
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

auto Sdf_raymarch_renderer::find_thumbnail(const Sdf_raymarch_input& input) const -> const Sdf_raymarch_program*
{
    const std::lock_guard<std::mutex> lock{m_cache_mutex};
    const std::unordered_map<std::uint64_t, Sdf_raymarch_program>::const_iterator it = m_thumbnail_programs.find(input.program.source_hash);
    return (it != m_thumbnail_programs.end()) ? &it->second : nullptr;
}

auto Sdf_raymarch_renderer::prepare(Sdf_raymarch_source& source) -> Sdf_raymarch_status
{
    ERHE_PROFILE_FUNCTION();

    const Sdf_raymarch_input& input = *source.input;
    const Sdf_raymarch_status refusal = get_refusal(input);
    if (refusal != Sdf_raymarch_status::ready) {
        return refusal;
    }
    const Sdf_raymarch_program* const program = find_thumbnail(input);
    if (program == nullptr) {
        return Sdf_raymarch_status::pending;
    }
    if (!program->valid) {
        return Sdf_raymarch_status::compile_failed;
    }
    find_or_upload_buffer(input, source.buffer);
    return Sdf_raymarch_status::ready;
}

auto Sdf_raymarch_renderer::prepare_viewport(Sdf_raymarch_source& source) -> Sdf_raymarch_status
{
    ERHE_PROFILE_FUNCTION();

    const Sdf_raymarch_input& input = *source.input;
    const Sdf_raymarch_status refusal = get_refusal(input);
    if (refusal != Sdf_raymarch_status::ready) {
        return refusal;
    }
    find_or_upload_buffer(input, source.buffer);
    return Sdf_raymarch_status::ready;
}

auto Sdf_raymarch_renderer::is_viewport_drawable(const Sdf_raymarch_source& source) const -> bool
{
    if (!source.input || (get_refusal(*source.input) != Sdf_raymarch_status::ready)) {
        return false;
    }
    return source.input->program.buffer_entries.empty() || static_cast<bool>(source.buffer);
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

void Sdf_raymarch_renderer::write_parameters(const std::span<std::byte> span, const std::size_t parameter_bytes, const Sdf_raymarch_input& input) const
{
    const std::size_t slot_bytes = std::min(input.program.parameter_slots.size() * sizeof(glm::vec4), parameter_bytes);
    std::memset(span.data(), 0, parameter_bytes);
    if (slot_bytes > 0) {
        std::memcpy(span.data(), input.program.parameter_slots.data(), slot_bytes);
    }
}

void Sdf_raymarch_renderer::render(
    erhe::graphics::Command_buffer&                 command_buffer,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Sdf_raymarch_source&                      source,
    const glm::quat&                                orientation
)
{
    ERHE_PROFILE_FUNCTION();

    const Sdf_raymarch_input&  input  = *source.input;
    const Sdf_raymarch_buffer* buffer = source.buffer.get();
    // prepare() was ready: programs are never evicted, and the source holds its buffer.
    const Sdf_raymarch_program* const program = find_thumbnail(input);
    ERHE_VERIFY((program != nullptr) && program->valid);
    const Sdf_raymarch_program& compiled = *program;
    ERHE_VERIFY(!compiled.has_buffer || (buffer != nullptr));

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
    write_parameters(parameters_range.get_span(), parameter_bytes, input);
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
}


void Sdf_raymarch_renderer::render_viewport(
    const erhe::scene_renderer::Base_render_parameters& base,
    const erhe::scene_renderer::Shader_key&             environment_key,
    const std::span<const Sdf_raymarch_draw>            draws
)
{
    ERHE_PROFILE_FUNCTION();

    // The variant has no view index: a multiview key VERIFYs in make_sdf_raymarch_key().
    ERHE_VERIFY(base.views.size() == 1);
    ERHE_VERIFY(base.render_pass != nullptr);
    const erhe::scene_renderer::Camera_view_input& view = base.views.front();
    if (draws.empty() || (view.camera == nullptr)) {
        return;
    }
    const erhe::scene::Camera_snapshot& camera = *view.camera;
    const erhe::scene::Camera_projection_transforms projection_transforms = camera.projection_transforms(
        base.viewport, base.reverse_depth, base.depth_range, base.conventions
    );
    const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();
    const glm::vec4 camera_world = get_camera_world(camera);

    const erhe::scene_renderer::Sdf_raymarch_interface& sdf_interface = m_program_interface.sdf_raymarch_interface;
    const erhe::graphics::Render_pass_format format          = erhe::graphics::make_render_pass_format(base.render_pass->get_descriptor());
    const std::size_t                        parameter_bytes = sdf_interface.sdf_parameters_block.get_size_bytes();
    const std::size_t                        draw_bytes      = sdf_interface.sdf_draw_block.get_size_bytes();
    const std::uint64_t                      frame_index     = m_device.get_frame_index();
    erhe::graphics::Render_command_encoder&  encoder         = base.render_encoder;
    erhe::graphics::Scoped_debug_group scope{encoder.get_command_buffer(), "Sdf raymarch"};

    std::optional<erhe::scene_renderer::Scene_pass_resources::Pass_state> pass_state;
    for (const Sdf_raymarch_draw& draw : draws) {
        if (!draw.source || !draw.source->input) {
            continue;
        }
        const Sdf_raymarch_input& input = *draw.source->input;
        const Sdf_raymarch_buffer* buffer = draw.source->buffer.get();
        const bool has_buffer = !input.program.buffer_entries.empty();
        if (has_buffer && (buffer == nullptr)) {
            continue;
        }
        // A zero scale has no inverse; nothing to draw either.
        const float determinant = glm::determinant(glm::mat3{draw.world_from_local});
        if (!std::isfinite(determinant) || (determinant == 0.0f)) {
            continue;
        }
        const Variant_key key{
            .program = Lit_key{
                .source_hash = input.program.source_hash,
                .shader_key  = make_draw_key(draw.material_key, environment_key)
            },
            .format          = format,
            .front_face_flip = (determinant < 0.0f) ? erhe::graphics::Front_face_flip::enabled : erhe::graphics::Front_face_flip::disabled
        };
        const Resolved_draw resolved = resolve_draw(draw.source->input, key, frame_index);
        if (resolved.failed && (m_failed_draw_sink != nullptr)) {
            if (std::find(m_failed_draw_sink->begin(), m_failed_draw_sink->end(), key.program.source_hash) == m_failed_draw_sink->end()) {
                m_failed_draw_sink->push_back(key.program.source_hash);
            }
        }
        if (resolved.pipeline == nullptr) {
            continue;
        }
        erhe::graphics::Render_pipeline* const pipeline = resolved.pipeline;

        // The pass prologue once, at the first draw; the SDF blocks then take the glyph, primitive and cube instance points.
        if (!pass_state.has_value()) {
            pass_state = m_pass_resources.begin_pass(
                base,
                glm::uvec4{0xffffffffu, 0u, 0u, 0u},
                {},
                nullptr,
                erhe::scene_renderer::make_environment_axis_words(environment_key, erhe::scene_renderer::Shader_bool_mask{0}, erhe::scene_renderer::Shader_bool_mask{0})
            );
        }

        erhe::graphics::Ring_buffer_range parameters_range = m_lit_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
        write_parameters(parameters_range.get_span(), parameter_bytes, input);
        parameters_range.bytes_written(parameter_bytes);
        parameters_range.close();

        erhe::graphics::Ring_buffer_range draw_range = m_lit_draw_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, draw_bytes);
        erhe::scene_renderer::write_sdf_draw(
            sdf_interface,
            draw_range.get_span(),
            erhe::scene_renderer::Sdf_draw_values{
                .clip_from_world  = clip_from_world,
                .world_from_local = draw.world_from_local,
                .camera_world     = camera_world,
                .box_min          = input.box.min,
                .box_max          = input.box.max,
                .step_scale       = input.step_scale,
                .box_shrink       = input.box_shrink,
                .max_steps        = input.max_steps,
                .depth_range      = base.depth_range,
                .reverse_depth    = base.reverse_depth,
                .material_slots   = draw.material_slots
            }
        );
        draw_range.bytes_written(draw_bytes);
        draw_range.close();

        encoder.set_render_pipeline(*pipeline);
        if (has_buffer) {
            encoder.set_buffer(erhe::graphics::Buffer_target::storage, buffer->buffer.get(), 0, buffer->byte_count, sdf_buffer_binding_point);
        }
        m_lit_parameters_buffer.bind(encoder, parameters_range);
        m_lit_draw_buffer.bind(encoder, draw_range);
        encoder.set_viewport_rect(base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
        encoder.set_scissor_rect (base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);

        parameters_range.release();
        draw_range.release();
    }
    if (pass_state.has_value()) {
        m_pass_resources.end_pass(pass_state.value(), encoder);
    }
}

auto Sdf_raymarch_renderer::render_shadow_casters(
    const erhe::scene_renderer::Shadow_extra_caster_pass& pass,
    const std::span<const Sdf_shadow_caster>              casters
) -> erhe::scene_renderer::Shadow_extra_caster_result
{
    ERHE_PROFILE_FUNCTION();

    using erhe::scene_renderer::Shadow_extra_caster_map;
    using erhe::scene_renderer::Shadow_extra_caster_result;
    ERHE_VERIFY(pass.render_pass != nullptr);
    Shadow_extra_caster_result result = Shadow_extra_caster_result::complete;
    if (casters.empty()) {
        return result;
    }

    // The light is the camera: its position, or for a directional light the direction toward it, the
    // projection's depth axis (+clip z runs away from the light, toward it under reverse depth).
    const glm::dmat4 world_from_clip = glm::inverse(glm::dmat4{pass.clip_from_world});
    glm::vec4 camera_world{0.0f};
    if (pass.map == Shadow_extra_caster_map::cube_face) {
        camera_world = glm::vec4{pass.light_position, 1.0f};
    } else if (pass.light_type == erhe::scene::Light_type::directional) {
        const glm::dvec3 depth_axis = glm::dvec3{world_from_clip * glm::dvec4{0.0, 0.0, 1.0, 0.0}};
        camera_world = glm::vec4{glm::vec3{glm::normalize(pass.reverse_depth ? depth_axis : -depth_axis)}, 0.0f};
    } else {
        // The projection centre: the point clip_from_world maps to clip x = y = w = 0.
        const glm::dvec4 eye = world_from_clip * glm::dvec4{0.0, 0.0, 1.0, 0.0};
        camera_world = glm::vec4{glm::vec3{glm::dvec3{eye} / eye.w}, 1.0f};
    }

    const erhe::scene_renderer::Shader_key& caster_key = m_caster_keys[(pass.map == Shadow_extra_caster_map::cube_face) ? 1 : 0];
    const erhe::scene_renderer::Sdf_raymarch_interface& sdf_interface = m_program_interface.sdf_raymarch_interface;
    const erhe::scene_renderer::Vertex_input_entry&     empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
    const std::size_t   parameter_bytes = sdf_interface.sdf_parameters_block.get_size_bytes();
    const std::size_t   draw_bytes      = sdf_interface.sdf_draw_block.get_size_bytes();
    const std::uint64_t frame_index     = m_device.get_frame_index();
    // The base pipeline's winding is the device's; a pass with other conventions (a cube face) flips it.
    const bool device_y_flip = (m_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled);
    const bool pass_y_flip   = (pass.conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled);
    erhe::graphics::Render_command_encoder& encoder = pass.encoder;
    erhe::graphics::Scoped_debug_group scope{encoder.get_command_buffer(), "Sdf shadow casters"};

    for (const Sdf_shadow_caster& caster : casters) {
        if (!caster.source || !caster.source->input) {
            continue;
        }
        const Sdf_raymarch_input&  input  = *caster.source->input;
        const Sdf_raymarch_buffer* buffer = caster.source->buffer.get();
        const bool has_buffer = !input.program.buffer_entries.empty();
        if (has_buffer && (buffer == nullptr)) {
            continue;
        }
        const float determinant = glm::determinant(glm::mat3{caster.world_from_local});
        if (!std::isfinite(determinant) || (determinant == 0.0f)) {
            continue;
        }
        const Lit_key key{.source_hash = input.program.source_hash, .shader_key = caster_key};
        const Sdf_raymarch_program* program = find_drawn_program(key, frame_index);
        if (program == nullptr) {
            const Caster_program_state state = request_caster_program(caster.source->input, key);
            if (state == Caster_program_state::pending) {
                result = Shadow_extra_caster_result::pending;
                continue;
            }
            program = find_drawn_program(key, frame_index);
        }
        if ((program == nullptr) || !program->valid) {
            continue; // failed to build; never requested again
        }
        const bool front_face_flip = (pass_y_flip != device_y_flip) != (determinant < 0.0f);
        erhe::graphics::Render_pipeline* const pipeline = program->viewport_pipeline->get_pipeline_for(
            pass.render_pass->get_descriptor(),
            pass.color_blend,
            program->shader_stages.get(),
            empty_vertex_input.vertex_input.get(),
            &empty_vertex_input.vertex_format,
            front_face_flip,
            false,
            erhe::graphics::Indirect_count_draw_support::disabled,
            pass.color_blend_attachments
        );
        if ((pipeline == nullptr) || !pipeline->is_valid()) {
            continue;
        }

        erhe::graphics::Ring_buffer_range parameters_range = m_lit_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
        write_parameters(parameters_range.get_span(), parameter_bytes, input);
        parameters_range.bytes_written(parameter_bytes);
        parameters_range.close();

        erhe::graphics::Ring_buffer_range draw_range = m_lit_draw_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, draw_bytes);
        erhe::scene_renderer::write_sdf_draw(
            sdf_interface,
            draw_range.get_span(),
            erhe::scene_renderer::Sdf_draw_values{
                .clip_from_world    = pass.clip_from_world,
                .world_from_local   = caster.world_from_local,
                .camera_world       = camera_world,
                .box_min            = input.box.min,
                .box_max            = input.box.max,
                .step_scale         = input.step_scale,
                .box_shrink         = input.box_shrink,
                .max_steps          = input.max_steps,
                .depth_range        = pass.depth_range,
                .reverse_depth      = pass.reverse_depth,
                .material_slots     = {},
                .caster_depth_clamp = pass.depth_clamp
            }
        );
        draw_range.bytes_written(draw_bytes);
        draw_range.close();

        encoder.set_render_pipeline(*pipeline);
        if (has_buffer) {
            encoder.set_buffer(erhe::graphics::Buffer_target::storage, buffer->buffer.get(), 0, buffer->byte_count, sdf_buffer_binding_point);
        }
        m_lit_parameters_buffer.bind(encoder, parameters_range);
        m_lit_draw_buffer.bind(encoder, draw_range);
        encoder.set_viewport_rect(pass.viewport.x, pass.viewport.y, pass.viewport.width, pass.viewport.height);
        encoder.set_scissor_rect (pass.scissor.x,  pass.scissor.y,  pass.scissor.width,  pass.scissor.height);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);

        parameters_range.release();
        draw_range.release();
    }
    return result;
}

void Sdf_raymarch_renderer::render_id(const Sdf_id_pass& pass, const std::span<const Sdf_raymarch_draw> draws, const std::uint32_t first_id)
{
    ERHE_PROFILE_FUNCTION();

    if (draws.empty()) {
        return;
    }
    const erhe::scene::Camera_projection_transforms projection_transforms = pass.camera.projection_transforms(
        pass.viewport, pass.reverse_depth, pass.depth_range, pass.conventions
    );
    const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();
    const glm::vec4 camera_world    = get_camera_world(pass.camera);

    const erhe::scene_renderer::Sdf_raymarch_interface& sdf_interface      = m_program_interface.sdf_raymarch_interface;
    const erhe::scene_renderer::Vertex_input_entry&     empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
    const std::size_t   parameter_bytes = sdf_interface.sdf_parameters_block.get_size_bytes();
    const std::size_t   draw_bytes      = sdf_interface.sdf_draw_block.get_size_bytes();
    const std::uint64_t frame_index     = m_device.get_frame_index();
    erhe::graphics::Render_command_encoder& encoder = pass.encoder;
    erhe::graphics::Scoped_debug_group scope{encoder.get_command_buffer(), "Sdf id"};

    for (std::size_t draw_index = 0, end = draws.size(); draw_index < end; ++draw_index) {
        const Sdf_raymarch_draw& draw = draws[draw_index];
        if (!draw.source || !draw.source->input) {
            continue;
        }
        const Sdf_raymarch_input&  input  = *draw.source->input;
        const Sdf_raymarch_buffer* buffer = draw.source->buffer.get();
        const bool has_buffer = !input.program.buffer_entries.empty();
        if (has_buffer && (buffer == nullptr)) {
            continue;
        }
        const float determinant = glm::determinant(glm::mat3{draw.world_from_local});
        if (!std::isfinite(determinant) || (determinant == 0.0f)) {
            continue;
        }
        const Lit_key key{.source_hash = input.program.source_hash, .shader_key = m_id_key};
        const Sdf_raymarch_program* program = find_drawn_program(key, frame_index);
        if (program == nullptr) {
            // Pending: this frame's pass leaves the SDF out, so a pick passes through it.
            if (request_caster_program(draw.source->input, key) == Caster_program_state::pending) {
                continue;
            }
            program = find_drawn_program(key, frame_index);
        }
        if ((program == nullptr) || !program->valid) {
            continue; // failed to build; never requested again
        }
        erhe::graphics::Render_pipeline* const pipeline = program->viewport_pipeline->get_pipeline_for(
            pass.render_pass.get_descriptor(),
            nullptr,
            program->shader_stages.get(),
            empty_vertex_input.vertex_input.get(),
            &empty_vertex_input.vertex_format,
            (determinant < 0.0f),
            false
        );
        if ((pipeline == nullptr) || !pipeline->is_valid()) {
            continue;
        }

        erhe::graphics::Ring_buffer_range parameters_range = m_lit_parameters_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, parameter_bytes);
        write_parameters(parameters_range.get_span(), parameter_bytes, input);
        parameters_range.bytes_written(parameter_bytes);
        parameters_range.close();

        erhe::graphics::Ring_buffer_range draw_range = m_lit_draw_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, draw_bytes);
        erhe::scene_renderer::write_sdf_draw(
            sdf_interface,
            draw_range.get_span(),
            erhe::scene_renderer::Sdf_draw_values{
                .clip_from_world    = clip_from_world,
                .world_from_local   = draw.world_from_local,
                .camera_world       = camera_world,
                .box_min            = input.box.min,
                .box_max            = input.box.max,
                .step_scale         = input.step_scale,
                .box_shrink         = input.box_shrink,
                .max_steps          = input.max_steps,
                .depth_range        = pass.depth_range,
                .reverse_depth      = pass.reverse_depth,
                .material_slots     = {},
                .caster_depth_clamp = false,
                .id                 = first_id + static_cast<std::uint32_t>(draw_index)
            }
        );
        draw_range.bytes_written(draw_bytes);
        draw_range.close();

        // The viewport and scissor stay as the id pass set them (the readback rect).
        encoder.set_render_pipeline(*pipeline);
        if (has_buffer) {
            encoder.set_buffer(erhe::graphics::Buffer_target::storage, buffer->buffer.get(), 0, buffer->byte_count, sdf_buffer_binding_point);
        }
        m_lit_parameters_buffer.bind(encoder, parameters_range);
        m_lit_draw_buffer.bind(encoder, draw_range);
        encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);

        parameters_range.release();
        draw_range.release();
    }
}

void Sdf_shadow_casters::set_frame(Sdf_raymarch_renderer* const renderer, const Sdf_shadow_caster_snapshot* const snapshot)
{
    m_renderer = renderer;
    m_snapshot = snapshot;
}

auto Sdf_shadow_casters::get_serial() const -> uint64_t
{
    return (m_snapshot != nullptr) ? m_snapshot->serial : 0u;
}

void Sdf_shadow_casters::get_world_bounds(std::vector<erhe::math::Aabb>& out) const
{
    if (m_snapshot != nullptr) {
        out.insert(out.end(), m_snapshot->bounds.begin(), m_snapshot->bounds.end());
    }
}

auto Sdf_shadow_casters::draw(const erhe::scene_renderer::Shadow_extra_caster_pass& pass) -> erhe::scene_renderer::Shadow_extra_caster_result
{
    if ((m_renderer == nullptr) || (m_snapshot == nullptr)) {
        return erhe::scene_renderer::Shadow_extra_caster_result::complete;
    }
    return m_renderer->render_shadow_casters(pass, m_snapshot->casters);
}

}
