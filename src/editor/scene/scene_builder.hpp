#pragma once

#include "brushes/brush_tool.hpp"
#include "physics/collision_generator.hpp"
#include "scene/make_mesh_config.hpp"

#include "erhe_item/scope.hpp"
#include "erhe_profile/profile.hpp"

#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

class btCollisionShape;

namespace tf {
    class Executor;
}
namespace GEO {
    class Mesh;
}
namespace erhe::graphics {
    class Buffer_transfer_queue;
    class Device;
}
namespace erhe::imgui {
    class Imgui_windows;
    class Imgui_renderer;
}
namespace erhe::physics {
    class ICollision_shape;
}
namespace erhe::primitive {
    class Build_info;
    class Material;
}
namespace erhe::rendergraph {
    class Rendergraph;
}
namespace erhe::scene {
    class Camera;
    class Light;
}
namespace erhe::scene_renderer {
    class Mesh_memory;
    class Shadow_renderer;
}

struct Scene_config;
struct Add_cameras_args;
struct Add_lights_args;
struct Add_room_args;

namespace editor {

class Brush;
class Brush_data;
class Brush_geometry_queue;
class Content_library;

class Depth_visualization_window;
class App_context;
class App_message_bus;
class App_rendering;
class App_scenes;
class App_settings;
class Fly_camera_tool;
class Json_library;
class Post_processing;
class Scene_root;
class Settings_window;
class Tools;
class Viewport_config_window;
class Viewport_scene_view;
class Scene_views;

class Scene_builder final
{
public:
    Scene_builder(
        const Scene_config&                scene_config,
        bool                               enable_post_processing,
        std::shared_ptr<Content_library>   content_library,
        App_context&                       app_context,
        App_settings&                      app_settings,
        erhe::scene_renderer::Mesh_memory& mesh_memory,
        tf::Executor&                      brush_geometry_executor
    );
    ~Scene_builder() noexcept;

    // Public API
    [[nodiscard]] auto get_scene_root() const -> std::shared_ptr<Scene_root>;

    // The content library the standard brushes are built into at editor init.
    // Shared with the default scene; used as the brush source when a new scene
    // is created (Scene_commands::create_new_scene, #259).
    [[nodiscard]] auto get_content_library() const -> std::shared_ptr<Content_library>;

    // The Scene_root is created later (by the scene.create startup command,
    // not at editor init), so Scene_builder is constructed with only the
    // content library (brushes are built into it eagerly) and the scene_root
    // is assigned here once it exists. Closing the target scene clears it
    // again (editor.cpp on_close_scene). The add_* methods re-target the
    // ACTIVE scene when one resolves (see resolve_scene_target) and refuse
    // (warn + return false) when no target scene exists at all -- they are
    // reachable at any time through the MCP scene.add_* commands and key
    // bindings, not just the guarded startup script.
    void set_scene_root(const std::shared_ptr<Scene_root>& scene_root);

    auto add_cameras        (const Add_cameras_args& args) -> bool;
    auto add_room           (const Add_room_args&    args) -> bool;
    auto add_lights         (const Add_lights_args&  args) -> bool;
    auto add_platonic_solids(const Make_mesh_config& config) -> bool;
    auto add_johnson_solids (const Make_mesh_config& config) -> bool;
    auto add_curved_shapes  (const Make_mesh_config& config) -> bool;
    auto add_torus_chain    (const Make_mesh_config& config, bool connected) -> bool;
    auto add_cubes          (glm::ivec3 shape, float scale, float gap) -> bool;

    // Resource registration / unregistration hooks driven by
    // Scene_builder_floor_resources_operation so undo of add_room()
    // tears down the floor brush, collision shape and material that
    // were created eagerly. Each call mutates m_floor_brushes /
    // m_collision_shapes / the material library under m_brush_mutex
    // and the content-library's own mutex. The Operation captures
    // the resource shared_ptrs at construction; remove_floor_resources
    // is idempotent if the resources are not present (returns false).
    void register_floor_resources(
        const std::shared_ptr<Brush>&                          brush,
        const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape,
        const std::shared_ptr<erhe::primitive::Material>&      material
    );
    void unregister_floor_resources(
        const std::shared_ptr<Brush>&                          brush,
        const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape,
        const std::shared_ptr<erhe::primitive::Material>&      material
    );

    // Test hooks: read-only size accessors used by the regression
    // test asserting that undo + redo of add_room does not leak.
    [[nodiscard]] auto floor_brushes_size   () const -> std::size_t;
    // True when the palette's brush geometry preparation queue has nothing
    // pending and no task in flight (doc/editor/brushes.md G5).
    [[nodiscard]] auto is_brush_geometry_idle() const -> bool;
    // At shutdown, before the executors are drained: drops the pending requests and refuses new ones.
    void stop_brush_geometry_queue();
    [[nodiscard]] auto collision_shapes_size() const -> std::size_t;

private:
    // Target resolution + guard for the public add_* entry points:
    // re-points m_scene_root at the active scene when one resolves, keeps
    // the current target otherwise. Returns false (with a warning naming
    // the refusing command) when no target scene exists at all.
    [[nodiscard]] auto resolve_scene_target(const char* command_name) -> bool;

    // A Camera and a Light are prims (doc/erhe/usd_compatibility_design.md C5), so
    // each maker returns the prim it made; it carries its own transform and
    // enters the scene as a child of the scene root.
    auto make_camera(
        std::string_view name,
        glm::vec3        position,
        glm::vec3        look_at,
        float            z_near,
        float            z_far,
        float            exposure,
        float            shadow_range
    ) -> std::shared_ptr<erhe::scene::Camera>;

