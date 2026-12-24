#include "geometry_graph/nodes/nature_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_foliage.hpp"
#include "level/kit_leaf.hpp"
#include "level/kit_leaf_arc.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_rock.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace editor {

namespace {

constexpr Block_input c_frame{.name = "frame", .key = nullptr, .type = Block_input_type::frame, .tooltip = "Where the part stands; the points and lengths below are in it"};
constexpr const char* c_detail_tooltip = "The factor of a Detail node: more or fewer points around, 1 is the number the block has of its own";
constexpr const char* c_weight_tooltip =
    "How far the points follow the wind branch the part is on:\n"
    "of_branch - as the branch says\n"
    "along - 0 at the start to 1 at the end, by the length along the part: the part is the branch";
constexpr const char* c_weights[] = {"of_branch", "along"}; // Kit_branch_w1

enum Rock_row : std::size_t {
    rock_frame = 0, rock_stations, rock_origin, rock_size, rock_turn, rock_roughness, rock_least_sides, rock_side_choices, rock_height, rock_depth, rock_flare, rock_dip,
    rock_lean, rock_top_tilt, rock_crown, rock_fracture
};
constexpr Block_input c_rock_inputs[] = {
    c_frame,
    {.name = "stations",     .key = nullptr,        .type = Block_input_type::profile, .tooltip = "A point for each ring over the base, bottom to top: its share of the footprint, its share of the height. The last is at 1"},
    {.name = "origin",       .key = "origin",       .type = Block_input_type::vector,  .tooltip = "The middle of the flat base"},
    {.name = "size",         .key = "size",         .type = Block_input_type::number,  .tooltip = "Width before the roughness, in meters", .value = glm::vec3{1.0f}},
    {.name = "turn",         .key = "turn",         .type = Block_input_type::number,  .tooltip = "Turn about the upright, in radians"},
    {.name = "roughness",    .key = "roughness",    .type = Block_input_type::number,  .tooltip = "0 to 1: irregular sides, and how much of dip, lean and top tilt there is", .value = glm::vec3{0.5f}},
    {.name = "least sides",  .key = "least_sides",  .type = Block_input_type::count,   .tooltip = "The fewest sides", .value = glm::vec3{6.0f}},
    {.name = "side choices", .key = "side_choices", .type = Block_input_type::count,   .tooltip = "A draw picks one of so many counts of sides, from the least on", .value = glm::vec3{3.0f}},
    {.name = "height",       .key = "height",       .type = Block_input_type::number,  .tooltip = "Per meter of size", .value = glm::vec3{0.62f}},
    {.name = "depth",        .key = "depth",        .type = Block_input_type::number,  .tooltip = "The footprint's depth over its width", .value = glm::vec3{0.85f}},
    {.name = "flare",        .key = "flare",        .type = Block_input_type::number,  .tooltip = "How much wider the base is than the first station", .value = glm::vec3{0.07f}},
    {.name = "dip",          .key = "dip",          .type = Block_input_type::number,  .tooltip = "Slope of the strata at roughness 1", .value = glm::vec3{0.18f}},
    {.name = "lean",         .key = "lean",         .type = Block_input_type::number,  .tooltip = "Drift of the top per meter of height, at roughness 1", .value = glm::vec3{0.10f}},
    {.name = "top tilt",     .key = "top_tilt",     .type = Block_input_type::number,  .tooltip = "Slope of the top face at roughness 1", .value = glm::vec3{0.6f}},
    {.name = "crown",        .key = "crown",        .type = Block_input_type::number,  .tooltip = "Rise of the top's point over its ring, a share of the height; 0: a flat top", .value = glm::vec3{0.09f}},
    {.name = "fracture",     .key = "fracture",     .type = Block_input_type::count,   .tooltip = "One side in so many is one plane from foot to top", .value = glm::vec3{4.0f}}
};

enum Stone_row : std::size_t {
    stone_frame = 0, stone_stations, stone_origin, stone_size, stone_height, stone_turn, stone_roughness, stone_least_sides, stone_side_choices, stone_depth, stone_base,
    stone_least_chamfer, stone_most_chamfer, stone_variation, stone_dip, stone_lean, stone_top_tilt, stone_crown, stone_fracture, stone_tilt, stone_tilt_azimuth
};
constexpr Block_input c_stone_inputs[] = {
    c_frame,
    c_rock_inputs[rock_stations],
    {.name = "origin",        .key = "origin",        .type = Block_input_type::vector,  .tooltip = "The middle of the flat base; of a tilted stone the height of its lowest point"},
    c_rock_inputs[rock_size],
    {.name = "height",        .key = "height",        .type = Block_input_type::number,  .tooltip = "Of the top ring, in meters", .value = glm::vec3{0.5f}},
    c_rock_inputs[rock_turn],
    {.name = "roughness",     .key = "roughness",     .type = Block_input_type::number,  .tooltip = "0 to 1: how much of variation, dip, lean and top tilt there is", .value = glm::vec3{0.5f}},
    {.name = "least sides",   .key = "least_sides",   .type = Block_input_type::count,   .tooltip = "The fewest sides", .value = glm::vec3{5.0f}},
    {.name = "side choices",  .key = "side_choices",  .type = Block_input_type::count,   .tooltip = "A draw picks one of so many counts of sides, from the least on", .value = glm::vec3{2.0f}},
    c_rock_inputs[rock_depth],
    {.name = "base",          .key = "base",          .type = Block_input_type::number,  .tooltip = "The base ring's share of the footprint: below 1 the stone is undercut", .value = glm::vec3{1.0f}},
    {.name = "least chamfer", .key = "least_chamfer", .type = Block_input_type::number,  .tooltip = "The narrowest cut of a corner, a share of the shorter side beside it", .value = glm::vec3{0.1f}},
    {.name = "most chamfer",  .key = "most_chamfer",  .type = Block_input_type::number,  .tooltip = "The widest cut of a corner, up to 0.45", .value = glm::vec3{0.2f}},
    {.name = "variation",     .key = "variation",     .type = Block_input_type::number,  .tooltip = "How far the sides stand in or out at roughness 1, a share of their distance from the middle", .value = glm::vec3{0.3f}},
    {.name = "dip",           .key = "dip",           .type = Block_input_type::number,  .tooltip = "Slope of the strata at roughness 1", .value = glm::vec3{0.25f}},
    {.name = "lean",          .key = "lean",          .type = Block_input_type::number,  .tooltip = "Drift of the top per meter of height, at roughness 1", .value = glm::vec3{0.2f}},
    {.name = "top tilt",      .key = "top_tilt",      .type = Block_input_type::number,  .tooltip = "Slope of the top face at roughness 1; 0: level", .value = glm::vec3{0.5f}},
    {.name = "crown",         .key = "crown",         .type = Block_input_type::number,  .tooltip = "Rise of the top's point over its ring, a share of the height; 0: a flat top"},
    c_rock_inputs[rock_fracture],
    {.name = "tilt",          .key = "tilt",          .type = Block_input_type::number,  .tooltip = "Turn of the whole stone about a level axis, in radians: one that lies on others"},
    {.name = "tilt azimuth",  .key = "tilt_azimuth",  .type = Block_input_type::number,  .tooltip = "Of that axis, in radians"}
};

enum Clump_row : std::size_t { clump_frame = 0, clump_center, clump_radii, clump_carrier, clump_detail };
constexpr Block_input c_clump_inputs[] = {
    c_frame,
    {.name = "center",  .key = "center",  .type = Block_input_type::vector, .tooltip = "Of the clump; of its base when it is flat"},
    {.name = "radii",   .key = "radii",   .type = Block_input_type::vector, .tooltip = "Half its width, its height and half its depth", .value = glm::vec3{0.3f, 0.25f, 0.3f}},
    {.name = "carrier", .key = "carrier", .type = Block_input_type::vector, .tooltip = "A point of the wood that holds the clump: leaves on the side toward it stay, those on the far side flutter most", .value = glm::vec3{0.0f, -1.0f, 0.0f}},
    {.name = "detail",  .key = "detail",  .type = Block_input_type::number, .tooltip = c_detail_tooltip, .value = glm::vec3{1.0f}}
};
constexpr const char*  c_clump_bases[]   = {"round", "flat"}; // Kit_clump_base
constexpr Block_choice c_clump_choices[] = {
    {.key = "base", .label = "Base", .tooltip = "round - a ball of leaves\nflat - it stands on the ground at its center", .names = c_clump_bases}
};

enum Tier_row : std::size_t { tier_frame = 0, tier_base, tier_radius, tier_height, tier_droop, tier_phase, tier_detail };
constexpr Block_input c_tier_inputs[] = {
    c_frame,
    {.name = "base",   .key = "base",   .type = Block_input_type::vector, .tooltip = "On the axis of the trunk, at the height of the rim"},
    {.name = "radius", .key = "radius", .type = Block_input_type::number, .tooltip = "Of the rim, before its draws", .value = glm::vec3{1.0f}},
    {.name = "height", .key = "height", .type = Block_input_type::number, .tooltip = "From the base to the point of the tier", .value = glm::vec3{1.0f}},
    {.name = "droop",  .key = "droop",  .type = Block_input_type::number, .tooltip = "The most the rim hangs below the base", .value = glm::vec3{0.1f}},
    {.name = "phase",  .key = "phase",  .type = Block_input_type::number, .tooltip = "Of the wind branch of the first column, in turns; those of the others follow once around the tier"},
    {.name = "detail", .key = "detail", .type = Block_input_type::number, .tooltip = c_detail_tooltip, .value = glm::vec3{1.0f}}
};

enum Trunk_row : std::size_t { trunk_frame = 0, trunk_height, trunk_radius, trunk_bend, trunk_detail };
constexpr Block_input c_trunk_inputs[] = {
    c_frame,
    {.name = "height", .key = "height", .type = Block_input_type::number, .tooltip = "To the last ring; a point is one radius over it", .value = glm::vec3{2.0f}},
    {.name = "radius", .key = "radius", .type = Block_input_type::number, .tooltip = "Over the flare of the roots", .value = glm::vec3{0.15f}},
    {.name = "bend",   .key = "bend",   .type = Block_input_type::vector, .tooltip = "How far the top drifts, in x and z: at the share t of the height the axis is t * t of it off"},
    {.name = "detail", .key = "detail", .type = Block_input_type::number, .tooltip = c_detail_tooltip, .value = glm::vec3{1.0f}}
};

enum Stem_row : std::size_t { stem_frame = 0, stem_stations, stem_height, stem_radius, stem_sides, stem_lean, stem_scales, stem_detail };
constexpr Block_input c_stem_inputs[] = {
    c_frame,
    {.name = "stations", .key = nullptr,  .type = Block_input_type::points, .tooltip = "A point for each ring, bottom to top: its share of the height, 0 to 1, its share of the radius, and how far the roots reach out or in there, a share of it"},
    {.name = "height",   .key = "height", .type = Block_input_type::number, .tooltip = "To the last ring; a low point is over it", .value = glm::vec3{1.0f}},
    {.name = "radius",   .key = "radius", .type = Block_input_type::number, .tooltip = "Of a station with the share 1", .value = glm::vec3{0.1f}},
    {.name = "sides",    .key = "sides",  .type = Block_input_type::count,  .tooltip = "Points of a ring at the detail 1, one draw each", .value = glm::vec3{7.0f}},
    {.name = "lean",     .key = "lean",   .type = Block_input_type::vector, .tooltip = "How far the top drifts, in x and z: at the share t of the height the axis is t * t of it off"},
    {.name = "scales",   .key = "scales", .type = Block_input_type::number, .tooltip = "The points stand out and in by turns, by this share of the radius: scales of old leaves"},
    {.name = "detail",   .key = "detail", .type = Block_input_type::number, .tooltip = c_detail_tooltip, .value = glm::vec3{1.0f}}
};

enum Limb_row : std::size_t { limb_frame = 0, limb_start, limb_elbow, limb_end, limb_start_radius, limb_elbow_radius, limb_end_radius, limb_sides };
constexpr Block_input c_limb_inputs[] = {
    c_frame,
    {.name = "start",        .key = "start",        .type = Block_input_type::vector, .tooltip = "The middle of the first ring"},
    {.name = "elbow",        .key = "elbow",        .type = Block_input_type::vector, .tooltip = "The middle of the second ring", .value = glm::vec3{0.5f, 0.6f, 0.0f}},
    {.name = "end",          .key = "end",          .type = Block_input_type::vector, .tooltip = "The middle of the last ring; the tip is two of its radii on", .value = glm::vec3{1.0f, 1.0f, 0.0f}},
    {.name = "start radius", .key = "start_radius", .type = Block_input_type::number, .tooltip = "Of the first ring", .value = glm::vec3{0.1f}},
    {.name = "elbow radius", .key = "elbow_radius", .type = Block_input_type::number, .tooltip = "Of the second ring", .value = glm::vec3{0.075f}},
    {.name = "end radius",   .key = "end_radius",   .type = Block_input_type::number, .tooltip = "Of the last ring", .value = glm::vec3{0.045f}},
    {.name = "sides",        .key = "sides",        .type = Block_input_type::count,  .tooltip = "Points of a ring; the limb shades round however few they are", .value = glm::vec3{5.0f}}
};
constexpr Block_choice c_limb_choices[] = {{.key = "weight", .label = "Wind weight", .tooltip = c_weight_tooltip, .names = c_weights}};

enum Tube_row : std::size_t { tube_frame = 0, tube_start, tube_start_handle, tube_end_handle, tube_end, tube_taper, tube_radius, tube_sides, tube_steps, tube_widest };
constexpr Block_input c_tube_inputs[] = {
    c_frame,
    {.name = "start",        .key = "start",        .type = Block_input_type::vector,  .tooltip = "Where the axis, a cubic Bezier curve, begins"},
    {.name = "start handle", .key = "start_handle", .type = Block_input_type::vector,  .tooltip = "The axis leaves the start toward this point", .value = glm::vec3{0.0f, 0.5f, 0.0f}},
    {.name = "end handle",   .key = "end_handle",   .type = Block_input_type::vector,  .tooltip = "The axis comes to the end from this point", .value = glm::vec3{0.0f, 1.0f, 0.0f}},
    {.name = "end",          .key = "end",          .type = Block_input_type::vector,  .tooltip = "Where the axis ends", .value = glm::vec3{0.0f, 1.5f, 0.0f}},
    {.name = "taper",        .key = nullptr,        .type = Block_input_type::profile, .tooltip = "Points of a place along the axis, rising from 0 to 1, and the share of the radius there; a last share of 0 makes a point. Without it the tube has one radius"},
    {.name = "radius",       .key = "radius",       .type = Block_input_type::number,  .tooltip = "Where the taper is 1", .value = glm::vec3{0.1f}},
    {.name = "sides",        .key = "sides",        .type = Block_input_type::count,   .tooltip = "Points of a ring", .value = glm::vec3{6.0f}},
    {.name = "steps",        .key = "steps",        .type = Block_input_type::count,   .tooltip = "Bands along the tube", .value = glm::vec3{8.0f}},
    {.name = "widest",       .key = "widest",       .type = Block_input_type::number,  .tooltip = "The share of the radius that the texture has its length around from, for one that does not follow the taper; 0: the widest of the taper"}
};
constexpr const char*  c_tube_axes[]    = {"curve", "line"};
constexpr Block_choice c_tube_choices[] = {
    c_limb_choices[0],
    {.key = "axis", .label = "Axis", .tooltip = "curve - a cubic Bezier curve by the two handles\nline - the line from the start to the end, whatever the handles are", .names = c_tube_axes}
};

enum Leaf_row : std::size_t {
    leaf_frame = 0, leaf_base, leaf_base_handle, leaf_tip_handle, leaf_tip, leaf_width, leaf_thickness, leaf_base_width, leaf_widest_at, leaf_widest_end, leaf_fold, leaf_roll,
    leaf_steps, leaf_across, leaf_flutter
};
constexpr Block_input c_leaf_inputs[] = {
    c_frame,
    {.name = "base",        .key = "base",        .type = Block_input_type::vector, .tooltip = "Where the midrib, a cubic Bezier curve, begins"},
    {.name = "base handle", .key = "base_handle", .type = Block_input_type::vector, .tooltip = "The midrib leaves the base toward this point", .value = glm::vec3{0.3f, 0.3f, 0.0f}},
    {.name = "tip handle",  .key = "tip_handle",  .type = Block_input_type::vector, .tooltip = "The midrib comes to the tip from this point", .value = glm::vec3{0.7f, 0.4f, 0.0f}},
    {.name = "tip",         .key = "tip",         .type = Block_input_type::vector, .tooltip = "Where the midrib and the leaf end", .value = glm::vec3{1.0f, 0.2f, 0.0f}},
    {.name = "width",       .key = "width",       .type = Block_input_type::number, .tooltip = "Where the leaf is widest", .value = glm::vec3{0.2f}},
    {.name = "thickness",   .key = "thickness",   .type = Block_input_type::number, .tooltip = "At the midrib", .value = glm::vec3{0.02f}},
    {.name = "base width",  .key = "base_width",  .type = Block_input_type::number, .tooltip = "At the base, a share of the width", .value = glm::vec3{0.15f}},
    {.name = "widest at",   .key = "widest_at",   .type = Block_input_type::number, .tooltip = "Where along the midrib the leaf is widest, 0.05 to 0.95", .value = glm::vec3{0.4f}},
    {.name = "widest end",  .key = "widest_end",  .type = Block_input_type::number, .tooltip = "The width holds from 'widest at' to here: an oblong leaf"},
    {.name = "fold",        .key = "fold",        .type = Block_input_type::number, .tooltip = "Of a folded leaf: how far its edges hang, per meter of half its width", .value = glm::vec3{0.3f}},
    {.name = "roll",        .key = "roll",        .type = Block_input_type::number, .tooltip = "Turn of the section about the midrib, in radians"},
    {.name = "steps",       .key = "steps",       .type = Block_input_type::count,  .tooltip = "Rings along the leaf", .value = glm::vec3{5.0f}},
    {.name = "across",      .key = "across",      .type = Block_input_type::count,  .tooltip = "Of a folded leaf: segments across each half; above 1 the halves arch down", .value = glm::vec3{1.0f}},
    {.name = "flutter",     .key = "flutter",     .type = Block_input_type::number, .tooltip = "The leaf coordinate at the tip or the edge, 0 to 1", .value = glm::vec3{1.0f}}
};
constexpr const char*  c_leaf_sections[] = {"flat", "folded", "thick"};  // Kit_leaf_section
constexpr const char*  c_leaf_flutters[] = {"none", "along", "across"}; // Kit_leaf_x
constexpr Block_choice c_leaf_choices[]  = {
    {.key = "section",     .label = "Section",     .tooltip = "flat - a thin lens\nfolded - two halves in a V about the midrib\nthick - a lens a third as thick as wide", .names = c_leaf_sections},
    {.key = "weight",      .label = "Wind weight", .tooltip = c_weight_tooltip, .names = c_weights},
    {.key = "flutters",    .label = "Flutters",    .tooltip = "none - a stalk, a stiff or a dead leaf\nalong - more from the base to the tip\nacross - more from the midrib to the edges", .names = c_leaf_flutters}
};

enum Shell_row : std::size_t {
    shell_frame = 0, shell_points, shell_direction, shell_normal, shell_thickness, shell_floor, shell_image_from, shell_image_to, shell_image_half_width, shell_flutter
};
constexpr Block_input c_shell_inputs[] = {
    c_frame,
    {.name = "points",    .key = nullptr,     .type = Block_input_type::points, .tooltip = "The hub, where the leaf is held, then its rim, counter-clockwise seen from the upper side"},
    {.name = "direction", .key = "direction", .type = Block_input_type::vector, .tooltip = "From the hub toward the tip, in the leaf", .value = glm::vec3{1.0f, 0.0f, 0.0f}},
    {.name = "normal",    .key = "normal",    .type = Block_input_type::vector, .tooltip = "Of the upper side", .value = glm::vec3{0.0f, 1.0f, 0.0f}},
    {.name = "thickness", .key = "thickness", .type = Block_input_type::number, .tooltip = "The under side is so far below the points", .value = glm::vec3{0.01f}},
    {.name = "floor",     .key = "floor",     .type = Block_input_type::number, .tooltip = "With 'over_floor': the height that no point of the leaf is under, outside its frame"},
    {.name = "image from",       .key = "image_from",       .type = Block_input_type::number, .tooltip = "With a half width: where the image begins along the direction, from the hub"},
    {.name = "image to",         .key = "image_to",         .type = Block_input_type::number, .tooltip = "And where it ends"},
    {.name = "image half width", .key = "image_half_width", .type = Block_input_type::number, .tooltip = "How far the image goes to each side, for one that does not follow the count of the points; 0: the image bounds the points"},
    {.name = "flutter",   .key = "flutter",   .type = Block_input_type::number, .tooltip = "The leaf coordinate at the farthest point of the rim, 0 to 1; it is 0 at the hub"}
};
constexpr const char*  c_shell_rims[]    = {"closed", "open"};        // Kit_shell_rim
constexpr const char*  c_shell_grounds[] = {"free", "over_floor"};
constexpr const char*  c_shell_folds[]   = {"none", "all", "first"};  // Kit_shell_folds
constexpr Block_choice c_shell_choices[] = {
    {.key = "rim",   .label = "Rim",   .tooltip = "closed - the rim goes around the hub\nopen - a fan from the first point of the rim to the last", .names = c_shell_rims},
    {.key = "folds", .label = "Folds", .tooltip = "Which lines from the hub to a point of the rim are sharp", .names = c_shell_folds},
    {.key = "ground", .label = "Ground", .tooltip = "free - the points are as given\nover_floor - the leaf is flattened about its hub until none is under the floor", .names = c_shell_grounds}
};

enum Branch_row : std::size_t { branch_part = 0, branch_root, branch_tip, branch_phase, branch_flexibility, branch_weight };
constexpr Block_input c_branch_inputs[] = {
    {.name = "part",        .key = nullptr,       .type = Block_input_type::part,   .tooltip = "Parts that sway together. The shape states its wind in Shape Output"},
    {.name = "root",        .key = "root",        .type = Block_input_type::vector, .tooltip = "The point the branch sways about, where it leaves the trunk or the ground"},
    {.name = "tip",         .key = "tip",         .type = Block_input_type::vector, .tooltip = "Its far end, which moves most", .value = glm::vec3{0.0f, 1.0f, 0.0f}},
    {.name = "phase",       .key = "phase",       .type = Block_input_type::number, .tooltip = "In turns, 0 to below 1: branches with other phases sway at other times"},
    {.name = "flexibility", .key = "flexibility", .type = Block_input_type::number, .tooltip = "0 to 1, a factor on that of the shape", .value = glm::vec3{1.0f}},
    {.name = "weight",      .key = "weight",      .type = Block_input_type::number, .tooltip = "With the weights 'one': how far the parts follow the tip, 0 to 1", .value = glm::vec3{1.0f}}
};
constexpr const char*  c_branch_weights[] = {"by_place", "one", "ends"}; // Kit_part_w1
constexpr Block_choice c_branch_choices[] = {
    {
        .key     = "weights",
        .label   = "Weights",
        .tooltip = "Of the parts that do not state theirs:\nby_place - from 0 at the root to 1 at the tip, by the place along the line between them\none - the weight above, for parts that hang on one point of the branch\nends - 0 up to the middle of the line and 1 past it, for a beam whose end faces move as a whole; also of the parts that state theirs",
        .names   = c_branch_weights
    }
};

enum Coordinate_row : std::size_t { coordinate_part = 0, coordinate_attachment, coordinate_inner, coordinate_tip };
constexpr Block_input c_coordinate_inputs[] = {
    {.name = "part",       .key = nullptr,      .type = Block_input_type::part,   .tooltip = "Leaves that are held at one point"},
    {.name = "attachment", .key = "attachment", .type = Block_input_type::vector, .tooltip = "Where they are held"},
    {.name = "inner",      .key = "inner",      .type = Block_input_type::number, .tooltip = "Points up to so far beyond the one nearest to the attachment, or so high over it, do not flutter"},
    {.name = "flutter",    .key = "flutter",    .type = Block_input_type::number, .tooltip = "The leaf coordinate of the farthest or highest point, 0 to 1", .value = glm::vec3{1.0f}}
};
constexpr const char*  c_coordinate_measures[] = {"distance", "height"}; // Kit_leaf_measure
constexpr Block_choice c_coordinate_choices[]  = {{
    .key     = "measure",
    .label   = "Measure",
    .tooltip = "What the flutter rises with: the distance from the attachment, or the height over it",
    .names   = c_coordinate_measures
}};

[[nodiscard]] auto make_stations(const Kit_profile& profile) -> std::vector<Kit_rock_station>
{
    std::vector<Kit_rock_station> stations;
    for (const glm::vec2& point : profile.points) {
        stations.push_back(Kit_rock_station{.t = point.y, .scale = point.x});
    }
    return stations;
}

template <typename Piece>
[[nodiscard]] auto make_foliage(const Piece& piece, const Kit_random& random) -> std::shared_ptr<const Kit_part_block>
{
    return std::make_shared<const Kit_foliage_part<Piece>>(piece, random);
}

} // anonymous namespace

