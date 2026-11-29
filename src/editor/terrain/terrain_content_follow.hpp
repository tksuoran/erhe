#pragma once

#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform_op.hpp"
#include "erhe_terrain/terrain_brush.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace erhe        { class Hierarchy; }
namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class Operation;
class Terrain;

// What a height stroke's end does with the content standing on the terrain (doc/editor/terrain.md "Content on the terrain").
enum class Terrain_content_follow : unsigned int
{
    move = 0,
    stay
};

// The local transform a following node takes: the before pose moved by the rise under its origin.
class Terrain_content_move
{
public:
    std::shared_ptr<erhe::scene::Node>         node;
    erhe::scene::Trs_transform                 parent_from_node_before;
    erhe::scene::Trs_transform                 parent_from_node_after;
    std::optional<erhe::scene::Xform_op_stack> xform_op_stack_before;
};

// The counts of one walk, for its log line.
class Terrain_content_walk
{
public:
    std::size_t visited   {0}; // nodes the walk reached
    std::size_t candidates{0}; // content meshes whose origin lies over the record's tiles
};

// Fills out_moves (cleared) with the moves of the content that stood on the terrain before a finished height stroke;
// main thread, once at the stroke's end. `stack` is the caller's walk scratch.
void find_terrain_content_moves(
    const Terrain&                       terrain,
    const erhe::terrain::Stroke_record&  record,
    std::vector<Terrain_content_move>&   out_moves,
    std::vector<erhe::Hierarchy*>&       stack,
    Terrain_content_walk&                out_walk
);

// The moves and the connector follow-up of the moved pieces as one operation; null without moves.
[[nodiscard]] auto make_terrain_content_operation(App_context& context, std::span<const Terrain_content_move> moves) -> std::shared_ptr<Operation>;

} // namespace editor
