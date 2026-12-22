#pragma once

#include "renderers/composer.hpp"
#include "scene/scene_view.hpp"

#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace erhe::graphics {
    class Command_buffer;
    class Render_pass;
    class Device;
    class Texture;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}
namespace erhe::primitive { class Material; }
namespace erhe::renderer  { class Light_projections; }
namespace erhe::scene {
    class Camera;
    class Light;
    class Mesh;
    class Xformable; using Node = Xformable;
}
namespace erhe::dataformat { class Vertex_format; }
namespace erhe::scene_renderer {
    class Forward_renderer;
    class Mesh_memory;
}

namespace editor {

class App_context;
class App_rendering;
class Content_library;
class Programs;
class Scene_root;
class Tools;

class Scene_preview : public Scene_view
{
public:
    Scene_preview(
        erhe::graphics::Device&         graphics_device,
        erhe::graphics::Command_buffer& init_command_buffer,
        App_context&                    app_context
    );
    ~Scene_preview() noexcept;

    // Implements Scene_view
    auto get_camera           () const -> std::shared_ptr<erhe::scene::Camera>           override;
    auto get_projection_scale(float view_distance) const -> float                                          override;
    auto get_rendergraph_node ()       -> erhe::rendergraph::Rendergraph_node*           override;
    auto get_light_projections() const -> const erhe::scene_renderer::Light_projections* override;
    auto get_shadow_texture   () const -> erhe::graphics::Texture*                       override;
    [[nodiscard]] auto get_light_count_limits () const -> erhe::scene_renderer::Light_count_limits;

    // Public API
    [[nodiscard]] auto get_content_library() -> std::shared_ptr<Content_library>;

    void resize                 (int width, int height);
    void set_color_texture      (const std::shared_ptr<erhe::graphics::Texture>& color_texture);
    // Lets go of the external color texture so it can return to its pool; the render pass is kept for the same texture.
    void release_color_texture  ();
    void set_color_texture_layer(unsigned int layer);
    void set_clear_color        (glm::vec4 clear_color);
    void update_rendertarget    (erhe::graphics::Device& graphics_device);

    // The preview roots are not in App_scenes::m_scene_roots, so they run
    // their own step 2 of the material schedule
    // (doc/erhe/draw_list_material_set.md D6) - sync, flush, update - at each
    // render entry point rather than in the tick. They are re-rendered
    // several times per frame with a different material each time, and the
    // flush is load-bearing: the per-thumbnail set_primitive_material()
    // ENQUEUES its reference, and applying it before the update is what makes
    // the set carry this thumbnail's material rather than the previous one's.
    void update_material_set    (erhe::graphics::Command_buffer& command_buffer);
    // Applies the preview scene's queued material membership changes (the
    // per-object lists the mesh material hooks enqueue) without touching the
    // GPU copy. update_material_set() does this before its GPU update; a
    // handler that unbinds a material outside a render (scene close, items
    // removed) calls this so the set lets the material go right away - the
    // preview scene is not among the scenes App_scenes flushes per frame,
    // so nothing else applies the queue before the next render, which a
    // preview rendered once (MCP assign_mesh_material) never gets.
    void flush_material_membership();

    // Init-time prewarm. Drives Forward_renderer::prewarm_standard_variants
    // against this preview's own scene_root + content_library, so the
    // first time the user opens the preview window does not pay for
    // glslang -> SPIR-V compile of the standard variants for the
    // preview's specific (Light_layer, content-library materials,
    // single-view view_count=0) combination. Pipelines targeted are
    // m_render_pipeline_states; the bucket+extra_materials walk uses
    // mesh_memory.vertex_format as the fallback. Safe to call before
    // update_rendertarget has built the offscreen render pass -- this
    // only populates the shader-module cache, not the per-render-pass
    // VkPipeline cache.
    void prewarm_variants(erhe::scene_renderer::Forward_renderer& forward_renderer);

    // Drops the cached depth textures; they are made again on demand.
    void release_depth_textures();

protected:
    class Depth_cache_entry
    {
    public:
        std::unique_ptr<erhe::graphics::Texture> texture;
        std::uint64_t                            last_use{0};
    };

    // One depth texture per size, least recently used replaced; covers the preview classes 64 to 2048 and the thumbnail sizes.
    auto get_depth_texture(erhe::graphics::Device& graphics_device) -> erhe::graphics::Texture*;

    App_context&                                       m_context;
    bool                                               m_y_flip;
    int                                                m_width{0};
    int                                                m_height{0};
    glm::vec4                                          m_clear_color{0.5f, 0.5f, 0.5f, 0.0f};
    bool                                               m_use_external_color_texture{false};
    erhe::dataformat::Format                           m_color_format;
    std::shared_ptr<erhe::graphics::Texture>           m_color_texture;
    std::weak_ptr<erhe::graphics::Texture>             m_color_texture_ref; // the texture of m_render_pass
    unsigned int                                       m_color_texture_layer{0};
    erhe::dataformat::Format                           m_depth_format;
    std::array<Depth_cache_entry, 12>                  m_depth_cache;
    std::uint64_t                                      m_depth_use_counter{0};
    erhe::graphics::Texture*                           m_depth_texture{nullptr}; // an entry of m_depth_cache
    std::shared_ptr<erhe::graphics::Render_pass>       m_render_pass;
    erhe::scene_renderer::Light_projections            m_light_projections;
    erhe::graphics::Base_render_pipeline               m_render_pipeline;
    std::vector<erhe::graphics::Base_render_pipeline*> m_render_pipelines;
    Composer                                           m_composer;
    std::shared_ptr<Scene_root>                        m_scene_root_shared;
    std::shared_ptr<erhe::scene::Camera>               m_camera;
    std::shared_ptr<Content_library>                   m_content_library;
    std::shared_ptr<erhe::graphics::Texture>           m_shadow_texture;
};

}