Rock_piece_node::Rock_piece_node()
    : Block_part_node{"Rock Piece", Block_table{.inputs = c_rock_inputs, .draws = Block_draws::of_a_seed}}
{
}

auto Rock_piece_node::make() const -> Made
{
    const std::shared_ptr<const Kit_profile> profile = get_input(rock_stations).get_profile();
    if (!profile) {
        return Made{.refusal = "The rock has no stations"};
    }
    std::vector<Kit_rock_station> stations = make_stations(*profile);
    const Kit_rock_form form{
        .stations        = stations,
        .side_min        = static_cast<uint32_t>(std::max(get_count(rock_least_sides), 0)),
        .side_range      = static_cast<uint32_t>(std::max(get_count(rock_side_choices), 0)),
        .height          = get_number(rock_height),
        .depth           = get_number(rock_depth),
        .flare           = get_number(rock_flare),
        .dip             = get_number(rock_dip),
        .lean            = get_number(rock_lean),
        .top_tilt        = get_number(rock_top_tilt),
        .crown           = get_number(rock_crown),
        .fracture_one_in = static_cast<uint32_t>(std::max(get_count(rock_fracture), 0))
    };
    const Kit_rock_piece piece{.origin = get_vector(rock_origin), .size = get_number(rock_size), .turn = get_number(rock_turn), .roughness = get_number(rock_roughness)};
    if (std::string refusal = check_kit_rock_piece(form, piece); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    const int draw_count = get_kit_rock_draw_count(get_random(), form);
    return Made{.block = std::make_shared<const Kit_rock_part>(std::move(stations), form, piece, get_random()), .draw_count = draw_count};
}

Stone_node::Stone_node()
    : Block_part_node{"Stone", Block_table{.inputs = c_stone_inputs, .draws = Block_draws::of_a_seed}}
{
}

auto Stone_node::make() const -> Made
{
    const std::shared_ptr<const Kit_profile> profile = get_input(stone_stations).get_profile();
    if (!profile) {
        return Made{.refusal = "The stone has no stations"};
    }
    std::vector<Kit_rock_station> stations = make_stations(*profile);
    const Kit_stone_form form{
        .stations        = stations,
        .side_min        = static_cast<uint32_t>(std::max(get_count(stone_least_sides), 0)),
        .side_range      = static_cast<uint32_t>(std::max(get_count(stone_side_choices), 0)),
        .depth           = get_number(stone_depth),
        .base_scale      = get_number(stone_base),
        .chamfer_min     = get_number(stone_least_chamfer),
        .chamfer_max     = get_number(stone_most_chamfer),
        .variation       = get_number(stone_variation),
        .dip             = get_number(stone_dip),
        .lean            = get_number(stone_lean),
        .top_tilt        = get_number(stone_top_tilt),
        .crown           = get_number(stone_crown),
        .fracture_one_in = static_cast<uint32_t>(std::max(get_count(stone_fracture), 0))
    };
    const Kit_stone_piece piece{
        .origin       = get_vector(stone_origin),
        .size         = get_number(stone_size),
        .height       = get_number(stone_height),
        .turn         = get_number(stone_turn),
        .roughness    = get_number(stone_roughness),
        .tilt         = get_number(stone_tilt),
        .tilt_azimuth = get_number(stone_tilt_azimuth)
    };
    if (std::string refusal = check_kit_stone(form, piece); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    const int draw_count = get_kit_stone_draw_count(get_random(), form);
    return Made{.block = std::make_shared<const Kit_stone_part>(std::move(stations), form, piece, get_random()), .draw_count = draw_count};
}

Foliage_clump_node::Foliage_clump_node()
    : Block_part_node{"Foliage Clump", Block_table{.inputs = c_clump_inputs, .choices = c_clump_choices, .draws = Block_draws::of_a_seed}}
{
}

auto Foliage_clump_node::make() const -> Made
{
    const Kit_foliage_clump clump{
        .base    = get_choice<Kit_clump_base>(0),
        .center  = get_vector(clump_center),
        .radii   = get_vector(clump_radii),
        .carrier = get_vector(clump_carrier),
        .detail  = get_number(clump_detail)
    };
    return Made{.block = make_foliage(clump, get_random()), .refusal = check_kit_foliage(clump), .draw_count = c_kit_clump_draw_count};
}

Foliage_tier_node::Foliage_tier_node()
    : Block_part_node{"Foliage Tier", Block_table{.inputs = c_tier_inputs, .draws = Block_draws::of_a_seed}}
{
}

auto Foliage_tier_node::make() const -> Made
{
    const Kit_foliage_tier tier{
        .base   = get_vector(tier_base),
        .radius = get_number(tier_radius),
        .height = get_number(tier_height),
        .droop  = get_number(tier_droop),
        .phase  = get_number(tier_phase),
        .detail = get_number(tier_detail)
    };
    return Made{.block = make_foliage(tier, get_random()), .refusal = check_kit_foliage(tier), .draw_count = c_kit_tier_draw_count};
}

Trunk_node::Trunk_node()
    : Block_part_node{"Trunk", Block_table{.inputs = c_trunk_inputs, .draws = Block_draws::of_a_seed}}
{
}

auto Trunk_node::make() const -> Made
{
    const Kit_trunk trunk{.height = get_number(trunk_height), .radius = get_number(trunk_radius), .bend = get_vector(trunk_bend), .detail = get_number(trunk_detail)};
    return Made{.block = make_foliage(trunk, get_random()), .refusal = check_kit_foliage(trunk), .draw_count = c_kit_trunk_draw_count};
}

Stem_node::Stem_node()
    : Block_part_node{"Stem", Block_table{.inputs = c_stem_inputs, .draws = Block_draws::of_a_seed}}
{
}

auto Stem_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> stations = get_input(stem_stations).get_points();
    if (!stations) {
        return Made{.refusal = "The stem has no stations"};
    }
    Kit_stem stem{
        .sides  = get_count(stem_sides),
        .radius = get_number(stem_radius),
        .height = get_number(stem_height),
        .lean   = get_vector(stem_lean),
        .scales = get_number(stem_scales),
        .detail = get_number(stem_detail)
    };
    for (const glm::vec3& point : stations->positions) {
        stem.stations.push_back(Kit_stem_station{.t = point.x, .radius = point.y, .flare = point.z});
    }
    return Made{.block = make_foliage(stem, get_random()), .refusal = check_kit_foliage(stem), .draw_count = stem.sides};
}

Tube_node::Tube_node()
    : Block_part_node{"Tube", Block_table{.inputs = c_tube_inputs, .choices = c_tube_choices}}
{
}

auto Tube_node::make() const -> Made
{
    const std::shared_ptr<const Kit_profile> taper = get_input(tube_taper).get_profile();
    if (!taper && is_linked(get_input_pins()[tube_taper])) {
        return Made{.refusal = "The taper has no output"};
    }
    const bool is_line = get_choice<int>(1) == 1;
    Kit_tube tube{
        .spine  = is_line ? std::vector<glm::vec3>{get_vector(tube_start), get_vector(tube_end)}
                          : std::vector<glm::vec3>{get_vector(tube_start), get_vector(tube_start_handle), get_vector(tube_end_handle), get_vector(tube_end)},
        .sides  = get_count(tube_sides),
        .radius = get_number(tube_radius),
        .taper  = taper ? taper->points : std::vector<glm::vec2>{},
        .steps  = get_count(tube_steps),
        .widest = get_number(tube_widest),
        .w1     = get_choice<Kit_branch_w1>(0)
    };
    std::string refusal = check_kit_tube(tube);
    return Made{.block = std::make_shared<const Kit_tube_part>(std::move(tube)), .refusal = std::move(refusal)};
}

Limb_node::Limb_node()
    : Block_part_node{"Limb", Block_table{.inputs = c_limb_inputs, .choices = c_limb_choices}}
{
}

auto Limb_node::make() const -> Made
{
    const glm::vec3 start = get_vector(limb_start);
    const glm::vec3 end   = get_vector(limb_end);
    const Kit_limb  limb{
        .centers = {start, get_vector(limb_elbow), end},
        .radii   = {get_number(limb_start_radius), get_number(limb_elbow_radius), get_number(limb_end_radius)},
        .side    = get_kit_limb_side(start, end),
        .sides   = get_count(limb_sides),
        .w1      = get_choice<Kit_branch_w1>(0)
    };
    return Made{.block = make_foliage(limb, Kit_random{0}), .refusal = check_kit_foliage(limb)};
}

Leaf_node::Leaf_node()
    : Block_part_node{"Leaf", Block_table{.inputs = c_leaf_inputs, .choices = c_leaf_choices}}
{
}

auto Leaf_node::make() const -> Made
{
    const Kit_leaf leaf{
        .spine      = {get_vector(leaf_base), get_vector(leaf_base_handle), get_vector(leaf_tip_handle), get_vector(leaf_tip)},
        .section    = get_choice<Kit_leaf_section>(0),
        .width      = get_number(leaf_width),
        .thickness  = get_number(leaf_thickness),
        .fold       = get_number(leaf_fold),
        .widest_at  = get_number(leaf_widest_at),
        .widest_end = get_number(leaf_widest_end),
        .base_width = get_number(leaf_base_width),
        .roll       = get_number(leaf_roll),
        .steps      = get_count(leaf_steps),
        .across     = get_count(leaf_across),
        .w1         = get_choice<Kit_branch_w1>(1),
        .leaf_x     = get_choice<Kit_leaf_x>(2),
        .tip_x      = get_number(leaf_flutter)
    };
    return Made{.block = std::make_shared<const Kit_leaf_part>(leaf), .refusal = check_kit_leaf(leaf)};
}

Leaf_shell_node::Leaf_shell_node()
    : Block_part_node{"Leaf Shell", Block_table{.inputs = c_shell_inputs, .choices = c_shell_choices}}
{
}

auto Leaf_shell_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(shell_points).get_points();
    if (!points) {
        return Made{.refusal = "The leaf has no points"};
    }
    const Kit_leaf_shell_shape shape{
        .direction = get_vector(shell_direction),
        .normal    = get_vector(shell_normal),
        .thickness = get_number(shell_thickness),
        .rim       = get_choice<Kit_shell_rim>(0),
        .folds     = get_choice<Kit_shell_folds>(1),
        .image_from       = get_number(shell_image_from),
        .image_to         = get_number(shell_image_to),
        .image_half_width = get_number(shell_image_half_width),
        .tip_x            = get_number(shell_flutter)
    };
    std::shared_ptr<const std::vector<glm::vec3>> positions{points, &points->positions};
    if ((get_choice<int>(2) == 1) && !positions->empty()) {
        const glm::mat4        frame = get_input(shell_frame).get_mat4();
        std::vector<glm::vec3> flat;
        for (const glm::vec3& point : *positions) {
            flat.push_back(glm::vec3{frame * glm::vec4{point, 1.0f}});
        }
        const float hub_y = flat.front().y;
        if (!(hub_y > get_number(shell_floor))) {
            return Made{.refusal = fmt::format("The hub is at the height {}, not over the floor at {}", hub_y, get_number(shell_floor))};
        }
        flatten_kit_points(flat, hub_y, get_number(shell_floor));
        const glm::dmat4 back = glm::inverse(glm::dmat4{frame});
        for (glm::vec3& point : flat) {
            point = glm::vec3{back * glm::dvec4{point, 1.0}};
        }
        positions = std::make_shared<const std::vector<glm::vec3>>(std::move(flat));
    }
    return Made{.block = std::make_shared<const Kit_leaf_shell_part>(positions, shape), .refusal = check_kit_leaf_shell(*positions, shape)};
}

