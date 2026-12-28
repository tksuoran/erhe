// The resolution paths of Shader_variant_cache: a key draws with its generic shader, its specialized variant builds on an
// executor and replaces it at a frame boundary with its pipeline made (doc/erhe/shader_variants.md "Resolution paths").

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/cull_frame_registry.hpp"
#include "erhe_scene_renderer/draw_list_renderer.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/scene_pass_resources.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_task/executor.hpp"
#include "erhe_task/task.hpp"
#include "erhe_task/task_log.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#   include <process.h>
#else
#   include <unistd.h>
#endif

namespace erhe::scene_renderer::test {

namespace {

// Suites of two build trees run at the same time.
auto process_id() -> long
{
#if defined(_WIN32)
    return static_cast<long>(_getpid());
#else
    return static_cast<long>(getpid());
#endif
}

} // anonymous namespace

namespace {

class Recording_listener : public IShader_variant_listener
{
public:
    void on_variants_changed(const std::span<const Shader_variant_change> changes) override
    {
        changes_seen.insert(changes_seen.end(), changes.begin(), changes.end());
    }

    std::vector<Shader_variant_change> changes_seen;
};

// Hosts the scene, so the registered mesh is in one (Draw_list_scene::register_object()).
class Test_scene_host : public erhe::scene::Scene_host
{
public:
    Test_scene_host() : scene{"variant paths", this} {}

    auto get_host_name   () const -> const char*         override { return "Test_scene_host"; }
    auto get_hosted_scene()       -> erhe::scene::Scene* override { return &scene; }

    void register_node    (const std::shared_ptr<erhe::scene::Node>&   node) override { scene.register_node  (node); }
    void unregister_node  (const std::shared_ptr<erhe::scene::Node>&   node) override { scene.unregister_node(node); }
    void register_camera  (const std::shared_ptr<erhe::scene::Camera>&)      override {}
    void unregister_camera(const std::shared_ptr<erhe::scene::Camera>&)      override {}
    void register_mesh    (const std::shared_ptr<erhe::scene::Mesh>&   mesh) override { scene.register_mesh  (mesh); }
    void unregister_mesh  (const std::shared_ptr<erhe::scene::Mesh>&   mesh) override { scene.unregister_mesh(mesh); }
    void register_skin    (const std::shared_ptr<erhe::scene::Skin>&)        override {}
    void unregister_skin  (const std::shared_ptr<erhe::scene::Skin>&)        override {}
    void register_light   (const std::shared_ptr<erhe::scene::Light>&)       override {}
    void unregister_light (const std::shared_ptr<erhe::scene::Light>&)       override {}

    void on_mesh_primitives_changed    (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_material_changed      (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_flags_changed         (const std::shared_ptr<erhe::scene::Mesh>&, uint64_t, uint64_t) override {}
    void on_mesh_transform_changed     (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_primitive_data_changed(const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_display_color_changed (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_lod_changed           (const std::shared_ptr<erhe::scene::Mesh>&, const erhe::scene::Lod_data&) override {}
    void on_mesh_bounds_changed        (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_light_changed              (const std::shared_ptr<erhe::scene::Light>&) override {}

    erhe::scene::Scene scene;
};

// Holds the first pipeline created with stages other than the generic shader's until released: a build in flight.
class Blocking_observer : public erhe::graphics::IRender_pipeline_observer
{
public:
    explicit Blocking_observer(const erhe::graphics::Shader_stages* generic) : m_generic{generic} {}

    void on_render_pipeline_created(erhe::graphics::Base_render_pipeline&, const erhe::graphics::Render_pipeline_create_info& create_info) override
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        if ((create_info.shader_stages == m_generic) || (blocked_stages != nullptr)) {
            return;
        }
        blocked_stages = create_info.shader_stages;
        m_changed.notify_all();
        m_changed.wait(lock, [this]() { return m_released; });
    }
    void on_base_render_pipeline_destroyed(erhe::graphics::Base_render_pipeline&) override {}

    [[nodiscard]] auto wait_blocked() -> bool
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        return m_changed.wait_for(lock, std::chrono::seconds{60}, [this]() { return blocked_stages != nullptr; });
    }
    void release()
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_released = true;
        m_changed.notify_all();
    }

    const erhe::graphics::Shader_stages* blocked_stages{nullptr}; // m_mutex until wait_blocked() returns

private:
    const erhe::graphics::Shader_stages* m_generic;
    std::mutex                           m_mutex;
    std::condition_variable              m_changed;
    bool                                 m_released{false};
};

enum class Pipeline_blend : unsigned int { opaque = 0, blended = 1 };

// The stages and the color blend state of every pipeline created while it is registered.
class Pipeline_recording_observer : public erhe::graphics::IRender_pipeline_observer
{
public:
    void on_render_pipeline_created(erhe::graphics::Base_render_pipeline&, const erhe::graphics::Render_pipeline_create_info& create_info) override
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_created.emplace_back(create_info.shader_stages, create_info.base.get_color_blend(0).enabled);
    }
    void on_base_render_pipeline_destroyed(erhe::graphics::Base_render_pipeline&) override {}

    [[nodiscard]] auto count(const erhe::graphics::Shader_stages* stages, const Pipeline_blend blend) -> std::size_t
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return static_cast<std::size_t>(std::count(m_created.begin(), m_created.end(), std::make_pair(stages, blend == Pipeline_blend::blended)));
    }
    [[nodiscard]] auto total() -> std::size_t
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return m_created.size();
    }

private:
    std::mutex                                                       m_mutex;
    std::vector<std::pair<const erhe::graphics::Shader_stages*, bool>> m_created;
};

// The warnings and errors one logger writes while this lives.
// A requester that hands one draw-list selection to a frame's batch.
class Selection_requester : public IRender_pipeline_requester
{
public:
    Selection_requester(Draw_list_scene& draw_list_scene, const Draw_list_renderer::Pass_selection& selection, const uint64_t frame_index)
        : m_draw_list_scene{draw_list_scene}
        , m_selection      {selection}
        , m_frame_index    {frame_index}
    {
    }

    void request_render_pipelines(Render_pipeline_batch& batch) override
    {
        ++request_count;
        Draw_list_renderer::request_pipelines(m_draw_list_scene, m_selection, m_frame_index, batch);
    }

    std::size_t request_count{0};

private:
    Draw_list_scene&                         m_draw_list_scene;
    const Draw_list_renderer::Pass_selection m_selection;
    uint64_t                                 m_frame_index;
};

class Log_capture
{
public:
    explicit Log_capture(const char* logger_name)
        : m_logger{spdlog::get(logger_name)}
        , m_sink  {std::make_shared<spdlog::sinks::ostream_sink_mt>(m_stream)}
        , m_level {m_logger->level()}
    {
        m_sink->set_level(spdlog::level::warn);
        m_logger->sinks().push_back(m_sink);
        m_logger->set_level(std::min(m_level, spdlog::level::warn));
    }
    ~Log_capture() noexcept
    {
        m_logger->set_level(m_level);
        std::erase(m_logger->sinks(), m_sink);
    }
    Log_capture(const Log_capture&) = delete;
    void operator=(const Log_capture&) = delete;

    [[nodiscard]] auto count(const std::string_view text) const -> std::size_t
    {
        const std::string all = m_stream.str();
        std::size_t result = 0;
        for (std::size_t position = all.find(text); position != std::string::npos; position = all.find(text, position + text.size())) {
            ++result;
        }
        return result;
    }

private:
    std::ostringstream              m_stream;
    std::shared_ptr<spdlog::logger> m_logger;
    spdlog::sink_ptr                m_sink;
    spdlog::level::level_enum       m_level;
};

// Counts the device's shader error callback calls while this lives; the cache's builds capture theirs (D13.3).
class Shader_error_callback_counter
{
public:
    explicit Shader_error_callback_counter(erhe::graphics::Device& device)
        : m_device{device}
    {
        m_device.set_shader_error_callback(
            [this](const std::string&, const std::string&, const std::string&) {
                const std::lock_guard<std::mutex> lock{m_mutex};
                ++m_count;
            }
        );
    }
    ~Shader_error_callback_counter() noexcept
    {
        m_device.set_shader_error_callback({});
    }
    Shader_error_callback_counter(const Shader_error_callback_counter&) = delete;
    void operator=(const Shader_error_callback_counter&) = delete;

    [[nodiscard]] auto get_count() -> int
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return m_count;
    }

private:
    erhe::graphics::Device& m_device;
    std::mutex              m_mutex;
    int                     m_count{0};
};

constexpr std::string_view c_broken_line            = "\nerhe_broken_identifier;\n";
constexpr std::string_view c_specialized_failed_log = "specialized variant failed to build";
constexpr std::string_view c_generic_failed_log     = "generic variant failed to build";

constexpr int                    c_target_size = 32;
constexpr std::array<uint8_t, 4> c_clear_rgba8{255, 0, 255, 255};

}

