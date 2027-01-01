#pragma once

#include "erhe_geometry/operation/csg/boolean_mode.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include <geogram/mesh/mesh.h>

#include <set>
#include <utility>
#include <vector>
#include <unordered_map>

namespace erhe::geometry::operation {

class Pair_hash {
public:
    template <typename T1, typename T2>
    auto operator() (const std::pair<T1, T2>& p) const -> std::size_t {
        std::size_t hash1 = std::hash<T1>{}(p.first);
        std::size_t hash2 = std::hash<T2>{}(p.second);
        return hash1 ^ (hash2 << 1);
    }
};

// A set of mesh sub-components addressed by GEO indices into one Geometry's
// GEO::Mesh: vertex indices, facet indices, and canonical (min, max) edge keys.
// Used to carry a component selection through an operation so it can be remapped
// from the source mesh to the components the operation produces.
class Geometry_component_selection
{
public:
    std::set<GEO::index_t>                          vertices;
    std::set<GEO::index_t>                          facets;
    std::set<std::pair<GEO::index_t, GEO::index_t>> edges; // canonical: first < second

    [[nodiscard]] auto is_empty() const -> bool
    {
        return vertices.empty() && facets.empty() && edges.empty();
    }
};

// In/out pair handed to a selection-aware operation: source carries the components
// selected on the source mesh; destination receives the components they map to on
// the operation's result. Both pointers must be non-null for remapping to happen.
class Component_remap
{
public:
    const Geometry_component_selection* source     {nullptr};
    Geometry_component_selection*       destination{nullptr};
};

// Tracks weighted provenance from source elements to destination elements.
// Each destination element can have multiple source elements with weights.
// Used for attribute interpolation (positions, normals, texcoords, etc.).
class Source_table
{
public:
    void add(GEO::index_t dst_index, float weight, GEO::index_t src_index);
    void resize(std::size_t count);
    [[nodiscard]] auto get(GEO::index_t dst_index) const -> const std::vector<std::pair<float, GEO::index_t>>&;
    [[nodiscard]] auto size() const -> std::size_t;
    [[nodiscard]] auto data() -> std::vector<std::vector<std::pair<float, GEO::index_t>>>&;

private:
    std::vector<std::vector<std::pair<float, GEO::index_t>>> m_entries;
};

// While one lives, the operations of its thread give their new facets the tag of the operation also when the source has
// no tags (doc/erhe/geometry.md "Facet tags"). The booleans are not among them.
class Tag_new_facets_scope
{
public:
    Tag_new_facets_scope();
    ~Tag_new_facets_scope() noexcept;
    Tag_new_facets_scope(const Tag_new_facets_scope&) = delete;
    auto operator=(const Tag_new_facets_scope&) -> Tag_new_facets_scope& = delete;
};

// Whether an operation on this source tags its new facets: the source has tags, or a Tag_new_facets_scope lives.
[[nodiscard]] auto tags_new_facets(const Geometry& source) -> bool;

class Geometry_operation
{
public:
    Geometry_operation(const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination)
        : source          {source}
        , destination     {destination}
        , source_mesh     {source.get_mesh()}
        , destination_mesh{destination.get_mesh()}
    {
        destination.get_facet_tag_names() = source.get_facet_tag_names();
    }

    Geometry_operation(const erhe::geometry::Geometry& lhs, const erhe::geometry::Geometry& rhs, erhe::geometry::Geometry& destination)
        : source          {lhs}
        , rhs             {&rhs}
        , destination     {destination}
        , source_mesh     {lhs.get_mesh()}
        , rhs_mesh        {&rhs.get_mesh()}
        , destination_mesh{destination.get_mesh()}
    {
    }

    // Map a source-side component selection to the components this operation
    // produced. Must be called after build(), while the operation's mapping tables
    // are still alive. Faces map to their descendant facets (every destination facet
    // whose provenance includes a selected source facet); vertices map to their
    // destination image; edges map to the chain of destination sub-edges along the
    // original edge (endpoint images plus any inserted split midpoints). Components
    // with no destination image are dropped. dst is cleared first.
    void remap_component_selection(const Geometry_component_selection& src, Geometry_component_selection& dst) const;

