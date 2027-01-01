#pragma once

#include "operations/operation.hpp"

#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_scene/mesh.hpp"

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

namespace erhe::geometry {
    class Geometry;
}
namespace erhe {
    class Item_base;
}
namespace erhe::scene {
    class Mesh;
    class Xformable; using Node = Xformable;
}

namespace editor {

class App_context;

class Mesh_operation_parameters
{
public:
    App_context&                context;
    erhe::primitive::Build_info build_info;
    std::optional<glm::mat4>    transform{};

    // Content items only (no hotbar etc.): filtered on the main thread, which owns the item flags. A worker reads this list.
    std::vector<std::shared_ptr<erhe::Item_base>> items{};

    // Per-Geometry selected-facet snapshot, taken on the main thread from the
    // Mesh_component_selection store (which must not be read from the async worker
    // thread). Keyed by the Geometry the facet indices index into; a selection-aware
    // operation (e.g. Catmull-Clark) looks up the geometry it is about to process and
    // restricts the topology change to those facets. Empty / missing => whole mesh.
    std::unordered_map<const erhe::geometry::Geometry*, std::set<GEO::index_t>> selected_facets{};

    // Per-Geometry component-selection snapshot (whichever component type the active
    // mesh-component mode selects: vertices, facets, or edges), taken on the main
    // thread alongside selected_facets. A selection-aware topology operation remaps
    // these source components to the components it produces, so the selection follows
    // the geometry change to the newly created components. Keyed by Geometry identity;
    // empty / missing => nothing to remap.
    std::unordered_map<const erhe::geometry::Geometry*, erhe::geometry::operation::Geometry_component_selection> component_selection{};

    // std::function<
    //     bool(
    //         const std::shared_ptr<erhe::Item_base>& item
    //     )
    // >                           make_entry_filter;

    std::function<
        void (
            erhe::scene::Node*,
            Mesh_operation_parameters&
        )
    >                           make_entry_node_callback{};

    // std::function<
    //     void (
    //         const std::shared_ptr<erhe::scene::Node>&,
    //         Compound_operation::Parameters&
    //     )
    // >                           make_operations_result_callback;
};

// What a geometry operation may read of the mesh it works on: captured under the scene lock,
// since the operation itself runs without it.
class Mesh_operation_source
{
public:
    std::string                     name;
    glm::mat4                       world_from_node{1.0f};
    glm::mat4                       node_from_world{1.0f};
    std::optional<glm::mat4>        transform{};             // Mesh_operation_parameters::transform of this node
    const erhe::geometry::Geometry* scene_geometry{nullptr}; // identity only: the operation reads a copy
    erhe::primitive::Normal_style   normal_style{erhe::primitive::Normal_style::corner_normals}; // as the primitive is shown
};

class Mesh_operation : public Operation
{
public:
    class Entry
    {
    public:
        // TODO consider keeping node always alive using std::shared_ptr<erhe::scene::Node> node;
        std::shared_ptr<erhe::scene::Mesh> scene_mesh;

        // The physics state of the node for this version of the mesh: the
        // collision shape built for it and the key value that says whether it
        // carries a body at all. Restoring a version writes both, so the
        // operation stays one undo entry
        // (doc/erhe/property_system.md section 4.26).
        class Version
        {
        public:
            std::shared_ptr<erhe::physics::ICollision_shape> collision_shape{};
            erhe::physics::Motion_mode                       motion_mode{erhe::physics::Motion_mode::e_none};
            std::vector<erhe::scene::Mesh_primitive>         primitives{};
            // The world scale collision_shape already carries (Node_physics_system::get_source_scale()).
            glm::vec3                                        collision_shape_scale{1.0f};
        };
        Version before{};
        Version after{};

        // Post-operation mesh-component selection for one result primitive: the
        // components the operation produced from this mesh's selected source
        // components, addressed against the result Geometry. Installed into the
        // Mesh_component_selection store by execute() so the selection follows the
        // topology change. primitive_index indexes the post-swap primitive list
        // (i.e. after.primitives). Only present when this primitive carried a live
        // component selection that mapped to a non-empty result.
        class Selection_remap
        {
        public:
            std::size_t                                            primitive_index{0};
            std::shared_ptr<erhe::geometry::Geometry>              after_geometry{};
            erhe::geometry::operation::Geometry_component_selection components{};
        };
        std::vector<Selection_remap> selection_remaps{};
    };