class Shader_variant_paths : public erhe::graphics::test::Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        initialize_scene_renderer_test_logging();
        static std::once_flag s_task_logging;
        std::call_once(s_task_logging, []() { erhe::task::initialize_logging(); });

        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, device());
        m_executor    = erhe::task::make_executor(erhe::task::Executor_create_info{.name = "Variant build", .thread_count = 2});
        make_shader_users(std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders");
        m_format.color_attachment_count      = 1;
        m_format.color_attachment_formats[0] = erhe::dataformat::Format::format_8_vec4_srgb;
        m_format.depth_attachment_format     = erhe::dataformat::Format::format_d32_sfloat;
    }

    // The program interface, the cache and the pipeline, with the shaders of shader_path.
    void make_shader_users(const std::filesystem::path& shader_path)
    {
        m_program_interface_config.shader_paths = {shader_path};
        m_program_interface = std::make_unique<Program_interface>(device(), *m_mesh_memory, m_program_interface_config);
        m_cache    = std::make_unique<Shader_variant_cache>(device(), *m_program_interface);
        m_pipeline = make_base_pipeline("shader variant paths");
    }

    [[nodiscard]] auto make_base_pipeline(const char* label) -> std::unique_ptr<erhe::graphics::Base_render_pipeline>
    {
        return std::make_unique<erhe::graphics::Base_render_pipeline>(
            device(),
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label       = erhe::utility::Debug_label{label},
                .input_assembly    = erhe::graphics::Input_assembly_state::triangle,
                .rasterization     = erhe::graphics::Rasterization_state::cull_mode_back_ccw,
                .depth_stencil     = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(device().get_reverse_depth()),
                .bind_group_layout = m_program_interface->bind_group_layout.get(),
                .color_blend       = &erhe::graphics::Color_blend_state::color_blend_disabled
            }
        );
    }

    // Builds from a copy of the shaders, so a test can change a source the shader monitor watches.
    void use_shader_copy()
    {
        m_pipeline.reset();
        m_cache.reset();
        m_program_interface.reset();
        m_shader_copy = std::filesystem::temp_directory_path() / ("erhe_shader_variant_paths_" + std::string{::testing::UnitTest::GetInstance()->current_test_info()->name()} + "_" + std::to_string(process_id()));
        std::filesystem::remove_all(m_shader_copy);
        std::filesystem::copy(std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders", m_shader_copy, std::filesystem::copy_options::recursive);
        make_shader_users(m_shader_copy);
    }

    // A change the shader monitor sees whatever the file system's time resolution.
    void touch_standard_frag() const
    {
        const std::filesystem::path path = m_shader_copy / "standard.frag";
        std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds{2});
    }

    void write_standard_frag(const std::string& text) const
    {
        const std::filesystem::path path = m_shader_copy / "standard.frag";
        const std::filesystem::file_time_type old_time = std::filesystem::last_write_time(path);
        {
            std::ofstream file{path, std::ios::binary | std::ios::trunc};
            file << text;
        }
        std::filesystem::last_write_time(path, old_time + std::chrono::seconds{2});
    }

    [[nodiscard]] auto read_standard_frag() const -> std::string
    {
        std::ifstream file{m_shader_copy / "standard.frag", std::ios::binary};
        return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }

    // Runs the shader monitor until it has reloaded the generic shader, which it does before calling the watches.
    [[nodiscard]] auto update_until_reloaded(const erhe::graphics::Reloadable_shader_stages* generic, const uint64_t old_serial) -> bool
    {
        erhe::graphics::Shader_monitor& monitor = device().get_shader_monitor();
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
        while (std::chrono::steady_clock::now() < deadline) {
            monitor.update_once_per_frame();
            if (generic->shader_stages.get_reload_serial() != old_serial) {
                return true;
            }
            std::this_thread::yield();
        }
        return false;
    }

    void TearDown() override
    {
        device().wait_idle();
        // Before the cache: the scene releases its resolutions into it.
        m_draw_list_scene.reset();
        m_draw_list_renderer.reset();
        m_pass_resources.reset();
        m_empty_material_set.reset();
        m_cull_frame_registry.reset();
        m_draw_pipeline.reset();
        m_mesh.reset();
        m_scene_host.reset();
        m_mesh_material.reset();
        m_fallback_sampler.reset();
        m_fallback_texture.reset();
        m_pipeline.reset();
        m_cache.reset();
        m_executor.reset();
        m_program_interface.reset();
        m_mesh_memory.reset();
        if (!m_shader_copy.empty()) {
            std::error_code error_code;
            std::filesystem::remove_all(m_shader_copy, error_code);
        }
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto vertex_input() -> const Vertex_input_entry&
    {
        return m_mesh_memory->get_vertex_input_from_vertex_format(m_mesh_memory->vertex_format_not_skinned);
    }

    [[nodiscard]] auto make_key() -> Shader_key
    {
        return Shader_key{}.derive(&m_material, &vertex_input().vertex_format, Vertex_space::node, Vertex_motion::rest);
    }

    // The pipeline a draw of stages makes; the cache records it as a use of the generic shader.
    [[nodiscard]] auto draw_pipeline(const erhe::graphics::Reloadable_shader_stages* stages) -> erhe::graphics::Render_pipeline*
    {
        return draw_pipeline_on(*m_pipeline, stages);
    }

    [[nodiscard]] auto draw_pipeline_on(erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Reloadable_shader_stages* stages) -> erhe::graphics::Render_pipeline*
    {
        const Vertex_input_entry& entry = vertex_input();
        return base.get_pipeline_for(m_format, &stages->shader_stages, entry.vertex_input.get(), &entry.vertex_format, erhe::graphics::Front_face_flip::disabled);
    }

    [[nodiscard]] auto find_pipeline(const erhe::graphics::Reloadable_shader_stages* stages) -> erhe::graphics::Render_pipeline*
    {
        const Vertex_input_entry& entry = vertex_input();
        return m_pipeline->find_pipeline_for(m_format, &stages->shader_stages, entry.vertex_input.get(), &entry.vertex_format, erhe::graphics::Front_face_flip::disabled);
    }

    void use_generic_then_specialized()
    {
        m_cache->set_build_executor(*m_executor, 1);
        m_cache->set_path(Shader_variant_path::generic_then_specialized);
        m_cache->frame_boundary(0);
        ASSERT_EQ(m_cache->get_path(), Shader_variant_path::generic_then_specialized);
    }

    // A Draw_list_scene with one registered box in front of an orthographic camera.
    void make_draw_list_scene(tf::Executor* const pipeline_executor = nullptr)
    {
        erhe::graphics::Device& graphics_device = device();
        m_fallback_sampler = std::make_unique<erhe::graphics::Sampler>(graphics_device, erhe::graphics::Sampler_create_info{.debug_label = "variant paths fallback sampler"});
        const auto material_set_create_info = [this](const char* label) -> Material_set_create_info {
            return Material_set_create_info{
                .graphics_device        = &device(),
                .material_interface     = &m_program_interface->material_interface,
                .bind_group_layout      = m_program_interface->bind_group_layout.get(),
                .fallback_texture       = m_fallback_texture.get(),
                .fallback_sampler       = m_fallback_sampler.get(),
                .max_textures           = 16,
                .initial_material_count = 4,
                .debug_label            = erhe::utility::Debug_label{label}
            };
        };
        m_cull_frame_registry = std::make_unique<Cull_frame_registry>();
        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                m_fallback_texture   = graphics_device.create_dummy_texture(command_buffer, erhe::dataformat::Format::format_8_vec4_srgb);
                m_empty_material_set = std::make_unique<Material_set>(material_set_create_info("variant paths empty material set"));
                m_pass_resources     = std::make_unique<Scene_pass_resources>(graphics_device, command_buffer, *m_program_interface, nullptr, *m_empty_material_set);
            }
        );
        m_draw_list_renderer = std::make_unique<Draw_list_renderer>(graphics_device, *m_program_interface, *m_pass_resources);
        const uint32_t multiview_view_counts[] = { 0u };
        m_draw_list_scene = std::make_unique<Draw_list_scene>(
            Draw_list_scene_create_info{
                .mesh_memory              = m_mesh_memory.get(),
                .shader_variant_cache     = m_cache.get(),
                .primitive_interface      = &m_program_interface->primitive_interface,
                .multiview_view_counts    = multiview_view_counts,
                .material_set_create_info = material_set_create_info("variant paths draw list material set"),
                .cull_frame_registry      = m_cull_frame_registry.get(),
                .pipeline_executor        = [pipeline_executor]() { return pipeline_executor; }
            }
        );
        m_draw_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label       = erhe::utility::Debug_label{"variant paths draw list"},
                .input_assembly    = erhe::graphics::Input_assembly_state::triangle,
                .rasterization     = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil     = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(graphics_device.get_reverse_depth()),
                .bind_group_layout = m_program_interface->bind_group_layout.get()
            }
        );

        m_mesh_material = std::make_shared<erhe::primitive::Material>(std::string_view{"box"});
        erhe::primitive::Triangle_soup soup{};
        soup.vertex_format = erhe::dataformat::Vertex_format{
            erhe::dataformat::Vertex_stream{
                0,
                {
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position, 0},
                    {erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::normal,   0}
                }
            }
        };
        // One quad facing +Z, in front of the camera.
        const float vertices[4][6] = {
            {-1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            { 1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            { 1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            {-1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f}
        };
        soup.vertex_data.resize(sizeof(vertices));
        std::memcpy(soup.vertex_data.data(), vertices, sizeof(vertices));
        soup.index_data = {0u, 1u, 2u, 0u, 2u, 3u};
        std::optional<erhe::primitive::Buffer_mesh> buffer_mesh = erhe::primitive::build_buffer_mesh_from_triangle_soup(soup, m_mesh_memory->make_primitive_buffer_info());
        ASSERT_TRUE(buffer_mesh.has_value());
        submit_and_wait([&](erhe::graphics::Command_buffer& command_buffer) { m_mesh_memory->flush(command_buffer); });

        m_scene_host = std::make_unique<Test_scene_host>();
        m_mesh  = std::make_shared<erhe::scene::Mesh>("quad");
        m_mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh.value())), m_mesh_material);
        m_mesh->set_parent(m_scene_host->scene.get_root_node());
        m_draw_list_scene->enqueue_register(Draw_list_object_create_info{.mesh = m_mesh});
        m_draw_list_scene->flush_pending();
        ASSERT_EQ(m_draw_list_scene->get_object_count(), 1u);

        m_camera = std::make_shared<erhe::scene::Camera>("variant paths camera");
        m_camera->set_projection(
            erhe::scene::Projection{
                .projection_type     = erhe::scene::Projection::Type::orthographic,
                .orthographic_z_near = 1.0f,
                .orthographic_z_far  = 5.0f,
                .ortho_width         = 4.0f,
                .ortho_height        = 4.0f
            }
        );
        m_camera->set_parent_from_node(glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, 3.0f}));
    }

    // frame_batch: the frame's pipelines are requested and created before the draw (m_frame_batch_count).
    // frame_shaders: as frame_batch, through create_frame_pipelines() with the cache, which builds the missing keys first.
    enum class Frame_pipelines : unsigned int { at_draw, frame_batch, frame_shaders };

    // One frame: publishes the lists and draws them; returns the center texel.
    [[nodiscard]] auto draw_frame(const std::size_t expected_entry_count = 1, const Frame_pipelines frame_pipelines = Frame_pipelines::at_draw) -> std::array<uint8_t, 4>
    {
        erhe::graphics::Device& graphics_device = device();
        const bool reverse_depth = graphics_device.get_reverse_depth();
        const erhe::math::Coordinate_conventions conventions = graphics_device.get_info().coordinate_conventions;
        const std::shared_ptr<erhe::graphics::Texture> color_target = make_color_target(c_target_size, c_target_size, erhe::dataformat::Format::format_8_vec4_srgb);
        const std::shared_ptr<erhe::graphics::Texture> depth_target = std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info{
                .device      = graphics_device,
                .usage_mask  = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment,
                .type        = erhe::graphics::Texture_type::texture_2d,
                .pixelformat = erhe::dataformat::Format::format_d32_sfloat,
                .width       = c_target_size,
                .height      = c_target_size,
                .debug_label = erhe::utility::Debug_label{"variant paths depth"}
            }
        );
        erhe::graphics::Render_pass_descriptor descriptor{};
        descriptor.color_attachments[0].texture       = color_target.get();
        descriptor.color_attachments[0].clear_value   = std::array<double, 4>{1.0, 0.0, 1.0, 1.0};
        descriptor.color_attachments[0].load_action   = erhe::graphics::Load_action::Clear;
        descriptor.color_attachments[0].store_action  = erhe::graphics::Store_action::Store;
        descriptor.color_attachments[0].usage_before  = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_before = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.color_attachments[0].usage_after   = erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_after  = erhe::graphics::Image_layout::transfer_src_optimal;
        descriptor.depth_attachment.texture           = depth_target.get();
        descriptor.depth_attachment.clear_value[0]    = reverse_depth ? 0.0 : 1.0;
        descriptor.depth_attachment.load_action       = erhe::graphics::Load_action::Clear;
        descriptor.depth_attachment.store_action      = erhe::graphics::Store_action::Dont_care;
        descriptor.depth_attachment.usage_before      = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
        descriptor.depth_attachment.layout_before     = erhe::graphics::Image_layout::undefined;
        descriptor.depth_attachment.usage_after       = erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment;
        descriptor.depth_attachment.layout_after      = erhe::graphics::Image_layout::depth_stencil_attachment_optimal;
        descriptor.render_target_width                = c_target_size;
        descriptor.render_target_height               = c_target_size;
        descriptor.debug_label                        = erhe::utility::Debug_label{"variant paths draw list"};

        const erhe::math::Viewport         viewport{0, 0, c_target_size, c_target_size};
        const erhe::scene::Camera_snapshot camera_snapshot{*m_camera};
        const Camera_view_input            view_input{.camera = &camera_snapshot, .viewport = viewport};
        erhe::graphics::Base_render_pipeline* pipelines[] = { m_draw_pipeline.get() };
        Material_set& material_set = m_draw_list_scene->get_material_set();

        submit_and_wait(
            [&](erhe::graphics::Command_buffer& command_buffer) {
                const uint64_t frame_index = graphics_device.get_frame_index();
                m_draw_list_scene->flush_pending();
                m_draw_list_scene->publish(frame_index, graphics_device.get_number_of_frames_in_flight(), Cull_classification::cpu, Occlusion_culling::off, Pvs_culling::off, Lod_frame_settings{}, {});
                material_set.update(command_buffer);
                {
                    erhe::graphics::Render_pass render_pass{graphics_device, descriptor};
                    const Draw_list_renderer::Pass_selection selection{
                        .render_pass           = &render_pass,
                        .view_count            = 1,
                        .base_render_pipelines = std::span<erhe::graphics::Base_render_pipeline* const>{pipelines},
                        .blending              = Draw_blending_selection::opaque_only
                    };
                    if (frame_pipelines == Frame_pipelines::frame_batch) {
                        Render_pipeline_batch batch{[this]() { return m_executor.get(); }};
                        Draw_list_renderer::request_pipelines(*m_draw_list_scene, selection, frame_index, batch);
                        m_frame_batch_count = batch.create().count;
                    } else if (frame_pipelines == Frame_pipelines::frame_shaders) {
                        Render_pipeline_batch batch{[this]() { return m_executor.get(); }};
                        batch.set_shader_variant_cache(m_cache.get());
                        Selection_requester requester{*m_draw_list_scene, selection, frame_index};
                        batch.add_requester(requester);
                        batch.create_frame_pipelines();
                        m_frame_request_count = requester.request_count;
                    }
                    erhe::graphics::Render_command_encoder   encoder = graphics_device.make_render_command_encoder(command_buffer);
                    const erhe::graphics::Scoped_render_pass scoped{render_pass, command_buffer};
                    encoder.set_viewport_rect(0, 0, c_target_size, c_target_size);
                    encoder.set_scissor_rect (0, 0, c_target_size, c_target_size);
                    const Draw_statistics statistics = m_draw_list_renderer->render(
                        Draw_list_renderer::Render_parameters{
                            .base = Base_render_parameters{
                                .render_encoder  = encoder,
                                .render_pass     = &render_pass,
                                .viewport        = viewport,
                                .views           = std::span<const Camera_view_input>{&view_input, 1},
                                .material_source = &material_set,
                                .reverse_depth   = reverse_depth,
                                .depth_range     = conventions.native_depth_range,
                                .conventions     = conventions,
                                .debug_label     = "variant paths draw list"
                            },
                            .draw_list_scene       = *m_draw_list_scene,
                            .selection             = selection
                        }
                    );
                    EXPECT_EQ(statistics.entry_count, expected_entry_count);
                }
                m_cull_frame_registry->release_frame_records();
            }
        );
        const std::vector<uint8_t> rgba = read_texture_rgba8(*color_target);
        const std::size_t center = ((static_cast<std::size_t>(c_target_size / 2) * c_target_size) + (c_target_size / 2)) * 4;
        return std::array<uint8_t, 4>{rgba[center], rgba[center + 1], rgba[center + 2], rgba[center + 3]};
    }

    // The frame boundary of the frame just drawn, numbered as the draws stamp.
    void frame_boundary()
    {
        m_cache->frame_boundary(device().get_frame_index());
    }

    std::filesystem::path                                 m_shader_copy;
    Mesh_memory_config                                    m_mesh_memory_config{};
    Program_interface_config                              m_program_interface_config{};
    std::unique_ptr<Mesh_memory>                          m_mesh_memory;
    std::unique_ptr<Program_interface>                    m_program_interface;
    std::unique_ptr<tf::Executor>                         m_executor;
    std::unique_ptr<Shader_variant_cache>                 m_cache;
    std::unique_ptr<erhe::graphics::Base_render_pipeline> m_pipeline;
    erhe::graphics::Render_pass_format                    m_format{};
    const erhe::primitive::Material                       m_material{std::string_view{"plain"}};

    std::shared_ptr<erhe::graphics::Texture>              m_fallback_texture;
    std::unique_ptr<erhe::graphics::Sampler>              m_fallback_sampler;
    std::unique_ptr<Material_set>                         m_empty_material_set;
    std::unique_ptr<Scene_pass_resources>                 m_pass_resources;
    std::unique_ptr<Draw_list_renderer>                   m_draw_list_renderer;
    std::unique_ptr<Cull_frame_registry>                  m_cull_frame_registry;
    std::unique_ptr<Draw_list_scene>                      m_draw_list_scene;
    std::size_t                                           m_frame_batch_count{0};
    std::size_t                                           m_frame_request_count{0};
    std::unique_ptr<erhe::graphics::Base_render_pipeline> m_draw_pipeline;
    std::shared_ptr<erhe::primitive::Material>            m_mesh_material;
    std::unique_ptr<Test_scene_host>                      m_scene_host;
    std::shared_ptr<erhe::scene::Mesh>                    m_mesh;
    std::shared_ptr<erhe::scene::Camera>                  m_camera;
};