    // Default finalization: rebuild connectivity / edges / centroids and
    // regenerate smooth vertex normals and facet texture coordinates.
    static constexpr uint64_t default_post_process_flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;

    // Structural finalization only; callers that preserve source attributes
    // (topology-preserving operations) pass this to keep process() from
    // overwriting normals / texture coordinates.
    static constexpr uint64_t structural_post_process_flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids;

protected:
    void post_processing(uint64_t process_flags = default_post_process_flags);

    // regeneration_flags names the process flags whose regenerated channels
    // need not be interpolated - either because this post_processing() run
    // regenerates them itself (the single-argument overload passes
    // process_flags), or because the caller declared them throwaway (an
    // iterated subdivision chain processes intermediates structurally but
    // passes flags that include them here: the chain's final full
    // post-processing re-derives those channels from positions anyway).
    void post_processing(uint64_t process_flags, uint64_t regeneration_flags);

    // Runs Geogram's exact-arithmetic mesh_boolean_operation() ("A+B",
    // "A*B", "A-B") for the two-source constructor. Geogram's CSG reads
    // and writes vertices through the double precision accessors and
    // asserts on erhe's single precision meshes, so this runs the
    // operation on double precision copies of both inputs and converts
    // the result back to single precision (same bridging pattern as
    // Remesh / Decimate).
    void run_mesh_boolean_operation(const char* operation, Boolean_mode mode);

    // Optional selection of source facets the operation should act on. When
    // nullptr, the operation processes the whole mesh (every facet is treated as
    // selected). When set, an operation restricts its topology change to the
    // selected facets and keeps the result connected to the rest of the mesh by
    // pinning the selection-boundary vertices, putting boundary-edge midpoints on
    // the original edges, and re-emitting each unselected boundary facet as an
    // n-gon that splices in those midpoints (no cracks, no T-junctions).
    const std::set<GEO::index_t>* m_selected_facets{nullptr};

    // True when the facet is in the active selection (or when there is no active
    // selection, i.e. whole-mesh operation).
    [[nodiscard]] auto is_facet_selected(GEO::index_t facet) const -> bool;

    // Re-emit every unselected facet into the destination. A facet not adjacent to
    // the selection is copied 1:1; a facet sharing one or more interface edges (an
    // edge that also borders a selected facet, hence carries operation-inserted
    // midpoints) is rebuilt as an n-gon with those midpoint vertices spliced into
    // its corner loop. Every split slot on an interface edge is spliced in, in the
    // unselected facet's traversal order, so multi-split operations (e.g. gyro, which
    // puts two midpoints on each edge) weld as cleanly as single-split ones. Relies
    // on m_src_edge_to_dst_vertex / get_src_edge_new_vertex so both sides of an
    // interface edge reference the same destination vertices. No-op when there is no
    // active selection.
    void emit_unselected_facets_with_boundary_splice();

    const erhe::geometry::Geometry&  source;
    const erhe::geometry::Geometry*  rhs{nullptr};
    erhe::geometry::Geometry&        destination;

    const GEO::Mesh&                 source_mesh;
    const GEO::Mesh*                 rhs_mesh{nullptr};
    GEO::Mesh&                       destination_mesh;

    std::vector<GEO::index_t>        m_vertex_src_to_dst;
    std::vector<GEO::index_t>        m_facet_src_to_dst;
    std::vector<GEO::index_t>        m_edge_src_to_dst;
    std::vector<GEO::index_t>        m_src_facet_centroid_to_dst_vertex;
    Source_table                      m_dst_vertex_sources;
    Source_table                      m_dst_vertex_corner_sources;
    Source_table                      m_dst_corner_sources;
    Source_table                      m_dst_facet_sources;

    class New_facet_tag
    {
    public:
        GEO::index_t    dst_facet{0};
        uint64_t        mask     {0};
        Facet_tag_carry carry    {Facet_tag_carry::none};
    };
    std::vector<std::pair<GEO::index_t, GEO::index_t>> m_facet_tag_sources; // destination facet, source facet
    std::vector<New_facet_tag>                         m_new_facet_tags;

