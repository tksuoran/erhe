#pragma once

#include "operations/mesh_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/operation.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_primitive/build_info.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace erhe::scene    { class Mesh; }

namespace editor {

class App_context;

// One corner texcoord a vertex move re-interpolates (the slides' "correct UVs",
// doc/editor/transform.md): the value of corner_texcoord_<set> at `corner`
// after the move.
class Corner_texcoord_change
{
public:
    GEO::index_t  corner{0};
    std::uint32_t set   {0}; // texcoord set 0 .. 2
    glm::vec2     after {0.0f};
};

// Undo-able edit that moves a set of geometry vertices of a single mesh
// primitive (and, for a slide, re-interpolated corner texcoords of the facets
// around them). It edits the same Geometry object in place (doc/editor/
// operations.md "In-place vertex edits"); undo restores the primitives every
// sharing mesh held before it (doc/editor/operations.md "Undo of an in-place edit").
// The stored normals and tangents turn with the surface (erhe::geometry::Frame_carry).
// Each execute reads the before state from what it finds (earlier queued operations included); undo drops it.
class Move_mesh_vertices_operation : public Operation
{
public:
    class Parameters
    {
    public:
        std::shared_ptr<erhe::scene::Mesh>        mesh{};
        std::size_t                               primitive_index{0};
        std::shared_ptr<erhe::geometry::Geometry> geometry{};
        std::vector<GEO::index_t>                 vertices{};          // affected geometry vertices
        std::vector<glm::vec3>                    after_positions{};   // mesh-local, parallel to vertices
        erhe::primitive::Build_info               build_info;
        // Corner texcoords the move re-interpolates (empty for a plain move).
        std::vector<Corner_texcoord_change>       corner_texcoords{};
        // Undo stack label; empty: "Move <n> mesh vertices".
        std::string                               description{};
    };

    explicit Move_mesh_vertices_operation(Parameters&& parameters);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    // False refuses the operation; nothing has been written then.
    [[nodiscard]] auto capture() -> bool;
    // Write the Geometry; the caller holds the item host mutex.
    void apply_move();
    void restore_geometry();

    Parameters                                   m_parameters;
    // Held from execute to undo: what the edit replaced.
    std::vector<GEO::vec3f>                      m_before_positions; // parallel to vertices
    std::vector<std::optional<GEO::vec2f>>       m_before_texcoords; // parallel to corner_texcoords
    erhe::geometry::Stored_frame_values          m_before_frames;
    Retained_primitives                          m_before_primitives;
    std::vector<Mesh_operation::Entry::Version>  m_before_physics; // parallel to m_before_primitives
    // Held from undo to redo: the primitive the edit made.
    std::shared_ptr<erhe::primitive::Primitive>  m_after_primitive;
};

}