TEST_F(Shader_variant_paths, specialized_only_builds_before_use)
{
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_FALSE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 1u);
    EXPECT_EQ(counts.generic,   0u);
    EXPECT_EQ(counts.queued,    0u);
    EXPECT_EQ(counts.stand_in,  0u);
    m_cache->release(resolution.variant);
}

TEST_F(Shader_variant_paths, stand_in_then_specialized)
{
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_TRUE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued);
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr);

    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    EXPECT_TRUE(listener.changes_seen.empty());
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages) << "built, not yet published";

    m_cache->frame_boundary(2);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    const Shader_variant_change& change = listener.changes_seen.front();
    EXPECT_EQ(change.variant, resolution.variant);
    EXPECT_FALSE(change.stand_in);
    ASSERT_NE(change.stages, nullptr);
    EXPECT_NE(change.stages, resolution.stages);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), change.stages);
    EXPECT_NE(find_pipeline(change.stages), nullptr) << "the build makes the pipeline of the recorded use";

    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 1u);
    EXPECT_EQ(counts.stand_in,  0u);
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u);

    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);
}

TEST_F(Shader_variant_paths, generic_only_builds_nothing)
{
    m_cache->set_build_executor(*m_executor, 1);
    m_cache->set_path(Shader_variant_path::generic_only);
    m_cache->frame_boundary(0);

    const erhe::graphics::Reloadable_shader_stages* const stages = m_cache->get(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(stages, nullptr);
    for (uint64_t frame = 1; frame < 4; ++frame) {
        m_cache->frame_boundary(frame);
    }
    m_cache->wait_for_builds();
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.queued + counts.building + counts.built + counts.published, 0u);
    EXPECT_EQ(counts.stand_in, 1u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), stages);
}