    // Per-destination-element weight sums, computed once per Source_table by
    // interpolate_mesh_attributes() instead of once per channel; channels
    // whose source presence is complete use them directly (see
    // interpolate_attribute()).
    std::vector<float>                m_dst_vertex_sum_weights;
    std::vector<float>                m_dst_corner_sum_weights;
    std::vector<float>                m_dst_facet_sum_weights;

    std::unordered_map<
        std::pair<GEO::index_t, GEO::index_t>,
        std::vector<GEO::index_t>,
        Pair_hash
    > m_src_edge_to_dst_vertex;

    void make_dst_vertices_from_src_vertices();
    void make_facet_centroids               ();

    //// [[nodiscard]] auto get_dst_vertex_from_src_edge(GEO::index_t src_edge) -> GEO::index_t;

    void make_edge_midpoints(std::initializer_list<float> relative_positions);

    // Selection-aware variant of make_edge_midpoints: creates the same split
    // midpoints (registered in m_src_edge_to_dst_vertex in relative_positions order)
    // but only for edges incident to at least one selected facet. With no active
    // selection every edge qualifies, reproducing make_edge_midpoints. Used by
    // selective operations so a midpoint is created exactly where the selected region
    // and its welded boundary need one.
    void make_selected_edge_midpoints(std::initializer_list<float> relative_positions);

    [[nodiscard]] auto get_src_edge_new_vertex(GEO::index_t src_vertex_a, GEO::index_t src_vertex_b, GEO::index_t vertex_split_position) const -> GEO::index_t;

    // Creates a new vertex to Destination from given src_vertex in Source and
    // registers src_vertex as source for the new vertex with specified weight.
    //
    // weight      Weight for old vertex as source.
    // src_vertex  Vertex in source used as source for the new vertex.
    // returns     The new vertex in destination.
    auto make_new_dst_vertex_from_src_vertex(float vertex_weight, GEO::index_t src_vertex) -> GEO::index_t;

    // Creates a new vertex to Destination from given src_vertex in Source and
    // registers src_vertex as source for the new vertex with weight 1.0.
    //
    // src_vertex  Vertex in source used as source for the new vertex.
    // returns     The new vertex in destination.
    auto make_new_dst_vertex_from_src_vertex(GEO::index_t src_vertex) -> GEO::index_t;

    // Creates a new vertex to Destination from centroid of given src_vertex in Source and
    // registers each corner of the src_facet as source for the new vertex with weight 1.0.
    auto make_new_dst_vertex_from_src_facet_centroid(GEO::index_t src_facet) -> GEO::index_t;

    // No-create variants of the make_new_dst_* helpers for batch created
    // destination elements. Creating destination elements one at a time
    // is quadratic: Geogram's MeshSubElementsStore::create_sub_elements()
    // computes its capacity growth from the store SIZE instead of the
    // store capacity, so once the size passes a power of two every
    // per-element create reallocates every attribute store (upstream
    // report: https://github.com/BrunoLevy/geogram/issues/371).
    // Operations that know their counts should create all elements with
    // one create_vertices(n) / create_quads(n) / ... call and register
    // them through these.
    void map_dst_vertex_from_src_vertex        (GEO::index_t dst_vertex, float vertex_weight, GEO::index_t src_vertex);
    void map_dst_vertex_from_src_facet_centroid(GEO::index_t dst_vertex, GEO::index_t src_facet);
    void map_dst_facet_from_src_facet          (GEO::index_t dst_facet, GEO::index_t src_facet);

    void add_facet_centroid(GEO::index_t dst_vertex, float facet_weight, GEO::index_t src_facet);

    void add_vertex_ring(GEO::index_t dst_vertex, float vertex_weight, GEO::index_t src_vertex);

    auto make_new_dst_facet_from_src_facet(GEO::index_t src_facet, GEO::index_t corner_count) -> GEO::index_t;

