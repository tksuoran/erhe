#pragma once

#include "app_message.hpp"
#include "background_work.hpp"

#include "config/generated/shader_variant_path_setting.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <cstdint>

namespace erhe::graphics       { class Device; }
namespace erhe::scene_renderer {
    class Shader_variant_cache;
    enum class Shader_variant_path : uint8_t;
}
namespace tf                   { class Executor; }

namespace editor {

class App_message_bus;
class Executor_status;

// The path a setting selects; backend_default is the one place the per-backend default is chosen.
[[nodiscard]] auto resolve_shader_variant_path(Shader_variant_path_setting setting) -> erhe::scene_renderer::Shader_variant_path;

// Gives the editor's Shader_variant_cache its background builds, its path and its frame boundary
// (doc/erhe/shader_variants.md "Editor wiring").
class Shader_variant_service
{
public:
    // Main thread, before anything resolves a key: sets the executor, then the path, and applies the path.
    Shader_variant_service(
        erhe::scene_renderer::Shader_variant_cache& shader_variant_cache,
        erhe::graphics::Device&                     graphics_device,
        tf::Executor&                               background_executor,
        Executor_status&                            executor_status,
        App_message_bus&                            app_message_bus,
        erhe::scene_renderer::Shader_variant_path   path,
        int                                         build_count_setting,
        int                                         switch_limit_setting
    );
    ~Shader_variant_service() noexcept;
    Shader_variant_service(const Shader_variant_service&) = delete;
    auto operator=(const Shader_variant_service&) -> Shader_variant_service& = delete;
    Shader_variant_service(Shader_variant_service&&) = delete;
    auto operator=(Shader_variant_service&&) -> Shader_variant_service& = delete;

    // Main thread, at the edit; the next frame boundary applies it.
    void set_path(erhe::scene_renderer::Shader_variant_path path);
    // The path of the latest set_path().
    [[nodiscard]] auto get_path() const -> erhe::scene_renderer::Shader_variant_path;

    // Main thread, in kick_frame() after the render join and the shader monitor update.
    void frame_boundary();

    // Main thread, at shutdown before the executors, Mesh_memory and Program_interface are destroyed.
    void stop_builds();

private:
    [[nodiscard]] auto get_counts() const -> Background_work_counts;

    erhe::scene_renderer::Shader_variant_cache&                m_shader_variant_cache;
    erhe::graphics::Device&                                    m_graphics_device;
    erhe::scene_renderer::Shader_variant_path                  m_path;
    erhe::message_bus::Subscription<Close_scene_message>       m_close_scene_subscription;
    erhe::message_bus::Subscription<Graphics_settings_message> m_graphics_settings_subscription;
    Background_work_owner                                      m_background_work; // last: reads the cache
};

} // namespace editor