TEST_F(Shader_variant_paths, stop_builds_empties_the_queue)
{
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_EQ(m_cache->get_counts().queued, 1u);

    m_cache->stop_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::unbuilt);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages);
    m_cache->release(resolution.variant);
}

TEST_F(Shader_variant_paths, unheld_entry_of_need_none_returns_to_unbuilt)
{
    use_generic_then_specialized();
    Shader_variant* variant = nullptr;
    {
        const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
        variant = resolution.variant;
        ASSERT_NE(variant, nullptr);
        m_cache->release(variant);
    }
    // Never drawn, no holder, no walk tag: the next choice drops it.
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*variant), Shader_variant_state::unbuilt);

    // A resolution by get() stamps the entry and queues it again.
    static_cast<void>(m_cache->get(make_key(), &vertex_input().vertex_format));
    EXPECT_EQ(m_cache->get_state(*variant), Shader_variant_state::queued);
}

// The draw list holds a stand-in, draws it, and switches to the specialized variant at the frame boundary that
// publishes it; generic_only switches it back; destroying the scene releases its holder.
TEST_F(Shader_variant_paths, draw_list_draws_across_a_switch)
{
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);
    make_draw_list_scene();

    const std::array<uint8_t, 4> stand_in_texel = draw_frame();
    EXPECT_NE(stand_in_texel, c_clear_rgba8) << "the stand-in draws";
    Draw_list_resolution_counts counts = m_draw_list_scene->get_resolution_counts();
    EXPECT_EQ(counts.held,     1u);
    EXPECT_EQ(counts.stand_in, 1u);

    frame_boundary(); // starts the build
    m_cache->wait_for_builds();
    EXPECT_TRUE(listener.changes_seen.empty());
    EXPECT_EQ(m_draw_list_scene->get_resolution_counts().stand_in, 1u) << "built, not yet published";
    frame_boundary(); // publishes
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    const Shader_variant_change change = listener.changes_seen.front();
    EXPECT_FALSE(change.stand_in);
    EXPECT_EQ(change.kind, Shader_variant_change_kind::switched);
    counts = m_draw_list_scene->get_resolution_counts();
    EXPECT_EQ(counts.held,     1u);
    EXPECT_EQ(counts.stand_in, 0u);
    EXPECT_EQ(change.variant->get_holder_count(), 1u);

    // Part B: the generic shader equals its specialized variant, so the image is the same.
    EXPECT_EQ(draw_frame(), stand_in_texel);
    EXPECT_EQ(m_cache->get_counts().stand_in, 0u);

    listener.changes_seen.clear();
    m_cache->set_path(Shader_variant_path::generic_only);
    frame_boundary();
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    EXPECT_TRUE(listener.changes_seen.front().stand_in);
    EXPECT_EQ(m_draw_list_scene->get_resolution_counts().stand_in, 1u);
    EXPECT_EQ(draw_frame(), stand_in_texel);

    m_draw_list_scene.reset();
    EXPECT_EQ(change.variant->get_holder_count(), 0u) << "destruction releases the resolutions";
    m_cache->remove_listener(listener);
}

// A draw's missing pipelines are created together on the pipeline executor: one per list, none the draw does not use.
TEST_F(Shader_variant_paths, draw_list_creates_its_missing_pipelines_together)
{
    make_draw_list_scene(m_executor.get());
    // A mirrored copy of the quad: a list of its own, drawn with the winding flipped.
    const std::shared_ptr<erhe::scene::Mesh> mirrored = std::make_shared<erhe::scene::Mesh>("mirrored quad");
    mirrored->add_primitive(m_mesh->get_primitives().front().primitive, m_mesh_material);
    mirrored->set_parent_from_node(glm::scale(glm::mat4{1.0f}, glm::vec3{-1.0f, 1.0f, 1.0f}));
    mirrored->set_parent(m_scene_host->scene.get_root_node());
    m_draw_list_scene->enqueue_register(Draw_list_object_create_info{.mesh = mirrored});

    Pipeline_recording_observer observer;
    device().add_render_pipeline_observer(observer);
    const std::array<uint8_t, 4> texel = draw_frame(2);
    EXPECT_NE(texel, c_clear_rgba8);
    EXPECT_EQ(observer.total(), 2u) << "one pipeline per list";
    EXPECT_EQ(draw_frame(2), texel);
    EXPECT_EQ(observer.total(), 2u) << "the next frame finds them";
    device().remove_render_pipeline_observer(observer);
}

// The frame's batch creates the pipelines its draws bind before they draw; a frame that changes nothing walks no list.
TEST_F(Shader_variant_paths, draw_list_pipelines_in_one_frame_batch)
{
    make_draw_list_scene(m_executor.get());
    // A mirrored copy of the quad: a list of its own, drawn with the winding flipped.
    const std::shared_ptr<erhe::scene::Mesh> mirrored = std::make_shared<erhe::scene::Mesh>("mirrored quad");
    mirrored->add_primitive(m_mesh->get_primitives().front().primitive, m_mesh_material);
    mirrored->set_parent_from_node(glm::scale(glm::mat4{1.0f}, glm::vec3{-1.0f, 1.0f, 1.0f}));
    mirrored->set_parent(m_scene_host->scene.get_root_node());
    m_draw_list_scene->enqueue_register(Draw_list_object_create_info{.mesh = mirrored});

    Pipeline_recording_observer observer;
    device().add_render_pipeline_observer(observer);
    const std::array<uint8_t, 4> texel = draw_frame(2, Frame_pipelines::frame_batch);
    EXPECT_NE(texel, c_clear_rgba8);
    EXPECT_EQ(m_frame_batch_count, 2u) << "one pipeline per list, in the frame's batch";
    EXPECT_EQ(observer.total(), 2u) << "the draw creates none";
    const std::size_t walks = m_draw_list_scene->get_pipeline_request_walk_count();
    EXPECT_EQ(walks, 1u);
    EXPECT_EQ(draw_frame(2, Frame_pipelines::frame_batch), texel);
    EXPECT_EQ(m_frame_batch_count, 0u);
    EXPECT_EQ(m_draw_list_scene->get_pipeline_request_walk_count(), walks) << "nothing changed: no walk";
    EXPECT_EQ(observer.total(), 2u);
    device().remove_render_pipeline_observer(observer);
}

// A frame's missing keys are collected, built together, then resolved by the walk; the next frame builds nothing.
TEST_F(Shader_variant_paths, frame_builds_its_missing_keys_together)
{
    make_draw_list_scene(m_executor.get());
    // A second quad with a material of another key: a list and a key of its own.
    const std::shared_ptr<erhe::primitive::Material> other_material = std::make_shared<erhe::primitive::Material>(std::string_view{"brushed"});
    other_material->set_use_circular_brushed_metal(true);
    const std::shared_ptr<erhe::scene::Mesh> other = std::make_shared<erhe::scene::Mesh>("other quad");
    other->add_primitive(m_mesh->get_primitives().front().primitive, other_material);
    other->set_parent_from_node(glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, -1.0f}));
    other->set_parent(m_scene_host->scene.get_root_node());
    m_draw_list_scene->enqueue_register(Draw_list_object_create_info{.mesh = other});

    const std::array<uint8_t, 4> texel = draw_frame(2, Frame_pipelines::frame_shaders);
    EXPECT_NE(texel, c_clear_rgba8);
    EXPECT_EQ(m_frame_request_count, 2u) << "the collect pass and the walk";
    Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 2u) << "both keys built before the draw";
    EXPECT_EQ(counts.failed,    0u);
    const std::size_t walks = m_draw_list_scene->get_pipeline_request_walk_count();
    EXPECT_EQ(walks, 1u) << "the collect pass leaves the walk state";

    EXPECT_EQ(draw_frame(2, Frame_pipelines::frame_shaders), texel);
    counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 2u) << "the next frame builds nothing";
    EXPECT_EQ(m_draw_list_scene->get_pipeline_request_walk_count(), walks) << "nothing changed: no walk";
}

// On generic_then_specialized a frame builds a key whose generic shader is not built specialized, never its generic.
TEST_F(Shader_variant_paths, frame_builds_missing_generic_key_specialized)
{
    // The frame starts the background build of the generic shader: its only thread is held until the count is read.
    const std::unique_ptr<tf::Executor> background_executor = erhe::task::make_executor(erhe::task::Executor_create_info{.name = "Held build", .thread_count = 1});
    std::promise<void>                  count_is_read;
    erhe::task::spawn(*background_executor, [gate = count_is_read.get_future().share()]() { gate.wait(); });

    make_draw_list_scene(m_executor.get());
    use_generic_then_specialized();
    m_cache->set_build_executor(*background_executor, 1);
    const std::array<uint8_t, 4> texel = draw_frame(1, Frame_pipelines::frame_shaders);
    EXPECT_NE(texel, c_clear_rgba8);
    EXPECT_EQ(m_cache->get_counts().generic, 0u) << "no generic shader built in the frame";
    count_is_read.set_value();
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->set_build_executor(*m_executor, 1);
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.generic,   1u) << "the key's generic shader follows in the background";
    EXPECT_EQ(counts.published, 1u) << "the specialized variant drawn at once";
    EXPECT_EQ(counts.stand_in,  0u);
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u) << "no background build of a specialized variant";
    EXPECT_EQ(draw_frame(1, Frame_pipelines::frame_shaders), texel);
}