    auto make_new_dst_corner_from_src_facet_centroid(GEO::index_t dst_facet, GEO::index_t dst_local_facet_corner, GEO::index_t src_facet) -> GEO::index_t;

    auto make_new_dst_corner_from_dst_vertex(GEO::index_t dst_facet, GEO::index_t dst_local_facet_corner, GEO::index_t dst_point) -> GEO::index_t;

    // Seam-aware variant of make_new_dst_corner_from_dst_vertex for an
    // edge-midpoint corner: instead of distributing the destination vertex's
    // corner sources (which mix corners of every facet around the edge and thus
    // blend corner attributes like texcoords across seams), sources the corner
    // attributes only from the two edge endpoint corners of the facet the
    // destination facet derives from (linear face-varying rule: 0.5 / 0.5).
    auto make_new_dst_corner_from_dst_vertex_linear(
        GEO::index_t dst_facet,
        GEO::index_t dst_local_facet_corner,
        GEO::index_t dst_vertex,
        GEO::index_t src_corner_a,
        GEO::index_t src_corner_b
    ) -> GEO::index_t;

    // Seam-aware variant of make_new_dst_corner_from_dst_vertex for facets
    // re-emitted from a known source facet (boundary splice): distributes only
    // the destination vertex's corner sources whose source corner belongs to
    // src_facet, keeping their registered split weights, so corner attributes
    // never blend across the interface edge. Falls back to distributing all
    // sources when the vertex carries none from src_facet.
    auto make_new_dst_corner_from_dst_vertex_facet_local(
        GEO::index_t dst_facet,
        GEO::index_t dst_local_facet_corner,
        GEO::index_t dst_vertex,
        GEO::index_t src_facet
    ) -> GEO::index_t;

    auto make_new_dst_corner_from_src_corner(GEO::index_t dst_facet, GEO::index_t dst_local_facet_corner, GEO::index_t src_corner) -> GEO::index_t;

    void add_facet_corners(GEO::index_t dst_facet, GEO::index_t src_facet);

    void add_vertex_source(GEO::index_t dst_vertex, float point_weight, GEO::index_t src_vertex);

    void add_vertex_corner_source(GEO::index_t dst_vertex, float corner_weight, GEO::index_t src_corner);

    void add_corner_source(GEO::index_t dst_corner, float corner_weight, GEO::index_t src_corner);

    // Inherit vertex sources to corner
    void distribute_corner_sources(GEO::index_t dst_corner, float point_weight, GEO::index_t dst_vertex);

    void add_facet_source(GEO::index_t dst_facet, float polygon_weight, GEO::index_t src_facet);

    // regeneration_flags: see post_processing(). Channels regenerated by the
    // named process flags (smooth vertex normals, generated facet texcoords)
    // are skipped - their interpolated values would be overwritten.
    void interpolate_mesh_attributes(uint64_t regeneration_flags = 0);

    void copy_mesh_attributes();

    // Facet tags (doc/erhe/geometry.md "Facet tags"); the first does nothing when the source carries none, the second
    // unless tags_new_facets().
    void add_facet_tag_source(GEO::index_t dst_facet, GEO::index_t src_facet); // for a facet without add_facet_source()
    void tag_new_facet       (GEO::index_t dst_facet, std::string_view tag, Facet_tag_carry carry);
    void carry_facet_tags    (); // part of interpolate_mesh_attributes(); before sanitize(), which renumbers the facets

    // Identity rule for edge_sharpness, run by post_processing() after the
    // destination edges are built: a source edge carrying edge_sharpness sets
    // the same value on the destination edge whose two vertices each derive
    // from exactly one of the source edge's vertices (a single vertex source
    // entry naming that source vertex, i.e. normalized weight 1). Operations
    // with their own sharpness rule (Catmull-Clark's Chaikin rule) write
    // after post_processing() returns and therefore override this.
    void propagate_edge_sharpness_identity();

protected:
    [[nodiscard]] static auto get_size_to_include(std::size_t old_size, std::size_t i) -> size_t;
};

} // namespace erhe::geometry::operation