    auto make_directional_light(
        std::string_view name,
        glm::vec3        position,
        glm::vec3        color,
        float            intensity,
        bool             cast_shadow
    ) -> std::shared_ptr<erhe::scene::Light>;

    auto make_spot_light(
        std::string_view name,
        glm::vec3        position,
        glm::vec3        direction,
        glm::vec3        color,
        float            intensity,
        glm::vec2        spot_cone_angle,
        bool             cast_shadow
    ) -> std::shared_ptr<erhe::scene::Light>;

    auto make_point_light(
        std::string_view name,
        glm::vec3        position,
        glm::vec3        color,
        float            intensity,
        bool             cast_shadow
    ) -> std::shared_ptr<erhe::scene::Light>;

    auto make_brush(erhe::Scope& scope, Brush_data&& brush_create_info) -> std::shared_ptr<Brush>;

    //// auto make_brush(
    ////     erhe::Scope&                       scope,
    ////     App_settings&                      app_settings,
    ////     erhe::scene_renderer::Mesh_memory& mesh_memory,
    ////     GEO::Mesh&&                        geo_mesh
    //// ) -> std::shared_ptr<Brush>;

    [[nodiscard]] auto build_info(erhe::scene_renderer::Mesh_memory& mesh_memory) -> erhe::primitive::Build_info;

    void animate_lights     (const double time_d);

    auto get_brushes() -> erhe::Scope&;

    // The brush makers below make_brushes() create every palette brush with a
    // Brush_data::geometry_generator and no geometry
    // (doc/editor/brushes.md G8), so make_brushes() builds no
    // mesh and uploads nothing: it names the brushes, places them in their
    // folders and returns. build_info() reads Mesh_memory vertex-input state,
    // so the Build_info is built once here and the makers receive it by const
    // reference instead of a Mesh_memory.
    void ensure_brushes             (float mass_scale, int detail);
    void make_brushes               (App_settings& app_settings, erhe::scene_renderer::Mesh_memory& mesh_memory);
    void make_platonic_solid_brushes(App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    void make_sphere_brushes        (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    [[nodiscard]] auto make_sphere_brush(App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info, glm::vec2 uv_scale) -> std::shared_ptr<Brush>;
    // The sphere brush of this texture coordinate scale, made on first use;
    // nullptr when the curved brushes were not made.
    [[nodiscard]] auto get_sphere_brush (glm::vec2 uv_scale) -> std::shared_ptr<Brush>;
    void make_torus_brushes         (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    void make_cylinder_brushes      (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    void make_cone_brushes          (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    void make_capsule_brushes       (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info);
    void make_json_brushes          (App_settings& app_settings, const erhe::primitive::Build_info& brush_build_info, const std::shared_ptr<const Json_library>& library);
    void make_mesh_nodes            (const Make_mesh_config& config, std::vector<std::shared_ptr<Brush>>& brushes);

    App_context&          m_context;
    const Scene_config&   m_scene_config;
    bool                  m_enable_post_processing;

    // The preparation queue of the palette brushes
    // (doc/editor/brushes.md G5). Declared before the brushes so
    // that it is destroyed after them (G6): its destructor only stops the
    // queue, and a task still in flight keeps the shared state alive on its
    // own.
    std::unique_ptr<Brush_geometry_queue> m_brush_geometry_queue;

    // Self owned parts
    ERHE_PROFILE_MUTEX(std::mutex,      m_brush_mutex);
    // shared_ptr so Scene_builder_floor_resources_operation can hold a
    // co-owning reference for undo-time re-registration.
    std::vector<std::shared_ptr<Brush>> m_floor_brushes;
    std::unique_ptr<Brush>              m_table_brush;
    std::vector<std::shared_ptr<Brush>> m_platonic_solids;
    std::vector<std::shared_ptr<Brush>> m_johnson_solids;
    // One sphere brush per texture coordinate scale used (Make_mesh_config::sphere_uv_scale).
    std::vector<std::pair<glm::vec2, std::shared_ptr<Brush>>> m_sphere_brushes;
    std::shared_ptr<Brush>              m_torus_brush;
    std::shared_ptr<Brush>              m_cylinder_brush[2];
    std::shared_ptr<Brush>              m_cone_brush;
    std::shared_ptr<Brush>              m_capsule_brush;

    std::vector<std::shared_ptr<erhe::physics::ICollision_shape>> m_collision_shapes;

    std::shared_ptr<erhe::Scope> m_platonic_solids_folder;
    std::shared_ptr<erhe::Scope> m_johnson_solids_folder;

    // The polyhedron source of the Johnson solid brushes. Read-only after
    // construction and shared with every Johnson brush's geometry generator,
    // which may run long after make_brushes() returned
    // (doc/editor/brushes.md G7, G8).
    std::shared_ptr<const Json_library> m_json_library;

    // Brushes are created in the Scene_builder constructor and their
    // generators read these defaults by value at that point
    // (doc/editor/brushes.md G7). ensure_brushes() guards on m_brushes_built and is
    // therefore a no-op for any later scene.add_* invocation -- the args
    // it passes for mass_scale / detail are ignored.
    float m_mass_scale    {1.0f};
    int   m_detail        {4};
    bool  m_brushes_built {false};

    // Content library holds the brushes/materials and outlives any scene_root.
    // Set at construction; the scene_root below is assigned later by
    // set_scene_root() once the scene.create startup command builds it.
    std::shared_ptr<Content_library>     m_content_library;

    // Output
    std::shared_ptr<Scene_root>          m_scene_root;
};

}