// The background generic shader of a frame's specialized key has the key's pipeline, and a later key that differs
// in a run-time axis only draws on it as its stand-in.
TEST_F(Shader_variant_paths, background_generic_serves_next_run_time_key)
{
    make_draw_list_scene(m_executor.get());
    use_generic_then_specialized();
    static_cast<void>(draw_frame(1, Frame_pipelines::frame_shaders));
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();

    Shader_key                             drawn_key{};
    const erhe::dataformat::Vertex_format* drawn_format = nullptr;
    m_cache->for_each_variant(
        Shader_variant_need_report::omit,
        [&](const Shader_variant_info& info) {
            drawn_key    = *info.key;
            drawn_format = info.vertex_format;
        }
    );
    ASSERT_NE(drawn_format, nullptr);
    std::size_t generic_count = 0;
    std::size_t use_count     = 0;
    m_cache->for_each_generic(
        [&](const Shader_variant_generic_info& info) {
            ++generic_count;
            EXPECT_TRUE(info.built);
            for (const Shader_variant_pipeline_use& use : info.pipeline_uses) {
                EXPECT_EQ(use.base, m_draw_pipeline.get());
                ++use_count;
            }
        }
    );
    ASSERT_EQ(generic_count, 1u);
    EXPECT_EQ(use_count, 1u) << "the pipeline the specialized key was drawn with, created for the generic shader";

    // A light count edit: the key differs in a run-time axis only.
    Shader_key edited_key = drawn_key;
    edited_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, drawn_key.get(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED) + 1u);
    ASSERT_TRUE(make_generic_key(drawn_key, drawn_format) == make_generic_key(edited_key, drawn_format));
    ASSERT_TRUE(m_cache->try_begin_collect(Shader_variant_collect_mode::specialized_keys));
    const Shader_variant_resolution resolution = m_cache->acquire(edited_key, drawn_format);
    EXPECT_TRUE(m_cache->end_collect().empty()) << "nothing to build in the frame";
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_TRUE(resolution.stand_in);
    m_cache->release(resolution.variant);
    m_cache->stop_builds();
}

// A drain's end creates the pipelines of a drawn generic shader and builds its other light shading twin.
TEST_F(Shader_variant_paths, drain_follow_up_creates_drawn_generic_pipelines_and_twin)
{
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_TRUE(resolution.stand_in);
    const erhe::graphics::Reloadable_shader_stages* const generic_stages = resolution.stages;
    ASSERT_NE(generic_stages, nullptr);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    ASSERT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);

    // The scene draws the specialized variant only: the pipeline state is recorded, the generic has no pipeline.
    ASSERT_NE(draw_pipeline(m_cache->get(make_key(), &vertex_input().vertex_format)), nullptr);
    EXPECT_EQ(find_pipeline(generic_stages), nullptr);

    // A light count edit queues a specialized variant; the end of its drain runs the follow-up.
    Shader_key edited_key = make_key();
    edited_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);
    const Shader_variant_resolution edited = m_cache->acquire(edited_key, &vertex_input().vertex_format);
    m_cache->frame_boundary(3);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(4);
    m_cache->wait_for_builds();
    EXPECT_NE(find_pipeline(generic_stages), nullptr) << "created in the background after the drain";

    std::size_t twin_count = 0;
    m_cache->for_each_generic(
        [&](const Shader_variant_generic_info& info) {
            if (info.key->get(Shader_bool::LIGHT_SHADING_CLUSTERED) != make_key().get(Shader_bool::LIGHT_SHADING_CLUSTERED)) {
                ++twin_count;
                EXPECT_TRUE(info.built);
                EXPECT_EQ(info.pipeline_uses.size(), 1u) << "the twin's pipeline, from the drawn generic's state";
            }
        }
    );
    EXPECT_EQ(twin_count, 1u);
    m_cache->release(edited.variant);
    m_cache->release(resolution.variant);
}

// A hot reload of a generic shader with background pipelines creates them again on the reloaded modules.
TEST_F(Shader_variant_paths, reloaded_generic_gets_its_pipelines_again)
{
    use_shader_copy();
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_TRUE(resolution.stand_in);
    const erhe::graphics::Reloadable_shader_stages* const generic_stages = resolution.stages;
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    ASSERT_NE(draw_pipeline(m_cache->get(make_key(), &vertex_input().vertex_format)), nullptr);

    Shader_key edited_key = make_key();
    edited_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);
    const Shader_variant_resolution edited = m_cache->acquire(edited_key, &vertex_input().vertex_format);
    m_cache->frame_boundary(3);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(4);
    m_cache->wait_for_builds();
    ASSERT_NE(find_pipeline(generic_stages), nullptr) << "created in the background after the drain";

    const uint64_t generic_serial = generic_stages->shader_stages.get_reload_serial();
    touch_standard_frag();
    ASSERT_TRUE(update_until_reloaded(generic_stages, generic_serial));
    m_cache->wait_for_builds();
    EXPECT_NE(find_pipeline(generic_stages), nullptr) << "created again in the background after the reload";
    m_cache->release(edited.variant);
    m_cache->release(resolution.variant);
}

// A scene walk's key gets its generic shader, the pipeline its draw used and its other light shading twin after the scene drew.
TEST_F(Shader_variant_paths, scene_walk_follow_up_builds_drawn_generic_and_twin)
{
    use_generic_then_specialized();
    const Shader_variant_request request{
        .key           = make_key(),
        .vertex_format = &vertex_input().vertex_format,
        .kind          = Shader_variant_request_kind::specialized
    };
    m_cache->build_request(request);
    m_cache->queue_scene_walk_generics(std::span<const Shader_variant_request>{&request, 1});
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    std::size_t early_count = 0;
    m_cache->for_each_generic([&](const Shader_variant_generic_info&) { ++early_count; });
    EXPECT_EQ(early_count, 0u) << "nothing builds before the scene drew";

    // The scene's first frame draws the specialized variant: the background generic records the pipeline state.
    ASSERT_NE(draw_pipeline(m_cache->get(make_key(), &vertex_input().vertex_format)), nullptr);
    m_cache->frame_boundary(2);
    m_cache->wait_for_builds();

    std::size_t generic_count = 0;
    std::size_t twin_count    = 0;
    m_cache->for_each_generic(
        [&](const Shader_variant_generic_info& info) {
            ++generic_count;
            EXPECT_TRUE(info.built);
            EXPECT_EQ(info.pipeline_uses.size(), 1u) << "the pipeline of the scene's draw, created in the background";
            if (info.key->get(Shader_bool::LIGHT_SHADING_CLUSTERED) != make_key().get(Shader_bool::LIGHT_SHADING_CLUSTERED)) {
                ++twin_count;
            }
        }
    );
    EXPECT_EQ(generic_count, 2u);
    EXPECT_EQ(twin_count, 1u);
}

// A background task started between a scene walk and its draws leaves the walk's generics waiting for the draws.
TEST_F(Shader_variant_paths, scene_walk_generics_wait_for_the_draws_when_the_task_starts_early)
{
    use_generic_then_specialized();
    const Shader_variant_request request{
        .key           = make_key(),
        .vertex_format = &vertex_input().vertex_format,
        .kind          = Shader_variant_request_kind::specialized
    };
    m_cache->build_request(request);
    m_cache->queue_scene_walk_generics(std::span<const Shader_variant_request>{&request, 1});
    EXPECT_EQ(m_cache->get_counts().background_generic_queued, 0u) << "held, not queued work";
    m_cache->start_background_generics(); // as an edit frame or a use on a stored generic does
    m_cache->wait_for_builds();
    std::size_t early_count = 0;
    m_cache->for_each_generic([&](const Shader_variant_generic_info&) { ++early_count; });
    EXPECT_EQ(early_count, 0u) << "nothing builds before the scene drew";

    ASSERT_NE(draw_pipeline(m_cache->get(make_key(), &vertex_input().vertex_format)), nullptr);
    m_cache->frame_boundary(1);
    m_cache->frame_boundary(2);
    m_cache->wait_for_builds();

    std::size_t generic_count = 0;
    std::size_t twin_count    = 0;
    m_cache->for_each_generic(
        [&](const Shader_variant_generic_info& info) {
            ++generic_count;
            EXPECT_EQ(info.pipeline_uses.size(), 1u);
            if (info.key->get(Shader_bool::LIGHT_SHADING_CLUSTERED) != make_key().get(Shader_bool::LIGHT_SHADING_CLUSTERED)) {
                ++twin_count;
            }
        }
    );
    EXPECT_EQ(generic_count, 2u);
    EXPECT_EQ(twin_count, 1u) << "the lit generic's light shading twin";
}