    explicit Mesh_operation(Mesh_operation_parameters&& parameters);
    ~Mesh_operation() noexcept override;

    // Implements Operation
    void execute (App_context& context)  override;
    void undo    (App_context& context)  override;

    // Public API
    // The physics state of `node` as the operation found it: the collision
    // shape its scene's system holds and the key value, so a version can be
    // restored whole.
    [[nodiscard]] static auto capture_physics(const erhe::scene::Node& node) -> Entry::Version;
    // Writes a captured version's physics state back onto `node`: the shape
    // first, then the key value, so a body is never made from a stale shape.
    static void restore_physics(erhe::scene::Node& node, const Entry::Version& version);
    // The convex hull collision shape of a geometry's vertices; empty when the
    // geometry has no volume (make_convex_hull() logs the reason).
    [[nodiscard]] static auto make_convex_hull_collision_shape(const erhe::geometry::Geometry& geometry) -> std::shared_ptr<erhe::physics::ICollision_shape>;

    void add_entry   (Entry&& entry);

    // Most general form. The geometry operation additionally receives the
    // selected-facet set for the geometry it is processing (nullptr when the mesh
    // has no live component selection), so a selection-aware operation can restrict
    // its topology change to those facets. It also receives a source component
    // selection to remap (nullptr when none) and a destination component selection to
    // fill with the components produced from it, so the mesh-component selection can
    // follow the topology change. The other make_entries overloads delegate here,
    // passing nullptr for all three.
    void make_entries(
        std::function<
            void(
                const erhe::geometry::Geometry&                               before_geometry,
                erhe::geometry::Geometry&                                     after_geometry,
                const Mesh_operation_source&                                  source,
                const std::set<GEO::index_t>*                                 selected_facets,
                const erhe::geometry::operation::Geometry_component_selection* remap_source,
                erhe::geometry::operation::Geometry_component_selection*       remap_destination
            )
        > geometry_operation
    );
    void make_entries(
        std::function<
            void(
                const erhe::geometry::Geometry& before_geometry,
                erhe::geometry::Geometry&       after_geo_mesh,
                const Mesh_operation_source&    source
            )
        > geometry_operation
    );
    void make_entries(
        std::function<
            void(
                const erhe::geometry::Geometry& before_geo_mesh,
                erhe::geometry::Geometry&       after_geo_mesh
            )
        > geometry_operation
    );

protected:
    auto describe_entries() const -> std::string;

    Mesh_operation_parameters m_parameters;
    std::vector<Entry>        m_entries;
    // make_entries() wraps the geometry-operation callback in
    // erhe::geometry::geogram_lock() by default, because most operation
    // implementations reach Geogram algorithms without locking themselves.
    // An operation whose implementation takes the lock internally exactly
    // where Geogram is involved (e.g. Make_atlas_operation - make_atlas
    // locks only its Geogram-parameterizer branch, so per-facet unwraps of
    // different meshes run in parallel on worker threads) sets this false
    // in its constructor BEFORE calling make_entries().
    bool                      m_callback_requires_geogram_lock{true};
    // What make_entries() does to each result, and the normals it shows (none: as its source). Set before make_entries().
    uint64_t                                     m_result_process_flags;
    std::optional<erhe::primitive::Normal_style> m_result_normal_style{};

private:
    class Captured_primitive
    {
    public:
        Mesh_operation_source                        source;
        std::shared_ptr<erhe::geometry::Geometry>    geometry;
        std::shared_ptr<erhe::primitive::Material>   material;
        std::optional<erhe::primitive::Lod_settings> lod_settings;
        erhe::primitive::Normal_style                normal_style;
    };
    class Captured_mesh
    {
    public:
        Entry                           entry;
        std::vector<Captured_primitive> primitives{};
    };

    // Reads the meshes of the items under the scene lock; false when there is nothing to work on.
    [[nodiscard]] auto capture_meshes(std::vector<Captured_mesh>& out_meshes) -> bool;

    void make_entry(
        Captured_mesh& captured_mesh,
        const std::function<
            void(
                const erhe::geometry::Geometry&,
                erhe::geometry::Geometry&,
                const Mesh_operation_source&,
                const std::set<GEO::index_t>*,
                const erhe::geometry::operation::Geometry_component_selection*,
                erhe::geometry::operation::Geometry_component_selection*
            )
        >& geometry_operation
    );
};

}