Wind_branch_node::Wind_branch_node()
    : Block_part_node{"Wind Branch", Block_table{.inputs = c_branch_inputs, .choices = c_branch_choices, .slot = Block_slot::none}}
{
}

auto Wind_branch_node::make() const -> Made
{
    const Kit_wind_branch branch{.root = get_vector(branch_root), .tip = get_vector(branch_tip), .phase = get_number(branch_phase), .flexibility = get_number(branch_flexibility)};
    const float           weight = get_number(branch_weight);
    if (!(branch.phase >= 0.0f) || !(branch.phase < 1.0f)) {
        return Made{.refusal = fmt::format("The phase is {}; it takes 0 to below 1", branch.phase)};
    }
    if (!(branch.flexibility >= 0.0f) || !(branch.flexibility <= 1.0f) || !(weight >= 0.0f) || !(weight <= 1.0f)) {
        return Made{.refusal = fmt::format("The flexibility is {} and the weight {}; each takes 0 to 1", branch.flexibility, weight)};
    }
    return Made{.parts = branch_kit_parts(get_input(branch_part).get_part(), branch, get_choice<Kit_part_w1>(0), weight)};
}

Leaf_coordinate_node::Leaf_coordinate_node()
    : Block_part_node{"Leaf Coordinate", Block_table{.inputs = c_coordinate_inputs, .choices = c_coordinate_choices, .slot = Block_slot::none}}
{
}

auto Leaf_coordinate_node::make() const -> Made
{
    const float inner   = get_number(coordinate_inner);
    const float flutter = get_number(coordinate_tip);
    if (!(inner >= 0.0f) || !(flutter >= 0.0f) || !(flutter <= 1.0f)) {
        return Made{.refusal = fmt::format("The inner distance is {}, which takes 0 or more, and the flutter {}, which takes 0 to 1", inner, flutter)};
    }
    return Made{.parts = set_kit_parts_leaf(get_input(coordinate_part).get_part(), get_vector(coordinate_attachment), inner, flutter, get_choice<Kit_leaf_measure>(0))};
}

} // namespace editor