// A pipeline state first drawn after the generic shader was stored gets its pipeline on it and on its twin in the background.
TEST_F(Shader_variant_paths, late_pipeline_use_is_created_on_stored_generic_and_twin)
{
    use_generic_then_specialized();
    const Shader_variant_request request{
        .key           = make_key(),
        .vertex_format = &vertex_input().vertex_format,
        .kind          = Shader_variant_request_kind::specialized
    };
    m_cache->build_request(request);
    m_cache->queue_scene_walk_generics(std::span<const Shader_variant_request>{&request, 1});
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    const erhe::graphics::Reloadable_shader_stages* const specialized = m_cache->get(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(draw_pipeline(specialized), nullptr);
    m_cache->frame_boundary(2);
    m_cache->wait_for_builds();

    // The specialized variant draws with a pipeline state no generic shader has.
    std::unique_ptr<erhe::graphics::Base_render_pipeline> other_pipeline = make_base_pipeline("shader variant paths late");
    Pipeline_recording_observer observer;
    device().add_render_pipeline_observer(observer);
    ASSERT_NE(draw_pipeline_on(*other_pipeline, specialized), nullptr);
    m_cache->wait_for_builds();
    device().remove_render_pipeline_observer(observer);

    EXPECT_EQ(observer.total(), 3u) << "the draw's pipeline, then the generic shader's and its twin's in the background";
    std::size_t generic_count = 0;
    m_cache->for_each_generic(
        [&](const Shader_variant_generic_info& info) {
            ++generic_count;
            EXPECT_EQ(info.pipeline_uses.size(), 2u);
        }
    );
    EXPECT_EQ(generic_count, 2u);
}

// A frame's collect resolves a new key under a built generic shader to its stand-in and queues its specialized variant.
TEST_F(Shader_variant_paths, frame_collect_uses_built_generic_as_stand_in)
{
    use_generic_then_specialized();
    m_cache->begin_collect(Shader_variant_collect_mode::generic_keys);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 1u);
    m_cache->build_request(requests[0]);
    ASSERT_EQ(m_cache->get_counts().generic, 1u);

    // A light count edit: the key differs in a run-time axis only.
    Shader_key edited_key = make_key();
    edited_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);
    ASSERT_TRUE(make_generic_key(make_key(), &vertex_input().vertex_format) == make_generic_key(edited_key, &vertex_input().vertex_format));
    ASSERT_TRUE(m_cache->try_begin_collect(Shader_variant_collect_mode::specialized_keys));
    const Shader_variant_resolution resolution = m_cache->acquire(edited_key, &vertex_input().vertex_format);
    EXPECT_TRUE(m_cache->end_collect().empty()) << "nothing to build in the frame";
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_TRUE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued);

    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
    m_cache->release(resolution.variant);
}

// Going to specialized_only drops the resolutions of stand-ins with no built variant; the next draw resolves them
// again, building the specialized variant synchronously.
TEST_F(Shader_variant_paths, draw_list_resolves_again_on_specialized_only)
{
    m_cache->set_build_executor(*m_executor, 1);
    m_cache->set_path(Shader_variant_path::generic_only);
    m_cache->frame_boundary(0);
    make_draw_list_scene();

    const std::array<uint8_t, 4> stand_in_texel = draw_frame();
    EXPECT_NE(stand_in_texel, c_clear_rgba8);
    EXPECT_EQ(m_draw_list_scene->get_resolution_counts().stand_in, 1u);

    m_cache->set_path(Shader_variant_path::specialized_only);
    frame_boundary();
    Draw_list_resolution_counts counts = m_draw_list_scene->get_resolution_counts();
    EXPECT_EQ(counts.held, 0u) << "the stand-in's resolution is dropped";

    EXPECT_EQ(draw_frame(), stand_in_texel);
    counts = m_draw_list_scene->get_resolution_counts();
    EXPECT_EQ(counts.held,     1u);
    EXPECT_EQ(counts.stand_in, 0u);
    const Shader_variant_counts cache_counts = m_cache->get_counts();
    EXPECT_EQ(cache_counts.published, 1u);
    EXPECT_EQ(cache_counts.stand_in,  0u);
}

// A saved edit turns a published entry back to its stand-in and queues it again; the replaced specialized object is
// retired, still allocated, and the rebuild publishes a new one (doc/erhe/shader_variants.md "Hot reload + invalidation").
TEST_F(Shader_variant_paths, stale_published_entry_returns_to_its_stand_in)
{
    use_shader_copy();
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    ASSERT_TRUE(resolution.stand_in);
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    ASSERT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    erhe::graphics::Reloadable_shader_stages* const old_specialized = listener.changes_seen.front().stages;
    ASSERT_NE(old_specialized, nullptr);
    listener.changes_seen.clear();

    const uint64_t generic_serial = resolution.stages->shader_stages.get_reload_serial();
    touch_standard_frag();
    ASSERT_TRUE(update_until_reloaded(resolution.stages, generic_serial)) << "the generic shader reloads in place";
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published) << "until the frame boundary";

    m_cache->frame_boundary(3);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    const Shader_variant_change change = listener.changes_seen.front();
    EXPECT_EQ(change.variant, resolution.variant);
    EXPECT_TRUE(change.stand_in);
    EXPECT_EQ(change.stages, resolution.stages);
    const Shader_variant_state state = m_cache->get_state(*resolution.variant);
    EXPECT_TRUE((state == Shader_variant_state::queued) || (state == Shader_variant_state::building)) << c_str(state);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages);
    EXPECT_FALSE(old_specialized->shader_stages.is_valid()) << "retired: invalidated, still allocated";
    listener.changes_seen.clear();

    m_cache->wait_for_builds();
    m_cache->frame_boundary(4);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    erhe::graphics::Reloadable_shader_stages* const new_specialized = listener.changes_seen.front().stages;
    ASSERT_NE(new_specialized, nullptr);
    EXPECT_NE(new_specialized, old_specialized) << "a rebuilt entry gets a new object";
    EXPECT_NE(new_specialized, resolution.stages);
    EXPECT_TRUE(new_specialized->shader_stages.is_valid());

    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);
}

// A build that started before the edit is discarded when it completes and the entry is queued again.
TEST_F(Shader_variant_paths, stale_build_in_flight_is_discarded)
{
    use_shader_copy();
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    ASSERT_TRUE(resolution.stand_in);
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr);

    Blocking_observer observer{&resolution.stages->shader_stages};
    device().add_render_pipeline_observer(observer);
    m_cache->frame_boundary(1);
    const bool blocked = observer.wait_blocked();
    if (blocked) {
        EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::building);
        const uint64_t generic_serial = resolution.stages->shader_stages.get_reload_serial();
        touch_standard_frag();
        EXPECT_TRUE(update_until_reloaded(resolution.stages, generic_serial));
    }
    observer.release();
    m_cache->wait_for_builds();
    device().remove_render_pipeline_observer(observer);
    ASSERT_TRUE(blocked) << "the build creates the pipeline of the recorded use";
    const erhe::graphics::Shader_stages* const discarded = observer.blocked_stages;

    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued) << "discarded, queued again";
    m_cache->frame_boundary(2);
    EXPECT_TRUE(listener.changes_seen.empty()) << "its draws kept the stand-in";
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    m_cache->frame_boundary(3);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    ASSERT_NE(listener.changes_seen.front().stages, nullptr);
    EXPECT_NE(&listener.changes_seen.front().stages->shader_stages, discarded) << "the discarded object stays allocated";

    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);
}

// A stale mark on a built entry at the frame boundary that applies specialized_only: its holders are on the stand-in,
// which that path does not draw, so they get a dropped change.
TEST_F(Shader_variant_paths, stale_built_entry_dropped_on_specialized_only)
{
    use_shader_copy();
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    ASSERT_TRUE(resolution.stand_in);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    ASSERT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);

    const uint64_t generic_serial = resolution.stages->shader_stages.get_reload_serial();
    touch_standard_frag();
    ASSERT_TRUE(update_until_reloaded(resolution.stages, generic_serial));
    m_cache->set_path(Shader_variant_path::specialized_only);
    m_cache->frame_boundary(2);

    ASSERT_EQ(listener.changes_seen.size(), 1u);
    EXPECT_EQ(listener.changes_seen.front().variant, resolution.variant);
    EXPECT_EQ(listener.changes_seen.front().kind, Shader_variant_change_kind::dropped);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::unbuilt);

    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);
}

// Destroying a Base_render_pipeline with a recorded use does not wait for a build that is creating a pipeline on
// another base; the build then skips the destroyed base's use.
TEST_F(Shader_variant_paths, destroyed_base_does_not_wait_for_a_build)
{
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    std::unique_ptr<erhe::graphics::Base_render_pipeline> other_pipeline = make_base_pipeline("shader variant paths other");
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr); // the first use: the build blocks in its pipeline
    ASSERT_NE(draw_pipeline_on(*other_pipeline, resolution.stages), nullptr);

    Blocking_observer observer{&resolution.stages->shader_stages};
    device().add_render_pipeline_observer(observer);
    m_cache->frame_boundary(1);
    const bool blocked = observer.wait_blocked();

    std::mutex              mutex;
    std::condition_variable destroyed_changed;
    bool                    destroyed = false;
    std::thread destroyer{
        [&]() {
            other_pipeline.reset();
            const std::lock_guard<std::mutex> lock{mutex};
            destroyed = true;
            destroyed_changed.notify_all();
        }
    };
    bool destroyed_while_blocked = false;
    {
        std::unique_lock<std::mutex> lock{mutex};
        destroyed_while_blocked = destroyed_changed.wait_for(lock, std::chrono::seconds{10}, [&]() { return destroyed; });
    }
    observer.release();
    destroyer.join();
    m_cache->wait_for_builds();
    device().remove_render_pipeline_observer(observer);
    ASSERT_TRUE(blocked);
    EXPECT_TRUE(destroyed_while_blocked) << "the destroy waited for the build";
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    m_cache->release(resolution.variant);
}

