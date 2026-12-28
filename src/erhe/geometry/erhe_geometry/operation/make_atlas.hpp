#pragma once

#include <cstddef>
#include <vector>

namespace GEO            { class Mesh;            }
namespace erhe::geometry { class Geometry;        }
namespace erhe::geometry { class Mesh_attributes; }

namespace erhe::geometry::operation {

// Chart parameterizer used to flatten each chart. Mirrors GEO::ChartParameterizer
// so the editor does not need to include Geogram parameterization headers.
enum class Atlas_parameterizer {
    projection,    // projection on least-squares fitted plane
    lscm,          // Least Squares Conformal Maps
    spectral_lscm, // spectral LSCM (less distorted than lscm)
    abf,           // Angle-Based Flattening++ (best quality, Geogram default)
    // Every facet is its own chart, flattened isometrically in its own
    // plane - zero parameterization distortion and zero overlapping
    // triangles by construction; nothing shares texels, so no shared-texel
    // artifact (cone tips, pole fans) can exist. Skips Geogram entirely;
    // the packer choice is ignored (erhe's own density-aware packing).
    // First pass of doc/plans/lightmap/seam_driven_unwrap.md; gutter-
    // dominated for tiny facets, so atlas area is larger than clustered
    // unwraps.
    per_facet
};

// Packer used to organize the charts in texture space. Mirrors GEO::ChartPacker.
enum class Atlas_packer {
    none,   // no packing
    tetris, // built-in "Tetris" packer
    xatlas  // XAtlas library (Geogram default)
};

// Generate a UV texture atlas for the source surface using Geogram's
// mesh_make_atlas() and write the resulting per-corner UVs into the destination's
// corner texture-coordinate channel selected by usage_index (0, 1 or 2), overwriting
// whatever was in that channel. Topology and every other attribute (including the
// other texture-coordinate channel, normals and colors) are preserved.
//
// hard_angles_threshold: edges whose dihedral angle exceeds this (in degrees)
//                        become chart boundaries.
//
// chart_pack_texel_density (texels per mesh-local unit; 0 = disabled): when
// positive, Geogram's own chart packing is bypassed (its gutters are sized at
// an internal resolution the caller cannot know - see
// doc/reference/geogram_atlas_packing_feature_request.md) and the charts are packed
// here instead, with at least chart_gutter_texels of empty space between any
// two charts at the resolution the caller will rasterize this unwrap at
// (side = sqrt(surface area) * density, the lightmap baker's region formula).
// Without this, adjacent charts land inside each other's bilinear footprint
// at practical lightmap densities and bleed across seams.
// chart_min_side_texels: charts whose shorter side would fall under this
// many texels at the expected rasterization density are scaled up to it
// (capped at 16x) - a sub-texel chart contains no texel center and bakes
// nothing. 0 disables the clamp.
//
// per_facet_chart_order (per_facet parameterizer only; ignored otherwise):
// optional per-facet sort key. Charts of similar size are packed in key
// order, placing similar keys next to each other in the atlas - feed baked
// per-facet luminance to camouflage cross-chart filter-tap / dilation
// pollution (similar neighbors leak invisibly). Keys are indexed by facet
// (== chart id in per_facet mode).
void make_atlas(
    const Geometry&           source,
    Geometry&                 destination,
    std::size_t               usage_index,
    double                    hard_angles_threshold,
    Atlas_parameterizer       parameterizer,
    Atlas_packer              packer,
    double                    chart_pack_texel_density = 0.0,
    double                    chart_gutter_texels      = 3.0,
    double                    chart_min_side_texels    = 2.0,
    const std::vector<float>* per_facet_chart_order    = nullptr);

// In-place core of the atlas operation: run Geogram's mesh_make_atlas() on the
// given mesh and move the resulting per-corner UVs into the corner texcoord
// channel selected by usage_index. Topology and all other attributes are
// preserved. Precondition: attributes must be UNBOUND on entry (mesh_make_atlas
// mutates the corner/facet/vertex attribute stores, which would invalidate live
// handles); on return attributes are bound again. Used both by make_atlas()
// (source->destination) and by Geometry::process() (in place).
// Throws Geogram_input_error, with the attributes bound and the mesh unchanged, unless the parameterizer is per_facet.
void generate_mesh_atlas_texture_coordinates(
    GEO::Mesh&                mesh,
    Mesh_attributes&          attributes,
    std::size_t               usage_index,
    double                    hard_angles_threshold,
    Atlas_parameterizer       parameterizer,
    Atlas_packer              packer,
    double                    chart_pack_texel_density = 0.0,
    double                    chart_gutter_texels      = 3.0,
    double                    chart_min_side_texels    = 2.0,
    const std::vector<float>* per_facet_chart_order    = nullptr);

} // namespace erhe::geometry::operation