// A generic shader whose first build fails is built again when its sources change; its holders switch to it.
TEST_F(Shader_variant_paths, failed_generic_rebuilds_after_a_fix)
{
    use_shader_copy();
    const std::string good_source = read_standard_frag();
    ASSERT_FALSE(good_source.empty());
    write_standard_frag(good_source + "\nthis line does not compile;\n");
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_EQ(resolution.stages, nullptr) << "the generic shader failed";

    write_standard_frag(good_source);
    erhe::graphics::Shader_monitor& monitor = device().get_shader_monitor();
    erhe::graphics::Reloadable_shader_stages* rebuilt = nullptr;
    uint64_t frame = 1;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while ((rebuilt == nullptr) && (std::chrono::steady_clock::now() < deadline)) {
        monitor.update_once_per_frame();
        m_cache->frame_boundary(frame++);
        for (const Shader_variant_change& change : listener.changes_seen) {
            if ((change.variant == resolution.variant) && change.stand_in && (change.stages != nullptr)) {
                rebuilt = change.stages;
            }
        }
        std::this_thread::yield();
    }
    ASSERT_NE(rebuilt, nullptr) << "the holder switches to the rebuilt generic shader";
    EXPECT_TRUE(rebuilt->shader_stages.is_valid());
    m_cache->wait_for_builds();
    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);

    make_draw_list_scene();
    EXPECT_NE(draw_frame(), c_clear_rgba8) << "the key draws";
}

// A specialized variant that fails to build in the background is failed, keeps its stand-in, and logs one warning;
// the device's shader error callback is not called (D13.2, D13.3).
TEST_F(Shader_variant_paths, failed_specialized_variant_is_captured)
{
    use_shader_copy();
    write_standard_frag(read_standard_frag() + "\n#if !defined(ERHE_GENERIC)" + std::string{c_broken_line} + "#endif\n");
    Shader_error_callback_counter callback_counter{device()};
    const Log_capture             log_capture{"erhe.scene_renderer.startup"};
    use_generic_then_specialized();

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr) << "the generic shader builds";
    ASSERT_TRUE(resolution.stand_in);
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    m_cache->wait_for_builds();

    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::failed);
    EXPECT_EQ(m_cache->get_counts().failed, 1u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages) << "its draws keep the stand-in";
    EXPECT_EQ(callback_counter.get_count(), 0);
    EXPECT_EQ(log_capture.count(c_specialized_failed_log), 1u);
    EXPECT_EQ(log_capture.count("GLSL compilation failed"), 1u) << "the warning carries the compile log";
    m_cache->release(resolution.variant);
}

// A synchronous specialized build that fails (specialized_only) is failed and not built again at each resolution.
TEST_F(Shader_variant_paths, failed_synchronous_specialized_variant_is_captured)
{
    use_shader_copy();
    write_standard_frag(read_standard_frag() + std::string{c_broken_line});
    Shader_error_callback_counter callback_counter{device()};
    const Log_capture             log_capture{"erhe.scene_renderer.startup"};

    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get_counts().failed, 1u);
    EXPECT_EQ(callback_counter.get_count(), 0);
    EXPECT_EQ(log_capture.count(c_specialized_failed_log), 1u) << "built once";
}

// A draw list holds a failed synchronous build; the edit that fixes the source drops it and the next draw builds it.
TEST_F(Shader_variant_paths, draw_list_resolves_again_after_a_fixed_synchronous_failure)
{
    use_shader_copy();
    const std::string good_source = read_standard_frag();
    ASSERT_FALSE(good_source.empty());
    write_standard_frag(good_source + std::string{c_broken_line});
    make_draw_list_scene();

    EXPECT_EQ(draw_frame(0), c_clear_rgba8) << "the failed key draws nothing";
    EXPECT_EQ(m_draw_list_scene->get_resolution_counts().held, 1u) << "the failure is held";
    EXPECT_EQ(m_cache->get_counts().failed, 1u);

    write_standard_frag(good_source);
    erhe::graphics::Shader_monitor& monitor = device().get_shader_monitor();
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while ((m_draw_list_scene->get_resolution_counts().held != 0) && (std::chrono::steady_clock::now() < deadline)) {
        monitor.update_once_per_frame();
        frame_boundary();
        std::this_thread::yield();
    }
    ASSERT_EQ(m_draw_list_scene->get_resolution_counts().held, 0u) << "the fix drops the failed resolution";
    EXPECT_NE(draw_frame(), c_clear_rgba8) << "the next draw builds the fixed source";
    const Draw_list_resolution_counts counts = m_draw_list_scene->get_resolution_counts();
    EXPECT_EQ(counts.held,     1u);
    EXPECT_EQ(counts.stand_in, 0u);
    EXPECT_EQ(m_cache->get_counts().failed,    0u);
    EXPECT_EQ(m_cache->get_counts().published, 1u);
}

// A generic shader that fails to build logs one error and draws with the error shader; the callback is not called.
TEST_F(Shader_variant_paths, failed_generic_is_captured)
{
    use_shader_copy();
    write_standard_frag(read_standard_frag() + std::string{c_broken_line});
    Shader_error_callback_counter callback_counter{device()};
    const Log_capture             log_capture{"erhe.scene_renderer.startup"};
    use_generic_then_specialized();

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_EQ(resolution.stages, nullptr) << "the generic shader failed";
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
    EXPECT_EQ(callback_counter.get_count(), 0);
    EXPECT_EQ(log_capture.count(c_generic_failed_log), 1u);
    // Its specialized entry is queued as usual (D13.1) and fails too.
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::failed);
    EXPECT_EQ(log_capture.count(c_specialized_failed_log), 1u);
    EXPECT_EQ(log_capture.count("GLSL compilation failed"), 2u) << "each line carries its compile log";
    m_cache->release(resolution.variant);
}

// A broken edit of a built generic shader fails its hot reload without calling the callback (D13.3, D14.1).
TEST_F(Shader_variant_paths, broken_edit_of_generic_is_captured)
{
    use_shader_copy();
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    m_cache->stop_builds();

    Shader_error_callback_counter callback_counter{device()};
    const Log_capture             log_capture{"erhe.graphics.shader_monitor"};
    const uint64_t generic_serial = resolution.stages->shader_stages.get_reload_serial();
    write_standard_frag(read_standard_frag() + std::string{c_broken_line});
    erhe::graphics::Shader_monitor& monitor = device().get_shader_monitor();
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while ((log_capture.count("Shader reload FAIL") == 0) && (std::chrono::steady_clock::now() < deadline)) {
        monitor.update_once_per_frame();
        std::this_thread::yield();
    }
    EXPECT_EQ(log_capture.count("Shader reload FAIL"), 1u);
    EXPECT_EQ(log_capture.count("GLSL compilation failed"), 1u) << "the warning carries the compile log";
    EXPECT_EQ(callback_counter.get_count(), 0);
    EXPECT_FALSE(resolution.stages->shader_stages.is_valid());
    EXPECT_EQ(resolution.stages->shader_stages.get_reload_serial(), generic_serial);
    m_cache->release(resolution.variant);
}

// Entries held before the executor is set are queued by set_build_executor().
TEST_F(Shader_variant_paths, executor_set_later_queues_held_entries)
{
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::unbuilt) << "no executor";

    m_cache->set_build_executor(*m_executor, 1);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    m_cache->release(resolution.variant);
}

// Under collect, an existing entry that specialized_only would build is recorded, not built.
TEST_F(Shader_variant_paths, collect_records_unbuilt_entry_on_specialized_only)
{
    m_cache->set_build_executor(*m_executor, 1);
    m_cache->set_path(Shader_variant_path::generic_only);
    m_cache->frame_boundary(0);
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);
    m_cache->release(resolution.variant);
    m_cache->set_path(Shader_variant_path::specialized_only);
    m_cache->frame_boundary(1);

    m_cache->begin_collect();
    const erhe::graphics::Reloadable_shader_stages* const stages = m_cache->get(make_key(), &vertex_input().vertex_format);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    EXPECT_EQ(stages, nullptr);
    EXPECT_EQ(requests.size(), 1u);
    EXPECT_EQ(m_cache->get_counts().published, 0u) << "nothing compiled while collecting";
}

// A key a specialized_keys collect requests builds its variant, not the generic shader, and stays on it.
TEST_F(Shader_variant_paths, specialized_keys_entry_stays_specialized)
{
    m_cache->set_build_executor(*m_executor, 1);
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);

    m_cache->begin_collect(Shader_variant_collect_mode::specialized_keys);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 1u);
    EXPECT_EQ(requests[0].kind, Shader_variant_request_kind::specialized);

    m_cache->build_request(requests[0]);
    const Shader_variant_resolution resolution = m_cache->request(make_key(), &vertex_input().vertex_format, Shader_variant_need::scene);
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_FALSE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages) << "a later resolution creates no generic";
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.generic, 0u);
    EXPECT_EQ(counts.published, 1u);
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u) << "no background build";

    // A key first needed after the walk resolves on the generic path as before.
    Shader_key other_key = make_key();
    other_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);
    const Shader_variant_resolution other = m_cache->request(other_key, &vertex_input().vertex_format, Shader_variant_need::scene);
    EXPECT_TRUE(other.stand_in);
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages) << "the specialized entry stays specialized";

    // A path switch leaves the entry on its specialized variant, as for an entry made under specialized_only.
    m_cache->set_path(Shader_variant_path::generic_only);
    m_cache->frame_boundary(2);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages);
    m_cache->set_path(Shader_variant_path::specialized_only);
    m_cache->frame_boundary(3);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages);
}

// A generic key asked for two specialized keys stays one generic request.
TEST_F(Shader_variant_paths, shared_generic_key_is_one_request)
{
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);
    Shader_key other_key = make_key();
    other_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);
    ASSERT_TRUE(make_generic_key(make_key(), &vertex_input().vertex_format) == make_generic_key(other_key, &vertex_input().vertex_format));

    m_cache->begin_collect();
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(other_key,  &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 1u);
    EXPECT_EQ(requests[0].kind, Shader_variant_request_kind::generic);
}

// A later walk (a scene walk) records no key whose generic shader is built: the key resolves on it while collecting.
TEST_F(Shader_variant_paths, collect_resolves_key_under_built_generic)
{
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);
    Shader_key other_key = make_key();
    other_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);

    m_cache->begin_collect();
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(other_key,  &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 1u);
    m_cache->build_request(requests[0]);
    ASSERT_EQ(m_cache->get_counts().generic, 1u);

    Shader_key third_key = make_key();
    third_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 2u);
    ASSERT_TRUE(make_generic_key(make_key(), &vertex_input().vertex_format) == make_generic_key(third_key, &vertex_input().vertex_format));
    m_cache->begin_collect();
    const Shader_variant_resolution resolution = m_cache->request(third_key, &vertex_input().vertex_format, Shader_variant_need::scene);
    const std::vector<Shader_variant_request> later_requests = m_cache->end_collect();
    EXPECT_TRUE(later_requests.empty()) << "a key under a built generic is not built";
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_TRUE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
}

// A collect of specialized_keys requests every key specialized on generic_then_specialized, shared generic keys too.
TEST_F(Shader_variant_paths, specialized_keys_collect_builds_no_generic)
{
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);
    Shader_key other_key = make_key();
    other_key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 1u);

    m_cache->begin_collect(Shader_variant_collect_mode::specialized_keys);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(other_key,  &vertex_input().vertex_format), nullptr);
    EXPECT_EQ(m_cache->get(other_key,  &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 2u);
    for (const Shader_variant_request& request : requests) {
        EXPECT_EQ(request.kind, Shader_variant_request_kind::specialized);
        m_cache->build_request(request);
    }
    const Shader_variant_resolution resolution = m_cache->request(other_key, &vertex_input().vertex_format, Shader_variant_need::scene);
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_FALSE(resolution.stand_in);
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.generic, 0u);
    EXPECT_EQ(counts.published, 2u);
}

// The collect gate is the collecting thread's: a resolution on another thread meanwhile builds as usual.
TEST_F(Shader_variant_paths, collect_leaves_other_threads_alone)
{
    m_cache->set_path(Shader_variant_path::specialized_only);
    m_cache->frame_boundary(0);
    m_cache->begin_collect();
    const erhe::graphics::Reloadable_shader_stages* other_thread_stages = nullptr;
    std::thread other_thread{
        [this, &other_thread_stages]() {
            other_thread_stages = m_cache->get(make_key(), &vertex_input().vertex_format);
        }
    };
    other_thread.join();
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    EXPECT_NE(other_thread_stages, nullptr);
    EXPECT_TRUE(requests.empty());
    EXPECT_EQ(m_cache->get_counts().published, 1u);
}

// Two threads collect at once, each into its own requests; a frame batch's try_begin_collect() declines meanwhile.
TEST_F(Shader_variant_paths, collects_of_two_threads_are_separate)
{
    m_cache->set_path(Shader_variant_path::specialized_only);
    m_cache->frame_boundary(0);
    m_cache->begin_collect();
    std::vector<Shader_variant_request> other_requests;
    bool                                other_try{true};
    std::thread other_thread{
        [this, &other_requests, &other_try]() {
            other_try = m_cache->try_begin_collect(Shader_variant_collect_mode::specialized_keys);
            m_cache->begin_collect();
            EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
            other_requests = m_cache->end_collect();
        }
    };
    other_thread.join();
    EXPECT_FALSE(other_try);
    EXPECT_EQ(other_requests.size(), 1u);
    EXPECT_TRUE(m_cache->end_collect().empty());
    EXPECT_EQ(m_cache->get_counts().published, 0u) << "a collect builds nothing";
}

// The init walk's collect requests a generic key of one specialized key generic, as any other, on both generic paths.
TEST_F(Shader_variant_paths, generic_key_of_one_key_stays_generic)
{
    for (const Shader_variant_path path : {Shader_variant_path::generic_then_specialized, Shader_variant_path::generic_only}) {
        m_cache->set_path(path);
        m_cache->frame_boundary(0);
        m_cache->begin_collect();
        EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
        const std::vector<Shader_variant_request> requests = m_cache->end_collect();
        ASSERT_EQ(requests.size(), 1u);
        EXPECT_EQ(requests[0].kind, Shader_variant_request_kind::generic) << c_str(path);
    }
}

// A specialized_keys request whose variant fails has no stand-in: it fails as under specialized_only.
TEST_F(Shader_variant_paths, failed_specialized_keys_variant_is_captured)
{
    use_shader_copy();
    m_cache->set_path(Shader_variant_path::generic_then_specialized);
    m_cache->frame_boundary(0);
    m_cache->begin_collect(Shader_variant_collect_mode::specialized_keys);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    const std::vector<Shader_variant_request> requests = m_cache->end_collect();
    ASSERT_EQ(requests.size(), 1u);

    write_standard_frag(read_standard_frag() + std::string{c_broken_line});
    Shader_error_callback_counter callback_counter{device()};
    const Log_capture             log_capture{"erhe.scene_renderer.startup"};
    m_cache->build_request(requests[0]);
    EXPECT_EQ(m_cache->request(make_key(), &vertex_input().vertex_format, Shader_variant_need::scene).stages, nullptr);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), nullptr);
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.failed, 1u);
    EXPECT_EQ(counts.generic, 0u);
    EXPECT_EQ(callback_counter.get_count(), 0);
    EXPECT_EQ(log_capture.count(c_specialized_failed_log), 1u) << "built once";
}

// A translucent and an opaque key share one generic shader under a run-time blending mode: the build of each makes
// the pipelines of the uses whose blend state its draws take, classified by the state each use was created on.
TEST_F(Shader_variant_paths, translucent_key_builds_the_blended_uses)
{
    use_generic_then_specialized();
    erhe::primitive::Material translucent_material{std::string_view{"translucent"}};
    translucent_material.set_blending_mode(erhe::primitive::Material_blending_mode::alpha_blend);
    const Shader_key opaque_key      = make_key();
    const Shader_key translucent_key = Shader_key{}.derive(&translucent_material, &vertex_input().vertex_format, Vertex_space::node, Vertex_motion::rest);
    ASSERT_EQ(translucent_key.get_blending_class(), erhe::primitive::Blending_class::translucent);

    const Shader_variant_resolution opaque      = m_cache->acquire(opaque_key,      &vertex_input().vertex_format);
    const Shader_variant_resolution translucent = m_cache->acquire(translucent_key, &vertex_input().vertex_format);
    ASSERT_NE(opaque.stages, nullptr);
    ASSERT_NE(translucent.stages, nullptr);
    ASSERT_TRUE(opaque.stand_in);
    ASSERT_TRUE(translucent.stand_in);
    if (c_shader_axis_table.is_run_time(Shader_int::MATERIAL_BLENDING_MODE)) {
        EXPECT_EQ(opaque.stages, translucent.stages) << "one generic shader for both blending classes";
    }

    // A base that takes the draw's blend state, as the forward renderer's: one draw of each class.
    erhe::graphics::Base_render_pipeline_create_info base_create_info = m_pipeline->data;
    base_create_info.debug_label = erhe::utility::Debug_label{"shader variant paths draw blend"};
    base_create_info.color_blend = nullptr;
    erhe::graphics::Base_render_pipeline draw_blend_pipeline{device(), base_create_info};
    const Vertex_input_entry& entry = vertex_input();
    const auto make_use = [&](const erhe::graphics::Color_blend_state& color_blend) -> erhe::graphics::Render_pipeline_create_info {
        erhe::graphics::Render_pipeline_create_info create_info{
            .base          = draw_blend_pipeline.data,
            .vertex_input  = entry.vertex_input.get(),
            .vertex_format = &entry.vertex_format
        };
        create_info.base.color_blend = &color_blend;
        create_info.set_format(m_format);
        return create_info;
    };
    const erhe::graphics::Render_pipeline_create_info unblended_use = make_use(erhe::graphics::Color_blend_state::color_blend_disabled);
    const erhe::graphics::Render_pipeline_create_info blended_use   = make_use(erhe::graphics::Color_blend_state::color_blend_premultiplied);
    ASSERT_NE(draw_blend_pipeline.create_pipeline_like(unblended_use, &opaque.stages->shader_stages), nullptr);
    ASSERT_NE(draw_blend_pipeline.create_pipeline_like(blended_use, &translucent.stages->shader_stages), nullptr);

    Pipeline_recording_observer observer;
    device().add_render_pipeline_observer(observer);
    m_cache->frame_boundary(1);
    m_cache->wait_for_builds();
    m_cache->frame_boundary(2);
    device().remove_render_pipeline_observer(observer);
    ASSERT_EQ(m_cache->get_state(*opaque.variant),      Shader_variant_state::published);
    ASSERT_EQ(m_cache->get_state(*translucent.variant), Shader_variant_state::published);

    const erhe::graphics::Shader_stages* opaque_stages      = &m_cache->get(opaque_key,      &entry.vertex_format)->shader_stages;
    const erhe::graphics::Shader_stages* translucent_stages = &m_cache->get(translucent_key, &entry.vertex_format)->shader_stages;
    EXPECT_EQ(observer.count(translucent_stages, Pipeline_blend::blended),  1u) << "the translucent key's pipeline blends";
    EXPECT_EQ(observer.count(translucent_stages, Pipeline_blend::opaque), 0u) << "no opaque state pipeline for the translucent key";
    EXPECT_EQ(observer.count(opaque_stages,      Pipeline_blend::opaque), 1u) << "the opaque key's pipeline does not blend";
    EXPECT_EQ(observer.count(opaque_stages,      Pipeline_blend::blended),  0u) << "no blended pipeline for the opaque key";

    m_cache->release(opaque.variant);
    m_cache->release(translucent.variant);
}

} // namespace erhe::scene_renderer::test
