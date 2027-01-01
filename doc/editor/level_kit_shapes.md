# Level kit shapes

Stability: experimental

The reference of the level kit's shape generators: the kits, the material
slots and the palette, the derive ranges, and per shape its id, parameters
(defaults and ranges), slots, connectors, body, mirror planes, tags and how
its mesh is built. What a shape is and how pieces are placed, derived,
replaced, grouped and lit is `doc/editor/level_tools.md` ("Shapes", "Derive
from seed", "Materials", "Groups", "Lights on pieces").
The open questions about the shapes are in `doc/plans/level_kit_more_shapes.md`,
`doc/plans/level_kit_extra_shapes.md` and
`doc/plans/level_kit_machine_elements.md`. The generators are in
`src/editor/level/kit_shapes_<group>.cpp`.

## Kits

`Kit_shape_library` (`kit_shape_library.cpp`) holds ten kits, each with a
triangle ceiling of 2000 (`Kit_definition::triangle_ceiling`, R2.6) that
binds at every in-range value: each shape's ranges and counts keep it within
the ceiling at its range maxima.

| Kit | Display name | Shapes |
|---|---|---|
| `basic` | Basic | "Basic kit" |
| `architecture` | Architecture | "Architecture kit" |
| `nature` | Nature | "Nature kit" |
| `prop` | Props | "Prop kit" |
| `ruin` | Ruins | "Ruin kit" |
| `traversal` | Traversal | "Traversal kit" |
| `harbour` | Harbour | "Harbour kit" |
| `light` | Lights | "Light kit" |
| `industrial` | Industrial | "Industrial kit" |
| `machine` | Machine Elements | "Machine kit" |

## Shared construction

- Topology from integers (R3.7), but for the level of detail ("Level of
  detail"), the one float that sets counts: the basic shapes, the door wall, pillar,
  arch, battlement, tower, rock, land mass, hill, tree, bush, rock spire, leaf
  plant and palm shrub, every shape of the prop kit but the cog wheel and the angle bracket, every shape of the ruin, traversal, harbour, light,
  industrial and machine kits, and the
  succulent, grass tuft, boulder cluster, stepping stone, timber bay,
  bamboo, stairs with side walls, spiral stairs, rock arch, bridge
  deck, buttress, log, shell and blocky tree build their topology (vertex
  count, facets, their order, the slot of each facet) from their integer and
  enum values and integer draws alone; float values, float draws and the
  seed only move vertices. The integers taken from lengths are the step count
  of the stairs (`Kit_stairs_layout::step_count`, `basic.stairs`,
  `architecture.stairs`, `architecture.spiral_stairs`), a ladder's rungs
  (from `height` and `rung_spacing`), a pier's planks (from `length`) and
  bents (from `length` and `pile_spacing`), and a rope bridge's planks (from
  `span` and `plank_gap`). Three shapes take further counts from
  lengths: the battlement its bays (from `length`, `merlon_width` and
  `crenel_width`); the railing its bays (from `length` and `bay_length`);
  the tower its merlons (round, from `width`), its
  crenels per side and corbels between the corners (square, from `width`),
  its rows of slits (as many of `slit_rows` as fit between the cut's head,
  from `opening_height`, and the corbels or the top floor, from `height`),
  and its front slits and the wall rings' plan corners (those the doorway's
  jambs leave room for, from `opening_width` and `width`). The window row
  takes its windows from `windows` and `length`, and the points of a window
  from `arch_radius` (none, a corner, a round arch). The cog wheel and the
  angle bracket have the points of their outlines from their integers and the
  detail, and their facets from the places of the points too: the ends of a
  region solid are divided into faces anew for each outline, and a boolean
  divides the faces it cuts. So has the gutter, by the ends of its brackets;
  its counts are `brackets`, `ends` and the detail. The open crate has one
  topology at every value. The bridge deck,
  buttress, log, shell and blocky tree draw integers only to choose places
  (a side, a face), never a count.
- Slots at every form: a shape of the prop, ruin, traversal, harbour, light,
  industrial and machine kits, and the bridge deck, buttress, log, shell and
  blocky tree, have facets of every slot at every form, since a piece has a
  part for each slot.
- Origin: a shape with `Kit_origin_rule::base_contains_origin` has a base
  that surrounds the origin without being centered on it (among others the
  quay wall, the pipe, the table, the cart, the well, the stairs and the
  machine parts that rest on narrow lines). A shape with
  `Kit_origin_rule::bounds_contain_origin` can rest on one point, and its
  horizontal bounds surround the origin (the boat).
- Arch heads: `make_kit_arch_head_points()` (`kit_shapes.hpp`, Q3 of
  `doc/plans/level_kit_more_shapes.md`) is the head of an opening: half an
  ellipse (`round`) or two arcs with their centers on the springing line that
  rise 1.5 half widths (`pointed`). The left half is the right half's mirror
  image to the bit, the feet and the crown are exact, and a pointed head
  lower than 1.2 of its half span is the head of that rise pressed down. It
  also serves a seeded jitter of the points along their radii. The window
  wall, the rock arch and the tunnel use it.
- Ropes: a rope (the garland's wire, the rope bridge's four ropes) is a chain
  of sheared boxes: a tube of four corners whose stretches share their
  rings, so its faces are planar along any curve.
- Lights: the stone lantern, the lamp post, the lantern, the fire, the buoy,
  the lighthouse and the garland carry light frames
  (`doc/editor/level_tools.md` "Lights on pieces"). "The kit's starting
  values" of a light are a warm white point light of 40 cd with a range of
  8 m.
- Shared points: where two parts of a surface meet (the halves of a folded
  leaf at its midrib and its tip, the two slopes of a ridge, a hull's sides at
  its stem, a hook and the coil it continues), they are one solid that shares
  the vertices of the join; a fold along the join is a hard edge ("Hard
  edges"), so a smooth shaded shape keeps it sharp. A
  concave section is closed by convex pieces that share their edges
  (the `cap_pieces` of `add_extrusion()` and `add_loft()`). Parts that only reach into one another
  (a post into a beam) stay separate closed solids.
- Hard edges: a generator names a designed sharp edge with
  `Kit_mesh_builder::add_hard_edge(a, b)` (a folded leaf's midrib, a leaf's
  rim, a fan's pleats). `write()` gives every corner at a vertex of a hard
  edge its normal: the facets met walking around the vertex both ways from
  the corner's facet up to a hard edge, weighted by their angles at the
  vertex. The facets are summed in facet order whatever the corner, so the
  corners of a smooth group have equal normal bits, which MikkTSpace needs to
  give them one tangent. `set_smooth_from(first)` makes the vertices from
  `first` to the last added shade the same way, split by the hard edges alone
  whatever the angles between their facets (a lumpy foliage clump, a limb of
  few sides).
  `add_hard_creases(first_facet)` names every edge between two facets from
  `first_facet` on that do not lie in one plane: a part of flat faces each
  mapped in its own plane (a box, a merlon, a roof course, a broken wall's
  break) keeps its creases crisp at any angle, so its shading and its map
  agree. With `Kit_crease_rim::hard` it names the edges of one facet alone too,
  for a part that a weld joins to another.
  The shape's normal style fills the other corners
  (`doc/editor/level_tools.md` "Kit brushes"); a faceted shape uses neither.
- Water is no snap to surface target (`doc/editor/level_tools.md` "Surface
  placement"): a buoy and a boat stand on their base and are sunk by hand.

### Texture coordinates

Every facet a generator makes has texture coordinate 0 on every corner
(`Mesh_attributes::corner_texcoord_0`), and the brush's tangents come from it
(`doc/editor/level_tools.md` "Kit brushes"). Texture coordinate set 1, which
`Geometry::process()` writes per facet, serves the brushed metal effect and is
not the kit's map. The rules every shape follows:

- Units: coordinates count tiles and are not normalized. One tile is
  `c_kit_metres_per_tile` (1 m) on every kit, and a material's own scale sets
  the look. A piece made larger by its parameters shows more tiles, never
  larger ones.
- Orientation: image row 0 is at `v = 0` and the map is unmirrored seen from
  outside, so every tangent has `w = +1`. Generators state coordinates from
  the final positions, so both halves of a shape with a mirror plane read
  unmirrored.
- Flat faces: a face group a generator chooses to project maps in its own
  plane, without stretch, from a texture frame (origin, x axis, up axis; the
  piece's frame by default). With `n` the face normal,
  `u_dir = normalize(cross(up, n))` (the frame's x axis where `n` is along
  `up`), `v_dir = cross(u_dir, n)` and
  `(u, v) = (dot(p - origin, u_dir), dot(p - origin, v_dir)) / tile`. On
  axis-aligned faces this is the table of the subdivided `make_box()`; on a
  slope `v` runs down the slope. Coplanar faces of one frame continue each
  other, and so do pieces placed a whole number of tiles apart. A polygon
  end, a flat band (the face of a washer, a frame, a plate with a bore) and a
  fan whose apex lies in its ring's plane map this way.
- Long members: a beam, a sweep, a rail, a pipe or a lying extrusion maps `u`
  along its length on its long faces, whatever its direction; its end faces
  map as flat faces.
- Surfaces around an axis (prism, lathe, loft, tube): `u` runs around the
  axis, growing eastward seen from the axis' top end, and `v` along the
  profile's arc length from the top end. The length around is the widest
  ring's circumference for every ring, so a taper compresses the map toward
  an apex (the facets there are denser than a tile). It is a whole number of
  tiles where the circumference is two tiles or more, and the true length
  with a seam below that. The seam lies at the piece's back, on the underside
  of a lying tube.
- Cells that differ in size: a band whose cells differ in length along takes
  its longest cell at the tile and the rest denser (`get_kit_longest_cell_t()`
  over a loft's rings, `get_kit_wire_station_s()` over a wire's four corners).
  A ring whose cells differ in length around between its rings takes each
  column's widest cell at the tile (`get_kit_widest_cell_s()`, which makes the
  loft's `point_s` and its length around); `get_kit_ring_shares()` gives the shares of
  a point over all rings together (a conch, whose lip bulges on a few). A cell beside a crack, a
  buttress or a setback is denser and nothing is stretched.
- Fans: a fan to an apex (cone, dome, a scallop's valve from its umbo)
  continues the surface map, each triangle's apex corner taking the middle
  of its base edge's coordinate along the ring. Across the edge where the
  ring seam reaches the apex the ring ends differ by the period and the apex
  corners by one cell less.
- Hard rings around flat faces: a ring around a flat face that would shade
  smooth into the band beside it is a hard edge, named by `add_loft()` and
  `add_kit_sweep()` (a generator names none of these).
- Leaves, blades, fronds and petals map fitted: `u` 0 to 1 across the width,
  `v` 0 at the tip to 1 at the attachment, each face unmirrored from its own
  side. Wood (trunk, branch, stem) maps as a surface around its axis.
- Detail: coordinates depend on the piece's parameters alone and are the same
  at every `detail` value at the same surface point. The seam place, the tile
  counts and the lengths come from dimensions, never from segment counts. A
  feature that would move with `segments` is placed by angle: the rock
  spire's ledges each take a start angle and an angular span in turns from
  seeded draws, with a column at each end, and the land mass's benches a
  centre and a half width in turns, at every detail. The seam itself lies on
  the ring point nearest the back, so where no point stands at the back at
  every detail the map turns by up to half a cell between details (the spire
  stands a column at the back).
- Rocks and terrain map as one surface patch, continuous across their smooth
  edges, with the stretch their section reports.

`Kit_texcoords` in `editor_level_tests` holds the shapes of its enforcement
list (`get_texcoord_enforced_shapes()`) to these rules at every detail value:
finite coordinates, no zero-area or mirrored facet in texture space, the
density per direction, continuity across smooth edges, tangents made from set
0, and equal texture-space bounds per slot. A shape outside the list states its
limit in its own section.

#### Builder

The code that adds geometry gives its vertices parametric coordinates (s, t),
metres of surface distance along the geometry's own two directions
(`add_vertex(position, param)`, `set_vertex_param()`). `Kit_mesh_builder`
resolves a facet's corner coordinates when the facet is added: the parameters
of its vertices when every vertex has them, else none (a facet without
coordinates writes none, and the tests report it). A `Kit_texture_scope` made
with an s period unwraps the s of each facet added while it lives against the
facet's first corner (a difference above half the period moves by one
period), so a ring closing with `(i + 1) % n` needs no seam vertex; the
builder verifies that each such facet spans less than half the period. The
scope's s and t periods are the facets' stated periods, written per facet in
tiles to the facet attribute `c_kit_texture_period_attribute` (0 for none; t is
not unwrapped): the checks accept a seam of a fraction of a tile only as a
stated period below two tiles.
`set_facet_params()` replaces the corners of the facet added last, for a
vertex that takes two values (a hard edge, a cap).

- `map_planar(first_facet, frame)` maps the facets from `first_facet` on in
  their own planes from a `Kit_texture_frame` and marks them `planar`. It runs
  only where a generator calls it; facets coplanar to float noise share one
  map.
- `map_unrolled(first_facet, frame)` maps them as `map_planar()` does and
  moves each along v to continue the facet before it across their shared edge
  along u (the two of one u direction): a strip bent about level lines (a
  curved roof's side) reads unrolled, t the slope length over the bends, and a
  flat strip reads as `map_planar()` maps it.
- `map_first_edge(first_facet)` maps each in its own plane with u along its first
  edge, from 0, and v 0 at its last corner, marked `metric`: a quad reads as a
  cell of `add_strip()`.
- `map_projected(first_facet, frame)` maps them by one projection: u along the
  frame's x axis, v against its up axis (made perpendicular to x), so the map
  runs on across every facet, a sloping facet stretched (`metric`; a land top,
  a cliff face). Every facet must face `cross(x_axis, up_axis)`, where the map
  is unmirrored; the builder verifies it. A projection from above takes x
  axis +X and up axis -Z: u runs east, v south, and the facets face +Y.
- `map_fitted(first_facet, frame)` maps them `fitted` from a `Kit_leaf_frame`
  (a leaf's tip, attachment and half width across): u 0 to 1 across, v 0 at
  the tip to 1 at the attachment, the upper face (the side of
  `cross(attachment - tip, across)`) and the underside each unmirrored from
  its own side. The facets named in the optional `wall_facets` (the rim wall
  and caps, ascending facet indices) map as flat faces about the upper normal
  in the frame's units, from the attachment or the optional `wall_origin` (a
  point on the axis), about u = 0.5 (a rim about the axis, a fan leaf's, stays
  inside the faces' u whatever its sides).
- `set_texture_kind()` marks the facets added after it `metric`, `planar` (a
  projection in the facet's own plane, without stretch) or `fitted` (a part
  spanning one image, a leaf), stored in the facet attribute
  `c_kit_texture_kind_attribute`, which the checks read and the brush's
  geometry drops. `Kit_texture_scope` saves the periods and the kind and
  restores them when it ends, optionally setting them
  (`Kit_texture_scope{builder, s_period, kind, t_period}`); scopes nest. The
  `map_*()` calls and the box maps state no period for the facets they map.
- `write()` writes corner texture coordinate 0 of every corner that has
  coordinates, a metric or planar one divided by `c_kit_metres_per_tile`, a
  fitted one as it is. `add_mesh()` takes a source mesh's corner texture
  coordinate 0 as the parameters of a facet whose corners all have it, and
  `extract_kit_slot_mesh()` copies texture coordinate 0.

#### Building blocks

`kit_blocks.hpp` holds shared solids that state their own parametric
coordinates. A `Kit_frame` (`kit_frame.hpp`; origin and three axes that
may be sheared and scaled) says where a part stands; the makers
`make_kit_frame_turned()`, `_leaning()`, `_sloping()`, `_rising()` and
`_along()` (a lying lathe, its frame's x straight down) build the usual ones.

- `Kit_mesh_builder::add_box(frame, lo, hi, map)` is the box `[lo, hi]` of a
  frame; its `Kit_box_map` maps the faces `upright` (as flat faces from the
  box's frame, `planar`), `along` an axis (the four long faces s along it, the
  ends upright), `longest` (along the longest side where it is `longest_ratio`
  times the next, else upright) or `fitted` (one image per face), with an
  optional texture frame of its own (boxes of one row continue each other), an
  offset and quarter turns. No map continues across a box's edge, so its
  twelve edges are hard (`add_hard_creases()`): a sheared brace stays crisp
  where its end meets a long face within the crease angle. `add_box(lo, hi)`
  maps upright from the piece's frame, `add_beam()` along its length.
- `add_loft()` joins rings of equal point count (a loop each, or a row each
  for a grid) with bands of quads or triangle pairs (`Kit_loft_cell`, per
  cell when listed) and closes them with polygon ends (or convex pieces),
  fans to a point, paired quads, nothing, or a loop back to the first ring;
  slots per band, cell or end, and per cell of the fan ends
  (`end_cell_slots`). It maps `around` (s around from the seam point, the
  length around a whole number of tiles from two tiles up and the s period
  set to it, t from the last ring, or `ring_t`, and from the last fan point
  where `end_t` states the fan points' t (a hill's crest; a fitted loft with
  a fan states it); `ring_s` turns a ring's s by a share of the period (a
  ring set half a column on from the one below); the rings joined
  by bands that are no flat face are one surface, which takes its widest
  ring's share of the length around, so a bore keeps its own density apart
  from its rim), `along` (s along the rings, t around, the length around a
  whole number of tiles from two tiles up and stated as the t period) or
  `fitted` (the given shares, a cell whose shares fall going around read as
  1 - share, so the folded back of a blade is unmirrored from its own side).
  Polygon and paired ends, bands whose two rings lie in one plane and fans
  whose point lies in their ring's plane map from its `flat_frame`; other
  fans continue the surface map to their point, at its `end_t` where stated (a
  ribbon's tip at the end of its arc). The rings in `hard_rings` are hard
  edges, and so is a ring around a flat face that would shade smooth into
  the band beside it (an edge within the builder's crease angle, or any edge
  of a `smooth` loft).
- `add_lathe()` makes the rings of a profile around a frame's y (a circle of a
  phase, or a plan outline, scaled per point) and lofts them with the length
  around from its widest ring and t from the profile (or `ring_t`, metres per
  ring, where the rings follow `detail`), so tile counts do not change with
  `segments`. Its seam is the ring point nearest the piece's back (-Z), or
  nearest down on a lathe that lies. The flat faces of a lathe whose axis
  lies more than 45 degrees from up take world up as their frame's up axis (x
  along up crossed with the axis), so a lying barrel's, tank's, wheel's or
  flange's caps show the image upright. `add_prism()` is a lathe of two
  rings, `make_kit_ring_profile()` the profile of a ring of rectangular
  section for a loop.
- `add_extrusion()` lofts an outline (counter-clockwise seen from its front)
  to its back, the outline moved by a depth or a list of back points, or to
  an apex (a pyramid); a concave outline closes with convex cap pieces. Its
  sides map `around` (a standing solid) or `along` (a lying one, s from the
  back to the front), with the outline's own length around and the seam at
  its first point, and its caps from its `flat_frame`.
- `add_sweep()` carries a section of (side, up) factors along stations that
  each hold a centre and scaled side and up vectors, open between two polygon
  ends or closed. It maps along (s the arc length through the centres, or
  `station_s`, metres per station, where the stations follow `detail`; t
  around the first station's section), takes its seam point by the lathe's
  rule from the first station's frame, and its end rings are hard edges by the
  loft's rule. `add_kit_wire()` is a sweep of a four-corner section along
  `Kit_sweep_station`s; `add_kit_flat_prism()` an extrusion of a level outline
  down by a depth, either way around; `add_kit_outline_prism()` an extrusion
  of an (x, y) outline from one z to another (a dentil, a railing member);
  `add_kit_bored_plate()` a plate with a bore (the cam, a camshaft's lobe):
  the rim wall and the bore wall two lofts mapped around, each from its own
  ring's length, and the two faces between them flat strips mapped by
  `map_planar()`.
- `add_kit_ring_wall()` (`kit_ring_wall.hpp`) is an upright wall around a room, between
  an outer and an inner outline of equally many corners, each once around the axis, with
  openings through it (the tower's wall).
  - An opening has two jambs and a height from and to. A jamb is straight, or goes by way of
    a throat between the faces (an arrow slit). Openings of equal jambs are over each other.
  - Each face takes the corners of its outline and the jambs in the order of their angles
    around the axis, without the corners nearer to a jamb than the clearance or inside an
    opening with a throat. So the two faces may have different counts. They are joined
    through the wall at each jamb, and at each corner that both have on the same side of the
    jambs; the level faces between two such lines are quads or `add_band()` triangles.
  - Every height at which an opening starts or ends goes all around, so faces share points.
  - The faces map around, each by its own length and a whole number of tiles, t down from the
    top; a jamb by `ruled` strips, and the level faces by `map_planar()`.
- `Kit_mesh_builder::add_strip()` joins two rows of added vertices of equal
  count with quads, a triangle where a row repeats a vertex (a fan), open or
  closed; its facets take the parameters of their vertices, or `ruled` ones (s
  the arc length along the first row from index 0, t the length of each
  ruling, 0 on the second row), or `none` (the caller maps them, a flat face
  on the vertices of a surface; `add_band()` takes it too).
- `add_kit_sweep()` (`kit_leaf.hpp`) sweeps by `erhe::geometry` `make_sweep()`
  and maps the sweep as wood: u around the profile from the point nearest the
  back (`get_kit_texture_seam_point()` on the first station's frame) at the
  widest taper key's scale of the length around, or the caller's
  `widest_scale` where the keys follow the stations (a palm trunk's rings), a
  whole number of tiles from two tiles up and stated as the s period; the length around is
  `around_length`, the profile's length at scale 1 from the caller's
  dimensions (a polygon's own length follows its side count), or the measured
  profile at 0; v the spine's arc length from its end; a collapsed tip's
  corners take the middle u of their base edges and v 0; the caps map as flat
  faces, and a cap's ring that would shade smooth into the side is a hard
  edge (a palm nut's top).
- `add_leaf()` makes a leaf's rings by `make_sweep()` and lofts them `fitted`
  with a fan to the tip: u each profile point's share across the width before
  the roll, v 1 less the ring's arc length share along the spine, the tip at
  v 0; its base cap's facets are walls of `map_fitted()`,
  about the upper face's normal at the attachment in the leaf's width and arc
  length. `add_leaf_shell()` is a thin closed leaf: a fan from a hub over a
  rim (counter-clockwise about the upper face's normal), its copy moved by an
  offset underneath, a wall of planar quads between the two rims and, on an
  open rim, a quad end wall at each end; the rims, the edges between wall
  quads and the named spokes (folds) are hard edges, and it maps by
  `map_fitted()` from its `Kit_leaf_frame`, naming its wall quads, with the
  hub as the walls' origin (an open fan's two end walls meet at the hub with
  one u). `make_kit_leaf_frame()` makes the frame that bounds a
  leaf's points along its direction and across it.

- `add_kit_rock_piece()` (`kit_rock.hpp`) is one rock: uneven sides around the axis through the
  stations of a `Kit_rock_form`, the rock's place, size, turn and roughness in a `Kit_rock_piece`. It draws its
  own count of sides, and `get_kit_rock_draw_count()` says how many draws that takes. `add_kit_stone()` is one
  whose corners are cut by chamfers from the base to the top, for the boulder cluster and the stepping stone.
- `add_kit_rock_shaft()` (`kit_rock_shaft.hpp`) is the shaft of the rock spire: rows (`Kit_rock_shaft_row`) over
  columns that stand at the back, at both ends of each ledge and evenly between them. Its three streams
  are apart (`Kit_rock_shaft_draws`), so the ledges stay where they are at every column count.
- `make_kit_rock_face()` (`kit_rock_face.hpp`) makes the points of the cliff's face from its rows, bulges, patches
  and column features, and `add_kit_grid_solid()` (`kit_grid_solid.hpp`) the solid behind a standing grid (the cliff) or
  under a lying one (the shore).
- `make_kit_hex_lattice()` and `limit_kit_rise()` (`kit_lattice.hpp`) lay out the basalt columns and bring their tops within a
  step of their neighbours. `get_kit_loft_lengths()` measures rings of points, and `get_kit_loft_steepest_degrees()`
  the steepest facet of a loft over them (the slope checks of the hill and the ground patch).
- `add_kit_trunk()`, `add_kit_limb()`, `add_kit_foliage_clump()` and `add_kit_foliage_tier()`
  (`kit_foliage.hpp`) are the pieces of the tree and the bush, the clump of the hill too. The drawing ones take a
  fixed count of draws (`c_kit_trunk_draw_count` and so on). The caller states the wind branch of a limb and
  of the clump on it; a tier puts each of its sides on a branch of its own. `add_kit_stem()` is the stem of the leaf
  plant and the palm shrub, with one draw for each side.
- `Kit_leaf_arc`, `add_kit_ribbon()`, `add_kit_frond()` and `add_kit_pointed_leaf()` (`kit_leaf_arc.hpp`) are the
  leaves of the plants, the grass, the succulent and the bamboo ("Plant parts" below), and `add_kit_tube()`
  (`kit_leaf.hpp`) the trunk, the crownshaft and the nuts of the palms.

Each of the rocks, the shaft, the grid solid, the foliage pieces and the leaves is a `Kit_part_block` too, with a check that says why values
make no piece; the nodes of `doc/editor/geometry_nodes.md` "Trees, leaves, rocks and wind" and "Rock faces, ground and lattices" use them.

- **Regions** (`kit_region_section.hpp`, `kit_region_blocks.hpp`): a `Kit_region_section` is a 2D region (`doc/erhe/region_2d.md`) as the section
  of a solid: loops of points with the edge of the region each side is made from, and convex pieces. Its loops are the outlines of
  `region_convex_pieces()`, so each corner of the inside has a vertex of its own at each end.
  A hole that touches its outer is one loop with it, so whether a side is of a hole goes by its edge (`get_edge_kind()`).
  - `check_kit_section_pieces()` refuses pieces that are thinner than 4 steps of `float` at the reach of the solid, or not strictly convex there. The
    same height is the `least_corner_height` of the pieces, so that joining triangles leaves no corner that float flattens.
  - `Kit_region_extrusion_part` makes the sides of each loop by `add_loft()` with open ends, and `add_kit_region_ends()` the two ends on the same
    vertices, with the hard edges that `add_loft()` gives a polygon end. A region of one loop gives the mesh of `add_extrusion()` to the bit. The
    sides map by the length of their own loop, from its first point, which is its least one in x.
  - The narrow end of a taper is `region_offset()` inward, which keeps each edge, paired by its source edges.
  - `Kit_region_lathe_part` is an `add_lathe()` loop for each loop of the section, or for a loop with edges on the axis an `add_lathe()` from the axis to
    the axis for each way between them; each `Surface` states the edges it follows. A round section has a seam of the texture along the ring nearest the axis.
  - `Kit_sweep_part` takes a section in place of its list of factors: an `add_sweep()` with open ends for each loop, and the ends as above.
  - The facets of the sides come first, loop after loop, in the order of `Kit_region_section::edges`; an edge of the region has its name there. A
    `Kit_extrusion_part` to a point of a region keeps the section in its shape for that.

A block keeps the builder's slot where no slot list is given and restores it
after. The builder adds no ring solid or prism of its own: rings are
`add_loft()` and `add_lathe()` (`add_prism()`), boxes `add_box()` and
`add_beam()`, the rest `add_strip()`, `add_band()` and `add_mesh()`.

#### Part lists

`Kit_part_list` (`kit_part_list.hpp`) records block calls with their frame and
slot; `run_kit_part_list()` makes them in order on one `Kit_mesh_builder`.
Joining, transforming and repeating a list make one entry that refers to the
lists it is made from, so only the run expands them. A part no transform
touches keeps its bits. `weld_kit_parts()` makes one skin of a list by
`Kit_mesh_builder::weld_from()`: vertices within the near miss distance
(`c_kit_near_miss_distance` of the extent, taken as 1 m at least) become the
first of them, facets with fewer than three points left go, and corners keep
their texture coordinates. `branch_kit_parts()` puts a list on a wind branch and `set_kit_parts_leaf()` gives it leaf
coordinates; a transform moves the branch with its part. A new block derives from `Kit_part_block`
(`kit_part_blocks.hpp`). The geometry graph's `part` pins carry these lists
(`doc/editor/geometry_nodes.md` "Node types").

#### Hand-built faces

Faces a generator adds itself state their texture coordinates by these
recipes:

- A literal face or face group (the wedge, the stairs' side walls, the
  entablature's end caps, a ring roof body's floor): read `get_facet_count()`
  before adding it and call `map_planar(first_facet, frame)` after, with the
  piece's frame (`Kit_texture_frame{}`), or the part's frame where the part
  leans or turns, so coplanar faces continue each other. Explicit coordinates
  (`set_facet_params()`, `add_vertex(position, param)`) serve a face that
  continues a parametric surface (an arch groove continuing its strip's s).
- A file-local helper that adds a part of several faces states their
  coordinates itself, so every call site has them: `add_roof_course()` reads
  the facet count on entry and maps its faces by `map_planar()` from the
  piece's frame before it returns, so u runs along the eave and the courses
  of a slope continue each other, and names its creases hard
  (`add_hard_creases()`): no face's map continues across them.
- A face on the vertices of two blocks, or of a block and a strip, states its
  coordinates explicitly (`map_planar()`, `set_facet_params()`): a loft's
  vertices carry that loft's (s, t), and a facet whose vertices all carry
  parameters takes them, so it would read two unrelated maps. A `ruled` strip
  writes its corners only, so a face on its vertices has no coordinates until
  it states them.
- A ring roof's sides (the slab's underside, fascia and top, the body's wall
  and slope) are faces side by side between rings of corners, a triangle where
  a ring's side collapses (hip ends, ridge, apex), mapped by `map_unrolled()`
  from the piece's frame: s along the eave, t the slope length over the rings,
  so a curved roof's map continues across its ring lines (a `ruled` cell with
  a collapsed row has no texture area). Each side maps by itself, so the hip
  lines and each group's first and last ring (eave, fascia, ridge) are hard
  edges.
- The arch's four faces are strips whose vertices carry (s, t): s the arc
  length along the face's measured row over the whole arch, its outer row on
  the front and the back (the widest edge, so the inner row is denser); t
  across the face from the stones' envelope, so a stone recessed or cut back
  at a joint keeps its place across. The strips of one face continue each
  other across stones and grooves.
- A flat face of a loft (a polygon or paired end, a flat fan, a flat band)
  does not continue the map of the band it meets, so `add_loft()` names its
  ring a hard edge where the two would shade smooth; the caller names no such
  ring. A hard edge's vertices are shaded by the builder, which averages their
  facets whatever the angle, so a `by_angle` loft with a hard ring also names
  the edges sharper than the crease angle that reach it through such edges
  (`Kit_mesh_builder::add_hard_edges_by_angle()`): a hex prism or a rock keeps
  its arrises sharp at the named end. The crease angle is the builder's: a
  generator makes its builder with the shape's
  (`Kit_mesh_builder builder{get_kit_crease_degrees(values)}`).
- A bolt's helical shank maps u around the axis from the back and v by the
  profile's arc length from the top, taken along the thread's rise, so the map
  continues across the turns, its length around by `get_kit_around_length()`;
  its tip cap and start and end faces are planar, its tip ring, roots and
  crests hard.
- A rock or terrain surface maps as one patch of its loft's own grid,
  continuous across its smooth edges; the flat faces beside it (a cliff's ends
  and base, a shore's skirt) map planar and meet it at hard edges.
- A flat face group (the window wall's wall faces, the pediment's body, the
  stairs' flight body) maps by `map_planar()` from the piece's frame. A part of
  flat faces only (a merlon, a broken wall) names its creases hard
  (`add_hard_creases()`); the door wall's walls through the slab name their
  edges on the faces hard and the sharper edges reaching them
  (`add_hard_edges_by_angle()`), so the reveal's chamfer meets a jamb crisp. A window
  surround's `ring_t` comes from its rings' offsets, a band as long as a
  square corner's cell, so the segment count does not move it; the rings the
  flat wall meets are hard rings (the flat band's are the loft's own), a
  pediment's rake ridges hard edges.
- A seam of a fraction of a tile belongs to a ring shorter than two tiles
  around: the column's lathes and the torii's posts and sleeves.

In a shape's section, a "Texture coordinates" line states how that shape's
map differs from these rules.

## Level of detail

Every shape takes the float parameter `detail` (`c_kit_detail_parameter`),
its last, which `Kit_shape_library` adds to every definition
(`make_detail_parameter()`): a ratio from 0.1 to 1, default 0.5, never
derived. At the default a shape builds with its own counts, so a piece's
mesh is the one it had before the parameter existed; lower values make fewer
triangles, higher values more. The default is left out of a piece's
canonical text, and a text without `detail` reads as the default
(`Kit_text_presence::unless_default`), so records written before the
parameter read and keep their mesh key.

A shape whose mesh follows the detail is `Kit_detail_response::scaled`; a
`fixed` shape builds one mesh at every value and its row is disabled ("This
shape has one level of detail"). A count follows the detail factor (detail
/ 0.5, `get_kit_detail_factor()`, 1 for a fixed shape) by
`kit_detail_count()`: its own value times factor ^ (1 / dimensions) (1 for a
ring's points, 2 for each of two counts that multiply, such as a grid's
columns and rows), rounded to whole steps from its own value (a step of 2
keeps the parity of a count whose odd values build differently) and kept
between a least and a most. Two ways use it:

- Detail counts: `Kit_shape_definition::detail_counts` names int parameters
  (`Kit_detail_count`: parameter, dimensions, step, and the fewest the
  detail lowers it to: the cylinder's and the pillars' round sides keep 6),
  scaled within the parameter's range (`get_kit_detail_values()`); the library makes such a
  shape scaled and wraps its generator and its other callbacks describing
  the mesh (walkability check, seam sides, connectors, light frames,
  collision kind), so all of them see the scaled counts.
- Counts of the generator's own: the generator reads the factor and scales
  its fixed counts (stations, sides, points across); its definition states
  `detail_response = scaled`. Where a count's points take random draws, the
  generator draws the default count's values and samples them at the scaled
  count, so the detail moves no draw and the plant or the piece keeps its
  layout at every detail.

The detail keeps a shape's form: the same parts in the same places, coarser
or finer. `Kit_detail` checks that a shape's bounds at every detail lie
within a tenth of their diagonal of the default's.

The kit's triangle ceiling holds at the default detail and scales by the
factor above it (`Kit_shape_library::get_triangle_ceiling()`). Parts no
count reaches keep their triangles: the share is the counts' share.

The shapes with detail counts scale their `segments`: `basic.cylinder`,
`architecture.pillar`, `architecture.column`, `architecture.torii`,
`architecture.window_wall`, `architecture.tunnel`, `nature.land_mass`,
`nature.hill` (two dimensions), `nature.rock_spire` (step 2),
`nature.rock_arch`, `nature.log`, `nature.dune`, `nature.ground_patch`,
`prop.barrel`, `prop.pot`, `prop.cart`, `prop.well`, `harbour.pier`,
`harbour.mooring`, `harbour.buoy`, `harbour.lighthouse`, `light.lamp_post`,
`industrial.pipe`, `industrial.tank`, `ruin.broken_pillar` and
`ruin.broken_arch`. `architecture.window_row` scales the edges of its arches
("Window row"), and `architecture.gutter` those of its channel and brackets
("Gutter"). The vegetation scales counts of its own:

- `nature.palm` and `nature.palm_clump` (and the trunk sides, `segments`,
  of the palm): a feather frond's steps follow the factor; from 5/3 of the
  default a palm's fronds take two segments across each half, their
  undersides arching down to the edges ("Leaf helper"), and their steps the
  rest of the factor. A fan leaf's sectors and the nuts' points follow the
  factor, the trunk's stations (in pairs, so the rings keep alternating) and
  sides its square root each.
- `nature.palm_shrub` and `nature.leaf_plant`: the blades' and spears'
  stations, the stalks' and the croziers' stations (their own at the
  default, evenly spaced otherwise), the pinnate fronds' leaflet pairs and
  the stems' sides; the fans' fingers and the hearts' outlines are the
  leaves' form and stay.
- `nature.succulent` and `nature.grass_tuft`: a blade's station table is
  interpolated between its stations, or thinned to its first, its last and
  evenly spaced others (`get_blade_stations()`; an ear, a plume and a
  panicle keep at least their own); the stems' and the bud's sides.
- `nature.tree` and `nature.bush`: the foliage clumps' and the conifer
  tiers' points around, the trunk's and the limbs' sides.
- `nature.bamboo`: the canes' sides; the nodes, sprays and leaves are the
  plant's form.

The other shapes are converted step by step (`doc/plans/level_kit_detail.md`).

## Shading

Every shape takes the enum parameter `shading` (`c_kit_shading_parameter`,
`make_shading_parameter()`), which `Kit_shape_library` adds after the
shape's own parameters and before `detail`, at the shape's
`default_shading`: `faceted`, or `smooth`, the shape's normal style with its
hard edges. A normal style is never faceted; unless the shape names its
own, it is smooth with hard edges above 50 degrees
(`c_kit_default_hard_edge_degrees`), so a turned part of eight or more
segments shades round while a box's corners and a cap's rim stay sharp. The
parameter is never derived and leaves the mesh as it is; the normals follow
it (`get_kit_shading()`). Like `detail`, the default is left out of a
piece's canonical text and a text without it reads as the default
(`Kit_text_presence::unless_default`), so pieces saved before the parameter
read and keep their mesh key.

Round and organic shapes default to smooth, boxy and flat ones to faceted
(their smooth style differs from faceted only at chamfers and slopes):

- Smooth: the cylinder, pillar, column, arch, tunnel, tower, torii and the
  broken pillar and arch; the props, harbour, industrial and light shapes
  with turned or curved parts (`prop.barrel`, `prop.pot`, `prop.well`,
  `prop.cart`, `harbour.lighthouse`, `harbour.buoy`, `harbour.mooring`,
  `harbour.boat`, `harbour.pier`, `industrial.tank`, `industrial.pipe`,
  `industrial.antenna`, `light.lamp_post`, `light.lantern`, `light.fire`,
  `light.garland`), `traversal.rope_bridge`, `architecture.spiral_stairs`,
  `architecture.railing`, `architecture.stone_lantern`; the hill, dune,
  shore, ground patch, log and shell; the plants and the machine parts; the
  boulder cluster and the stepping stone.
- Faceted: every other shape, among them `nature.rock`,
  `nature.rock_spire`, `nature.rock_arch`, `nature.basalt_columns`,
  `nature.cliff` and `nature.land_mass`, whose smooth style is the 80
  degree crease.

Groups with hard edges of their own:

- Rocks: the 80 degree crease, a boulder's or a piece's flat base and flat
  top outlines hard edges.
- Plants (the 80 degree crease): the tree's and the bush's trunk, limbs,
  twigs, clumps and conifer tiers are smooth vertices (`set_smooth_from()`),
  with hard edges at a flat base on the ground and a tier's drooping rim. A
  succulent's or grass tuft's blade has its two edges hard from base to tip,
  a stem its ground ring. The bamboo's node bands are slots of their own, so
  their rings stay sharp, and a leaf's outline is hard; a cane of three or
  four sides stays faceted at the crease. The palms and the leaf plant shade
  smooth with hard edges above 75 degrees and their folds and rims hard.
- The arch: its four arrises and the creases across its faces at the joint
  grooves, the steps between stones and the feet are hard edges, so the
  grooves shade crisp while the faces between them curve smooth.
- Machine parts: a bolt's thread marks its roots and crests hard (a lathe's
  `hard_rings`, the helix's root and ridge lines).
- Ropes (`light.garland`'s wire, `traversal.rope_bridge`'s ropes): a rope is
  a tube of four sides, smooth vertices with its two end caps hard loops.

## Slots and palette

The palette (`Kit_shape_library::get_palette()`, base colors linear):

| Material | Base color | Roughness | Metallic | Emissive |
|---|---|---|---|---|
| Kit Stone | (0.50, 0.50, 0.47) | 0.85 | 0 | - |
| Kit Floor | (0.42, 0.34, 0.26) | 0.75 | 0 | - |
| Kit Plaster | (0.78, 0.72, 0.60) | 0.9 | 0 | - |
| Kit Trim | (0.60, 0.56, 0.50) | 0.8 | 0 | - |
| Kit Wood | (0.45, 0.29, 0.15) | 0.7 | 0 | - |
| Kit Dark Wood | (0.16, 0.09, 0.05) | 0.7 | 0 | - |
| Kit Vermilion | (0.72, 0.07, 0.03) | 0.55 | 0 | - |
| Kit Rock | (0.36, 0.35, 0.34) | 0.95 | 0 | - |
| Kit Earth | (0.36, 0.24, 0.14) | 0.95 | 0 | - |
| Kit Grass | (0.22, 0.42, 0.12) | 0.9 | 0 | - |
| Kit Foliage | (0.10, 0.32, 0.08) | 0.85 | 0 | - |
| Kit Autumn Foliage | (0.48, 0.22, 0.05) | 0.85 | 0 | - |
| Kit Bark | (0.22, 0.15, 0.09) | 0.95 | 0 | - |
| Kit Dark Rock | (0.13, 0.12, 0.11) | 0.95 | 0 | - |
| Kit Sand | (0.76, 0.62, 0.40) | 0.95 | 0 | - |
| Kit Shell | (0.85, 0.78, 0.70) | 0.6 | 0 | - |
| Kit Roof Tile | (0.52, 0.20, 0.12) | 0.8 | 0 | - |
| Kit Water | (0.04, 0.18, 0.30) | 0.1 | 0 | - |
| Kit Shallow Water | (0.10, 0.40, 0.42) | 0.1 | 0 | - |
| Kit Straw | (0.66, 0.55, 0.30) | 0.9 | 0 | - |
| Kit Bamboo | (0.30, 0.42, 0.10) | 0.55 | 0 | - |
| Kit Golden Bamboo | (0.68, 0.52, 0.16) | 0.55 | 0 | - |
| Kit Pale Wood | (0.62, 0.47, 0.28) | 0.8 | 0 | - |
| Kit Coral | (0.80, 0.30, 0.18) | 0.7 | 0 | - |
| Kit Glow | (1.00, 0.72, 0.36) | 0.4 | 0 | (2.20, 1.20, 0.35) |
| Kit Metal | (0.22, 0.23, 0.25) | 0.5 | 0.6 | - |
| Kit Rust | (0.32, 0.13, 0.06) | 0.85 | 0.4 | - |
| Kit Cloth | (0.70, 0.64, 0.52) | 0.95 | 0 | - |
| Kit Red Cloth | (0.55, 0.07, 0.06) | 0.95 | 0 | - |
| Kit Blue Cloth | (0.08, 0.17, 0.42) | 0.95 | 0 | - |
| Kit Clay | (0.58, 0.27, 0.15) | 0.8 | 0 | - |
| Kit Ember | (0.60, 0.18, 0.05) | 0.6 | 0 | (1.60, 0.45, 0.08) |
| Kit Steel | (0.70, 0.72, 0.75) | 0.35 | 0.6 | - |
| Kit Brass | (0.78, 0.58, 0.22) | 0.35 | 0.6 | - |
| Kit Leaf | (0.17, 0.53, 0.13) | 0.6 | 0 | - |
| Kit Young Leaf | (0.40, 0.70, 0.18) | 0.55 | 0 | - |
| Kit Autumn Leaf | (0.80, 0.37, 0.08) | 0.7 | 0 | - |
| Kit Grass Blade | (0.34, 0.65, 0.18) | 0.7 | 0 | - |

The last four are leaf materials (`doc/erhe/leaf_material.md`): the light
behind a leaf shows through it, tinted by its transmission color.

| Material | Transmission | Transmission color | Thickness |
|---|---|---|---|
| Kit Leaf | 0.40 | (0.45, 0.75, 0.12) | 0.06 m |
| Kit Young Leaf | 0.45 | (0.60, 0.85, 0.20) | 0.06 m |
| Kit Autumn Leaf | 0.40 | (0.95, 0.55, 0.12) | 0.06 m |
| Kit Grass Blade | 0.35 | (0.55, 0.80, 0.18) | 0.04 m |

A leaf material's base color is its opaque counterpart's divided by
`1 - transmission`, so a lit leaf reflects as much as the opaque material
does. The shapes' leaves are closed thin solids, so the thickness is over the
thickest leaf the shapes make (palm fronds and banana blades about 5 cm,
grass blades about 3.6 cm): transmitted light's shadow is looked up at the
far face. `make_palette_material()` makes a palette entry with a
transmission a leaf material, single sided, its back face copying the front.

Each slot name has a `Kit_slot_palette` (`get_slot_palettes()`,
`find_slot_palette()`): its default material and a few alternatives, by
palette name:

| Slot | Default | Alternatives |
|---|---|---|
| stone | Kit Stone | Kit Rock, Kit Plaster, Kit Wood, Kit Shell, Kit Clay |
| floor | Kit Floor | Kit Wood, Kit Stone, Kit Earth |
| wall | Kit Plaster | Kit Stone, Kit Wood, Kit Trim |
| trim | Kit Trim | Kit Wood, Kit Stone, Kit Plaster |
| rock | Kit Rock | Kit Stone, Kit Earth |
| earth | Kit Earth | Kit Grass, Kit Rock, Kit Stone, Kit Sand |
| grass | Kit Grass | Kit Earth, Kit Foliage |
| foliage | Kit Foliage | Kit Autumn Foliage, Kit Grass |
| leaf | Kit Leaf | Kit Young Leaf, Kit Autumn Leaf, Kit Foliage |
| young_leaf | Kit Young Leaf | Kit Leaf, Kit Autumn Leaf, Kit Grass |
| blade | Kit Grass Blade | Kit Leaf, Kit Autumn Leaf, Kit Grass, Kit Straw |
| bark | Kit Bark | Kit Wood, Kit Rock |
| cliff | Kit Dark Rock | Kit Rock, Kit Stone, Kit Sand |
| sand | Kit Sand | Kit Earth, Kit Rock |
| roof | Kit Roof Tile | Kit Wood, Kit Stone |
| water | Kit Water | Kit Shallow Water |
| wood | Kit Wood | Kit Vermilion, Kit Dark Wood, Kit Bark |
| shoot | Kit Grass | Kit Foliage, Kit Autumn Foliage |
| plume | Kit Straw | Kit Shell, Kit Bark, Kit Autumn Foliage |
| cane | Kit Bamboo | Kit Golden Bamboo, Kit Straw, Kit Dark Wood |
| sapwood | Kit Pale Wood | Kit Wood, Kit Straw, Kit Shell |
| heartwood | Kit Wood | Kit Dark Wood, Kit Bark, Kit Pale Wood |
| shell | Kit Shell | Kit Sand, Kit Stone, Kit Coral |
| coral | Kit Coral | Kit Shell, Kit Vermilion, Kit Sand |
| glow | Kit Glow | Kit Ember |
| metal | Kit Metal | Kit Rust, Kit Dark Wood, Kit Stone, Kit Steel, Kit Brass |
| cloth | Kit Cloth | Kit Red Cloth, Kit Blue Cloth, Kit Straw |
| steel | Kit Steel | Kit Brass, Kit Metal, Kit Rust |

## Derive ranges

The derivable parameters, their derive ranges and the default masks (masked
in bold) of the shapes whose sections below do not state them; every seed
and every segment count is fixed.

| Shape | Derivable (range) |
|---|---|
| basic.block | width, height, depth (0.5 - 3 modules, step 0.25) |
| basic.wedge | run (2 - 4 modules), rise (0.25 - 1.25 modules), width (1 - 3 modules), step 0.25 |
| basic.cylinder | radius (0.25 - 1.5 modules, step 0.05), height (0.5 - 3 modules, step 0.25) |
| basic.stairs | rise (0.25 - 1.5 wall heights, step 0.05), width (1 - 3 modules, step 0.25); step_rise_limit fixed |
| basic.floor_slab | width, depth (1 - 4 modules, step 0.5), thickness (0.1 - 0.4 m, step 0.05) |
| architecture.wall | length (1 - 6 modules, step 0.5), height (0.75 - 1.25 wall heights, step 0.05), thickness (0.15 - 0.4 m, step 0.05) |
| architecture.door_wall | length (2.5 - 6 modules, step 0.5), height (0.85 - 1.25 wall heights), thickness (0.15 - 0.4 m), opening_height (2.0 - 2.4 m), step 0.05; opening_width (0.9 - 1.6 m, step 0.1) |
| architecture.pillar | profile, width (0.3 - 1 modules), height (0.5 - 1.5 wall heights), step 0.05 |
| architecture.arch | span (2 - 4 modules, step 0.25), rise (0.8 - 1.2 wall heights), depth (0.3 - 1 modules), thickness (0.2 - 0.5 m), step 0.05 |
| architecture.column | order, height (0.8 - 1.6 wall heights, step 0.05), width (0.3 - 0.9 modules, step 0.05), flutes (12 - 24), taper (0 - 0.2, step 0.01) |
| architecture.entablature | length (1 - 4 modules, step 0.5), height (0.2 - 0.35 wall heights), cornice (0.05 - 0.3 m), step 0.01; depth (0.3 - 0.9 modules, step 0.05), frieze |
| architecture.torii | width (2.5 - 5 m, step 0.25), height (3.2 - 4.8 m, step 0.1), **curve** (0 - 0.15, step 0.01), post_width (0.2 - 0.45 m, step 0.01), lean (0 - 4 degrees, step 0.5) |
| architecture.battlement | length (1 - 6 modules, step 0.5), height (0.8 - 1.2 m), thickness (0.2 - 0.6 m), merlon_height (0.7 - 1.2 m), crenel_width (0.5 - 1 m), step 0.05; merlon_width (0.8 - 1.6 m, step 0.1), merlon |
| architecture.tower | profile, width (3 - 6 m, step 0.5), height (1.2 - 3 wall heights, step 0.1), batter (0 - 8 degrees, step 0.5), wall (0.3 - 0.6 m, step 0.05), top, slit_rows (0 - 2); opening_width and opening_height fixed |
| architecture.roof | form, width, depth (2 - 8 modules, step 0.5), pitch (20 - 45 degrees, step 5), overhang (0.1 - 0.5 m), curve (0 - 0.3), step 0.05 |
| architecture.window_wall | length (2.5 - 6 modules, step 0.5), height (0.85 - 1.25 wall heights), thickness (0.15 - 0.4 m), opening_height (1.0 - 1.3 m), sill_height (0.7 - 1.0 m), step 0.05; opening_width (0.8 - 1.6 m, step 0.1), head, mullions (0 - 2), transoms (0 - 1); segments fixed |
| architecture.pediment | width (2 - 8 modules, step 0.5), pitch (12 - 30 degrees, step 1), depth (0.3 - 0.9 modules, step 0.05), recess (0.05 - 0.2 m, step 0.01), dentils (6 - 12) |
| architecture.stepped_platform | width, depth (3 - 8 modules, step 0.5), tiers (1 - 5), tier_rise (0.15 - 0.35 m), tier_inset (0.3 - 0.5 m), step 0.05 |
| architecture.stone_lantern | height (1.2 - 2.1 m, step 0.1), width (0.5 - 0.8 m, step 0.05), cap (every value), **cap_curve** (0.2 - 0.9, step 0.05) |
| nature.rock | form, **size** (0.6 - 1.5 modules, step 0.05), roughness (0.25 - 0.8, step 0.01), pieces (1 - 4) |
| nature.land_mass | footprint (3 - 8 modules, step 0.5), height (0.5 - 2 modules, step 0.25), **erosion** (0.2 - 0.9, step 0.01) |
| nature.hill | radius (2.5 - 6 modules, step 0.5), **height** (0.5 - 0.9 modules, step 0.05), rocks (1 - 3) |
| nature.tree | **trunk_height** (0.4 - 0.8 wall heights, step 0.05), **canopy_size** (1.5 - 3 modules, step 0.1), species |
| nature.bush | **size** (0.6 - 1.4 modules, step 0.05), twigs (2 - 4) |
| nature.cliff | length (2 - 16 modules, step 0.5), **height** (1 - 4 wall heights, step 0.1), depth (1.5 - 3 modules, step 0.25), strata, **overhang** (-0.2 - 0.05, step 0.05), roughness (0.3 - 0.8, step 0.05), ledges (0 - 3) |
| nature.shore | length (2 - 8 modules), run (5 - 10 modules), step 1; **undulation** (0 - 0.15 m, step 0.01), berm (0 - 0.4, step 0.05); rise fixed |
| nature.water | width, depth (4 - 16 modules, step 1); subdivisions fixed |
| nature.palm | species, **height** (1 - 5 wall heights, step 0.1), **bend** (0 - 0.35, step 0.01), **fronds** (8 - 20), frond_length (3 - 5.5 m, step 0.1), **droop** (0.2 - 0.7, step 0.01) |
| nature.leaf_plant | form, **height** (0.4 - 4 m, step 0.1), **leaves** (4 - 12), **droop** (0.1 - 0.7, step 0.01), leaf_width (0.25 - 0.45, step 0.01) |
| nature.rock_spire | form, **height** (1 - 6 wall heights, step 0.1), **radius** (0.5 - 4 modules, step 0.1), taper (0.2 - 0.8, step 0.05), **lean** (0 - 8 degrees, step 0.5), roughness (0.3 - 0.9, step 0.05), strata (7 - 11) |
| nature.basalt_columns | **radius** (1 - 3 modules, step 0.25), column_width (0.4 - 0.8 modules), height (0.5 - 1.5 wall heights), **height_spread** (0.1 - 0.6), step 0.05; step fixed |
| nature.palm_clump | species, **stems** (3 - 9), **height** (0.6 - 1.6 wall heights, step 0.1), spread (0.2 - 0.8, step 0.05), fronds (4 - 8) |
| nature.palm_shrub | species, **size** (0.6 - 2.5 m, step 0.1), **fronds** (5 - 16) |
| nature.dune | **length** (9 - 15 m, step 0.5), **width** (4.5 - 7 m, step 0.25), **height** (0.5 - 0.85 m), asymmetry (0 - 0.4), step 0.05 |
| nature.ground_patch | **size** (1 - 6 modules, step 0.25), **irregularity** (0.1 - 0.5, step 0.01), dome (0 - 0.1, step 0.01); thickness fixed |
| nature.succulent | form, **size** (0.4 - 2.5 m, step 0.1), **leaves** (8 - 24), spread (20 - 80 degrees, step 5) |
| nature.grass_tuft | form, **height** (0.2 - 2 m, step 0.05), **blades** (8 - 24), spread (0.2 - 0.8, step 0.05) |
| nature.boulder_cluster | **radius** (1 - 4 modules, step 0.25), **count** (3 - 9), size_spread (0.3 - 0.8), roughness (0.3 - 0.9), step 0.05; form |
| nature.stepping_stone | **diameter** (0.6 - 1.5 m, step 0.05), thickness (0.2 - 0.4 m, step 0.05), sides (5 - 9) |

The basic and architecture shapes mask nothing by default but the torii's
curve and the stone lantern's cap curve. The ranges of the walkable shapes
keep them walkable at every seed at the default lengths (R2.10): a derived
wedge is at most 32 degrees steep, a derived hill's height is at most half
its radius, a derived door opening and arch opening pass the opening check,
the stairs' step rise limit and the shore's rise are never derived, a
derived shore is at most 40 degrees steep, a cliff's setbacks leave its top
walkable at every value, a derived torii's tie beam stays above the agent and
its posts apart, a derived tower keeps its doorway, inside and walkway (its
doorway is never derived), the basalt columns' step is never derived, a
derived dune's lee stays within 45 degrees and a derived ground patch's dome
within the agent's slope. A derived window's sill is above the agent's climb
at any level lengths (it is stated in meters), and its least length and
height hold every derived opening, so no derived value set is refused. The
torii, the tower, the dune and the window wall state the sizes the agent
bounds in meters, so their derived values are accepted and walkable at any
level lengths; six shapes (the wedge, stairs, floor slab, arch, land mass
and shore) scale theirs with the lengths and derive unwalkable values at
other lengths (`doc/plans/open_items/level_kit.md`).

## Parameter handles

A shape lists the viewport handles of its dimension parameters in
`Kit_shape_definition::handles` (`Kit_parameter_handle`,
`level/kit_parameter_handle.hpp`); the tool that draws them is described in
`doc/editor/level_tools.md` "Parameter handles". An entry names a
float parameter in meters, its `kind`, the `side` toward which the value
grows and its `span`.

`at` (`Kit_handle_place`) places the grip on the two axes other than the
handle's own: a face's rectangle goes where its side has surface (on a wall
beside the opening, on the high end of a wedge), a line where its size is
measured. Each axis has a `Kit_handle_coordinate`, one of:

- a share of the bounds, 0 at their minimum and 1 at their maximum (a plain
  number; default 0.5): for a place that moves with the bounds, such as a
  share of a wall's length or the top of a table;
- meters from the origin plane, `from_origin(0.0f)`: for a surface fixed to
  the origin, such as a pipe's run, whose bounds grow to one side with the
  branch's length;
- a factor of a parameter, `from_origin("height", 0.5f)`: meters from the
  origin plane that follow another size, such as half way up a crate's box
  under an open lid.

A share is right only while the bounds on that axis follow the surface the
grip is on; where another parameter widens them the place is from the origin.
A place a little inside an edge leaves its rectangle room.

- `face`: a rectangle on the side of the mesh bounds; the parameter is that
  bounds extent. `centered` (the whole size across the origin plane, the face
  at half the value) declares one entry per side; `from_base` (the reach from
  the origin plane, a height) one on +y. A round pillar's -x face is on the
  bounds at even segment counts and up to a chord's height outside them at odd
  ones.
- `line`: a segment from the origin plane to a grip at the value's reach (half
  the value when `centered`), crossing the other two axes at `at`. A line with
  a `start_parameter` starts at that parameter's reach instead (an arch's ring
  over its rise). Lines carry the dimensions inside the bounds. `inside` is
  `centered` for a size the outer size does not follow (a door wall's opening
  width): both its sides move and the piece never does.
- `proportional` (a `face`): for a size the mesh follows without showing it (a
  rock's size, a palm's height). The rectangle is on the bounds side at the
  present values and a drag of d multiplies the value by (reach + d) / reach,
  the reach being that side's distance from the origin plane at the press; the
  piece never moves, with either anchor. The side follows the pointer by at
  least half the drag. A side within 5 % of the bounds' extent of the origin
  plane, or behind it, gives no handle.

An entry may have a `condition` (`Kit_handle_condition`): an enum parameter and
the values at which the entry applies, so a standing and a lying barrel have
their own. A handle's index is its place in the shape's list whatever applies.

An exact face or line, with a condition where it holds in some forms only, is
preferred to a proportional entry. A parameter whose side or reach the mesh
does not show exactly still gets a `line` to its nominal reach (the value, or
half of it) while that lies within about a tenth of the size from the surface
it names at the defaults and at other seeds and sizes; the entry says
"nominal". Farther off it is proportional, and where the side does not follow
it by half the drag the parameter has none.

Counts, angles, ratios, enums, the seed and the detail have no handle, nor
does a length that locates nothing a pointer can grab (a stairs' step rise
limit); a value derived from a handled one follows the drag.

`get_kit_handle_shapes()` gives, for each handle that applies at the values,
its index, local grip and direction, the face's half extents or the line's
start, and a proportional handle's reach, from the values and the bounds;
`get_kit_handle_shape()` gives one, or nothing when it does not apply.
`apply_kit_handle_drag()` maps a drag of an offset along the direction to the
step's values and the piece's local translation: the value is the start value
plus the offset, or plus twice the offset for an `inside` handle and a
`centered` one `about_origin` (`Kit_handle_anchor`), or times the factor above
for a `proportional` one; with the opposite side held (`opposite_held`, the
default) the piece moves half the change along the direction. Then the snap
(`Kit_handle_snap`: `absolute` lands the value on multiples of the step,
`relative` changes it in multiples), the clamp to the parameter's range
(widened to a start value outside it) and, when the value changed, the
parameter's from-seed bit cleared; values that `validate()` refuses (the
stairs' step limit) give nothing. The builders `add_face_handles()`,
`add_top_face_handle()`, `add_box_handles()`, `add_line_handles()`,
`add_from_base_handle()` and `add_proportional_handles()` (`kit_shapes.hpp`)
write the usual entries; `add_face_handle()` writes one side of a pair.

`Kit_parameter_handle.faces_follow_bounds` holds every shape with handles to
its table at the defaults and the derived values of the seed sweep, a
conditional entry at every value its condition names: a face's plane is its
bounds side within 0.1 mm; after a drag of d the side has moved by d and, with
the translation applied, the opposite side stays (held, and every `from_base`
face) or has moved by d the other way (about the origin); a line's grip moves
by d. `proportional_handles_follow_bounds` drags every proportional entry a
tenth of its reach both ways over the same values: the side moves the same way
by 0.5 to 1.25 times the drag. A parameter whose face fails becomes a line, a
conditional or a proportional entry, or has none.

`grips_are_at_the_mesh` holds every grip to the mesh surface over the same
values and each float parameter at both ends of its range and each enum value,
one at a time: its distance from the mesh is at most 0.075 of the bounds'
diagonal for a face, 0.1 for a line and 0.15 for a proportional face. The
handles off the mesh by design are in the test's `c_grip_exceptions` with the
reason; a grip that fails gets another place, never a wider limit.
`grips_are_apart` keeps two grips of a shape from one place.

## Basic kit

`kit_shapes_basic.cpp`. Every basic shape has the slot `stone` (the floor
slab: `floor`), is faceted by default (the cylinder: smooth), draws
nothing from its seed and masks nothing by default.

### Block

`basic.block`, built from `res/editor/kit_shapes/basic.block.json`
(`doc/editor/level_kit_graph_shapes.md`), is a box with its origin at the center of its base that tiles
on the module grid. Parameters `width`, `height` and `depth` (1 module each,
0.05 - 64 m); connectors base, top, and front, back, left and right at the
centers of the base's edges; a box body; mirror planes x and z; every
side a seam side; tags `obstacle`, `walkable` and `tiles`. Six quads over
eight corners, 12 triangles.
Handles: faces of `width` (x), `depth` (z) and `height` (+y).

### Wedge

`basic.wedge` is a ramp rising toward -Z from its front edge at +Z, its
origin at the center of its base. Parameters `run` (the slope's length along
Z, 2 modules), `rise` (the high end's height, 1 module) and `width` (1
module); connectors bottom (the front edge on the ground, facing +Z), top
(the high edge, facing -Z) and base; a convex hull body; mirror plane x; tags
`walkable` and `slope`. The triangular prism, five facets over six corners,
8 triangles. Built from `res/editor/kit_shapes/basic.wedge.json`.
Handles: faces of `width` (x), `run` (z) and `rise` (+y).

### Cylinder

`basic.cylinder` is an upright cylinder around Y, its origin at the center of
its base. Parameters `radius` (0.5 modules), `height` (1 module) and
`segments` (sides around the axis, 16, 3 - 64); connectors base and top; a
convex hull body; mirror plane z; tags `obstacle` and `walkable`. The sides
are one quad per segment, each cap one polygon. The ring's points
(`get_kit_circle_point()`, `kit_shapes.hpp`, shared by the round shapes) are
mirror images of each other to the bit (about z = 0 at every segment count,
about x = 0 at an even one), the points on the axes are exact, and a side edge
uses one (x, z) at both ends.
Handles: a line of `radius` across the top cap to +x and a face of `height`
(+y).

### Stairs

`basic.stairs` is a straight run of equal steps rising toward -Z from its
front edge at +Z. Parameters `rise` (the height climbed, 1 wall height),
`width` (1 module) and `step_rise_limit` (the highest single step, 0.2 m,
0.05 - 1; never derived): the step count is the least that keeps each step
within the limit and the tread depth is 1.5 times the step rise. Built from
`res/editor/kit_shapes/basic.stairs.json`. Connectors
bottom, top and base as the wedge's; a triangle mesh body; mirror plane x;
tags `walkable` and `stairs`. The side walls are a column per step - a
trapezoid from the base up to the line of the riser feet and the step's
triangle above it - and the base a strip per step, 12 triangles a step (180
at the defaults, 1536 at 128 steps). No vertex has more than six facets: the
riser feet lie on one line, so a side wall without a fan has vertices on the
base, each costing four triangles.
Handles: faces of `width` (x) and `rise` (+y); the step count follows the
rise.

### Floor slab

`basic.floor_slab` is a flat slab with its origin at the center of its base;
its top is the walking surface. Parameters `width` and `depth` (2 modules
each) and `thickness` (0.2 m, 0.01 - 4); slot `floor`; connectors base, top,
and front, back, left and right at the top's edges; a box body;
mirror planes x and z; every side a seam side; tags `walkable`, `floor` and
`tiles`. Six quads over eight corners, 12 triangles. Built from
`res/editor/kit_shapes/basic.floor_slab.json`.
Handles: faces of `width` (x), `depth` (z) and `thickness` (+y).

## Architecture kit

### Wall

`architecture.wall` (`kit_shapes_architecture.cpp`) is a straight wall along
X with its faces toward +Z and -Z, its origin at the center of its base.
Parameters `length` (4 modules), `height` (1 wall height) and `thickness`
(0.25 m); slot `wall`; connectors start and end (the ends, types `wall` and `generic`),
base (type `wall-floor`), top, front and back; a box body; mirror planes x and z; every side a seam side;
tags `obstacle`, `wall` and `tiles`. 12 triangles.
Handles: faces of `length` (x), `thickness` (z) and `height` (+y).

### Door wall

`architecture.door_wall` is a wall along X with a door opening from the
floor at its center in a frame with a lintel; its ends and top meet plain
walls. The wall's parameters (`length` at least 2 m, `height` at least 2.5
m) and `opening_width` (the clear width, 1.2 m, 0.3 - 1.8) and
`opening_height` (2.2 m, 0.5 - 2.4); slots `wall` and `trim`; connectors
start, end, base, top, opening_front and opening_back; a triangle mesh body;
mirror planes x and z; seam sides -x, +x and +y; tags `obstacle`, `wall`,
`opening` and `tiles`. The opening passes the opening check
(`check_kit_opening()`). Built from
`res/editor/kit_shapes/architecture.door_wall.json`.
Handles: the wall's faces (`thickness` near the -x end, beside the opening),
and on the front face lines of `opening_width` (x, a quarter up the wall) and
`opening_height` (+y, up the opening's middle).

- A door frame on both faces: a chamfer from the frame down to the opening's
  edge (the reveal), a flat frame band, and a V groove around the band that
  turns out under the lintel and back over it, so the lintel is a block with
  an ear past each jamb. The frame's face is the wall's face; the opening is
  the stated clear width and height at the reveal's edge, and the ends and
  the top are full rectangles. The frame's widths (chamfer 0.07 m, band
  0.10 m, groove 0.07 m) shrink with a jamb narrower than 0.42 m and its
  heights (lintel 0.20 m) with a header lower than 0.45 m; the groove is at
  most 0.16 and the reveal 0.28 of the thickness deep. The wall has no
  threshold: a sill would lower the stated clear height.
- The frame is the `trim` slot: the reveal, the band out to the center of the
  groove beside it, and the lintel with its ears out to the center of the
  groove around it, on both faces, with the opening's three walls through the
  slab (131 of the 314 facets at every value); the rest of the slab is
  `wall`.
- `Relief_slab` builds it: a grid in the XY plane whose nodes lie at one of a
  few depths below the faces, mirrored about z = 0; a cell between two depths
  is a bevel (a quad), a cell with three corners at one depth is a mitre (two
  triangles split through the fourth corner), and an open cell is an opening
  with a wall through the slab on each of its edges. It holds a slot per cell
  (`set_cell_slot()`), and a wall through the slab takes its solid cell's
  slot.

572 triangles at every value.

### Pillar

`architecture.pillar` is an upright pillar with a base and a capital, its
origin at the center of its base. Parameters `profile` (`square`, `round`),
`width` (the width or diameter, 0.5 modules), `height` (1 wall height) and
`segments` (sides of a round pillar, 12, 3 - 64); slot `trim`; connectors base
and top; a box body for a square pillar, whose plinth and abacus fill its
bounds, a convex hull body for a round one; mirror plane z; a square pillar's seam sides are
-y and +y; tags `obstacle` and `pillar`.
Handles: faces of `width` (x only, on the base: a round pillar's z extent is
the width at segment counts divisible by four alone) and `height` (+y).

- Round: a base (a plinth and a torus), a shaft that tapers from 0.80 to 0.70
  of the radius, and a capital (an astragal, a necking, an echinus and an
  abacus), all inside the cylinder of the width and the height: the plinth
  and the abacus have the full radius. Base and capital follow the width
  (0.34 and 0.40 of it), take at most 0.20 and 0.22 of a low pillar's height
  and at least 0.02 of a thin tall one's. 15 rings of the segment count, a
  quad per segment between two rings and a polygon per cap: 30 triangles a
  segment less 4 (356 at 12 segments, 1916 at 64).
- Square: a pier of 13 square rings - a plinth, a chamfered base course, a
  shaft inset to 0.80 of the half width, a necking band, a flare and an
  abacus - 100 triangles at every value. The plinth and the abacus have the
  full width, so the pier's bounds are the width's square box. Base and
  capital heights follow the width as the round profile's do.
- `add_lathe()` takes the plan as unit points, so the round and the square
  profile share it.

### Arch

`architecture.arch` is a free-standing masonry arch across X with a
half-elliptic opening of the span and the rise, standing on its two feet,
its faces toward +Z and -Z. Parameters `span` (the clear width at the base,
2 modules), `rise` (the clear height, 0.8 wall heights), `depth` (0.5
modules), `thickness` (of the ring, 0.3 m) and `segments` (the stones, 12,
2 - 48); slots `trim` and `stone`; connectors start and end (beyond the
feet), base and top (at rise + thickness); a triangle mesh body; mirror
planes x and z; tags `obstacle`, `opening` and `arch`.
Handles: faces of `depth` (z, on the -x foot), and on the front face lines of
`span` (x, along the base), `rise` (+y, to the crown) and `thickness` (+y, from
the rise).

- The opening is the half ellipse of the span and the rise, its points on
  the ellipse at equal steps of the angle, at least 32 of them and among them
  every point of the `segments`-point half ellipse that
  `get_arch_clear_width()` measures the opening's clear width at a height
  by. The ring is the thickness measured along the ellipse's normal.
- `segments` counts the stones: one keystone at the crown, a springer at each
  foot and voussoirs between them (11 stones at 12 segments: an even count
  has its keystone across the crown and springers of one and a half
  segments; 2 segments make 3 stones). The keystone and the springers fill
  the envelope - the feet span the opening and the thickness on each side,
  the keystone's top is at rise + thickness; the voussoirs lie back from it
  (0.16 of the thickness at the extrados, 0.16 of the half depth on each
  face, 0.05 of the thickness outside the opening's curve), so every joint to
  them is a step. A joint between two voussoirs is a V groove around the
  ring. The curve is smooth shaded inside a stone and the steps and grooves
  are hard edges.
- Slots `trim` (the voussoirs) and `stone` (the keystone and the two
  springers, with the steps down to the voussoirs beside them). An arch of
  two to four segments has no voussoirs: its springers are the `trim` slot
  and its keystone the `stone` slot, so both slots have facets at every
  segment count.

516 triangles at 12 segments, at most 1476 (48 segments). Built from
`res/editor/kit_shapes/architecture.arch.json`.

### Column

`architecture.column` (`kit_shapes_classical.cpp`) is a classical column
standing at its origin, its top the top of a square abacus. Parameters `order`
(`doric`, `ionic`, `corinthian`), `height` (1 wall height), `width` (the
shaft's diameter at its foot, 0.5 modules), `flutes` (0 - 24, 0 a plain
shaft), `taper` (how much narrower the shaft's top is, 0 - 0.3), `seed` (draws
nothing) and `segments` (sides of the base and the capital, 8 - 20); slot
`trim`; connectors base and top (the abacus' top); a convex hull body (it
stands off the shaft by at most the capital's overhang, 0.06 - 0.11 shaft
diameters, under the agent's radius at the usual sizes); no
declared mirror plane (the corinthian leaves have no exact mirror
triangulation).
Handles: a face of `height` (+y, the abacus' top) and a nominal line of
`width` (x, centered, a third of the way up: the shaft's foot, inside the
wider base and abacus).

- The order sets, in shaft diameters: the base (doric: a low torus; ionic and
  corinthian: a square plinth under an Attic base of two tori and a scotia),
  the capital (doric: annulets and a flaring echinus under a 1.26 diameter
  abacus; ionic: a small echinus, two scrolls along Z on the sides with an eye
  standing out of each face and the channel between them, under a thin
  abacus; corinthian: a bell of one diameter with two rows of eight leaves
  curling out and four scrolls reaching for the abacus' corners), and the
  flutes (doric: sharp arrises; ionic and corinthian: flat fillets between
  the grooves).
- The shaft is a lathe of its section through three rings: its foot, a third
  of its height (entasis: the width holds to there) and its top, narrower by
  the taper. Each flute is a rounded groove sampled so the section has about
  twice the segments' points; the section is symmetric about the plane z = 0.
  The base and the capital are round lathes in quads, the plinth and abacus
  boxes; the parts overlap (closed parts, R2.5).
- Base and capital keep at most half the height: a short column squashes them
  vertically, its scrolls with them, so every height keeps a shaft.
- A line layout of columns at the module spacing (2 m) is a colonnade; a
  column stands on a floor slab by base on top and carries an entablature by
  the entablature's base on its top. Replace carries `width` and `height` to
  and from `architecture.pillar`.

At the defaults (doric, 20 flutes) it has 724 triangles (budget 760) and
generates in about 1 ms (Debug); the most is 1560 (corinthian, 24 flutes, 20
segments) in about 3 ms.

### Entablature

`architecture.entablature` (`kit_shapes_classical.cpp`) is a classical beam run
along X that rests on column tops. Parameters `length` (2 modules), `height`
(0.25 wall heights), `depth` (the architrave's, 0.5 modules), `cornice` (the
corona's projection beyond the architrave, 0 - 0.3 m), `frieze` (`triglyph`,
`plain`) and `seed` (draws nothing); slot `trim`; connectors base, top, start
and end (the base's end centers); a triangle mesh body (a hull would fill the
space under the cornice and before the recessed frieze); mirror planes x and z.
It is a rider (`doc/editor/level_tools.md` "Riders"): its base accepts `rail`
and `generic`, and it maps `child.length` to `length`.
Handles: faces of `length` (x) and `height` (+y) and a nominal line of `depth`
(z, centered, 0.22 up: the architrave, under the cornice that widens the
bounds). `cornice` is a trim size. Built from
`res/editor/kit_shapes/architecture.entablature.json`.

- The profile, bottom to top: two fasciae and a taenia (the architrave, 0.35
  of the height), the frieze recessed 4 cm behind the architrave's face (0.38),
  a bed moulding, the corona and a cyma (the cornice). It is extruded along X;
  each band's end is one quad, or where a narrower neighbouring band's
  corners lie on its line, a middle quad and two side pieces, so the ends are
  their own mirror images.
- Triglyphs stand 5.5 cm out of the frieze on both faces: at every bay's ends
  and center, the bays about 1.6 frieze heights long (at most 16 per run),
  each three bars with the two glyphs between them and a regula under the
  taenia. The run's ends carry half triglyphs, so runs joined end to start
  make whole ones; both ends' outlines are equal, so runs join flush.

At the defaults it has 540 triangles (budget 560), about 0.5 ms; the most is
1692 (8 m long, 0.2 m high: 16 bays of triglyphs).

### Torii

`architecture.torii` (`kit_shapes_japanese.cpp`) is a Japanese gate across X
standing at its origin, walked through along Z. Parameters `width` (the posts'
feet apart, 3 m), `height` (the top lintel's top at the center, 3.6 m; both in
meters, because the agent fixes the least opening at every level length), `curve` (how far the top lintel's ends turn up, a share of the width,
0 - 0.2; in the default mask), `post_width` (0.3 m), `lean` (the posts' inward
lean, 0 - 8 degrees), `seed` and `segments` (stations along the lintels, 2 -
24); slot `wood`; connectors base, opening_front and opening_back (the
threshold on each face); a triangle mesh body; mirror planes x and z; tags
`opening` and `japanese`.
Handles: lines of `width` (x, centered, at the foot: the posts' foot centers)
and `height` (+y, up the middle to the top lintel's top). Faces fail: the
lintels overhang the posts and their ends turn up past the height.
`post_width`, `curve` and `lean` have none. Built from
`res/editor/kit_shapes/architecture.torii.json`.

- Two round posts of horizontal caps (a leaning post's foot lies flat) on
  stone sleeves, a straight tie beam (`Kit_mesh_builder::add_beam()`) through
  the posts and out past them, a strut from it to the lower lintel, and the
  lower and the top lintel, both following the top lintel's curve: its
  underside rises with the square of the distance from the center, the curve
  times the width at its ends. The lintels are closed strips of quads between
  vertical stations.
- Refused combinations (`check_combination`): posts whose lean brings their
  tops closer than a post's width. Walkability (R2.10): the clear width
  between the posts at the agent's height and the tie beam's underside pass
  the opening check; the derive ranges keep a derived torii accepted and
  walkable at any level lengths.
- A path or line layout of torii makes a gate tunnel; the composition image
  stands four in vermilion (`Kit Vermilion`) along a path slab.

At the defaults it has 400 triangles (budget 420), about 0.4 ms; the most is
592 (1 m wide, 24 stations).

### Battlement

`architecture.battlement` (`kit_shapes_medieval.cpp`) is a medieval parapet
run along X on a wall top. Parameters `length` (2 modules), `height` (the
crenels' sill, 0.9 m), `thickness` (the wall's default, 0.25 m),
`merlon_height` (above the sill, 0.9 m), `merlon_width` (1.2 m) and
`crenel_width` (0.8 m) (nominal: the bays fit the length), `merlon`
(`square`, `swallowtail`, `pointed`) and `seed`; slots `wall` (the masonry)
and `trim` (the dressed stone); connectors base, start and end; a triangle
mesh body; mirror planes x and z; no seam side, since the band and the
copings stand out of the faces (bounds along Z: the thickness and twice the
overhang).
Handles: faces of `length` (x, half way up to the sill); on the front face
lines of `height` (+y, to the sill), `merlon_height` (+y, from the sill to the
copings' top) and `thickness` (z, centered, 0.2 of the way up the breastwork,
whose band and copings overhang the faces). `merlon_width` and `crenel_width`
are nominal (the bay count derives) and have none. Built from
`res/editor/kit_shapes/architecture.battlement.json`.

- A closed part per piece of masonry, overlapping. A breastwork (a box flush
  with the wall it stands on) carries a sill band - the crenels' sill stones
  as one course of the `trim` slot, at most 0.07 m high, standing at most
  0.035 m out of both faces with weathered edges - and on the band one merlon
  per bay: a block with chamfered upright edges (at most 0.04 m), pierced by
  an arrow loop (0.1 m wide, 0.55 of the merlon's height under its lowest top
  line) whose reveal is splayed on both faces, under a coping of the `trim`
  slot that overhangs the faces - a saddleback over a `square` merlon, a slab
  along the two top lines of a `swallowtail` or a `pointed` one. The stated
  top (`height` + `merlon_height`) is the copings' highest line. The detail's
  sizes follow the merlon's width, its height and the thickness where those
  leave little room.
- A bay is a merlon between two half crenels, so runs join into whole
  crenels, every merlon and coping is whole, and a run's two ends are the
  breastwork and the band alone, equal at every value; at most 22 bays.
- It rests on a wall's top by base on top, keeping the wall's direction; a
  line layout of battlements without a step steps by their length, end to
  end along a wall. Replace carries `length`, `thickness` and `height`
  (clamped to the sill's range) to and from `architecture.wall`.
- It is a rider (`doc/editor/level_tools.md` "Riders"): its base accepts
  `rail` and `generic`, and it maps `child.length` to `length` and
  `wall.thickness` to `thickness`, so on a wall's top it takes the wall's
  length and thickness; its bay count follows the length.

112 triangles at the defaults, 80 a bay with square merlons and 88 with the
two other forms plus 32, at most 1968 (22 bays).

### Tower

`architecture.tower` (`kit_shapes_medieval.cpp`) is a medieval tower segment
standing at its origin. Parameters `profile` (`round`, `square`), `width` (the
outer width above the batter, 3 m: in meters, because the doorway and the
agent fix the least width at every module), `height` (the top floor, 1.5 wall
heights), `batter` (the base's outward slope, 0 - 10 degrees), `wall`
(0.4 m), `opening_width` and `opening_height` (the doorway's clear size,
fixed: 0.8 - 1.8 m and 2 - 3.4 m, default 1.2 by 2.2 m, the agent's clearance
at their minimums), `top` (`battlement`, `flat`), `slit_rows` (rows of arrow
slits, 0 - 2, default 1) and `seed`; slots `wall` (the masonry), `trim` (the
dressed stone) and `floor` (the walkable top at `height`); connectors base,
top (the top floor's center), opening_front (the surround's front at the
ground), left, right and back (the sides' wall middles at the base, where
joined walls end inside the tower's wall); a triangle mesh body; tags
`walkable`, `opening` and `medieval`; origin rule `base_contains_origin`. The
tower declares no mirror plane.
Handles: lines of `height` (+y, up the axis to the top floor), `opening_width`
(x, inside, 0.15 of the bounds' height up the front, so below the doorway's
head at the usual sizes) and `opening_height` (+y, up the doorway's middle),
and a nominal line of `width` (x, centered, 0.6 up where the wall stands
straight above the batter). `wall`, `batter` and `slit_rows` have none.
Closed, overlapping parts:

- the wall, an upright shell between an outer and an inner ring from the
  ground to inside the top floor, cut through by the doorway (0.04 m wider on
  each side than the clear opening and 0.1 m higher) and by the slits;
- the base, a plinth course 0.35 m high and 0.07 m out with a chamfer and
  above it the batter up to the cut's head, around the tower from one jamb
  stone to the other; its section has five points at every batter, the
  batter's face ending at least 5 mm inside the wall's face (at a batter of 0
  an upright face just inside it);
- a string course over the batter, around the whole tower;
- the doorway's surround - two jamb stones 0.28 m wide through the base, whose
  faces are the clear width, and a gabled lintel on them, whose underside is
  the clear height - standing out of the plinth;
- arrow slits 0.9 m high in rows 1.5 m apart from 0.4 m above the cut's head
  (as many of `slit_rows` as stay clear of the corbels, or of a flat top's
  floor): 0.28 m wide on the outer face, 0.09 m at the throat 0.4 of the wall
  in, and up to 0.44 m on the inner face - on a round tower four, a third of a
  half turn before and after each side connector (the front two only where
  the doorway's jambs leave them room), on a square tower two on each of the
  side and back faces;
- with the `battlement` top a top floor that stands 0.25 m out on corbels (one
  at each corner, and one to seven along each side of a square tower), a
  parapet 0.35 m thick with a breastwork 1 m above the walkway, and merlons to
  0.9 m above it under saddleback copings - a round tower has three sides per
  merlon, five or six merlons (15 or 18 sides), a crenel over the doorway; a
  square tower's sides have corner merlons and one to six crenels between
  merlons 1.6 times as wide; with the `flat` top the floor as a course 0.04 m
  out of the wall, which a further segment stands on by base on top.

The walkway is 0.1 m narrower than the wall's outer face all around. The
doorway's clear box holds no vertex at any value. The wall is
`add_kit_ring_wall()` ("Building blocks") with a clearance of 0.07 m.

- Refused combinations: an inside narrower than the doorway and 0.4 m, and a
  height less than the doorway's and 0.9 m. Walkability (R2.10): the doorway
  passes the opening check, the inside and the walkway are at least the
  agent's width; the derive ranges keep a derived tower accepted and walkable
  at any level lengths.
- A wall's start joined to the tower's right side ends inside the tower's
  wall; a navigation build reaches the hollow through the doorway, and the
  top is a walkable floor (an island of its own until stairs reach it).

1524 triangles at the defaults (round, battlement top, one row of four
slits), at most 1940 (square, 16 m wide, two rows); more than 10 parts. Built from
`res/editor/kit_shapes/architecture.tower.json`.

### Roof

`architecture.roof` (`kit_shapes_roof.cpp`) is a roof over a rectangle of
wall lines (the walls' center lines), its base at the walls' top. Parameters
`form` (`gable`, `hip`, `shed`, `pyramid`), `width` and `depth` (4 modules
each), `pitch` (15 - 60 degrees, 35), `overhang` (the eaves beyond the wall
lines, 0 - 0.6 m, 0.3), `curve` (0 - 0.3: the slope's height along its run is
`s - 2.5 curve s (1 - s)`, so the eaves flatten and the ridge steepens: the
Japanese roof) and `seed` (draws nothing); slots `roof` (the slab, tiles and
caps; Kit Roof Tile) and `trim` (the body: gable ends and underside);
connectors base, left, right, front and back (on the base plane at the wall
lines, facing down, their up axes facing out of the room); a triangle mesh
body; mirror plane x (a shed rises toward -Z); origin rule
`base_contains_origin`.
Handles: lines of `width` (x) and `depth` (z), centered, along the base level
at the wall lines (a quarter across the other axis); faces fail since the
eaves reach out by `overhang`. `overhang` (measured from the wall line),
`pitch` and `curve` have none.

- The slab is 0.15 m thick (vertically), its eaves' underside at y = 0. The
  gable and the shed are a section along Z extruded along X over the width
  plus the overhang at each rake end; the hip and the pyramid are rings of
  four corners from the eave to the ridge (a hip roof whose ridge would be
  shorter than 0.1 m, and a pyramid, end in an apex), a ring collapsing to
  the ridge or the apex giving triangles at the hip ends.
- The body closes the roof below: the stations inside the wall lines
  (2 cm in, so it meets no slab vertex at any overhang) from y = 0 up into the
  slab's middle; its gable ends are the gable's trim triangles.
- Tile courses about 0.32 m along the slope (2 - 14 per slope): each a
  closed strip on the slab, its butt 5 cm above it at the lower edge, 1.2 cm
  at the upper, ending 2 cm short of the next station and 1.5 cm short of a
  hip line; a ridge cap (gable, hip), hip caps and a finial on a pyramid.
- A hip cap is one straight beam where the hip sags less than 1 cm, else a
  beam to every two courses, each reaching 2 cm into the next. The caps end at
  the middle, under the ridge cap or the finial. So no corners of two caps
  almost meet, except at single values of steep, oblong pyramids.
- Texture coordinates: the gable's and the shed's slab and body map along X,
  t around the section from the back's lower corner (a crease, not the flat
  underside), the length around a whole number of tiles.
- On walls: four walls whose fronts face out, the roof's front connector
  joined to the front wall's top, the roof covers the room centred on it;
  a door wall's top serves the same.

At the defaults (gable, 4 by 4 m) it has 508 triangles (budget 520), about
0.3 ms; the most is 1360 (a curved hip roof). Built from
`res/editor/kit_shapes/architecture.roof.json`.

### Window wall

`architecture.window_wall` (`kit_shapes_build_13_16.cpp`) is
`architecture.wall` with a window opening at its center. Parameters `length`
(4 modules, at least 2 m), `height` (1 wall height, at least 2.5 m),
`thickness` (0.25 m), `opening_width` (1 m, 0.3 - 4), `opening_height` (the
clear height from the sill to the crown of the head, 1.2 m, 0.3 - 6),
`sill_height` (0.9 m, 0.1 - 4), `head` (`flat`, `round`, `pointed`),
`mullions` (upright bars, 1, 0 - 4), `transoms` (level bars, 1, 0 - 3), `seed`
(draws nothing) and `segments` (along a curved head, 12, 4 - 32; an odd count
uses one less); slots `wall`, `trim` (the surround) and `wood` (the casing
and its bars); the wall's six connectors (start, end, base, top, front, back);
a triangle mesh body; mirror planes x and z; seam sides -x, +x, -y and +y, so
it joins plain walls end to end and carries what a wall carries.
Handles: the wall's faces of `length` (x), `thickness` (z, near the -x end,
beside the opening) and `height` (+y); on the front face lines of `opening_width` (x, inside, at mid height),
`sill_height` (+y) and `opening_height` (+y, from the sill up to the crown).

- Refused combinations (`check_combination`): an opening that leaves less
  than 0.15 m of wall beside it (`length` against `opening_width`) or above
  it (`height` against `sill_height` plus `opening_height`). The least length
  and height hold every derived opening.
- The opening's outline is the sill's two ends and the head: two corners
  (`flat`), half an ellipse of the half width's rise, at most half the
  opening height (`round`), or two arcs with their centers on the springing
  line that rise 1.5 half widths, at most 0.6 of the opening height
  (`pointed`). The head's points are `make_kit_arch_head_points()`
  ("Shared construction").
- Both faces carry the same surround, cut into the wall so nothing stands
  out of its thickness: five rings, each the outline moved out by a distance
  (mitred at its corners, the sill by its own larger distance): the reveal's
  edge 0.054 m inside the face, a splay out to the face (0.06 m, the sill's
  0.13 m: the sill slopes), a flat band (0.10 m), and a groove 0.03 m deep
  and 0.06 m wide whose center is the border between the `trim` and the
  `wall` slot. A quad between two rings is planar, since moved edges stay
  parallel. The surround keeps these sizes where the jambs and the header are
  0.32 m or more and the sill 0.38 m or more above the base, and shrinks in
  proportion below that; its depths are at most 0.28 (reveal) and 0.16
  (groove) of the thickness.
- A wall face outside the surround is a quad under the sill and fans of
  triangles about the two top corners over the outermost ring, mirrored
  about x = 0; the ends, the top and the bottom are one quad each.
- The casing is a ring of wood 0.06 m deep in the middle of the wall: 0.05 m
  into the opening (less in an opening too small for it), its outer edge
  0.01 m inside the wall. Mullions divide the width evenly and run from the
  sill into the wall above the head; transoms divide the height from the sill
  to the head (`flat`) or to the springing line, where the highest one lies
  (`round`, `pointed`). Casing and bars are closed parts of their own.
- Texture coordinates: the surround and the casing map around at the true
  length of their outermost ring, measured on a fine outline, so the tile
  count around does not follow `segments`.
- Walkability (R2.10): a sill higher than the agent's climb makes no way
  through, which every derived sill is; with a sill the agent climbs the
  opening is a doorway and has to pass the door wall's opening check.
- Replace carries `length`, `height` and `thickness` to and from
  `architecture.wall`, and the opening's width and height to and from
  `architecture.door_wall`.

At the defaults (a flat head, one mullion, one transom) it has 152 triangles
(budget 160); a curved head of 12 segments has 460, the most is 1080 (32
segments, 4 mullions, 3 transoms). Built from
`res/editor/kit_shapes/architecture.window_wall.json`.

### Pediment

`architecture.pediment` is a classical gable front along X that stands on
an entablature. Parameters `width` (4 modules), `pitch` (the rakes' slope,
18 degrees, 8 - 45), `depth` (0.5 modules), `recess` (how far the field lies
behind the cornice's bed, 0.1 m, 0.01 - 0.5; at most half of what the depth
leaves), `dentils` (under each rake, 9, 0 - 16) and `seed` (draws nothing);
slots `trim` and `wall` (the field); connectors base, start and end (the
ends of the base); a triangle mesh body; mirror planes x and z; seam side -y.
Handles: faces of `width` (x, low at the ends) and `depth` (z, on the base's
frame). `pitch` is an angle and `recess` a trim size. Built from
`res/editor/kit_shapes/architecture.pediment.json`.

- The outline is the bottom, two upright eave ends and the two rakes to the
  apex over the origin; the apex stands the eave's height plus the half
  width's rise above the base. Both faces are alike.
- A face steps back in three nested triangles, each inside the rakes by its
  inset and above the bottom by its base: the sima at the face, the corona
  one step behind it, the bed three steps behind, and the field behind the
  bed by the recess. The mouldings' measure is 0.08 of the half width, at
  most 0.26 of the half width's rise and 1.2 depths, so a narrow, a low and a thin
  pediment keep a field; a step is 0.3 of it, at most 0.07 of the depth.
- Dentils stand plumb on the bed under each rake on both faces, evenly from
  the apex to the field's corner, each half its spacing wide, its head inside
  the corona; each is a closed part of its own.
- It rests on an entablature's top by base on top; a line of columns under an
  entablature under a pediment is a temple front.

At the defaults it has 520 triangles (budget 540): 88 and 48 for each of the
count of dentils; the most is 856.

### Stepped platform

`architecture.stepped_platform` is tiers of slabs, each inset from the one
below: a platform with one tier, a stylobate with three, a stepped pyramid
with nine. Parameters `width`, `depth` (4 modules each), `tiers` (3, 1 - 9),
`tier_rise` (0.2 m, 0.05 - 4), `tier_inset` (each tier's step in, 0.3 m,
0.05 - 8) and `seed` (draws nothing); slots `stone` and `floor` (the deck);
connectors base, top (the deck's center), front, back, left and right (the
centers of the base's edges); a box body for one tier, a triangle mesh body
for more; mirror planes x and z; seam side -y; tag `walkable`.
Handles: faces of `width` (x) and `depth` (z) and a line of `tier_rise` (+y,
up the outer edge to the first tier's top). `tier_inset` has none: it is
measured inward from the edge, not from the origin plane. Built from
`res/editor/kit_shapes/architecture.stepped_platform.json`.

- One closed mesh: per tier a riser, a chamfer round its top edge (0.12 of the
  rise, at most 0.06 m and a quarter of the inset) and the tread to the
  next tier's foot. The top is a rim of stone (0.18 m, at most a quarter of
  the top's smaller half side) around the deck.
- The inset shrinks where the tiers would leave less than 0.4 of the smaller
  side for the top (`tier_inset` at most 0.3 of that side over the tiers less
  one), so every value set is a platform and none is refused.
- With a tier rise within the agent's climb (0.4 m) and an inset of at least
  the rise every side is stairs; it states no walkability check, since a
  pyramid of high tiers is an obstacle by intent.
- It carries columns on its deck by base on top; a grid layout of platforms
  tiles by their base's edge connectors.

At the defaults it has 76 triangles (budget 80): 24 for each tier and 4; the
most is 220.

### Timber bay

`architecture.timber_bay` is one bay of a Japanese post-and-beam wall along X.
Parameters `length` (2 modules, 0.5 - 16 m), `height` (1 wall height, 1 - 8 m),
`post_width` (width and depth of a whole post, 0.15 m, 0.06 - 0.4), `infill`
(`open`, `shoji`, `plaster`, `half`; default `shoji`), `rails` (0 - 3, default 1),
`panels` (1 - 4, default 2) and `seed`; slots `wood` and `wall`; the wall's six
connectors (start, end, base, top, front, back; front and back on the posts'
faces); a triangle mesh body; mirror planes x and z; tags `wall`, `japanese`
and `tiles`.
Handles: faces of `length` (x) and `height` (+y). `post_width` has none (its z
face fails the bounds test). Built from
`res/editor/kit_shapes/architecture.timber_bay.json`.

- The frame is seven boxes: a half post at each end (two bays joined end to
  start make a whole post, as the battlement's half merlons), a top beam of the
  whole length, a sill, a lintel with its underside at 0.62 of the height, a
  tie rail of the whole length that stands out of the posts on both faces just
  above the lintel, and a plaster field (slot `wall`) between the lintel and
  the beam. Every member's size is a share of the post width, bounded by a
  share of the height or the length, so a short or low bay keeps its parts.
- `open`: nothing below the lintel; the sill is a low threshold.
- `shoji`: `panels` sliding screens side by side over a low threshold. A screen
  is two stiles, a top and a bottom rail, a hip board under a mid rail, and a
  lattice over paper (slot `wall`): 5, 3 or 2 upright bars for 1, 2 or more
  screens, and 2 + 2 * `rails` level bars.
- `plaster`: a plaster field from the sill to the lintel, `rails` rails across
  it and a stud between two of its `panels` fields.
- `half`: the plaster field with its rails and studs reaches 0.45 of the way
  to the lintel under a cap rail; above it the bay is open.
- The shape has no walkability check and no `opening` tag: an open bay is a
  frame, not a stated doorway.

Derive ranges: `length` 1.5 - 4 modules (step 0.5), `height` 0.85 - 1.25 wall
heights (0.05), `post_width` 0.12 - 0.24 m (0.03), `infill` all values, `rails`
0 - 2, `panels` 1 - 3.

At the defaults it has 420 triangles (budget 440); the most is 900 (four
screens with three rails).

### Railing

`architecture.railing` is a railing or fence run along X in equal bays.
Parameters `length` (2 modules, 0.5 - 16 m), `height` (the posts' height, 1 m,
0.4 - 2), `bay_length` (the nominal bay, 1 module, 0.25 - 8), `post_width`
(0.12 m, 0.04 - 0.3; at most 0.35 of a bay), `style` (`rail`, `picket`,
`balustrade`, `lattice`; default `balustrade`), `infill` (1 - 8, default 5) and
`seed`; slot `trim`; connectors start, end and base; a triangle mesh body;
mirror planes x and z; tags `railing`, `fence` and `tiles`.
Handles: faces of `length` (x) and `height` (+y, on an end post). `post_width`
has none (its z face fails the bounds test) and `bay_length` is nominal (the
bay count derives). Built from
`res/editor/kit_shapes/architecture.railing.json`.

- The bay count is the count (1 - 32) whose bays, `length` / count, are nearest
  to `bay_length`, the smaller count on a tie (`get_kit_repeat_count()`), so a
  run that takes another length keeps its bays about `bay_length` long. The
  posts stand `length` / count apart.
- A run of more than six bays may take as many more triangles than its kit's
  ceiling as it has more bays (`Kit_shape_definition::get_ceiling_scale`,
  `Kit_shape_library::get_triangle_ceiling()`).
- It is a rider (`doc/editor/level_tools.md` "Riders"): its base accepts
  `rail` and `generic`, and it maps `child.length` to `length`, so on a
  floor's rail or a wall's top it takes the host's length.
- A half post stands at each end (two runs joined make a whole post) and a
  post between two bays, each a shaft under a pyramid whose apex stands over
  the post's center line (an end post's over the run's end). The balustrade's
  and the lattice's posts carry a collar slab under the pyramid.
- `rail`: level rails through the posts, one for every two of `infill` (1 - 4).
- `picket`: two stringers through the posts and `infill` pointed pickets in
  each bay, thicker than the stringers.
- `balustrade`: a plinth and a handrail through the posts and `infill` turned
  balusters in each bay. The more balusters the run has, the fewer triangles
  each takes: up to 6 in all 8 sides and 8 stations (124 triangles), up to 12
  6 sides and 6 stations (68), up to 24 4 sides and 6 stations (44), more 4
  sides and 4 stations (28).
- `lattice`: a low and a top rail through the posts and `infill` crosses of
  two slats in each bay.

Derive ranges: `length` 1.5 - 4 modules (0.5), `height` 0.9 - 1.2 m (0.05),
`bay_length` 0.75 - 2 modules (0.25), `post_width` 0.1 - 0.16 m (0.02), `style`
all values, `infill` 3 - 6.

At the defaults it has 782 triangles (budget 800); the most is 1550 (a
balustrade of 6 bays of 8).

### Stairs with side walls

`architecture.stairs` is stone stairs between side walls. Parameters `form`
(`walled`, `l_landing`, `u_landing`), `rise` (1 wall height, 0.2 - 12 m),
`width` (the clear width between the walls, 1.2 m, 0.3 - 8; in meters, because
the agent fixes the least width at every level length), `step_rise_limit`
(0.2 m, 0.05 - 1; never derived), `wall_height` (of the walls above the steps'
edges, 0.9 m, 0.05 - 1.5) and `seed`; slots `stone` and `trim`; connectors
bottom, top and base; a triangle mesh body; the origin rule is
`base_contains_origin`; tags `walkable` and `stairs`.
Handles: lines of `rise` (+y) by form, each on the top tread at the end of the
flight: `walled` at the -z end, `u_landing` at the +z end, `l_landing` at the
+x end; and proportional ones of `width` (x) for `walled` and `u_landing`,
whose side walls widen the bounds past it. The width of `l_landing` has none:
both sides of the bounds in x and z are one flight's width and the other's
run. `wall_height` and `step_rise_limit` locate nothing alone. Built from
`res/editor/kit_shapes/architecture.stairs.json`.

- Steps follow `basic.stairs`: the step count is the least that keeps a step
  within the limit, the tread depth 1.5 times the step rise. At most 64 steps;
  more are refused, and so is a landing form whose rise makes one step.
- A flight is a stepped stone block from the ground under a tread slab per
  step (slot `trim`) with a nosing over the riser below. `walled`: one flight
  rising toward -Z, its foot at +Z, the origin at the center of the run as
  `basic.stairs`. `l_landing`: half the steps (rounded down) rise toward -Z to
  a square landing of the width, the rest rise toward +X from its right edge.
  `u_landing`: the landing spans both flights and the second flight comes back
  toward +Z beside the first, 1.6 wall thicknesses apart. The origin of a
  landing form is the center of the bounds of the steps and the landing.
- The side walls stand from the ground (the thickness is 0.15 of the width,
  0.1 - 0.35 m), their tops parallel to the steps' edges and level over the
  top tread and around the landing's outer sides, under a coping (slot
  `trim`), with a string course on both faces at the height of the steps'
  edges. A pier with a cap stands at every wall end: at the foot, at the
  landing's corners and at the top. A `wall_height` at its least makes a curb.
- Connectors: `bottom` on the ground before the first riser facing +Z; `top`
  at the far edge of the last tread at the rise, facing the way the last
  flight climbs (-Z, +X or +Z); `base` at the origin.
- Walkability (R2.10): the step rise, the slope and the width against the
  agent, as `basic.stairs`; the derive ranges hold at any level lengths.

Derive ranges: `form` all values, `rise` 0.25 - 1.5 wall heights (0.05),
`width` 1 - 2 m (0.1), `wall_height` 0.3 - 1.1 m (0.1).

At the defaults (15 steps) it has 520 triangles (budget 540); the most is
1856 (a U landing with 64 steps).

### Spiral stairs

`architecture.spiral_stairs` is medieval spiral stairs about a newel at the
origin. Parameters `rise` (1 wall height, 0.2 - 12 m), `radius` (of the steps'
outer edge, 1.25 m, 0.6 - 4; in meters, because the agent fixes the least),
`step_rise_limit` (0.2 m, 0.05 - 0.4; never derived), `turn` (`left`,
`right`), `newel_width` (0.3 m, 0.1 - 1) and `seed`; slots `stone` and `trim`
(the treads); connectors bottom, top and base; a triangle mesh body; the
origin rule is `base_contains_origin`; tags `walkable`, `stairs` and
`medieval`.
Handles: a face of `rise` (+y, the newel's top) and a proportional one of
`radius` on the first step's end: +x for `turn` `left`, -x for `right`.
`newel_width` and `step_rise_limit` have none.

- The step count is that of `basic.stairs`. The stairs climb 2.4 m in a turn
  at every step rise, so a step turns 2 pi times its rise over 2.4 m (30
  degrees at a 0.2 m step) and the headroom under the turn above is 2.4 m less
  a step's thickness. At most 96 steps; a newel wider than the radius is
  refused.
- A step is a wedge of five corners (its outer edge two chords) 1.35 step
  rises thick, from inside the newel to the radius; it reaches 0.12 of its
  angle before its riser (the nosing) and 0.1 under the next step, so each
  step laps the one below. The first step stands on the ground.
- The newel is a prism of ten sides to the rise, on a plinth and under a
  collar that ends at the rise, so stairs stack.
- The first riser lies along +X (a right turn: -X) and the steps rise toward
  -Z; a right turn is the left turn's mirror image across x = 0. `bottom` lies
  on the ground at the middle of the first riser facing +Z, `top` at the
  middle of the last step's far edge at the rise, facing the way the steps
  turn.
- Walkability (R2.10) on the line the agent's center walks closest to the
  newel (the newel's radius plus the agent's): the step rise, the slope there,
  the clear width from the newel to the radius, and the headroom.

Derive ranges: `rise` 0.5 - 1.5 wall heights (0.05), `radius` 1.15 - 1.6 m
(0.05), `turn` both values, `newel_width` 0.25 - 0.4 m (0.05).

At the defaults (15 steps, 1.25 turns) it has 348 triangles (budget 360); the
most is 1644 (96 steps). Built from
`res/editor/kit_shapes/architecture.spiral_stairs.json`.

### Bridge deck

`architecture.bridge_deck` is a walkable deck along X between its two ends.
Parameters `length` (4 modules, 1 - 32 m), `width` (2 m, 1.2 - 8; in meters and
not derivable, since the agent fixes the least width), `thickness` (the slab's,
0.3 m, 0.1 - 1; at most 0.4 of the height), `height` (the walking surface over
the base on piers or arches, 0.75 wall heights, 0.5 - 16 m), `supports` (`none`,
`piers`, `arched`; default `arched`), `spans` (bays between supports, 1 - 4,
default 1), `parapet` (`none`, `solid`, `open`; default `solid`),
`parapet_height` (0.7 m, 0.2 - 1.5), `courses` (courses of paving stones along
the deck, 1 - 16, default 8) and `seed`; slots `stone`, `floor` and `trim`;
connectors start and end (at the ends of the walking surface, facing -X and +X)
and base; a triangle mesh body; mirror planes x and z; tags `walkable`,
`bridge`, `floor` and `tiles`.
Handles: faces of `length` (x) and `width` (z, on the parapet at a quarter of
the length) and, for `supports` `piers` and `arched`, a line of `height` (+y,
up the +z side to the walking surface; without supports the height is not in
the mesh). `thickness` and `parapet_height` sit on it. Built from
`res/editor/kit_shapes/architecture.bridge_deck.json`.

- The deck is a slab (slot `trim`, a string course along both faces) under
  paving stones (slot `floor`) whose tops are the walking surface. The courses
  run across the deck, two and three stones to a course in turn from both ends,
  so the joints break and the deck mirrors. A kerb of stone runs along each
  edge, level with the paving.
- `parapet` `none` leaves the kerbs. `solid` raises them to walls under a
  coping (slot `trim`). `open` leaves a low curb under two rails and three
  balusters to a bay (two with three or four spans), all slot `trim`. A solid
  or open parapet has a post under a cap over every support, half a post at the
  deck's ends.
- `supports` `none`: the deck lies on two beams along it and a cross beam at
  every support's place (slot `trim`); its walking surface is the beams' height
  (0.8 of the thickness, 0.1 - 0.5 m) plus the thickness over the base, and
  `height` has no effect.
- `piers`: a pier on a plinth under a cap (slot `trim`) at every support, two
  beams along the deck on the caps.
- `arched`: a pier on a plinth at every support with an impost band at the
  springing line, and in every bay an arch of voussoirs through the deck's
  width (slots `trim` and `stone` in turn, an odd count so they mirror about the
  crown: 15, 11, 9 or 7 for 1 to 4 spans), a spandrel wall behind their faces up
  to the slab, and a keystone (slot `trim`). The arch is half an ellipse: its
  rise is the opening's half width where the height allows, less under a low
  deck.
- Half piers and half posts stand at the deck's ends, so two decks joined end
  to start make whole ones (as the railing's half posts).
- Walkability (R2.10): the clear width is the whole width without a parapet,
  and the width between the posts with one (the width less two wall
  thicknesses and four lips: 0.86 m at the least width, 1.46 m at the default);
  the check refuses a deck whose clear width is under the agent's width plus
  the opening margin. The paving stones' tops are level at one height at every
  value.
- Texture coordinates: the spandrel wall is an extrusion of its outline, the
  level line over the arch's middle polyline, closed by one convex cell per
  voussoir, so its front and back faces map as flat faces and its seam lies
  at the level line's right corner; a pier's shaft maps along Y and its
  plinth along Z.

Derive ranges: `length` 3 - 8 modules (step 1), `thickness` 0.2 - 0.4 m (0.05),
`height` 0.5 - 1.25 wall heights (0.05), `supports` all values, `spans` 1 - 2,
`parapet` all values, `parapet_height` 0.5 - 1 m (0.1), `courses` 6 - 10. No
parameter is in the default mask.

At the defaults it has 728 triangles (budget 760); the most is 1848 (four
arched spans, railings, sixteen courses).

### Buttress

`architecture.buttress` is a medieval stepped buttress against a wall face at
its back (z = -depth / 2). Parameters `height` (1 wall height, 1 - 16 m),
`depth` (how far the foot stands out of the wall, 1 module, 0.3 - 6 m), `width`
(0.5 modules, 0.2 - 3 m), `steps` (stages, 1 - 4, default 3), `cap`
(`weathered`, `gabled`, `pinnacle`; default `gabled`) and `seed`; slots `stone`
and `trim`; connectors back (on the wall face at the base, facing -Z) and base;
a convex hull body; mirror plane x; tags `buttress` and `medieval`. Built from
`res/editor/kit_shapes/architecture.buttress.json`.
Handles: faces of `width` (x), `depth` (z, on the plinth) and `height` (+y):
at the wall for the `cap` `weathered`, in the middle for `gabled`; for
`pinnacle` a line about where the spire stands, which `steps` moves.

- A plinth with a chamfered front edge fills the width and the depth. On it
  stand `steps` stages, each a profile extruded across the width: every stage
  stands 0.55 / `steps` of the depth less far out than the one below and is a
  little narrower, a lower stage is higher than an upper one, and a sloping
  offset leads from a stage's front edge back to the next stage's face over a
  drip course (slot `trim`).
- `weathered`: the last stage ends under a slope from its front edge back to
  the wall at the full height. `gabled`: it ends level under a gablet on a base
  course, the ridge running out from the wall. `pinnacle`: it ends level under
  a square pinnacle at its front: a base course, a shaft under a band and a
  spire to the full height.
- The bounds are the width by the height by the depth at every value.
- Texture coordinates: the drip courses and the gablet's base course map along
  X.

Derive ranges: `height` 0.8 - 1.2 wall heights (step 0.05), `depth` 0.75 - 1.5
modules (0.25), `width` 0.4 - 0.7 modules (0.05), `steps` 1 - 4, `cap` all
values. No parameter is in the default mask.

At the defaults it has 104 triangles (budget 110); the most is 154 (four
stages under a pinnacle).

### Stone lantern

`architecture.stone_lantern` (`kit_shapes_build_21_24.cpp`, built from
`res/editor/kit_shapes/architecture.stone_lantern.json`) is a Japanese
stone lantern at its origin that carries a light. From the ground up:
a pedestal of a ground slab, a step and a shoulder that falls away from the
shaft's foot; a shaft with rings at its foot, middle and head; a platform that
flares to a slab; the light box; a broad cap; and a jewel on a collar. Heights
are shares of `height`, plan sizes shares of `width`, so the two scale the
lantern independently.
Handles: faces of `width` (x) and `height` (+y). `cap_curve` is a ratio.

- Parameters: `height` (meters, default 1.5, 0.6 - 4), `width` (meters,
  default 0.6, 0.3 - 2: the cap's size along X), `cap` (`square`,
  `hexagonal`; default `hexagonal`), `cap_curve` (ratio, default 0.5, 0 - 1;
  in the default derive mask) and `seed`. The generator draws no random
  numbers; the seed only derives values.
- `cap` is the plan of the cap, the light box, the platform and the pedestal.
  A hexagonal lantern has two corners on the X axis (its size along Z is 0.866
  of the width) and a round shaft of twelve sides; a square lantern has its
  sides on the axes and a square shaft.
- The light box is a sill and a head, a post on every corner and a window
  panel on every side around a flame in the slot `glow`: a small solid of
  three rings on the sill (0.604 - 0.646 of the height), so the light above
  it is enclosed by no geometry and with shadow casting on it still leaves
  through the windows. The sides toward +Z
  and -Z have open windows (a rectangular opening in a frame), the other
  sides round moon windows of twelve points.
- The cap's slope is steep under the jewel and level at the eaves, with a
  ridge down to every corner. `cap_curve` turns the corners up (by up to 0.36
  of the half width, at most 0.08 of the height) and bows the sides inward (by
  up to 0.07 of their distance from the axis); at 0 the eaves are level and
  straight.
- Slots: `stone` and `glow`.
- Connector: `base` at the origin, facing -Y.
- Light frame: `light`, a point light on the axis at the middle of the light
  box (0.6725 of the height), direction -Y, starting at 12 cd with a range of
  6 m and the color (1, 0.72, 0.42): a flame behind stone, dimmer than the
  kit's starting 40 cd ("Shared construction").
  Shadow casting starts off (`doc/editor/level_tools.md` "Lights on pieces"); turned on, the light still
  lights the box through its windows, and the platform under the box shades
  the ground near the lantern.
- Body: convex hull. Mirror planes: x and z (every ring's sides are built
  from integer weights and the band diagonals leave each side's middle, so
  the mirror images are equal to the bit).
- Mesh: 27 closed parts under a hexagonal cap (1864 triangles), 21 under a
  square one (1296); the topology follows from `cap` alone.
- Texture coordinates: the flat fans of the pedestal, the platform, the flame,
  the collar and the cap's underside are flat faces; the cap's top ring,
  under its low top fan, and its hips (its corners' edges) are hard. The cap
  maps around at its widest ring's length and along by its longest cells. A
  window panel is two lofts, the opening's wall and the outer edge, each
  around at its own widest ring's length, and the front and back plates
  between them, flat.

### Tunnel

`architecture.tunnel` is a tunnel segment along X. Parameters `length`
(2 modules, 1 - 32 m), `bore_width` (2 m, 1.2 - 8) and `bore_height` (2.4 m,
2.3 - 8; both in meters and not derivable, since the agent fixes the least
bore), `wall` (the stone beside and over the bore, 0.3 m, 0.1 - 2), `profile`
(`round`, `pointed`, `square`; default `round`), `seed` and `segments` (along a
round or a pointed head, 2 - 48, default 12); slots `stone` and `floor`;
connectors start and end (on the floor at the two mouths, facing -X and +X)
and base; a triangle mesh body; mirror plane x; tags `walkable`, `opening`,
`tunnel` and `tiles`.
Handles: faces of `length` (x, over the opening) and lines of `bore_width` (z,
centered, a quarter up the jambs of the +x end) and `bore_height` (+y, just
inside the -x end to the opening's crown; nominal, the floor stands 0.1 m over
the base). `wall` has none.

- One part: a block the bore's width and two walls wide and the floor, the
  bore's height and a wall high, with the bore through it along X.
- The bore stands on a floor 0.1 m over the base (slot `floor`), between
  upright jambs under its head: `round` half an ellipse and `pointed` two arcs
  (`make_kit_arch_head_points()`), whose rise is at most 0.6 of the bore's
  height; `square` a lintel.
- Segments join end to start along a line and a path.
- Walkability (R2.10): the check holds the bore's height and its clear width
  at the agent's height plus the opening margin over the floor to the agent
  (`check_kit_opening()`).
- 4 * (head points + 2) + 32 triangles.
- Texture coordinates: the two ends and the block's outer faces map planar from
  the piece's frame; the bore maps along X: u along X from the start, v
  along its outline from the right foot, the head's length measured on its
  curve (`get_kit_arch_head_point()`, `Kit_arc_length`) so the tile counts do
  not follow `segments`; courses run level along the jambs and the vault. The
  floor maps planar.

Derive ranges: `length` 2 - 6 modules (step 1), `wall` 0.2 - 0.5 m (0.05),
`profile` all values. No parameter is in the default mask.

At the defaults it has 92 triangles (budget 100); the most is 236 (a round head
of 48 segments). Built from
`res/editor/kit_shapes/architecture.tunnel.json`.

### Window row

`architecture.window_row` is `architecture.wall` with a row of windows at even
distances, each with a flat head, rounded upper corners or a round arch. It has
no C++ shape: its mesh is a 2D region, the face of the wall minus the windows,
extruded (`doc/editor/geometry_nodes.md` "Regions", "Solids from regions"), and
its `shape_output` asks for a closed mesh (`require_closed`). Parameters
`length` (4 modules, 1 - 64 m), `height` (1 wall height, 2.5 - 32 m), `thickness`
(0.25 m, 0.05 - 4), `windows` (3, 1 - 8), `window_width` (0.7 m, 0.3 - 8),
`window_height` (the clear height from the sill to the crown, 1.4 m, 0.3 - 8),
`sill_height` (0.9 m, 0.1 - 4), `arch_radius` (the radius of the two upper
corners of a window, 0.35 m, 0 - 4), `sill_depth` (0 m, 0 - 0.3; not derivable)
and `seed` (draws nothing); slots `wall` and `trim` (the reveals and the sill
boards); the wall's six connectors (start, end, base, top, front, back); a
triangle mesh body, so the windows stay open; mirror planes x and z; smooth
shading with a hard edge angle of 40 degrees, so an arch shades round and a
corner is sharp; tags `obstacle`, `wall`, `window` and `tiles`.
Handles: faces of `length` (x) and `height` (+y); lines of `thickness` (z, over
the windows near an end, +z at the start and -z at the end; lines, as sill
boards widen the bounds) and, on the front face at the middle of the wall, of
`sill_height` (+y) and `window_height` (+y, from the sill up). The widths, the count and the radius have none: a window is at the
middle of the wall at an odd count alone.

- Refused combination (a `check`): windows that leave less than 0.15 m of wall
  over their crown (`height` against `sill_height` plus `window_height`). The
  sill and the height of a window are as stated, so their handles stand at the
  mesh, and a drag of them or of the height stops where the check starts. The
  least height holds every derived sill and window, and the defaults at every
  wall height.
- Along the wall no value is refused; the length decides what it has room for:
  - `windows` is at most the whole number of bays of 0.45 m in `length`, a bay
    being `length` divided by the count.
  - A window is at the middle of its bay and at most the bay less 0.15 m wide.
    So two windows have a pier of 0.15 m or more between them, and an end of
    the wall half of it: walls joined end to end have one rhythm.
  - The radius is at most half the width and 0.05 m less than the height of
    the window. Under 0.02 m it is none (a flat head), and within 0.01 m of
    half the width it is half the width (a round arch): a wall of 64 m cannot
    tell an arc or a flat of a millimetre from a point, and such a mesh is
    refused.
- The windows: one `region_rectangle` twice as high as a window with the corner
  radius, about the sill; two, four and eight of it a bay apart by
  `region_transform` and unions; the intersection with a rectangle as long as
  the wall from the sill up, which keeps the count and the upper halves; the
  face minus that. `extrude_region` makes the solid with `hole_slot` `trim`.
- An arch has 8 edges to a quarter turn, by the chord error of the rectangle;
  the detail makes them 4 to 16 (`detail`, a count of the shape's own). The
  region halves an arc until the error is met, so the counts are 4, 8 and 16.
- With a `sill_depth` of 0.005 m or more each window has a board of slot
  `trim`, a closed part of its own: 0.06 m high with its top at the sill,
  0.04 m wider than the window to each side, through the wall and that far out
  of both faces. The opening then starts 0.02 m lower, inside the board.
- Seam sides -x, +x, -y and +y of a wall without boards, so it joins plain
  walls end to end and carries what a wall carries. With boards the bounds are
  wider than the ends and the top, and it has no seam side.
- Texture coordinates are those of `extrude_region`: the faces map by x and y
  in meters, and a reveal around its own outline.

Derive ranges: `length` 2 - 6 modules (step 0.5), `height` 0.85 - 1.25 wall
heights, `thickness` 0.15 - 0.4 m, `window_width` 0.5 - 0.9 m, `window_height`
1.0 - 1.3 m, `sill_height` 0.7 - 1.0 m, `arch_radius` 0 - 0.45 m (step 0.05
each), `windows` 2 - 4. No parameter is in the default mask.

At the defaults it has 252 triangles; the most at the default detail is 780
(eight round arches with boards) and 1292 at the full detail. Built from
`res/editor/kit_shapes/architecture.window_row.json`, which
`scripts/kit_shape_author.py architecture.window_row` makes;
`scripts/kit_shape_graph_verify.py --only-region` places it at the corners of
its ranges that the check accepts.

### Gutter

`architecture.gutter` is a half round roof gutter along X on brackets, open at
the top. It has no C++ shape: its section is a 2D region, the lower half of a
circle, swept along the piece and shelled to a sheet
(`doc/editor/geometry_nodes.md` "Solids from regions", "Modifiers"), and its
`shape_output` asks for a closed mesh. Parameters `length` (2 modules,
1 - 16 m), `width` (of the channel over its rims, 0.15 m, 0.08 - 0.4), `wall`
(thickness of the sheet, 0.008 m, 0.003 - 0.05), `brackets` (2, 1 - 8), `ends`
(`open`, `start`, `end`, `both`: where a stop end closes the channel; default
`open`) and `seed` (draws nothing); slot `metal`; connectors start (-x) and
end (+x), at the axis of the channel and only at an open end, base, and back
(-z, at the plates of the brackets, for the face of a wall); a triangle mesh
body, so the channel stays open; origin rule `bounds_contain_origin`, as the
piece stands on the lowest line of its straps; tags `decoration`, `roof` and
`gutter`; flat shaded (every edge hard), as the faces map each in their own
plane.
Handles: faces of `length` (x), on the lowest line of the channel at its
ends, and lines of `width` (z, from the axis to each rim, between the plates
and straps that stand out of the bounds).

- No value is refused. Every size of the section is a share of half the
  width, the radius:
  - The sheet is the `wall`, at least 0.06 and at most 0.3 of the radius.
  - A strap reaches from 0.97 to 1.1 of the radius, so it begins inside the
    sheet, and is 0.3 of the radius wide along the piece. It ends 0.08 of the
    radius over both rims. Its plate stands behind the channel, from 0.99 to
    1.15 of the radius behind the axis and from 0.3 of the radius under the
    rims to 0.6 over them.
  - The rims are 1.1 of the radius over the base, where the straps stand.
- The section is a `region_circle` cut by a rectangle whose edges have the
  name `top`. `sweep` takes it along a path of two points, and the ends of the
  solid have the tags `start` and `end`.
- `shell` gives the faces it does not open the thickness of the sheet, inward.
  It opens the faces of `top` and of each end without a stop: a
  `switch_selection` picks the `select_combine` of the form of `ends`. A stop
  end is the end of the solid, as thick as the sheet.
- A bracket is one outline: a circle of the strap's outside cut off over the
  rims, with the plate, less a circle of its inside. It is extruded along x,
  and `instance` and `realize` put a copy on each point of a `formula_points`:
  the middles of `brackets` equal stretches, so brackets keep one distance
  over the joints of pieces in a row.
- A quarter turn of the channel and of a strap has 8 edges at the default
  detail and 4 to 16 by it (`detail`, a count of the shape's own).
- Texture coordinates: each face in its own plane, in meters (`kit_map`). A
  shell keeps the coordinates of its source on both sides, mirrored on the
  inner one, which a kit mesh may not have.

Derive ranges: `length` 1 - 4 modules (step 0.5), `width` 0.12 - 0.2 m (0.02),
`wall` 0.006 - 0.012 m (0.002), `brackets` 2 - 4, `ends` any. No parameter is
in the default mask.

At the defaults it has 444 triangles; the most at the default detail is 1380
(eight brackets) and 2500 at the full detail. Built from
`res/editor/kit_shapes/architecture.gutter.json`, which
`scripts/kit_shape_author.py architecture.gutter` makes;
`scripts/kit_shape_graph_verify.py --only-modifier` places it at every corner
of its ranges with each form of its ends.

## Nature kit

### Rock

`nature.rock` (`kit_shapes_nature.cpp`) is one to four pieces, the largest on
the origin and the smaller ones (0.62, 0.45 and 0.30 of its size) against its
flank. Parameters `form` (`boulder`, `angular`: tall shards, `slab`: low,
wide, one ledge, `layered`: ledges and overhangs, a third of the sides
sheer), `size` (the largest piece's width, 1 module), `roughness` (irregular
sides, dip, lean, tilt), `pieces` (1 - 4, default 3) and `seed`; slot `rock`;
a convex hull body; tags `obstacle` and `decoration`.
Handles: proportional ones of `size` (x and +y): the pieces and the roughness
move the bounds by 15 - 40 % from it.

- A piece is a stack of convex rings on a flat base. Every ring has the same
  edge directions, so each side face between two rings is a planar trapezoid
  and the ring lines read as strata; a side whose offsets run straight from
  foot to top is one fracture plane; the other sides stand steeper or slope in
  earlier by a draw. The strata dip and the piece leans by one affine map, the
  base ring is the lowest level's side planes cut by the ground, the top face
  tilts by itself (the band under it is triangles) and the boulder and the
  angular form end in an apex inside the top ring. A ring's offsets are moved
  toward the footprint's by the least share that keeps every edge at least 45
  percent of its length, which keeps each ring a valid polygon without a
  decision.
- Texture coordinates: a piece maps around from its seam at the back, each
  column at its widest cell and each band at its longest; its base and a flat
  top map planar.

162 triangles at the defaults.

### Land mass

`nature.land_mass` (`kit_shapes_nature.cpp`) is a plateau with a lobed
outline (the radius between 68 and 100 percent of half the footprint) and a
flat walkable top. Parameters `footprint` (the foot's diameter before the
lobes, 4 modules), `height` (of the flat top, 1 module), `erosion` (depth of
the gullies and roughness of the cliff, 0 - 1), `seed` and `segments`
(columns around the axis, 8 - 48, default 20); slots `grass` (top, rim,
benches), `earth` (soil band, talus, base) and `rock` (cliff); connectors
base and top; a triangle mesh body; tags `walkable` and `ground`.
Handles: a face of `height` (+y, the flat top: the rim overhangs the cliff but
stays at the height) and proportional ones of `footprint` (x, at the foot: the
lobes put the outline at 68 - 100 % of half of it).

- Seven rings of `segments` columns from the ground up: a talus foot, a cliff
  with gullies down the columns, a bench of turf over two windows of the
  perimeter, a soil band and a turf rim that overhangs the cliff. The benches
  stand by angle, from their own stream "land mass benches": a full bench
  within 1/6 and 1/10 of a turn of its centre, the second opposite the first
  and up to 1/10 of a turn on, each tapering over 1/20 of a turn more; a
  column takes the level its angle falls in.
- The walkability check holds the top at least the agent's width across at
  the outline's deepest lobe.
- Texture coordinates: the walls map around like the hill's, at the foot's
  circumference, each column at its angle, v down the flanks from the top: each
  band at its longest, a full bench, the deepest gully and the draws reaching
  out, all from the dimensions. The ground and the level top are flat fans and
  map planar from the piece's frame.

280 triangles at the defaults.

### Hill

`nature.hill` is a hill with a lobed foot and its crest off center, with
walkable sides. Parameters `radius` (of the foot before its lobes, 3
modules), `height` (of the crest, 1 module), `rocks` (1 - 4, default 2),
`seed` and `segments` (columns around the crest, 8 - 40, default 18; the
rings a quarter of it and one); slots `grass` and `rock`; normals smooth with
hard edges at 38 degrees, so the hill is smooth and the rocks faceted; a
convex hull body; tags `walkable` and `ground`.

- A polar grid about a crest that stands 8 to 18 percent of the way toward
  the foot along a direction drawn by angle (stream "hill crest", with the
  spur's phase), so that side is steep and the opposite one long; a lobed
  foot, a rounded crest, a straight flank and an easing foot, and a spur that
  lifts the flank along one direction. The crest and the rocks stand by
  angle, not by column, so the detail moves neither.
- The rocks crop out of the steep side: pieces of the rock's boulder form
  sunk into the surface without its noise, 20 degrees apart about the crest's
  direction, at one of four distance shares from the crest.
- Texture coordinates: the grass maps around at the foot's circumference
  before its lobes, v from the crest down the profile of the longest column
  (the crest at its farthest, the flank at its highest), the rings and
  the crest by `ring_t` and `end_t`; the ground fan maps planar. The rocks map
  as the rock's pieces.
- The walkability check measures the steepest facet of the generated surface
  against the agent's slope; the derive range of the height keeps the steep
  side at most 43 degrees at every seed.

304 triangles at the defaults.

Handles: a line of `height` (+y, up the middle to the crest: the rocks cropping
out stand 9 - 27 % over it) and proportional ones of `radius` (x, low at the
lobed foot).

### Tree

`nature.tree` is a tree standing at the origin. Parameters `trunk_height`
(the canopy's base, 0.6 wall heights), `canopy_size` (its diameter, 2
modules), `species` (`broadleaf`, `conifer`, `bare`) and `seed`; slots `bark`
and `foliage`; a triangle mesh body; tags `obstacle` and `decoration`.
Handles: a line of `trunk_height` (+y, to where the canopy begins, beside a
leaning trunk) and proportional ones of `canopy_size` (x, at the canopy's
widest height: lower for `conifer` than for `broadleaf` and `bare`; the limbs
reach to one side).

- A trunk of five rings with a lobed root flare, a bend and a taper, its base
  a fan about a vertex on the origin (slot `bark`), and by species:
  `broadleaf` - three or four limbs with an elbow, each carrying a clump of
  leaves, a crown clump on the trunk's top and two small clumps that break the
  outline; `conifer` - four or five tiers, each a skirt with a ragged drooping
  edge, hollow underneath; `bare` - four forked limbs and three small tufts of
  leaves (slot `foliage`). Every part is a closed solid and they overlap.
- Texture coordinates: the trunk,
  limbs and forks are wood, mapped around from the seam at the back (down on
  a lying limb) at the circumference of their widest radius and along from
  the top or tip; a clump maps around at the clump's widest circumference. A
  conifer tier maps around at its radius, each band at its longest cell over
  the columns its draws can make and its cap points at their distances from
  the inner and the widest upper ring, all from the dimensions. A clump's
  rings stand half a column of the default count on from the one below; its
  cells take the short diagonal, and each ring's s turns with it, so u runs
  level around the clump.

### Bush

`nature.bush` is a bush on the origin: a heart clump, a ring of four or five
lower clumps standing on the ground about it and two small clumps on top
(slot `foliage`), with bare twigs reaching past the leaves (slot `bark`).
Parameters `size` (its diameter, 1 module), `twigs` (1 - 6, default 3) and
`seed`; a convex hull body; tags `obstacle` and `decoration`. The clumps and
twigs map as the tree's. 408 triangles at the defaults.
Handles: proportional ones of `size` (x and +y): the diameter of the clumps,
which the twigs and the lower clumps stand out of.

### Nature construction

The rock, land mass, hill, tree, bush, rock spire, leaf plant and palm shrub
generators run no convex hull or sweep, sort by no computed key, weld by no
distance and take no branch on a computed position: limits are `min` / `max`
of continuous terms, shared vertices are made once and reused by index, and
each draw is its own statement, so the order of the draws is the same with
every compiler. The plants and the rock spire draw from two streams of their
seed: one whose float draws only move vertices, and one named `... cells`
whose integer draws decide counts, windows and diagonals.
`Kit_nature_shapes.nature_topology_follows_from_integers_alone`,
`Kit_nature_plants.plant_topology_follows_from_integers_alone` and
`Kit_nature_rocks.rock_spire_topology_follows_from_integers_alone` hold the
facet lists equal across the corners of the float ranges.

### Cliff

`nature.cliff` (`kit_shapes_nature_terrain.cpp`) is a cliff segment along X
with its rock face toward +Z: parameters `length`, `height` (the flat top),
`depth` (from the back at z = -depth / 2 to the face's plane at +depth / 2),
`strata` (`massive`, `layered`, `blocky`), `overhang` (how far the face leans
out at the top, a share of the height, -0.25 - 0.25; default -0.1 and derived
within -0.2 - 0.05, so a cliff is battered: its base reaches further out than
its top), `roughness`, `ledges` (0 - 3) and `seed`; slots `cliff` (the face,
ends, back and base; Kit Dark Rock) and `grass` (the top); connectors start
and end (the base's end centers), base and top (the center of the walkable
top, between the back and the rim's nominal line); a triangle mesh body; seam
side -z (the flat back, for placing against a hill).
Handles: faces of `length` (x) and a face of `height` (+y, the flat top), and a
proportional one of `depth` (-z, the back; the front leans by `overhang` and
its base is battered).

- Rows (`Cliff_row`, `Cliff_profile`) depend on the values alone: base rows
  about every 0.4 m, and a shelf - a row 0.06 m above another - at each ledge
  and, for layered strata about every 1 m and for blocky about every 1.6 m
  (at most eight), at each band boundary; at most 28 rows. Columns about
  every 0.35 m, at most 28. Two triangles per cell, the diagonal alternating.
- The nominal line, also of the values alone: the batter (the overhang), a
  talus foot (the lowest quarter of the height pushed out by up to 0.08 of
  the height, 0.2 - 1 m) and the ledge setbacks (0.4 m each), the setbacks
  and a backward lean scaled down together so the top keeps 1.5 m of depth.
- The relief, seeded from the stream "cliff face", scaled by the roughness
  and by the depth (0.4 - 1.2 m at roughness 1): bulges of 0.7 - 2.2 m radius
  (strongest for massive strata), each band stepping in or out (layered), each
  block of three columns by a band doing so (blocky), cracks (one column cut
  in) and buttresses (two columns standing out), and per-vertex noise.
- Joining rule: the end columns take no seeded relief and the next ones half,
  so a segment's end profiles depend on `height`, `depth`, `strata`,
  `overhang`, `ledges` and `roughness` alone; segments with those values equal
  join in a run without a gap, whatever their seeds and lengths.
- The top row's front rim wanders within 0.4 m of its nominal line; the top
  stays flat. Walkability (R2.10): the top's depth less the rim's 0.4 m is at
  least the agent's width at every value.
- The back, the base and the grass top are one quad per column; each end is a
  fan of triangles from its back bottom corner, which sees the whole outline.
- Texture coordinates: the face is one surface patch: u along the rows
  from the -X end, v down the columns from the top row, each column as wide
  as its widest cell and each row band as long as its longest cell
  (`get_kit_widest_cell_s()`, `get_kit_longest_cell_t()`), so no cell is
  stretched and a cell beside a crack, a buttress or a shelf's setback is
  denser. The back, the base, the ends and the grass top map planar from the
  piece's frame; the face's end columns and its bottom row are hard edges.

At the defaults (height derived from seed 1: 6.9 m) the cliff has 428
triangles (budget 500); at its range maxima at most 2000.

### Shore and water

`nature.shore` (`kit_shapes_nature_terrain.cpp`) is a beach tile along X:
sand from a flat berm at its back edge (z = -run / 2) sloping down toward +Z
to a front lip 0.1 m high. Parameters `length`, `run`, `rise` (the berm's
height above the lip, fixed: walkability depends on it), `undulation`, `berm`
(the flat share of the run) and `seed`; slot `sand`; connectors start, end,
top (the back edge's center at the berm's height, facing -Z) and base; a
triangle mesh body; seam side -y; smooth shading.
Handles: faces of `length` (x) and `run` (z) and a proportional one of `rise`
(+y, on the -z crest, whose lip stands 0.1 m over it).

- The sand is a height grid, a sample about every 0.5 m (2 - 32 per side),
  two triangles per cell. Its nominal profile is flat over the berm, then an
  S curve (`1 - (3q^2 - 2q^3)` over the slope) steepest halfway down and flat
  at the lip. The undulation adds two crossing waves of seeded heading and
  phase (wavelength 3 - 6 m, stream "shore undulation"), faded to zero at the
  four edges, so the ends and edges depend on the values alone and tiles
  join. At most 30 cells per side, which keeps the shore within the ceiling.
- The bottom is one quad; the back, front and ends are fans of triangles
  from a bottom corner (the sand falls toward the front, so a back corner sees
  each end's outline).
- Texture coordinates: the sand is one surface patch projected from above as
  every level face maps, u east along X and v south along Z, so it continues
  a floor beside it (a slope stretches by its steepness); the bottom, back,
  front and ends map planar from the piece's frame, and the sand's outer edge
  is a hard edge.
- Walkability (R2.10): the steepest slope, `atan(1.5 rise / slope run +
  2 pi undulation / 3)`, is at most the agent's maximum slope; the derive
  ranges keep a derived shore within 40 degrees.

At the defaults it has 238 triangles (budget 260).

`nature.water` is a flat rectangular water surface at y = 0 facing up, a
shape with `Kit_mesh_kind::surface` and `Kit_collision::none` (P5 of
`doc/plans/level_kit_extra_shapes.md`): parameters `width`, `depth` and
`subdivisions` (quads along each side, 1 - 31, fixed, within the ceiling; vertices for later
vertex effects) and `seed` (draws nothing); slot `water`; connectors left,
right, front and back (the edge centers); mirror planes x and z; 2
triangles at the defaults (budget 2). It maps planar from the piece's frame,
u east and v south, as every level face. A piece of it has no physics body and
is not navigation input (`doc/editor/level_tools.md` "Kit brushes"), and it is no surface for snap to
surface or support (`doc/editor/level_tools.md` "Surface placement"): what is snapped from above passes
through it to the sand below. It is placed at the water level and other
pieces pass through it (U20): a shore slopes down under it, the shoreline
being where they meet, and a cliff stands in it.
Handles: faces of `width` (x) and `depth` (z), the surface's edges.

### Palm

`nature.palm` (`kit_shapes_nature_plants.cpp`) is a single-trunk palm standing
at its origin. Parameters `species` (`coconut`, `date`, `royal`, `fan`,
`bottle`), `height` (the crown above the base), `bend` (the crown's
horizontal offset, a share of the height, 0 - 0.5), `fronds` (3 - 24),
`frond_length` (bounded to 0.1 - 0.6 of the height, so no leaf, fan rim or
dead leaf reaches the ground and no frond is too small for the mesh checks),
`droop`, `seed` and `segments` (trunk sides, 4 - 12); slots
`bark` (trunk, nuts, dead leaves) and `leaf` (fronds, fan leaves,
crownshaft); normals smooth with hard edges at 75 degrees (above the turn of
a trunk of five sides, below the caps' right angles), the leaves' folds and
rims hard edges; a triangle mesh body.
Handles: a proportional one of `height` (+y, the crown's top, about 20 % over
it). `frond_length` has none: `bend` hides it in the bounds.

- The species sets the trunk's radius per meter of height, how much of the
  bend the trunk takes, the trunk's taper and rings (every second station
  wider), a green crownshaft (royal, bottle), the crown (feather fronds or
  fan leaves), the fronds' elevations from the lowest to the youngest, their
  droop factor, width and fold, and the nuts (coconut: three). Coconut: a
  slender curved trunk; date: a thick ringed trunk, stiff upright fronds;
  royal: a straight smooth column; fan: palmate leaves on stalks with a skirt
  of dead leaves (`bark`) below the crown; bottle: a trunk swollen low.
- The trunk is a `make_sweep()` of a regular polygon along a cubic Bezier that
  starts vertical (its base ring lies flat at y = 0) and leans toward a
  seeded heading (stream "palm trunk"); the crownshaft a short sweep along
  the trunk's end tangent; a nut a sweep tapering to a point.
- A feather frond is a folded leaf ("Leaf helper") along a cubic Bezier that
  leaves the crown at its elevation and sags by the droop; a fan leaf a
  pleated half disc on a stalk, a closed thin shell. The fronds go around the
  crown at the golden angle from a seeded heading (stream "palm fronds").
  `editor_level_tests` checks every species at the corners of its size
  parameters (least height with the longest, most drooping fronds, and the
  opposite corners) over four seeds: the base is the lowest point.
- Texture coordinates: the trunk, crownshaft and nuts map as wood
  (`add_kit_sweep()`, "Leaf helper"), a nut's top ring a hard edge; fronds and
  a fan leaf's stalk map fitted (`add_leaf()`); a fan leaf maps fitted
  (`map_fitted()`) from a frame of its arc's radius and half angle, not of its
  rim points, which follow the detail.

At the defaults (seed 1 derives height 11.1 m, bend 0.1, 20 fronds, droop
0.69) it has 1390 triangles (budget 1600); over derived seeds every species
keeps within the kit's ceiling (`editor_level_tests` records the counts).

#### Leaf helper

`add_leaf(builder, leaf, scratch)` (`kit_leaf.hpp`, Q2 of
`doc/plans/level_kit_more_shapes.md`) adds one leaf, frond or blade: a
`Kit_leaf` holds the spine (four cubic Bezier points, base to tip), the
section (`Kit_leaf_section::flat`, a thin lens; `thick`, a lens a third of its
width; `folded`, two thin halves sharing the midrib in an inverted V, the
leaflet rows of a feather frond), the width, thickness, fold, the spine
parameters of the widest station and of the end of the widest stretch
(`widest_end`: an oblong blade; at most `widest_at`, one station), the base's
share of the width, the section's roll about the spine (`roll`: pi / 2 stands
the blade on edge), the station count and, for `folded`, the segments across
each half (`across`): at 1 the halves are straight from the keel to the
edge; above, the underside drops by (share across) ^ 1.6 to the edge, each
upper point over the middle of its underside segment, the leaf thinning over
its outer half; where the underside bends down at an inner corner, the two
upper points beside it rise until the leaf is as thick over the corner as
the middle of a segment there would be, so the section never pinches. The
base cap triangles share their edges. The hard edges
(`add_hard_edge()`) run from the base outline to the tip along the lens's two
edges, and along a folded leaf's outer edges, keel and the keel's top (arched:
also the outer points of the upper side), so each half is smooth along the
leaf and the midrib a sharp fold. Each part is a `make_sweep()` tapered from the base share to
the widest station and to a point, made in the generator's scratch mesh and taken in by
`Kit_mesh_builder::add_mesh()`, which adds a generated mesh's facets under
the current slot and splits each quad into two triangles (a bent sweep's
quads are not planar). `add_kit_sweep()` is the same for a sweep a generator
sets up itself.

Texture coordinates ("Texture coordinates" of "Shared construction"):
`add_leaf()` maps each leaf `fitted` by `map_fitted()` on each face from the
`Kit_leaf_frame` that `make_kit_leaf_frame()` makes from the leaf's points, its
chord and its first station's upper normal (turned by the roll); the facets of
the caps, edge-on to the faces, are named to `map_fitted()` as wall facets.
`add_kit_sweep()` takes the length around from the caller: the palm trunk,
crownshaft and nuts pass the circumference of their radius, and the trunk
passes as its widest scale the species' widest taper key times its ring
bulge, since its keys follow its steps. A trunk's ring bulge or flare
narrows the upper rings against the widest, so their facets are denser than
a tile.

The builder's other helpers (P4 of `doc/plans/level_kit_extra_shapes.md`):
`add_beam(a, b, width, height)` adds a box from a to b (a and b distinct, a
verified precondition), its width along the
axis' horizontal normal and its height along the normal above it (the
torii's tie beam and strut); `add_band(first, first_keys, second,
second_keys)` triangulates between two polylines whose keys rise along each,
advancing on the smaller next key (a closed ring repeats its first vertex a
turn later): the tower's rings of different corners.

`Kit_mesh_builder::write()` makes the facets in runs of equal corner count,
one resize of the mesh's attribute stores per run: at the defaults the palm
generates in about 4 ms (Debug, about the rock's), the cliff and shore in
under 0.5 ms.

### Leaf plant

`nature.leaf_plant` (`kit_shapes_nature_plants.cpp`) is a lush plant of large
leaves standing at its origin. Parameters `form` (`banana`, `taro`,
`strelitzia`, `fern`, `tree_fern`), `height` (0.3 - 8 m), `leaves` (3 - 14),
`droop` (0 - 1), `leaf_width` (0.1 - 0.6) and `seed`; height, leaves and droop
in the default mask; slots `bark` (stems and dead leaves), `leaf` and
`young_leaf` (the youngest leaves); normals smooth with hard edges at 75
degrees, the leaves' folds and rims hard edges ("Plant parts"); no
connectors; no body (`Kit_collision::none`,
P5 of `doc/plans/level_kit_extra_shapes.md`: soft dressing a walker passes
through; its pieces carry `pass_through`). It shares its parts with the palm
shrub ("Plant parts"). By form:
Handles: a proportional one of `height` (+y): the bounds' top is 0.49 (`fern`)
to 0.98 (`strelitzia`) of it, beside the middle where the tallest leaves tip.

- `banana`: a tapering stem, broad oblong blades with a V fold at the base
  that arch over and twist, a rolled new leaf standing in the crown (slot
  `young_leaf`) and one or two dry leaves hanging down the stem (slot `bark`).
- `taro`: heart-shaped blades hanging from the tips of long stalks that rise
  from a mound, each blade's halves raised about its midrib.
- `strelitzia`: paddle blades on long stalks in one fan, alternately to
  either side, leaning out more the older they are.
- `fern`: arching fronds of nine pairs of leaflets (seven above ten fronds)
  about two or three unrolling croziers (slot `young_leaf`).
- `tree_fern`: the fern's crown on a trunk with two or three dead fronds
  hanging under it (slot `bark`).

`leaf_width` is the blade's width over its length (banana, strelitzia, taro)
and the leaflets' length (ferns); `droop` turns the leaves' ends down. 488
triangles at the defaults, at most 1652 (a tree fern with every parameter at
its maximum).

#### Plant parts

The leaf plant and the palm shrub share their parts, all closed, overlapping
solids:

- a leaf's midrib is an arc in a vertical plane whose direction turns from
  one elevation to another (`Kit_leaf_arc`). `fit()` scales the arc's
  descents by the largest share that keeps its tip above a given height, so a
  drooping leaf rests above the ground at every value;
- a ribbon (`add_kit_ribbon()`, `add_blade()`): at each station the two edges, the
  midrib and the keel under it, pointed at both ends; the edges' lift over the
  midrib is the leaf's fold. A blade is a stalk widening into an oblong blade,
  its edges, midrib and keel hard edges, so each face is flat across and
  smooth along; a stalk or crozier has none and is round;
- a shell (`add_leaf_shell()`, "Shared construction"): a fan of triangles
  from a hub over a rim, its copy underneath and walls between; a palm's
  pleated fan leaf (`add_fan_leaf()`) is one too, its pleats the heights of
  its rim points. A palm's fan (`add_fan()`) has fingers that
  are ridges from the hub to their tips between dropped clefts; a taro's blade
  (`add_heart()`) is a closed rim of ten points. `flatten_kit_points()` scales a
  shell's heights about its hub (one affine map) where it would reach the
  ground. The rims of both faces are hard edges, and so are a fan's spokes
  (its pleats) and a heart's midrib;
- a frond (`add_kit_frond()`): a three-sided rachis and pairs of leaflets, each a
  low tetrahedron whose ridge folds it, every edge a hard edge;
- a stem (`add_kit_stem()`): rings from the ground up, the base a fan about a
  vertex on the origin, mapped around.

Texture coordinates: a blade and
a frond's rachis are lofts mapped `fitted` (u folded across the width, v 0 at
the tip to 1 at the base, the tip point at the arc's end and the base point
behind the first station by the arc's length); a leaflet maps fitted by
`map_fitted()`, its ridge's side the upper face; shells map fitted by
`map_fitted()`. A stalk and a crozier are round wood: around at their first
station's section length from the seam at the back, along from the tip by the
longer of the midrib's and the keel's arc at every step (the keel runs
outside a curl), so a band's longest cell is at most the tile. A stem
maps around at its widest station's circumference, along by the longest cell
of each band over the columns its draws can make (toward the lean and away,
its scale in and out, the root lobe at either end).

Leaf k of n has a rank from 0 (oldest, lowest, drooping most) to 1 (youngest,
standing); leaves follow each other by the golden angle.

### Rock spire

`nature.rock_spire` (`kit_shapes_nature_rocks.cpp`) is a standing rock on a
flat base at its origin. Parameters `form` (`pinnacle`, `stack`, `hoodoo`,
`mesa`), `height` (2 wall heights), `radius` (the base's, 1 module), `taper`
(how much narrower the top is), `lean` (0 - 15 degrees), `roughness`,
`strata` (beds of rock between the foot and the top, 4 - 16, default 9),
`seed` and `segments` (columns, 6 - 20); height, radius and lean in the
default mask; slots `rock` and `grass` (the ledge tops and a flat top);
connector base; a triangle mesh body.
Handles: proportional ones of `height` (+y; the bounds' top is up to 16 % over
it) and of `radius` (z, at the lobed base).

- One grid of columns and rows from a flaring foot to the top, two triangles
  a cell with the diagonal by an integer draw. The rows are the foot, the
  beds of uneven thickness (alternately harder and softer, so they stand out
  or are worn back), a shelf row after two or three of them, and the hoodoo's
  cap rock. A ledge is a window of the perimeter whose face is set back above
  its shelf: a start angle and a span of 1/6 - 5/12 of a turn, drawn from
  their own stream "rock spire ledges". A column stands at each ledge's two
  ends and one at the back (-Z), exactly at their angles; places nearer than
  1/24 of a turn share one, a ledge's end moving onto the earlier place. The
  arc between two such columns is divided evenly into its share of
  `segments` cells, one at least, so the column count grows with `segments`
  and every shelf covers the same angles at every column count. The columns
  inside a ledge are set back, its end columns half as deep.
- Every column has its own plan radius (a lobed plan, about one column in
  three a groove), a shoulder above which it is set back, and a vertical
  shift (a dip plus faults between column blocks) that every row takes as a
  share of the gap to its nearer neighbour row, so beds never cross and no
  seam runs around the rock at one height. The shaft leans by `lean` and its
  upper half bends aside. `Kit_nature_rocks.rock_spire_rows_rise_up_every_column`
  holds the rows' order at the corners of the ranges.
- Forms: `pinnacle` (three ledges, a point off the top ring's center),
  `stack` (a wave-cut notch on one side of the foot, a turf top), `hoodoo` (a
  neck under a wider cap rock), `mesa` (a talus foot, a flat turf top at the
  height).
- One to five fallen blocks, by the form and an integer draw, lie half sunk in
  the foot.
- Replace carries `roughness` to and from `nature.rock`; the forms take
  their default (the rock's form names differ).
- Texture coordinates: the grid maps around at the widest row's
  circumference from its seam on the back column; each ledge-end and back
  column at its angle, the columns between two of them sharing the turn
  between by their widest cells. Along, each band at its longest, a column
  whose plan, flute, lean, shoulder and noise reach out and whose rows shift
  apart, through the ledges or past them, from the dimensions; the fans'
  points past the end rows. A fallen block maps by its widest columns and
  longest band. The grass shelves and a flat top continue the rock's map.
  Under smooth shading a few corners of the rough faces have no stable
  tangent (two at seed 3, up to nine at roughness 0.9).

444 triangles at the defaults (budget 480), at most 1026 (a hoodoo with 16
strata and 20 segments).

### Basalt columns

`nature.basalt_columns` (`kit_shapes_nature_rocks.cpp`) is a cluster of
hexagonal columns in a round footprint at its origin. Parameters `radius`
(1.5 modules), `column_width` (across the flats, 0.5 modules), `height` (the
highest top, 1 wall height), `height_spread` (the share of the height the
lowest tops stand below it, 0 - 0.9), `step` (the height quantum, 0.3 m;
fixed: walkability depends on it) and `seed`; radius and height spread in
the default mask; slot `rock`; connector base; a triangle mesh body; tags
`walkable` and `rock`.
Handles: a proportional one of `height` (+y, the highest column's top; `step`
quantizes the tops, so the side can follow in steps) and a nominal line of
`radius` (+x, low: the outer columns stand 6 - 20 % inside it).

- The columns stand on a hexagonal lattice inside the footprint (the center
  cell always), each 2 - 5 cm in from its cell (joints, so neighbours share
  no vertex); a lattice of more than 72 columns widens its spacing, which
  keeps the shape within the ceiling.
- Each top lies a whole number of steps below the height: a smooth field
  rising toward a seeded side and toward the middle, with a wave and a little
  noise (stream "basalt columns"), then lowered until neighbouring tops
  differ by at most one step: terraces.
- Walkability (R2.10): with the step at most the agent's climb the tops are
  stairs among themselves; the outer columns stand from the ground at their
  full height.

At the defaults (seed 1 derives a radius of 1.75 m) it has 740 triangles
(budget 760), about 1.1 ms; the most is 1220.

### Palm clump and palm shrub

`nature.palm_clump` (`kit_shapes_nature_plants.cpp`) is several slender
stems from one root ball at its origin. Parameters `species` (`areca`:
ringed canes and arching feather fronds; `rhapis`: thin canes with fan
leaves; `nipa`: long erect fronds from short stems at the ground), `stems`
(1 - 9), `height` (the tallest stem's crown, 1.2 wall heights), `spread`
(how far the outer stems lean out), `fronds` (per stem, 2 - 10) and `seed`;
stems and height in the default mask; slots `bark` and `leaf`; normals as
the palm's; a triangle mesh body.
Handles: a proportional one of `height` (+y, the tallest crown's top, about 24
% over it).

- Each stem is the palm's trunk and crown (`add_palm_tree()`, shared with
  `nature.palm`) with a lighter crown: five trunk sides, three stations per
  frond, five sectors per fan leaf, no skirt. The first stem stands in the
  middle at the full height, the others around it (stream "palm clump
  stems") at 0.55 - 0.95 of it, leaning out by the spread. The clump has at
  most 40 fronds in all, which keeps it within the ceiling: nine stems carry
  four or five each.
- No frond's or fan's control point lies lower than its own reach below its
  spine above the ground, so a low clump's fronds rest above it.

`nature.palm_shrub` is a trunkless crown at the ground at its origin.
Parameters `species`, `size` (1.2 m), `fronds` (3 - 16) and `seed`; size and
fronds in the default mask; slots `bark` (the stem and dead leaves),
`leaf` and `young_leaf` (the youngest leaves); normals as the leaf plant's;
a convex hull body. It shares
its parts with the leaf plant ("Plant parts"). By species:
Handles: proportional ones of `size` (x and +y): the bounds are 1.3 - 1.45
times it across and 0.75 times it high.

- `palmetto`: pleated fans of eight pointed fingers on long stalks, the young
  ones standing and the old ones low and drooping, a spear leaf in the middle
  (slot `young_leaf`) and one or two dead fans on the ground (slot `bark`).
- `cycad`: a scaly barrel carrying a rosette of arching feather fronds of
  eleven leaflet pairs standing in a V (eight above twelve fronds) about a
  flush of two or three new fronds (slot `young_leaf`).
- `seedling`: pleated undivided wedge leaves of four fingers on a thin stem
  about a spear.

- Replace carries `height` and `fronds` (clamped) between the palm and the
  clump; the species take their default.

At the defaults the clump (seed 1: eight areca stems of 3.9 m) has 1672
triangles (budget 1940), about 4 - 6.5 ms, the most 1708; the shrub 1246,
at most 1778 (a cycad with every parameter at its maximum).

### Dune and ground patch

`nature.dune` (`kit_shapes_nature_terrain.cpp`) is an elongated sand mound
along X. Parameters `length` (10 m), `width` (5.5 m) and `height` (0.9 m; all
in meters, because the lee's slope bounds the height by the width at every
level length), `asymmetry` (how far the crest lies toward the lee, +Z, a
share of the half width, 0 - 0.8), `seed` and `segments` (points around,
8 - 48; an odd count uses one less); length, width and height in the default
mask; refused combination (`check_combination`): a length under 1.04 times
the width (the derive ranges keep to it; a Replace whose carried values give
one is refused); slot `sand`;
smooth shading with hard edges above 30 degrees (the brink stays sharp); a
convex hull body; tag `walkable`.
Handles: nominal lines of `length` (x, centered) and `width` (z, centered), at
the foot, and `height` (+y, up the middle to the crest): the ends taper in by
up to 7 % and the crest lies toward +z by `asymmetry`, so no face.

- Nine rings from the rim to a narrow flat crest, each a stadium: straight
  sides of the length less the width between half
  circles whose radius shrinks by the half width over the rings, the center
  drifting toward the lee by the asymmetry and along X by a seeded share (at
  most 0.1 of the half width), the radius scaled by a seeded outline of up to
  6 percent that fades out at the rim and the crest. The profile eases in at
  the foot and over the crest, straight between (its steepest rate 1.25).
- The base and the crest are strips of quads pairing each point with its
  mirror across x = 0 (a `paired` end of `add_loft()`):
  a fan from one point over a long narrow ring makes slivers.
- Texture coordinates: the rings map around at the stadium's perimeter, and
  each band as long as its longest cell, the windward side's; the base and the
  crest map planar.
- Walkability (R2.10): the next ring lies inside each ring by at least the
  half width times (0.94 less the drift), so the steepest slope is
  `atan(1.25 height / (0.95 x that distance))`; `editor_level_tests` checks
  that no facet of a dune the check passes is steeper than the agent's slope.

`nature.ground_patch` is a thin irregular patch lying on other ground.
Parameters `size` (3 modules), `thickness` (the edge's height, 0.01 - 0.4 m:
at most the agent's climb; fixed), `irregularity` (0 - 0.6), `dome` (0 - 0.1
of the size), `seed` and `segments` (24); size and irregularity in the
default mask; slot `earth` (Kit Sand and Kit Grass among its alternatives);
smooth shading; a convex hull body; tag `walkable`.
Handles: a nominal line of `size` (x, centered, a little behind the middle:
the irregular outline lies within a tenth of it). `thickness` has none: the
edge stands at an irregular height and the dome lifts the bounds' top past it.

- Three rings: the outline at y = 0, a bevelled edge at the thickness (0.97
  of it) and the dome's ring (0.55 of it), then the dome's top. The outline
  is 1 plus harmonics 2, 3 and 4 of seeded amplitudes falling with their
  order, scaled to the irregularity.
- Walkability: the edge is at most the climb; the slope is measured on the
  patch's own top triangles (the outline varies between neighbouring
  points, so no closed form bounds it).
- Texture coordinates: the rings map around at the circumference of the size
  and the dome's top as a fan to its point; the base maps planar.

At the defaults the dune has 284 triangles (budget 290), about 0.3 ms, the
most 860 (48 segments); the patch 144 (budget 150), about 0.2 ms, the most
288.

### Succulent

`nature.succulent` is a rosette of thick pointed leaves in a spiral at its
origin: the old leaves low and wide, the young ones upright about a bud of
unopened leaves. Parameters `form` (`agave`, `aloe`, `yucca`), `size` (twice
the longest leaf: a rosette's width, a yucca's height; 1 m, 0.2 - 4),
`leaves` (16, 6 - 32), `spread` (the angle of the outermost leaves from the
upright, 65 degrees, 10 - 85) and `seed`; size and leaves in the default
mask; slots `foliage`, `bark` (the leaves' dry points, a yucca's trunk and
dead leaves) and `shoot` (the youngest fifth of the leaves and the bud);
`shading` ("Shading"); a convex hull body.
Handles: proportional ones of `size` (x and +y), a rosette's width and a
yucca's height.

- A leaf is one closed part: rings of its section along an arc that turns
  from its elevation at the stem to the one at its tip, closed to a point.
  The leaves follow the golden angle around the axis from the oldest,
  outermost one to the youngest; their lengths, turns and elevations vary by
  seed. An arc that would end below the ground descends by the share that
  keeps it above it, so no leaf passes through the ground at any spread.
- `agave`: broad channelled leaves (0.28 of their length wide, the edges
  raised over the midrib) that bend back a little, each ending in a dark
  spine (slot `bark`), on a low core.
- `aloe`: thick tapering leaves curving up and in, their last tenth dry
  (slot `bark`).
- `yucca`: a trunk of half the size, leaning by seed, carrying a head of two
  thin straight swords for each of the `leaves`, from below the level to the
  upright; the oldest quarter hang dead down the trunk (slot `bark`).
- Topology follows from the form and the leaf count alone; no seed changes
  it.

At the default values (16 leaves) an agave has 702 triangles: 40 for each
leaf and 62; with the default mask's leaves and size of seed 1 the shape has
582 (budget 600). The most is 1626 (a yucca of 32 leaves: 24 for each of its
64 swords).

### Grass tuft

`nature.grass_tuft` is a tuft of blades on a tussock at its origin.
Parameters `form` (`grass`, `reed`, `pampas`), `height` (of the tallest
stalk, 0.6 m, 0.1 - 3), `blades` (16, 4 - 40), `spread` (how far the blades
lean and arch out, 0.5, 0 - 1) and `seed`; height and blades in the default
mask; slots `blade` (the blades and the tussock) and `plume` (ears, panicles and plumes; Kit Straw);
`shading` ("Shading"); no body (`Kit_collision::none`): a walker passes through it and it
is no navigation input.
Handles: a proportional one of `height` (+y, the tallest stalk's tip).

- A blade is one closed part of three-point rings (its two edges and its
  keel) along an arc, closed on the ground under its foot and to a point at
  its tip; the blades stand in a spiral by the golden angle, the inner ones
  upright, the outer ones leaning and arching over. An arc that would end
  below the ground descends by the share that keeps it above it.
- `grass`: arching blades and one stalk for every ten blades and one, each
  ending in an ear.
- `reed`: a cane for every three blades (at least two) in a loose stand,
  each ending in a panicle that droops to one side; the blades are the
  leaves standing off the canes, shared out over them level by level.
- `pampas`: a fountain of long blades that arch to the ground under two
  tall plumes and one for every six blades, their stalks bowing over.
- Topology follows from the form and the blade count alone.

With the default mask's blades and height of seed 1 it has 614 triangles
(budget 640); the most is 1952 (a reed of 40 blades).

### Boulder cluster

`nature.boulder_cluster` is a heap of boulders in a round footprint.
Parameters `radius` (of the footprint, 2 modules, 0.3 - 16), `count` (5,
2 - 10), `size_spread` (how much smaller the smallest boulder is than the
largest, 0.5, 0 - 1), `form` (`angular`, `worn`, `mixed`; default mixed),
`roughness` (0.6, 0 - 1) and `seed`; radius and count in the default mask;
slot `rock`; `shading` ("Shading", default smooth: the base outline and a
flat top's outline hard edges ("Hard edges"), so the sides and chamfers
shade round); a triangle mesh body.
Handles: proportional ones of `radius` (x, low): the boulders lie well inside
the footprint's.

- The largest boulder stands over the origin; the others follow the golden
  angle around it, each smaller than the last, leaning on its flank out to
  the footprint's edge; every third one, a smaller one, lies tilted on the
  largest one's shoulder. The parts are closed and overlap.
- A boulder is a stack of rings of one convex outline (5 - 7 sides by an
  integer draw) whose edges keep their directions from ring to ring, so
  every side face is a planar trapezoid, with a chamfer down each corner
  that is planar too. One affine map dips its strata and leans it; the base
  ring is where the lowest band's planes meet the ground. Some sides are one
  fracture plane from foot to top (an integer draw per side).
- `angular`: 5 - 6 sides, narrow chamfers, a ledge above the foot, every
  other side a fracture plane, a tilted flat top face. `worn`: 5 - 7 sides,
  wide chamfers, an undercut foot, a rounded profile to a low apex. `mixed`:
  each boulder one or the other by an integer draw.
- Topology follows from the count, the form and the seed's integer draws
  (side counts, fracture sides, forms) alone.
- Texture coordinates: a boulder maps around from its seam at the back,
  each column between two ring points as wide as its widest cell over the
  rings and each band as long as its longest cell, so the chamfers, the
  fracture planes and the narrower upper rings are denser and nothing is
  stretched; a worn top's fan runs on to its apex, the base and a flat
  top map planar.

With the default mask's radius and count of seed 1 it has 332 triangles
(budget 340); a boulder has at most 138 (a worn one of seven sides), so the
most is 1380.

### Stepping stone

`nature.stepping_stone` is a flat-topped stone to step on. Parameters
`diameter` (its width before the outline's variation, 0.9 m, 0.3 - 4),
`thickness` (the height of its level top, 0.25 m, 0.05 - 0.5), `sides` (of
the outline, 7, 5 - 9) and `seed`; the diameter in the default mask; slot
`rock`; `shading` as the boulder cluster's (a boulder's base and level top
hard edges); connectors base and top (the top face's height); a convex
hull body; tag `walkable`.
Handles: a face of `thickness` (+y, the level top) and a nominal line of
`diameter` (x, centered, mid height; the outline varies from it by a few
percent).

- The boulder's construction with a level top: a convex outline of the
  sides with a chamfer down each corner, undercut at the ground, upright to
  0.8 of the thickness and bevelled to a top face of 0.9 of the footprint;
  about one side in four is a fracture plane from foot to top. The top is
  one polygon at exactly the thickness.
- A thickness within the agent's climb (0.4 m) is a step up; the derive
  range keeps to it. A stone is narrower than the agent's standing room by
  intent, so it states no walkability check.
- Topology follows from the sides alone: 6 facets a side and 2.
- Texture coordinates: the boulder's (widest columns, longest bands); the
  base and the level top map planar.

At the defaults it has 108 triangles (budget 120); the most is 140 (9
sides).

### Bamboo

`nature.bamboo` is a clump of jointed canes. Parameters `height` (of the
tallest cane, 1.5 wall heights, 1 - 16 m; in the default mask), `culms` (3 -
16, default 6; in the default mask), `radius` (of the canes' feet, 0.5
modules, 0.1 - 4 m), `lean` (outward lean of the outermost canes, 5 degrees,
0 - 20; in the default mask), `cane_width` (of the thickest cane at its foot,
0.1 m, 0.03 - 0.3) and `seed`; slots `cane`, `bark` (the nodes) and
`leaf`; no connectors; a triangle mesh body; seeded.
Handles: a nominal line of `height` (+y, a quarter in from -x, by the tallest
cane; the lean puts the top up to a tenth off). `radius` has none: the feet
stand well inside it, and the leaning canes set the bounds' sides, which
follow it by 0.37 at most.

- The tallest cane stands at the origin; the others stand around it on a
  golden-angle spiral out to the radius, 0.55 - 0.95 of the height, leaning
  outward and arching further toward their tips.
- A cane is a stack of level rings (so every side is a plane): the foot, a
  ring under and over each node, and the tip, tapering toward the tip. The band over a node is slot `bark`, wider below than above, which
  draws the joint.
- A spray is a twig (a level triangle under a point, slot `cane`) with leaves
  along it to the left and the right and one from its tip; a leaf is five
  points: a flat top over a keel, pointed at both ends, drooping. One spray
  stands on the cane's tip, the others leave the nodes below it, two to a node
  on opposite sides.
- Texture coordinates: a cane maps around from the back at its widest ring's
  circumference, along from its tip; a twig around its foot; a leaf fitted by
  `map_fitted()` (u across, v 0 at the tip to 1 at the twig, the top the
  upper face).
- The more canes, the fewer sides, nodes and leaves each takes, so every count
  stays within the ceiling: up to 4 canes 6 sides, 8 internodes and 7 sprays
  of 4 leaves (384 triangles a cane); up to 8 canes 5, 6 and 5 sprays of 3
  (226); up to 12 canes 4, 5 and 3 sprays of 3 (142); more 3, 5 and 3 sprays
  of 3 (122).

Derive ranges: `height` 1 - 4 wall heights (0.25), `culms` 3 - 16, `radius`
0.3 - 1 modules (0.1), `lean` 0 - 10 degrees (1), `cane_width` 0.07 - 0.14 m
(0.01).

At the defaults (seed 1 derives 3 canes) it has 1152 triangles (budget 1200);
six canes have 1356; the most is 1952 (16 canes).

### Rock arch

`nature.rock_arch` is a natural arch across X over its origin, walked through
along Z. Parameters `span` (the clear width at the ground, 3 m, 1 - 12),
`rise` (the clear height at the center, 3 m, 1 - 10; both in meters, because
the agent fixes the least opening at every level length), `thickness` (of the
rock over the crown, 1.2 m, 0.4 - 4; in the default mask), `depth` (along Z
at the crown, 1.6 m, 0.5 - 6), `roughness` (0.6), `seed` and `segments`
(stations along the arch, 8 - 24, default 14); slot `rock`; connectors start,
end and base; a triangle mesh body; seeded; tag `opening`.
Handles: nominal lines of `span` (x, centered, at the ground: the opening's
feet), `rise` (+y, up the middle to the crown's underside) and `depth` (z,
centered, 0.85 up near the crown); the roughness and the random sides put the
rock up to a tenth off them. `thickness` has none.

- The opening's outline is `make_kit_arch_head_points()` ("Shared construction") with the seeded
  jitter, drawn outside the stated half ellipse by the jitter and the chords'
  sag, so no vertex stands inside the ellipse of the span and the rise.
- The rock is one band of sections of ten points from the right foot over the
  crown to the left foot. A section spans from the opening's outline to an
  outer outline that is a squarish quarter on each side (one leg heavy, 1.5 -
  2 thicknesses, the other 0.9 - 1.3; one shoulder square, the other worn);
  it is a squarish ring, deeper at the feet, whose point on the opening's
  outline stays and whose other points stand in or out by the roughness. The
  feet's sections lie on the ground.
- The start (-X) and end (+X) connectors lie on their own foot's outer edge,
  each at its side's seeded reach: the connectors and the generator draw the
  opening's outline and the two sides from the same seed.
- Four loose rocks (two rings of six under a point) lie before and behind the
  feet, drawn from a stream of their own, so they stand still when `segments`
  changes.
- Texture coordinates: the band maps along: u along the arch, v around
  each section from its point on the opening's outline (the underside, where
  the seam lies). Both lengths come from the dimensions, since the stations'
  draws follow `segments`: the arch of the stated half ellipse with the sides'
  middle draws and the noise at its most outward, its longest line along and
  its widest section around, a whole number of tiles from two tiles up. The bands share the length along by their
  longest cells and the columns the length around by their widest cells.
  The feet's fans lie on the ground and map planar; the loose rocks map
  around.
- Walkability (R2.10): the clear width of the stated ellipse at the agent's
  height plus the margin, and the rise, pass the opening check.

Derive ranges: `span` 2.5 - 5 m (0.25), `rise` 2.6 - 4 m (0.2), `thickness`
0.8 - 2 m (0.1), `depth` 1.2 - 2.6 m (0.2), `roughness` 0.3 - 0.9 (0.05).

At the defaults it has 396 triangles (budget 420): 20 a station, 20 for the
feet and 24 a loose rock; the most is 596 (24 stations).

### Log

`nature.log` is dead wood at its origin. Parameters `form` (`log`, `stump`,
`driftwood`; default `log`), `length` (2 m, 0.3 - 8; a stump is 0.4 of it
high), `width` (the trunk's, 0.4 m, 0.1 - 2), `bend` (0 - 1, default 0.3: how
far a lying trunk bows toward -Z at its ends, 0.15 of the length at 1, and how
far a stump leans), `stubs` (branch stubs, 0 - 4, default 2), `seed` and
`segments` (points around the trunk, 6 - 14, default 10); slots `bark`,
`sapwood` and `heartwood`; connectors base and top (over the origin: on a lying
trunk's upper side, at the height of a stump's cut); a convex hull body;
seeded; tags `decoration` and `wood`.
Handles: for `log` and `driftwood` a line of `length` (x, centered) and a
nominal one of `width` (+y, through the trunk); for `stump` proportional ones
of `width` (x, at the root flare). A stump's height, 0.4 of `length`, has
none: the slanted cut of a low wide stump stands over its middle, so the top
follows it by 0.39 only.

- `log`: a trunk along X of nine rings, a little thicker toward -X, each point
  a little in or out. It is pressed into the ground: its two lowest lines of
  points lie in the ground plane, so the base is flat under the whole trunk.
  Each end is a cut on a slant showing the bark's edge (slot `bark`), the
  sapwood and the heartwood about a pith off the center.
- `stump`: a trunk of five rings on the ground, every second line of points a
  root that reaches out at the foot by its own share, the trunk leaning by the
  bend. The top is a cut on a slant with the same three rings of colour.
- `driftwood`: a barkless trunk (slot `sapwood`) that is full about its middle
  and thins toward both ends, which rise off the ground, wander aside and end
  in broken points (slot `heartwood`); a patch of bark is left on its upper
  side.
- Stubs leave a lying trunk on its upper half, to the two sides in turn and
  leaning toward the nearer end; they leave a stump outward and upward. A stub
  has a collar where it leaves the trunk and a cut end (bark around sapwood);
  driftwood's stubs are longer and end in a point.
- The trunk is one closed part and every stub one more.
- Texture coordinates: a lying trunk maps around at its widest ring's
  circumference and along by its longest cells. A stump maps around at its
  root ring's circumference with the roots' mean reach, and along by its
  rings' profile at the farthest and the nearest reach, from the dimensions,
  since its roots follow the point count.

Derive ranges: `form` all values, `length` 0.5 - 4 m (step 0.25), `width`
0.2 - 0.8 m (0.05), `bend` 0 - 0.6 (0.05), `stubs` 0 - 4. `length`, `width` and
`bend` are in the default mask.

At the defaults it has 360 triangles (budget 380); the most is 564 (a log of
fourteen points with four stubs).

### Shell

`nature.shell` is sea life left on the sand at its origin. Parameters `form`
(`conch`, `scallop`, `starfish`; default `conch`), `size` (a conch's length, a
scallop's width, a starfish's width, 0.3 m, 0.05 - 2), `ribs` (5 - 12, default
8: a scallop's ribs, a starfish's arms, the knobs around a conch's whorl) and
`seed`; slots `shell` and `coral`; no connectors; no body (`Kit_collision::none`,
P5 of `doc/plans/level_kit_extra_shapes.md`): a walker passes through it and it is no navigation input; seeded; tags
`decoration` and `beach`.
Handles: proportional ones of `size` (x), a conch's length and a scallop's or a
starfish's width.

- `conch`: rings of 2 * `ribs` points about an axis along X from the spire's
  point at -X over three stepped whorls with knobs on their shoulders to the
  body whorl and the canal's point at +X. The whorls lean, the outer lip flares
  up and toward +Z, and the strips of the body whorl under the lip are the
  aperture (slot `coral`), drawn in a little. The body rests on its two lowest
  lines of points, which lie in the ground plane. 40 * `ribs` triangles.
- `scallop`: the upper valve over a flat underside: rays from the umbo at the
  back (-Z) to the rim, a furrow and a rib in turn, the rays' lengths those of
  a circle through the umbo, so the rim is round and scalloped; two flat ears
  along the hinge end at a notch beside the fan. Every third rib is a band of
  slot `coral`.
- `starfish`: `ribs` arms about a disc, flat below, with a ridge along each
  arm; every arm has its own length and turns aside toward its tip, which lifts
  a little. Three knobs stand on every ridge and one on the middle (slot
  `shell`; the body is slot `coral`).

Derive ranges: `form` all values, `size` 0.1 - 0.6 m (step 0.05), `ribs`
5 - 12. `size` is in the default mask.

At the defaults it has 320 triangles (budget 340); the most is 606 (a starfish
of twelve arms).

Texture coordinates:

- `conch`: a loft around the axis, u from the back at the widest ring's
  length, each point's share the sum of its runs over the rings, v along from
  the canal's end by its longest cells (`get_kit_longest_cell_t()`).
- `scallop`: the valve maps metric. The upper side and the underside are each
  a fan from the umbo: v the length along each ray from the umbo (the short
  ear and notch rays end at a smaller v); u across the rays, the column
  between two neighbouring rays as wide as its widest cell over all stations
  (the zigzag of the ribs included), so every column has its widest cell at
  the tile and the others denser toward the umbo; the umbo takes the middle u
  of each fan triangle's base, so it is the apex of one closed fan. The
  underside's u runs the other way, unmirrored from below. The rim wall maps
  u along the rim from the first ear and v down from the rim's upper edge. The
  rim, and each notch's ray, are hard edges.
- `starfish`: the arms' flanks are a loft around the outline, u by the
  widest ring's shares, v by the longest cells; the underside is flat and the
  upper side one patch seen from above. The knobs are pyramids.

### Blocky tree

`nature.blocky_tree` is a tree of boxes at its origin. Parameters `form`
(`cube`, `tiers`, `cluster`; default `cube`), `trunk_height` (the trunk under
the canopy, 0.6 wall heights, 0.3 - 8 m), `canopy_size` (the canopy's width,
2 modules, 0.5 - 8 m), `blocks` (canopy blocks, 1 - 4, default 3) and `seed`;
slots `bark`, `foliage` and `shoot`; no connectors; a triangle mesh body;
seeded; tags `decoration` and `tree`.
Handles: a line of `trunk_height` (+y, up the middle to the canopy's base) and
proportional ones of `canopy_size` (x, up the canopy: the drawn width differs
from it by a fifth with the seed).

- Every part is a box turned about the upright: 12 triangles. The trunk is
  square, on a wider root block with one smaller root against a side.
- A canopy block is four boxes: the block, a lighter block on its top toward
  one side (slot `shoot`), and two buds standing half out of two faces next to
  one another.
- `cube`: a cube on the trunk (the whole canopy size with one block, 0.6 of it
  otherwise) and smaller cubes around it a third of a turn apart, each higher
  than the one before; the first hangs under the main cube's foot.
- `tiers`: slabs on one another, each 0.21 of the canopy size smaller than the
  one below and turned against it: a blocky conifer.
- `cluster`: a cube on the trunk and one on a branch (a beam of slot `bark`
  from the trunk) for each further block, at its own height around the trunk.
- The parts are 3 + 4 * `blocks` boxes, and a branch for each block of a
  cluster but the first.

Derive ranges: `form` all values, `trunk_height` 0.4 - 0.8 wall heights (step
0.05), `canopy_size` 1.5 - 3 modules (0.25), `blocks` 1 - 4. `trunk_height`,
`canopy_size` and `blocks` are in the default mask.

At the defaults it has 132 triangles (budget 280, the most a seed derives); the
most is 264 (four cubes of a cluster).

## Prop kit

`kit_shapes_extra_01_08.cpp` and `kit_shapes_extra_09_16.cpp`. The cog wheel,
the angle bracket and the open crate are files without a C++ shape.

### Crate

`prop.crate` is a slatted wooden crate at its origin. Parameters `width`,
`height` and `depth` (each 0.75 modules, 0.3 - 4 m), `slats` (slats on a side
and planks in the lid, 2 - 5, default 3), `lid` (`closed`, `open`, `none`;
default `closed`) and `seed`; slot `wood`; connectors base and top; a box
body with the lid closed or left out, a convex hull body with it open; mirror
plane x; tags `prop`, `crate` and `stack`.
Handles: faces of `width` (x) and `depth` (z), half way up the box, and a line
of `height` (+y, up the +x +z corner post to the posts' top, which an open lid
stands over, so no face). Built from
`res/editor/kit_shapes/prop.crate.json`.

- Every part is a box: two skids along Z under a floor, four corner posts that
  stand out of the sides, and `slats` level slats on each of the four sides
  with a gap between two, their ends inside the posts. The crate has no inner
  lining: the gaps are open.
- `closed`: a lid of `slats` planks along X lies on the posts under two battens
  along Z, whose tops are the height. `open`: the same lid stands on its back
  edge (-Z), 70 degrees up from closed, over the height; the top connector is
  on the rim of the posts. `none`: the posts and slats reach the height.
- The bounds are the width by the depth; the parts are 7 + 4 * `slats` boxes,
  and `slats` + 2 for a lid.
- Crates stack base on top.

Derive ranges: `width`, `height` and `depth` 0.5 - 1.25 modules (step 0.25),
`slats` 2 - 5, `lid` all values. `width`, `height` and `depth` are in the
default mask.

At the defaults it has 288 triangles (budget 300); the most is 408 (five slats
under a lid).

### Barrel

`prop.barrel` is a wooden barrel at its origin. Parameters `height` (from head
to head, 0.9 m, 0.4 - 2), `radius` (of the staves at the middle, 0.3 m,
0.15 - 1), `bulge` (how much narrower the ends are than the middle, 0 - 0.2,
default 0.12), `hoops` (2 - 4, default 4), `pose` (`upright`, `lying`; default
`upright`), `seed` and `segments` (staves around the barrel, 8 - 24, default
12); slots `wood` and `metal`; connectors base and top; a convex hull body;
mirror plane z; tags `prop` and `barrel`.
Handles: `upright` a face of `height` (+y) and proportional ones of `radius`
(x), `lying` faces of `height` (x, the two ends) and proportional ones of
`radius` (z): the hoops stand out of the staves. Built from
`res/editor/kit_shapes/prop.barrel.json`.

- One closed part: rings of `segments` points from head to head, a flat side
  to a stave. The staves bulge along a parabola between two heads that lie a
  little inside the chime. A hoop (slot `metal`) is three bands standing out of
  the staves: two hoops lie toward the ends, three add one about the middle,
  four are two pairs.
- `upright`: it stands on its lower chime. `lying`: its axis is along X and it
  rests on a side of its widest ring, between two chocks (wedges of slot
  `wood`) at +Z and -Z; the top connector is on its upper side, the widest
  ring's highest point (a side at an even `segments`, a point at an odd one).
- 2 * `segments` * (12 + 3 * `hoops`) + 2 * (`segments` - 2) triangles, and 16
  for the chocks.

Derive ranges: `height` 0.7 - 1.2 m (step 0.05), `radius` 0.25 - 0.4 m (0.05),
`bulge` 0.06 - 0.18 (0.02), `hoops` 2 - 4, `pose` all values. `height` and
`radius` are in the default mask.

At the defaults it has 596 triangles (budget 620); the most is 1212 (a lying
barrel of 24 staves with four hoops).

### Pot

`prop.pot` is a vessel at its origin, hollow at its mouth. Parameters `form`
(`jar`, `amphora`, `urn`, `bowl`, `planter`; default `jar`), `height` (0.6 m,
0.15 - 3), `width` (the widest diameter, 0.5 m, 0.15 - 3), `neck` (the mouth's
width in widths, 0.3 - 0.9, default 0.6), `seed` and `segments` (8 - 20,
default 12); slot `stone`; connectors base and top; a convex hull body; mirror
plane z; tags `prop` and `pot`.
Handles: a face of `height` (+y, on the rim) and faces of `width` (x): the
bounds' x extent in every form. `neck` is a share. Built from
`res/editor/kit_shapes/prop.pot.json`.

- One closed part turned about the upright: rings from the foot over the rim
  down into the hollow, whose floor lies under the rim.
- `jar`: a belly under a short neck and a rim. `amphora`: a belly on a small
  foot under a long neck and a wide lip, with two handles of two beams each
  toward +X and -X. `urn`: a belly on a pedestal foot under a neck and a rim.
  `bowl`: wide and open, rounded. `planter`: a tapered tub under a rim band,
  filled to under the rim.
- `neck` sets the mouth of a jar, an amphora and an urn; a bowl and a planter
  are open at their full width.

Derive ranges: `form` all values, `height` 0.3 - 1.2 m (step 0.1), `width`
0.3 - 0.8 m (0.1), `neck` 0.3 - 0.9 (0.1). `height` and `width` are in the
default mask.

At the defaults it has 236 triangles (budget 250); the most is 524 (an amphora
of 20 points).

### Table

`prop.table` is wooden furniture at its origin, filling its width, depth and
height. Parameters `form` (`table`, `bench`, `stool`, `shelf`; default
`table`), `width` (1.4 m, 0.3 - 4), `depth` (0.8 m, 0.3 - 2), `height` (0.75 m,
0.3 - 3), `legs` (`posts`, `trestles`; default `posts`) and `seed`; slot
`wood`; connectors base and top; a triangle mesh body; mirror plane x; tags
`prop`, `furniture` and `table`.
Handles: faces of `width` (x), `depth` (z) and `height` (+y): every form fills
them. They are on the top board; for `bench` on the seat (`width`, `depth` +z)
and the back rest (`depth` -z, `height`). Built from
`res/editor/kit_shapes/prop.table.json`.

- Every part is a box; a splayed leg has a level foot and a level head.
- `table`: a top on legs. `bench`: a seat of two planks at 0.55 of the height,
  on legs, before a back of two uprights and two slats at -Z. `stool`: a seat
  on four splayed legs with four rungs, or (`trestles`) on two boards with a
  stretcher. `shelf`: four shelves between four posts, or (`trestles`) between
  two side boards before a back board.
- Legs of a table and a bench: `posts` are four posts under four aprons;
  `trestles` are two trestles of two splayed legs under a tie, joined by a
  stretcher.

Derive ranges: `form` all values, `width` 1 - 1.8 m (step 0.2), `depth`
0.6 - 0.9 m (0.1), `height` 0.7 - 0.8 m (0.05), `legs` all values. No parameter
is in the default mask.

At the defaults it has 108 triangles (budget 110); the most is 168 (a bench on
posts).

### Market stall

`prop.market_stall` is a market stall at its origin, its counter toward +Z.
Parameters `width` (2 modules, 1.2 - 8 m), `depth` (between the posts,
1 module, 0.6 - 4 m), `height` (0.8 wall heights, 1.8 - 6 m), `awning` (`flat`,
`sloped`, `peaked`; default `sloped`), `overhang` (0.3 m, 0 - 0.8) and `seed`;
slots `wood` and `cloth`; connectors base, start and end (at the base's sides,
facing -X and +X); a triangle mesh body; mirror plane x; tags `prop`, `market`
and `stall`.
Handles: faces of `width` (x, on the awning) and `height` (+y, the awning's
high edge or ridge) and a line of `depth` (z, centered, a quarter up the -x
posts; the awning and the counter reach past the posts, so no face). Built from
`res/editor/kit_shapes/prop.market_stall.json`.

- Four posts stand at the corners, a rail joining the front two and the back
  two under the cloth. The counter is a top at 0.9 m (at most 0.45 of the
  height) on a front and two sides of boards.
- The awning (slot `cloth`) is a slab the width wide that reaches `overhang`
  beyond the posts at the front and the back: `flat` level at the height;
  `sloped` falling from the height at the back by 0.2 of the height to the
  front; `peaked` two slopes falling by 0.18 of the height from a ridge along X
  at the height. A valance hangs flush from its front edge. The cloth and the
  valance are one solid: a prism along X whose section's end caps are convex
  quads sharing their edges (`add_extrusion()`, mapped along X).
- The sides are the width apart: stalls join side to side by end and start.
- The parts are 10 boxes and the awning.

Derive ranges: `width` 2 - 3 modules (step 0.5), `depth` 1 - 1.5 modules
(0.25), `height` 0.75 - 0.9 wall heights (0.05), `awning` all values,
`overhang` 0.2 - 0.5 m (0.1). `overhang` is in the default mask.

At the defaults it has 140 triangles (budget 150); the most is 148 (a peaked
awning).

### Cart

`prop.cart` is a two-wheel hand cart along Z, its axle over the origin.
Parameters `length` (from the bed's back to the handles' ends, 1.5 modules,
0.8 - 4 m), `width` (over the wheels, 1 module, 0.5 - 2.5 m), `wheel_radius`
(0.4 m, 0.2 - 0.8), `tilt` (0 - 15 degrees, default 8), `sides` (`open`,
`rails`, `boards`; default `rails`), `seed` and `segments` (points around a
wheel, 8 - 16, default 12); slots `wood` and `metal`; connector base; a
triangle mesh body; mirror plane x; tags `prop` and `cart`.
Handles: a face of `width` (x, on the hubs), a line of `wheel_radius` (+y, up
the +x wheel beside the hub: the wheel stands on the ground) and a
proportional one of `length` (+z, at the -x shaft's end: the axle is not at
the middle of the bounds). Built from
`res/editor/kit_shapes/prop.cart.json`.

- Two shafts run under a deck from 0.3 of the length behind the axle to 0.7 of
  it before, where they are the handles. The bed tilts about the axle toward
  the handles by `tilt`, at most what keeps the handles' ends over the ground,
  and stands on two legs under its front at every tilt; the legs rise from the
  ground into the deck's middle, so they meet the deck at every tilt.
- The wheels stand on the ground the width apart: a disc of wood between a hub
  and a tyre of slot `metal`, on an axle of slot `metal`.
- `rails`: two posts and a rail on each side. `boards`: a board on each side
  and across both ends. `open`: the deck alone.
- The parts are 8, 14 with rails and 12 with boards.

Derive ranges: `length` 1.5 - 2 modules (step 0.25), `width` 1 - 1.25 modules
(0.25), `wheel_radius` 0.3 - 0.5 m (0.05), `tilt` 0 - 15 degrees (1), `sides`
all values. `tilt` is in the default mask.

At the defaults it has 520 triangles (budget 540); the most is 648 (rails and
wheels of 16 points).

### Well

`prop.well` is a well at its origin. Parameters `radius` (of the wall's outer
face, 0.75 modules, 0.4 - 3 m), `wall_height` (0.9 m, 0.4 - 1.5), `roof`
(`none`, `crossbar`, `gable`; default `crossbar`), `seed` and `segments`
(points around the wall, 8 - 20, default 12); slots `stone` and `wood`;
connector base; a triangle mesh body; tags `prop` and `well`.
Handles: lines of `radius` (+x, a quarter up the wall's outer face; nominal, a
facet's flat lies under the radius) and `wall_height` (+y, up the +z side of
the wall to the coping; nominal). Built from
`res/editor/kit_shapes/prop.well.json`.

- The ring wall (slot `stone`) is one part: from its foot up to a coping that
  stands out of both faces, and down the shaft to a floor at 0.15 of the wall
  height. A wooden bucket stands on the coping toward +Z at every roof.
- `crossbar`: two posts beside the wall at +X and -X carry a beam, 1.4 radii
  (0.9 - 2.2 m) over the wall, over a windlass with a crank beyond the post at
  +X. `gable`: the same under a roof of two slopes sharing a ridge along X
  (one prism), half the radius and a post over the beam, on two king posts.
- The parts are 2, 8 with a crossbar and 11 with a gable.

Derive ranges: `radius` 0.6 - 1 modules (step 0.05), `wall_height` 0.7 - 1 m
(0.1), `roof` all values. No parameter is in the default mask.

At the defaults it has 392 triangles (budget 400); the most is 552 (a gable
over a wall of 20 points).

### Signpost

`prop.signpost` is a signpost at its origin. Parameters `height` (0.8 wall
heights, 1 - 6 m), `arms` (arrow boards, 1 - 4, default 2), `arm_length` (0.6 m,
0.3 - 1.5), `lean` (0 - 6 degrees, default 2) and `seed`; slot `wood`;
connector base; a triangle mesh body; seeded; tags `prop` and `sign`.
Handles: a nominal line of `height` (+y, up the origin; a leaning post's point
stands beside it). `arm_length` has none: the arms point in seeded headings.

- A square post under a point stands on a foot block and leans in a direction
  the seed draws; its point is the height at every lean.
- Each arm is an arrow board, a five-sided prism with its point ahead, against
  the post's side at a heading the seed draws, one under the other from under
  the post's point; it stands off the post's axis by the square post's reach
  across its heading, so it clears the post's corners.
- The parts are the foot block, the post and a board to an arm:
  26 + 16 * `arms` triangles.

Derive ranges: `height` 0.7 - 0.9 wall heights (step 0.05), `arms` 1 - 4,
`arm_length` 0.5 - 0.8 m (0.1), `lean` 0 - 6 degrees (1). `arms` and `lean` are
in the default mask.

At the default seed it has 74 triangles (three derived arms; budget 100); the
most is 90 (four arms). Built from
`res/editor/kit_shapes/prop.signpost.json`.

### Cog wheel

`prop.cog_wheel` is a cast cog wheel lying flat, its axis along Y: a piece of
old machinery to lay down, lean or hang. `machine.gear` is the gear that
meshes, by its module, and is made of a turned body with a tooth part for each
tooth; the cog wheel is one skin, made of one 2D region
(`doc/editor/geometry_nodes.md` "Regions", "Selections"), with round roots
between its teeth and windows between its spokes. It has no C++ shape.
Parameters `diameter` (over the tops of two opposite teeth, 0.8 m, 0.3 - 4),
`teeth` (16, 8 - 24), `thickness` (0.08 m, 0.03 - 0.5), `bore` (diameter, 0.1 m,
0.02 - 1), `spokes` (5, 3 - 6), `bevel` (width of the bevel of the upper rims,
0.01 m, 0.002 - 0.05) and `seed` (draws nothing); slot `metal`; connectors base
and axis (+y, at the thickness); a triangle mesh body, so the windows and the
bore stay open; tags `decoration`, `obstacle`, `prop` and `gear`; flat shaded
(every edge hard), as the faces map each in their own plane.
Handles: a line of `diameter` (+x, to the top of the tooth there; on -x an odd
count has a root) and a face of `thickness` (+y, over the spoke on +x).

- No value is refused. Every size without a handle is a share of the wheel:
  - A tooth is as high as half the pitch of the tops, and at most 0.22 of the
    radius, which counts where the teeth are few. Its top is 0.3 of the pitch
    angle wide, and its corners stand out of the `diameter` by 1 / cos of half
    that angle, 0.7 % at eight teeth: the middle of a top is at the radius.
  - The radius of the bore is at most a quarter of that of the root circle.
    The hub reaches 1.5 radii of the bore and 0.06 of the root circle's, and
    at least 0.22 of the root circle's; the corners of the inside of the rim
    are at 0.86 of it.
  - A spoke is 0.14 of the radius of the root circle wide, and at most 0.9 of
    a side of the hub.
  - The bevel is at most 0.3 of the thickness, 0.3 of a spoke and a quarter
    of the top of a tooth.
- The outline of the teeth is a `formula_profile` of three points to a tooth:
  the two corners of its top, and the V where its flank meets the next one.
  `region_fillet` rounds the V, over 0.45 of each flank: the root.
- The windows are the ring between two regular polygons, the inside of the rim
  and the hub, with three sides to a spoke and a corner on each spoke, less a
  star of spokes from another `formula_profile`. So a window has straight
  edges, which a fillet of its four corners needs; the corners where two
  sides meet turn by 40 degrees at most and stay.
- The region is the toothed outline less the windows and the bore, extruded
  along y. `select_tag` `top` takes, as edges, the rims of the upper end: of
  the teeth, of each window and of the bore. `bevel_edges` bevels them, one
  segment, without slide.
- The bevel moves corners of the convex faces of the upper end, so these go
  through `triangulate` apart from the other faces, and a `weld` makes one skin
  of both (`doc/editor/level_kit_graph_shapes.md` "The graph of a shape").
- A root has 4 edges at the default detail and 2 to 8 by it (`detail`, a count
  of the shape's own); a corner of a window has half of them and the bore four
  times as many. The chord errors of the fillets and of the circle follow the
  count, so the points of the outline follow from the integers and the detail.
- Texture coordinates: each face in its own plane, in meters (`kit_map`).

Derive ranges: `diameter` 0.6 - 1.2 m (step 0.1), `teeth` 10 - 20, `thickness`
0.06 - 0.12 m (0.02), `bore` 0.08 - 0.14 m (0.02), `spokes` 4 - 6, `bevel`
0.005 - 0.015 m (0.005). No parameter is in the default mask.

At the defaults it has 1386 triangles; the most at the default detail is 1850
(24 teeth, 6 spokes) and 2928 at the full detail. Built from
`res/editor/kit_shapes/prop.cog_wheel.json`, which
`scripts/kit_shape_author.py prop.cog_wheel` makes;
`scripts/kit_shape_graph_verify.py --only-selection` places it at every corner
of its ranges.

### Angle bracket

`prop.bracket` is a steel angle bracket standing on its foot, the leg at the
back (-Z): it holds a post, a beam or a machine to the floor, and turned over
it carries a shelf. It has no C++ shape: its section is a 2D region, extruded
along X. Parameters `width` (x, 0.2 m, 0.08 - 1), `height` (of the leg, 0.25 m,
0.1 - 1), `depth` (z, the foot with the leg at its back, 0.25 m, 0.1 - 1),
`thickness` (of the foot and the leg, 0.02 m, 0.008 - 0.08), `holes` (bolt
holes in the leg and slots in the foot, side by side, 2, 1 - 3), `bolt`
(diameter of a hole and width of a slot, 0.016 m, 0.004 - 0.05), `bevel` (width
of the bevel of the long outer edges, 0.004 m, 0.001 - 0.02) and `seed` (draws
nothing); slot `metal`; connectors base and back (-z, at the middle of the
leg); a triangle mesh body; mirror plane x; origin rule
`base_contains_origin`, as the slots make the foot's points uneven; tags
`decoration`, `obstacle`, `prop` and `bracket`; flat shaded (every edge hard).
Handles: faces of `width` (x) and `depth` (z), at the ground where the ends
and the foot reach them, and of `height` (+y, over the back of the leg).

- No value is refused. Every size without a handle is a share of those that
  have one:
  - The thickness is at most a quarter of the depth and of the height. The
    fillet between the foot and the leg has 0.8 of it as its radius, and the
    bevel is at most 0.3 of it.
  - A hole is at most 0.4 of the width divided by `holes`, and 0.3 of the
    flat of the foot and of the leg, which is what the thickness and the
    fillet leave of the depth and the height.
  - A slot is three holes long, its round ends included, and at most 0.6 of
    the flat of the foot.
- The section is the union of two rectangles, whose sources name their edges
  `foot` and `leg`; `region_simplify` drops the point that the union keeps
  where an edge of one ends in the middle of an edge of the other, and
  `region_fillet` rounds the one concave corner.
- The long outer edges are where two sides meet at a corner: `select_between`
  of the tag `side` with itself, `and` `select_sharp` at 60 degrees, which the
  edges of the fillet stay under. `bevel_edges` bevels the five of them, one
  segment. The ends have the tag `cap`, so their rims stay sharp.
- The holes are cut by `mesh_boolean`. The cutters are regions too, made by a
  group that runs for each hole: a `region_slot` extruded along y through the
  foot, at the middle of its flat, and a `region_circle` extruded along z
  through the leg, at the middle of its flat.
- A quarter turn of the fillet, of a hole and of the end of a slot has 4 edges
  at the default detail and 2 to 8 by it (`detail`, a count of the shape's
  own).
- Texture coordinates: each face in its own plane, in meters (`kit_map`).

Derive ranges: `width` 0.15 - 0.3 m (step 0.05), `height` and `depth`
0.2 - 0.35 m (0.05), `thickness` 0.015 - 0.03 m (0.005), `holes` 1 - 3, `bolt`
0.012 - 0.02 m (0.004), `bevel` 0.002 - 0.006 m (0.002). No parameter is in the
default mask.

At the defaults it has 344 triangles; the most at the default detail is 492
(three holes) and 892 at the full detail. Built from
`res/editor/kit_shapes/prop.bracket.json`, which
`scripts/kit_shape_author.py prop.bracket` makes;
`scripts/kit_shape_graph_verify.py --only-selection` places it at every corner
of its ranges.

### Open crate

`prop.crate_open` is an open box of boards between four corner posts, which
are its feet and stand over its rim: it holds goods, earth or tools, and the
posts carry the next one. `prop.crate` is the slatted crate with a lid. It has
no C++ shape: a box whose top a selection deletes, shelled, with inset sides
(`doc/editor/geometry_nodes.md` "Selections", "Modifiers"). Parameters `width`
(x, over the posts, 0.8 m, 0.3 - 3), `height` (to the tops of the posts, 0.5 m,
0.2 - 2), `depth` (z, over the posts, 0.6 m, 0.3 - 3), `wall` (thickness of
the boards of the sides and the floor, 0.03 m, 0.01 - 0.1), `frame` (width of
the flat frame around the sunk panel of a side, 0.06 m, 0.02 - 0.3) and `seed`
(draws nothing); slots `wood` and `trim` (the panels); connectors base and top
(+y, at the height); a triangle mesh body, so the inside stays open; mirror
planes x and z; tags `obstacle`, `decoration`, `prop`, `crate`, `container`
and `stack`; flat shaded (every edge hard).
Handles: faces of `width` (x) and `depth` (z), each on the outer edge of a post
of its own, as the sides stand back from the bounds, and a line of `height`
(+y, at the post of +x and +z).

- No value is refused. Every size without a handle is a share of those that
  have one:
  - A post is 0.1 of the least of width, depth and height wide, from 0.03 to
    0.09 m, and stands 0.25 of that out of the sides.
  - The floor is half a post over the ground, and the rim 0.2 of a post under
    the tops of the posts.
  - The frame beside a post is the `frame`, and at most what leaves 0.3 of the
    least size of the box to the panel. Over and under the panel it is wider
    by what a post covers of a side, 0.75 of a post.
  - A panel is sunk by 0.4 of the `wall`, and at most half the frame, behind a
    slope as wide.
- The box is a `region_rectangle` extruded along y, so its sides have the tag
  `side` and its upper end the tag `top`. `delete_faces` takes the top, and
  `shell` gives the open box the thickness of the boards, inward; its inner
  surface has the tag `inner`.
- The outer sides are `side` `without` `inner`. One `inset_faces` leaves the
  frame around each, whose faces have the tag `rim`; a second one sinks what
  is no rim, and `set_material` gives that panel the slot `trim`.
- The posts are one `mesh_box` at the corner of +x and +z and two `mirror`
  nodes, over the plane of x and over that of z.
- Texture coordinates: each face in its own plane, in meters (`kit_map`).

Derive ranges: `width` 0.6 - 1.2 m (step 0.1), `height` 0.4 - 0.8 m (0.1),
`depth` 0.5 - 0.9 m (0.1), `wall` 0.02 - 0.04 m (0.01), `frame` 0.04 - 0.08 m
(0.02). No parameter is in the default mask.

It has 140 triangles at every value. Built from
`res/editor/kit_shapes/prop.crate_open.json`, which
`scripts/kit_shape_author.py prop.crate_open` makes;
`scripts/kit_shape_graph_verify.py --only-modifier` places it at every corner
of its ranges.

## Ruin kit

`kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_17_24.cpp` and
`kit_shapes_extra_33_36.cpp`.

### Broken wall

`ruin.broken_wall` is `architecture.wall` in ruins. Parameters `length`,
`height` and `thickness` (the wall's, with its defaults and ranges), `intact`
(the share of the wall's face left standing, 0.3 - 0.8, default 0.55), `break`
(`stepped`, `jagged`, `slope`; default `stepped`), `course` (0.25 m, 0.05 - 1),
`steps` (columns the top falls in, 3 - 24, default 8) and `seed`; slot `wall`;
connectors start, end, base, front and back (the wall's, without top); a
triangle mesh body; seeded; seam sides -X and -Y; tags `wall`, `ruin` and
`tiles`.
Handles: faces of `length` (x, low, where the wall stands at both ends),
`height` (+y) and `thickness` (z), both at the intact -x end. `intact`,
`course` and `steps` have none.

- The start (-X) is the wall's whole end face at the full height, so it joins
  an intact wall or a door wall flush; turned half a turn it joins at its other
  end. From there the top stays whole, falls through a break and ends in a low
  stub of about 0.15 of the height at the end (+X). The break lies where the
  face left standing is `intact` of the whole (within about 0.1).
- The top falls in `steps` columns of seeded widths; each column's end stands
  over the next column's start, so the outline is one closed part of
  12 * `steps` triangles at every value.
- `stepped`: level tops on the courses, a seeded course up or down, each lower
  than the one before; where two columns share a course the second is a chip
  lower. `jagged`: each top rises to a tooth of up to a course over the next
  column's start. `slope`: the tops follow the line of the break with a notch
  between two.
- Replace carries the wall's values: an intact wall run becomes a broken one in
  place, and the seed gives each piece its own break.

Derive ranges: `length`, `height` and `thickness` as the wall's, `intact`
0.3 - 0.8 (step 0.05), `break` all values, `course` 0.2 - 0.3 m (0.05), `steps`
6 - 12. `intact` is in the default mask.

At the defaults it has 96 triangles (budget 100); the most is 288 (24 columns).
Built from `res/editor/kit_shapes/ruin.broken_wall.json`.

### Rubble

`ruin.rubble` is a heap of tumbled ashlar blocks about its origin. Parameters
`radius` (of the round footprint, 1 module, 0.3 - 8 m), `height` (the heap's
height in radii, 0.2 - 0.6, default 0.4), `blocks` (4 - 48, default 16),
`block_size` (a block's length, 0.4 m, 0.1 - 1.5; at most 0.7 of the radius)
and `seed`; slot `stone`; no connectors; a convex hull body; seeded; tags
`ruin` and `rubble`.
Handles: a nominal line of `radius` (+x, a quarter up: the blocks and the mound
reach about the radius). `height` is a share of the radius.

- A low mound of debris (a faceted dome of eight points around) fills 0.85 of
  the radius. Half of the blocks (at least four) lie flat on the ground around
  its foot, one to a sector, so the base surrounds the origin; the others lie
  on the mound, tilted 9 to 31 degrees about a seeded level axis and half sunk
  into it. A block is a box of seeded proportions, 0.8 - 1.3 of the block size
  long.
- Every point stays within the radius, and the highest point is the height:
  the heap is squeezed or stretched along Y to it.
- The parts are the mound and a box to a block: 46 + 12 * `blocks` triangles.

Derive ranges: `radius` 0.5 - 2 modules (step 0.25), `height` 0.2 - 0.6 (0.05),
`blocks` 8 - 24, `block_size` 0.25 - 0.5 m (0.05). `radius` and `height` are in
the default mask.

At the defaults it has 238 triangles (budget 240); the most is 622 (48 blocks).
Built from `res/editor/kit_shapes/ruin.rubble.json`.

### Broken pillar

`ruin.broken_pillar` is `architecture.pillar` in ruins. Parameters `profile`,
`width`, `height` and `segments` (the pillar's, with its defaults and ranges),
`standing` (the stump's height in heights, 0.2 - 0.7, default 0.4), `fallen`
(drums, 0 - 3, default 2) and `seed`; slot `trim`; connector base; a triangle
mesh body; seeded; tags `pillar` and `ruin`.
Handles: lines of `width` (x, centered, low through the stump at the origin).
`height` has none: the stump stands only `standing` of it, and over a wide
pillar's stump the drums set the bounds' top, which then does not follow it.

- The stump stands at the origin, `standing` of the height high at its axis,
  under a break that slants in a seeded direction (a rise of 0.15 - 0.45 for
  each meter across, less on a low stump).
- Each fallen drum lies on a side on the ground in its own sector about the
  stump, 1.3 - 2 widths away, 0.7 - 1.3 widths long, at a seeded heading, one
  end broken on a slant.
- A square pillar's parts are rings of four points, a round one's of
  `segments`: (1 + `fallen`) * (4 * points - 4) triangles.
- Replace carries the pillar's values.

Derive ranges: `profile`, `width` and `height` as the pillar's, `standing`
0.2 - 0.7 (step 0.05), `fallen` 0 - 3. `standing` and `fallen` are in the
default mask.

At the default seed it has 24 triangles (one derived drum; budget 60); the most
is 1008 (three drums of 64 points). Built from
`res/editor/kit_shapes/ruin.broken_pillar.json`.

### Broken arch

`ruin.broken_arch` is `architecture.arch` in ruins. Parameters `span`, `rise`,
`depth`, `thickness` and `segments` (the arch's, with its defaults and
ranges), `gap` (the share of the ring that is gone, 0.15 - 0.5, default 0.3),
`gap_center` (where the gap's middle lies along the ring from the foot at +X,
0.25 - 0.75, default 0.5) and `seed`; slot `trim`; connectors start, end (the
arch's, at the feet) and base; a triangle mesh body; tags `arch` and `ruin`.
Handles: a line of `span` (x, centered, at the feet's inner edges on the front
face), a face of `depth` (z, on the -x foot) and a proportional one of `rise`
(+y: the crown can lie in the gap, and the bounds' top is then the higher
stub's, where the face stands). `thickness` has none: no surface stands where
its grip would. Built from
`res/editor/kit_shapes/ruin.broken_arch.json`.

- Two arms stand on the arch's two feet, each from its foot up to a break cut
  across the ring; the ring between the breaks is gone. An arm is at least
  0.08 of the ring.
- Each arm has `segments` / 2 + 1 segments. An arm that reaches beyond the
  crown has its segments up to the crown and one beyond it, so no segment lies
  across the crown.
- The generator draws nothing from the seed; with `gap` and `gap_center`
  derived, the seed places the gap.
- Replace carries the arch's values.
- Texture coordinates: each arm's sweep takes s as the length of the ring's
  outer edge, its longest cells' path, from the arm's first station (the
  arch's angles, not its segments); its two end faces are flat.

Derive ranges: `span`, `rise`, `depth` and `thickness` as the arch's, `gap`
0.15 - 0.5 (step 0.05), `gap_center` 0.25 - 0.75 (0.05). `gap` and `gap_center`
are in the default mask.

At the defaults it has 120 triangles (budget 130); the most is 408 (48
segments).

### Cracked floor

`ruin.cracked_floor` is `basic.floor_slab` in ruins. Parameters `width`,
`depth` and `thickness` (the slab's, with its defaults and ranges),
`fragments` (3 - 24, default 9), `tilt` (the most a fragment tilts, 0 - 4
degrees, default 2), `missing` (the share of fragments that are missing,
0 - 0.2, default 0.1) and `seed`; slot `floor`; the slab's six connectors
(base, top, front, back, left, right); a box body with no fragment missing
or tilted and a thickness of at least 4 cm (twice the most a fragment sinks),
a triangle mesh body otherwise; seeded; tags `walkable`, `floor`, `ruin` and
`tiles`.
Handles: faces of `width` (x) and `depth` (z) and a nominal line of `thickness`
(+y, at the +x +z corner; no fragment need reach the slab's top, so no face).

- Seeded straight cuts split the slab into rows across Z (as many as the root
  of the count, rounded down; the first rows take the fragments left over) and
  each row into its fragments, so every fragment has four corners. A crack of
  up to 1.2 cm runs around each; the slab's four sides stay whole. A corner
  stands back toward the fragment's middle; in a long narrow fragment, where that
  is almost along a cut, it goes on along both cuts until it is 6e-6 of the
  slab's longest side off each, so the corners of two fragments never almost meet.
  That is at slabs of 8 m and longer, at least 8 times as long as wide.
- A fragment is a prism from the base to a tilted top: it tilts toward a
  seeded heading by a seeded share of `tilt` (a corner rises at most 0.1 m
  over the fragment's middle) and sinks by up to 2 cm besides, so its highest
  corner is at most the slab's top; on a thin slab it sinks and tilts less
  (at most 0.7 of the thickness in all).
- A missing fragment (each with the chance `missing`) lies level and deep:
  0.85 of the thickness under the slab's top, at most 0.3 m.
- Walkability (R2.10): the check refuses a floor whose greatest step between
  two fragments (a sunk and tilted one, or a missing one) is over the agent's
  climb.
- The parts are the fragments: 12 triangles each.
- Texture coordinates: a fragment's top, base and four walls map planar from
  the piece's frame, so the walls of neighbouring fragments and the level tops
  continue each other. A tilted top's texture turns with the fragment's seeded
  heading, taken from the draw, as the corners of a nearly level top do not tell
  it. A fragment's corners are hard edges, and so are its
  top's and base's outlines where they would shade smooth.
- Replace carries the slab's values.

Derive ranges: `width`, `depth` and `thickness` as the slab's, `fragments`
6 - 16, `tilt` 0 - 4 degrees (step 0.5), `missing` 0 - 0.2 (0.05). `tilt` and
`missing` are in the default mask.

At the defaults it has 108 triangles (budget 120); the most is 288 (24
fragments). Built from `res/editor/kit_shapes/ruin.cracked_floor.json`.

## Traversal kit

`kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_17_24.cpp` and
`kit_shapes_extra_33_36.cpp`.

### Ladder

`traversal.ladder` is a ladder standing on its origin. Parameters `height`
(1 wall height, 0.5 - 12 m), `width` (0.5 modules, 0.3 - 1.5 m), `rung_spacing`
(the most from a rung to the next, 0.3 m, 0.15 - 0.5; in meters and not
derivable), `lean` (0 - 20 degrees toward -Z, default 10) and `seed`; slot
`wood`; connectors bottom (at the origin, facing down) and top (on the rails'
tops, facing -Z); a triangle mesh body; mirror plane x; tags `traversal`,
`ladder` and `climb`.
Handles: faces of `width` (x) and `height` (+y, on a rail's end).
`rung_spacing` is a nominal rung gap and has none.

- Two rails stand on the ground with level feet and level tops; with a lean
  the tops stand `height` * tan(`lean`) toward -Z of the feet. The rungs are
  level boxes in equal steps from the ground to the top, each step at most the
  rung spacing: the step count is the height over the spacing, rounded up (at
  most 81), and the rungs are one less.
- The bounds are the width and the height; the parts are two rails and the
  rungs, 12 triangles each.
- The reachable area crosses a ladder only with a navigation link, which is
  not built: the walkable reads report its two ends as separate islands.

Derive ranges: `height` 0.75 - 1.25 wall heights (step 0.05), `width`
0.4 - 0.6 modules (0.05), `lean` 0 - 20 degrees (5). No parameter is in the
default mask.

At the defaults it has 132 triangles (budget 140); the most is 972 (12 m with
rungs 0.15 m apart).

### Trestle

`traversal.trestle` is a support under a deck at its origin. Parameters
`height` (the cap beam's top, 1 wall height, 0.5 - 16 m), `width` (the cap
beam's length along Z, 1 module, 0.5 - 8 m), `splay` (0 - 15 degrees, default
8), `braces` (0 - 3, default 2) and `seed`; slot `wood`; connectors base and
top; a triangle mesh body; mirror plane x; tags `traversal`, `trestle` and
`support`.
Handles: a face of `height` (+y, the cap beam's top) and a line of `width` (z,
centered, along the cap beam's top at its +x edge; the splayed legs widen the
bounds, so no face). Built from
`res/editor/kit_shapes/traversal.trestle.json`.

- Two legs stand across Z on a sill, each leaning outward toward its foot by
  the splay, under a cap beam the width long whose top is the height.
- `braces` boards cross the bays between the sill and the cap, each sloping
  the other way from the one below.
- Every part is a box: 4 + `braces` of them.

Derive ranges: `height` 0.5 - 1.25 wall heights (step 0.25), `width`
1 - 2 modules (0.5), `splay` 0 - 15 degrees (2.5), `braces` 0 - 3. No parameter
is in the default mask.

At the defaults it has 72 triangles (budget 80); the most is 84 (three braces).

### Scaffold

`traversal.scaffold` is one scaffold bay at its origin. Parameters `width`
(along X, 2 modules, 1 - 8 m), `depth` (along Z, 1 module, 1 - 4 m), `levels`
(decks, 1 - 6, default 2), `level_height` (from a deck to the next, 2.4 m,
2.2 - 6; in meters and not derivable), `braces` (`none`, `single`, `cross`;
default `cross`) and `seed`; slots `wood` and `metal`; connectors base, top
(on the top deck), left, right, front and back (at the base's sides); a
triangle mesh body; tags `walkable`, `traversal`, `scaffold` and `tiles`.
Handles: faces of `width` (x) and `depth` (z), on the first deck.
`level_height` is the spacing of the decks and has none; the height follows
from it and `levels`. Built from
`res/editor/kit_shapes/traversal.scaffold.json`.

- Four poles stand on base plates (slot `metal`) at the bay's corners and
  reach 1 m over the top deck, where a guard rail runs along the back and the
  two sides.
- Every level has a deck of three planks along X, its top at the level's
  height, on two ledgers along X and two transoms along Z.
- `single`: one brace (slot `metal`) crosses the back face (-Z) under every
  deck, the other way at every second level. `cross`: two cross it.
- The bay fills its width and depth: bays join side to side and back to front,
  and stack base on top.
- Walkability (R2.10): the check refuses decks whose clear depth between the
  poles is under the agent's width plus the opening margin, and a level whose
  headroom under the next deck's transoms (the level height less 0.12 m) is
  under the agent's height plus the opening margin.
- The parts are 11 boxes and 7 to a level, and a level's braces.

Derive ranges: `width` 2 - 3 modules (step 0.5), `depth` 1 - 1.5 modules
(0.25), `levels` 1 - 3, `braces` all values. No parameter is in the default
mask.

At the defaults it has 348 triangles (budget 400); the most is 780 (six
cross-braced levels).

### Rope bridge

`traversal.rope_bridge` is a rope bridge along X between its two ends.
Parameters `span` (6 modules, 2 - 16 m), `width` (between the hand ropes, 1 m,
1 - 3; in meters and not derivable), `sag` (how far the deck's middle hangs
under its ends, 0.03 - 0.1 of the span, default 0.06), `plank_gap` (0.03 m,
0.01 - 0.04; not derivable), `missing` (the share of planks that lie loose,
0 - 0.15, default 0.08), `rail_height` (the hand ropes over the deck at the
ends, 1 m, 0.6 - 1.5) and `seed`; slots `wood` and `cloth`; connectors start
and end (the ends of the walking surface, facing -X and +X); a triangle mesh
body; seeded; tags `walkable`, `traversal`, `bridge` and `rope`.
Handles: faces of `span` (x, on an end post) and a nominal line of `width` (z,
centered, at the -x end posts, which stand 0.11 m outside them, so no face).
`rail_height` has none: it is measured over the deck, which sags, not from the
base.

- The deck hangs in a parabola. Its planks lie across two ropes under them, a
  plank to every 0.2 m and gap of the span (4 to 64); each follows the deck's
  slope, a little off its place and a little low by the seed.
- Two hand ropes hang over the deck's edges, `rail_height` over it at the ends
  and 0.78 of that at mid span, on a hanger at every fourth plank, between two
  posts at each end.
- `missing`: each plank but the first two and the last two lies loose with
  that chance, never two in a row: it lies turned on the next plank and leaves
  a gap of a plank and two plank gaps. A loose plank is flat on a curved deck:
  it is raised by the deck's curvature at its corners' reach, so it rests on
  its ends and no corner lies under the walking surface.
- The origin is under mid span at the bridge's lowest point (the deck ropes
  beside the middle, or the posts' feet); a bridge is hung by its two
  connectors.
- Walkability (R2.10): the check refuses a bridge whose clear width between
  the hand ropes is under the agent's width plus the opening margin, whose
  ends rise steeper than the agent's slope (the ends rise by four sags to a
  span: 21.8 degrees at the most sag), or whose widest gap (a loose plank's,
  where `missing` is over 0) is wider than the agent's radius.
- The parts are the planks, four ropes, two hangers at every fourth plank and
  four posts.

Derive ranges: `span` 4 - 10 modules (step 1), `sag` 0.03 - 0.1 (0.01),
`missing` 0 - 0.15 (0.01), `rail_height` 0.9 - 1.2 m (0.1). `sag` and `missing`
are in the default mask.

At the defaults it has 1000 triangles (budget 1010); the most is 1696 (16 m of
the narrowest planks). Built from
`res/editor/kit_shapes/traversal.rope_bridge.json`.

## Harbour kit

`kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_09_16.cpp`,
`kit_shapes_extra_17_24.cpp`, `kit_shapes_extra_25_32.cpp` and
`kit_shapes_extra_33_36.cpp`.

### Pier

`harbour.pier` is a timber pier along X. Parameters `length` (2 modules,
1 - 16 m), `width` (2 m, 1.2 - 8; in meters and not derivable, since the agent
fixes the least width), `pile_depth` (the walking surface over the piles'
feet, 1 wall height, 0.5 - 16 m), `pile_spacing` (from a bent to the next,
2 m, 1 - 8), `braces` (`none`, `cross`; default `cross`), `plank_jitter`
(0 - 1, default 0.4), `seed` and `segments` (points around a pile, 6 - 12,
default 8); slot `wood`; connectors start and end (at the ends of the walking
surface, facing -X and +X) and left and right (at its sides, facing -Z and
+Z); a triangle mesh body; seeded; tags `walkable`, `pier`, `harbour`, `floor`
and `tiles`.
Handles: faces of `length` (x) and `width` (z), on the deck's edge, and a line
of `pile_depth` (+y, up the +z side to the walking surface; the planks' tops
lie up to 8 mm under it, so no face). `pile_spacing` is a nominal bent pitch
and has none.

- The base is the piles' feet: the piece is sunk into the water by what the
  piles stand in, and its walking surface is `pile_depth` over the base.
- The deck is planks across the pier, one to every 0.25 m of the length (at
  most 64) with a gap of 2 cm between two, on two stringers along X. With
  `plank_jitter` each plank's two ends stand back from the pier's sides by up
  to 0.1 m and its top lies up to 8 mm under the walking surface; at 0 the
  ends are even and the tops are one level.
- A bent stands at the middle of every `length` / `pile_spacing` part of the
  length (rounded, 1 to 8): two round piles, a little thinner at the foot,
  under a cap beam across the whole width. `cross` adds two braces across the
  bent, one on each face of the piles.
- The bounds are the length by the width: two piers joined end to start go on
  with their planks, stringers and bents at an even pitch, and two side by
  side meet at their cap beams.
- Walkability (R2.10): the check refuses a deck narrower than the agent's
  width plus the opening margin, and a gap between planks over a tenth of the
  agent's radius.

Derive ranges: `length` 2 - 6 modules (step 1), `pile_depth` 0.5 - 1.25 wall
heights (0.25), `pile_spacing` 1.5 - 3 m (0.5), `braces` all values,
`plank_jitter` 0.2 - 1 (0.1). `plank_jitter` is in the default mask.

At the defaults it has 212 triangles (budget 220); the most is 1784 (16 m on
eight braced bents of piles of twelve points). Built from
`res/editor/kit_shapes/harbour.pier.json`.

### Mooring

`harbour.mooring` is a mooring fixture at its origin. Parameters `form`
(`bollard`, `cleat`, `post`, `pile_cluster`; default `bollard`), `size` (0.5 m,
0.2 - 2), `lean` (0 - 8 degrees, default 3), `rope` (`none`, `coil`; default
`none`), `seed` and `segments` (points around the round parts, 6 - 16, default
10); slots `metal` and `wood`; connector base; a convex hull body; seeded; tags
`harbour` and `mooring`.
Handles: proportional ones of `size`: +y for `bollard`, `post` and
`pile_cluster`, whose height grows with it, x (at the pad) for `cleat`, whose
length it is.

- `bollard`: a cast bollard (slot `metal`) one size high on a square timber
  pad: a flange, a waist and a wide head.
- `cleat`: a horn cleat one size long along X on a timber pad: two legs under
  a six-sided bar that thins to a point at both ends; 0.42 sizes high.
- `post`: a round timber post 2.4 sizes high under an iron band and an iron
  cap.
- `pile_cluster`: three round piles 4 sizes high (two of them up to a tenth
  shorter) standing a third of a turn apart and leaning together, bound by an
  iron hoop that follows the three piles.
- The upright parts lean by `lean` in a direction the seed draws: every point
  moves level by the tangent of the lean for its height, so feet and tops stay
  level and a pad stays flat.
- `coil`: three turns of rope (slot `wood`), each a ring of a square section
  on its corner, a little tilted: around a bollard's waist, a cleat's legs, a
  post's middle, a pile cluster under its hoop.

Derive ranges: `form` all values, `size` 0.4 - 0.6 m (step 0.05), `lean`
1 - 8 degrees (1), `rope` all values. `lean` is in the default mask.

At the defaults it has 188 triangles (budget 200); the most is 680 (a bollard
of 16 points with a rope). Built from
`res/editor/kit_shapes/harbour.mooring.json`.

### Quay wall

`harbour.quay_wall` is a quay segment along X, walkable on top. Parameters
`length` (2 modules, 1 - 32 m), `height` (the walking surface, 1 wall height,
0.5 - 16 m), `thickness` (the top's size along Z, 1 module, 1 - 8 m), `batter`
(how far the water face leans from upright, 0 - 10 degrees, default 5),
`fenders` (0 - 4, default 2) and `seed`; slots `stone` and `wood`; connectors
start and end (at the ends of the walking surface, facing -X and +X), base and
top; a box body without fenders and batter, a triangle mesh body otherwise;
mirror plane x; tags `walkable`, `quay`, `harbour`, `wall` and `tiles`.
Handles: faces of `length` (x) and lines of `height` (+y, up the middle to the
walking surface; the kerb stands up to 12 cm over it, so no face) and
`thickness` (z, centered, just under the top, which is that wide; the batter's
foot widens the bounds, so no face). Built from
`res/editor/kit_shapes/harbour.quay_wall.json`.

- The land face (-Z) is upright at half the thickness. The water face (+Z)
  leans out: its foot stands `height` * tan(`batter`) beyond half the
  thickness, so the top is the thickness wide at every batter. The origin is
  under the middle of the top.
- The wall stands on a plinth at the water's foot under a coping, whose top is
  the walking surface. The wall and the coping are one prism along X: the land
  face rises upright to the walking surface, the coping overhangs the water
  face. A timber kerb (slot `wood`) runs along the water's edge
  on the coping, up to 0.12 m high, and `fenders` timbers lean on the water
  face from over the plinth to under the coping, evenly along the length.
- The ends are the length apart, so segments join end to start.
- Walkability (R2.10): the clear width is the thickness less the kerb (at most
  0.15 m); the check refuses a top narrower than the agent's width plus the
  opening margin. The least thickness, 1 m, leaves 0.88 m.
- The parts are the wall with its coping, the plinth, the kerb and one box to
  a fender.

Derive ranges: `length` 2 - 6 modules (step 1), `height` 0.5 - 1.25 wall
heights (0.25), `thickness` 1 - 2 modules (0.5), `batter` 0 - 10 degrees (2.5),
`fenders` 1 - 3. No parameter is in the default mask.

At the defaults it has 76 triangles (budget 80); the most is 100 (four fenders).

### Buoy

`harbour.buoy` is a buoy at its origin, standing on its foot. Parameters `form`
(`can`, `cone`, `sphere`, `spar`; default `can`), `size` (1 m, 0.4 - 3), `tilt`
(0 - 12 degrees, default 4), `bands` (bands of trim, 1 - 3, default 1), `seed`
and `segments` (points around the float, 8 - 16, default 10); slots `metal`,
`trim` and `glow`; connector base; a convex hull body; seeded; tags `harbour`,
`buoy` and `light`.
Handles: a proportional one of `size` (+y): every form's height grows with it,
leaning by `tilt`.

- The float is twelve rings of facets: `can` a drum one size high, `cone` a
  drum under a cone 1.25 sizes high, `sphere` a ball one size wide, `spar` a
  pole 2.6 sizes high with a float collar. It is 2 * `bands` + 1 stripes, metal
  and trim in turn.
- A mast with a cross piece stands on the float under a lamp (slot `glow`),
  0.43 sizes over the float.
- The whole leans by `tilt` in a direction the seed draws; its foot stays
  level.
- Light: one point frame `light` with the kit's starting values, 0.5 sizes
  over the float, over the lamp, leaning with the buoy.
- The base is the float's foot: water is no snap to surface target, so the
  buoy is sunk by hand (`doc/editor/level_tools.md` "Surface placement").

Derive ranges: `form` all values, `size` 0.8 - 1.2 m (step 0.1), `tilt`
1 - 12 degrees (1), `bands` 1 - 3. `tilt` is in the default mask.

At the defaults it has 312 triangles (budget 320); the most is 468 (16 points).
Built from
`res/editor/kit_shapes/harbour.buoy.json`.

### Cargo

`harbour.cargo` is a pallet with a stack of goods at its origin. Parameters
`load` (`crates`, `sacks`, `barrels`, `mixed`; default `crates`), `layers`
(1 - 3, default 2), `fill` (the share of the pallet the goods cover, 0.5 - 1,
default 0.8), `width` (the pallet's size along X and Z, 1 module, 0.6 - 3 m)
and `seed`; slots `wood` and `cloth`; connectors base and top (on the load); a
convex hull body; seeded; tags `harbour`, `cargo` and `stack`.
Handles: faces of `width` (x, on the pallet) and a line of `width` (z,
centered, low at the +x edge; the bounds' z extent lies a few millimeters
under it at some fills, so no face there).

- The pallet is three runners along X under five boards along Z, 0.14 widths
  high (0.08 - 0.16 m).
- Every layer is four goods about the middle, two by two; `fill` sets their
  size, and the seed moves (up to 0.02 widths) and turns (up to 0.1 rad) each
  a little. Each good's center stands off the middle by its footprint's reach
  at the most turn and move, so the four never meet and stay on the pallet. A crate is a box under a
  lid, 0.36 widths high; a sack (slot `cloth`) lies flat, longer than wide,
  0.15 widths high; a barrel is 0.4 widths high. `mixed` is a layer of crates
  under a layer of sacks under a layer of barrels.
- A folded tarp (slot `cloth`) lies on the load at a seeded turn, so every
  load has both slots.
- The parts are the pallet's eight boxes, the tarp, and four to a layer (eight
  to a layer of crates).

Derive ranges: `load` all values, `layers` 1 - 3, `fill` 0.5 - 1 (step 0.05),
`width` 1 - 1.25 modules (0.25). `layers` and `fill` are in the default mask.

At the default seed it has 300 triangles (budget 320); the most is 828 (three
layers of barrels). Built from
`res/editor/kit_shapes/harbour.cargo.json`.

### Crane

`harbour.crane` is a quay crane at its origin. Parameters `form` (`derrick`,
`tower`; default `derrick`), `height` (the mast or the tower's head, 1.5 wall
heights, 2 - 40 m), `jib_length` (4 m, 1 - 20), `jib_heading` (where the jib
points, from +X toward -Z, 0 - 360 degrees, default 0), `jib_angle` (how far
the jib rises from level, 10 - 60 degrees, default 30) and `seed`; slots
`metal` and `wood`; connector base; a triangle mesh body; tags `harbour` and
`crane`. Built from
`res/editor/kit_shapes/harbour.crane.json`.
Handles: a line of `height` (+y, up the mast at the origin). `jib_length` has
none: it is a slant length at that heading.

- `derrick`: a timber mast on two crossed sills under an iron cap, with a
  timber jib from before its foot, held by a line from the mast's head to the
  jib's end.
- `tower`: a lattice tower of four chords and four bays (a rail around each
  bay's top and a diagonal across each face, the other way in the next bay) up
  to 0.8 of the height, under a slewing deck with a head up to the height, a
  jib from the deck's edge, a counter jib of 0.35 of the jib's length with its
  weight, two pendants from the head, and a timber cab beside the jib's foot.
- A hook hangs on a line from the jib's end, half way to the ground. A tower
  refuses a jib whose end does not reach beyond the slewing deck's corners
  (a short jib at a steep angle on a tall tower), since its hook line would
  pass through the deck.
- The generator draws nothing from the seed; with `jib_heading` derived, the
  seed turns the jib.
- The parts are 8 (derrick) and 46 (tower), each a box.

Derive ranges: `form` all values, `height` 1.5 - 2.5 wall heights (step 0.25),
`jib_length` 3 - 6 m (0.5), `jib_heading` 0 - 345 degrees (15), `jib_angle`
10 - 60 degrees (5). `jib_heading` is in the default mask.

At the defaults it has 96 triangles (budget 110); the most is 552 (a tower).

### Lighthouse

`harbour.lighthouse` is a lighthouse at its origin. Parameters `height`
(4 wall heights, 6 - 60 m), `base_radius` (2 modules, 1 - 10 m), `taper` (the
radius under the gallery in base radii, 0.5 - 0.9, default 0.7), `bands` (bands
of trim, 1 - 6, default 3), `gallery` (`none`, `rail`; default `rail`), `seed`
and `segments` (points around the tower, 8 - 24, default 12); slots `wall`,
`trim` and `glow`; connectors base and top (at the roof's point); a triangle
mesh body; mirror plane z; tags `landmark`, `harbour`, `lighthouse` and
`light`.
Handles: a face of `height` (+y, the roof's point) and a nominal line of
`base_radius` (-x, a tenth up: the door stands out at +x). Built from
`res/editor/kit_shapes/harbour.lighthouse.json`.

- The tower tapers from the base radius to the radius under the gallery at
  0.76 of the height, in 2 * `bands` + 1 stripes: wall, and a band of trim
  between each two. A door (slot `trim`) stands out of its foot toward +X.
- The gallery is a deck 1.35 of the upper radius wide; `rail` adds a post at
  every point under a rail 0.7 - 1.2 m high.
- The lantern room (slot `glow`) is a drum 0.62 of the upper radius wide up to
  0.9 of the height, under a roof to a point at the height.
- Light: one spot frame `light` beside the lantern room toward +X, at the
  middle of its glass, shining level toward +X: 4000 cd, a range of 100 m,
  cone angles of 0.15 and 0.3 rad.
- The parts are 5, and a post to every point and the rail with a rail.

Derive ranges: `height` 3 - 5 wall heights (step 0.5), `base_radius`
1.5 - 2.5 modules (0.25), `taper` 0.5 - 0.9 (0.05), `bands` 1 - 6, `gallery`
all values. No parameter is in the default mask.

At the defaults it has 622 triangles (budget 660); the most is 1534 (a rail,
six bands and 24 points).

### Boat

`harbour.boat` is an open boat along X, its bow toward +X. Parameters `form`
(`rowboat`, `skiff`, `barge`; default `rowboat`), `length` (4 m, 2 - 12),
`beam` (the width amidships, 1.4 m, 0.8 - 4), `sheer` (how far the gunwale
rises toward the ends, 0 - 0.3, default 0.15), `thwarts` (0 - 4, default 2),
`heel` (how far the boat lies over toward +Z, 0 - 25 degrees, default 0),
`sleepers` (`none`, `pair`; default `pair`) and `seed`; slots `wood` and `trim`; connector base; a triangle mesh body; origin
rule `bounds_contain_origin`; tags `harbour` and `boat`.
Handles: faces of `length` (x, bow to stern) and proportional ones of `beam`
(z, before the middle: `heel` turns the hull about the keel).

- The hull is one part of two skins: eleven stations along the keel, nine
  points across each from gunwale over keel to gunwale, the outer skin and the
  inner skin a skin's thickness inside it, joined by a rim along both gunwales
  and across both ends. Its facets are triangles. The rim and the top strake
  of both sides are slot `trim`.
- `rowboat`: a round section, a transom at the stern and a stem at the bow,
  where the two sides share their points, the keel rising toward the bow.
  `skiff`: a flat bottom out to a chine under flared sides, closing to a stem
  the same way. `barge`: a flat bottom under nearly upright sides, the
  ends square and raked. The hull is 0.36 beams deep (a barge 0.3).
- `sheer` lifts the gunwale toward the ends by up to 0.25 of it times the
  length, the bow more than the stern.
- A board closes each end inside the hull, `thwarts` boards cross it at 0.62
  of its depth and reach into the inner skin at their lower face.
- `sleepers` `pair`: two sleepers lie level on the ground under the hull at
  stations 3 and 7, each up to the hull's lowest point over its station, so
  the hull rests on both. `none`: no sleepers, and the hull's lowest point is
  on the ground (a boat on water or on a beach). The default is left out of a
  piece's canonical text (`Kit_text_presence::unless_default`), so pieces
  saved before the parameter keep their sleepers.
- `heel` turns the hull, its boards and its thwarts about the keel line toward
  +Z; the hull's lowest point lies on the sleepers, or on the ground, at every
  heel, so the base is level: water is no snap to surface target, and the boat is sunk by hand
  (`doc/editor/level_tools.md` "Surface placement").
- The generator draws nothing from the seed; with `length` and `heel`
  derived, the seed sizes and heels the boat.
- Texture coordinates: the skins state their corners from the (station,
  strake) grid: t the arc length across the station from the gunwale at -Z, s
  the same at every strake of a station, growing by the longest step along a
  strake with its sideways part along the station taken off (no facet is
  stretched along s); the outer skin's s runs toward the stern, so both skins
  are unmirrored from their own side. The gunwale rim is one strip around the
  bow (s along one gunwale and back along the other, t across the rim); its two
  ends differ by a whole tile at the stem, so a tangent does not average across
  the turn. The edges along both skins at the rim are hard edges.

Derive ranges: `form` all values, `length` 3 - 8 m (step 0.5), `beam`
1.2 - 1.8 m (0.1), `sheer` 0 - 0.3 (0.05), `thwarts` 0 - 4, `heel` 0 - 25
degrees (5), `sleepers` both values. `length` and `heel` are in the default mask.

At the default seed it has 488 triangles (budget 520); the most is 512 (a
rowboat with four thwarts). Built from `res/editor/kit_shapes/harbour.boat.json`.

## Light kit

`kit_shapes_extra_01_08.cpp`, `kit_shapes_extra_17_24.cpp` and
`kit_shapes_extra_33_36.cpp`.

### Lamp post

`light.lamp_post` is a lamp post at its origin with a light to a head
(`doc/editor/level_tools.md` "Lights on pieces"). Parameters `height` (1.2 wall heights, 1.5 - 12 m),
`arms` (0 - 4, default 0), `arm_length` (from the post's axis to a head on an
arm, 0.6 m, 0.3 - 2), `head` (`lantern`, `globe`, `hood`; default `lantern`),
`seed` and `segments` (points around the post, 6 - 16, default 8); slots
`metal` and `glow`; connector base; a convex hull body; mirror plane z; tags
`light` and `lamp`.
Handles: a face of `height` (+y: the head's top, or the finial's point, is the
height, over the post). `arm_length` has none: `arms` is 0 by default and no
arm stands then. Built from
`res/editor/kit_shapes/light.lamp_post.json`.

- The post is one part: a plinth, a pedestal, a tapering shaft and a collar.
  Its sizes follow a unit of 0.028 of the height (0.045 - 0.16 m), the shaft's
  radius at its foot; the heads are sized in it, but a head on an arm too
  short for it is sized smaller, so it keeps clear of the post's collar
  (1.2 units): the head's unit is at most the arm's length less the collar,
  over the head's reach toward the post (a lantern 1.65 units, a globe 1.6, a
  hanging hood 2.5).
- `arms` 0: one head stands on the post, and its top is the height. 1 to 4: the
  post ends under a finial whose point is the height, and each arm is a beam
  from the post with a strut under it, the first toward +X, the others at
  equal angles around the post; a head stands on each arm's end.
- `lantern`: a four-sided lantern turned with its arm: a neck and a plate, a
  glowing core (slot `glow`) between four bars, eaves and a roof to a point.
- `globe`: a glowing globe in a cup.
- `hood`: on the post, a glowing bulb on a plate under a wide hat on four
  rods; on an arm, a shade hanging from the arm's end over a glowing disc.
- Lights: one frame to a head, named `light_1` to `light_4` by the head's
  number (`light_1` is the head on the post, or on the arm toward +X), with
  the starting values of a kit light (a warm white point light of 40 cd with a
  range of 8 m); under a hood it starts as a spot shining down with cone
  angles of 1.2 and 2 rad. The frame stands in the open by its head's glowing
  part: over a lantern's core under the eaves, over a bulb under the hat,
  0.3 units over a globe's top, and 0.3 units under a hanging hood's disc.

Derive ranges: `height` 1 - 1.4 wall heights (step 0.1), `arms` 0 - 4,
`arm_length` 0.5 - 0.9 m (0.1), `head` all values. No parameter is in the
default mask.

At the defaults it has 258 triangles (budget 270); the most is 1322 (four
globes on a post of 16 points).

### Lantern

`light.lantern` is a cage lantern at its origin. Parameters `mount`
(`standing`, `hanging`, `bracket`; default `standing`), `size` (the lantern's
width, 0.3 m, 0.15 - 1.5), `chain_length` (0.5 m, 0.1 - 4), `sides` (4 - 8,
default 6) and `seed`; slots `metal` and `glow`; connectors base, top and
back; a convex hull body; tags `light` and `lantern`.
Handles: a nominal line of `size` (x, centered, at the roof's foot, a `size`
over the base). `chain_length` has none: only a hanging lantern has a chain.
Built from `res/editor/kit_shapes/light.lantern.json`.

- The body is 1.7 sizes high: a plate, a glowing core (slot `glow`) inside a
  bar to each of the `sides` corners, eaves, a roof to a point and a loop.
- `standing`: it stands on its plate. `hanging`: a chain of five links, each
  turned a quarter against the one below, rises `chain_length` from the loop;
  the top connector is at the chain's top. `bracket`: a link leads up to an arm
  from a plate on the wall behind the lantern (-Z), 1.3 sizes from its axis,
  over a strut; the back connector is on that wall at the arm's height.
- The base is the plate's foot at every mount: a hanging lantern and one on a
  bracket attach by top and back.
- Light: one point frame `light` with the kit's starting values, on the axis
  0.93 sizes up: over the core, under the eaves, inside the cage.
- The parts are 5 + `sides`, five more with a chain, four more with a bracket.

Derive ranges: `mount` all values, `size` 0.25 - 0.4 m (step 0.05),
`chain_length` 0.3 - 1 m (0.1), `sides` 4 - 8. No parameter is in the default
mask.

At the defaults it has 190 triangles (budget 200); the most is 314 (a hanging
lantern of eight sides).

### Fire

`light.fire` is an open flame at its origin. Parameters `form` (`brazier`,
`torch`, `campfire`; default `brazier`), `size` (0.6 m, 0.3 - 2), `flame` (the
flame's height, 0.4 m, 0.1 - 1.5) and `seed`; slots `metal`, `glow` and
`stone`; connectors base and back; a convex hull body; seeded; tags `light`
and `fire`.
Handles: proportional ones of `size`: x at the bowl's rim for `brazier` and at
the poles' feet for `campfire`, +y for `torch`, whose length it is. `flame` has
none: it stands on another foot in each form.

- `brazier`: a bowl one size high and wide on three legs, on a round plinth of
  slot `stone`, with embers (slot `glow`) in the bowl.
- `torch`: a shaft standing on the origin and leaning toward +Z, through a ring
  on an arm from a stone on the wall behind it (0.12 sizes toward -Z), under a
  cup; the back connector is on that wall.
- `campfire`: embers in a ring of seven stones 1.5 sizes wide, under a tripod
  of three rods (slot `metal`) that cross on the axis over the flame, at 0.85
  of their height.
- The flame (slot `glow`) is rings of six points up to a point, `flame` high
  over its foot; the seed sets each point's reach and where the tip stands.
  The campfire's stones take their sizes and places from the seed too.
- Light: one point frame `light` 0.06 m over the flame's tip, with the color
  (1, 0.62, 0.3) and the kit's other starting values.
- The parts are 7 (brazier), 5 (torch) and 12 (campfire).

Derive ranges: `form` all values, `size` 0.5 - 0.8 m (step 0.1), `flame`
0.3 - 0.6 m (0.05). `flame` is in the default mask.

At the defaults it has 230 triangles (budget 240), which is also the most.
Built from `res/editor/kit_shapes/light.fire.json`.

### Garland

`light.garland` is a garland along X between its two ends. Parameters `span`
(4 modules, 1 - 24 m), `sag` (how far the wire's middle hangs under its ends,
0.05 - 0.15 of the span, default 0.1), `count` (3 - 24, default 8), `item`
(`bulb`, `flag`, `paper_lantern`; default `bulb`) and `seed`; slots `metal`,
`glow` and `cloth`; connectors start and end (the wire's ends, facing -X and
+X); a triangle mesh body; mirror plane x; tags `light` and `garland`.
Handles: faces of `span` (x, high at the ends). `sag` is a share of the span.

- The wire (slot `metal`) hangs in a parabola, a stretch between each two
  points; `count` items hang at even steps along it.
- `bulb`: a bulb (slot `glow`) in a socket. `flag`: a pennant (slot `cloth`),
  its upper edge along the wire and its point down; a lamp hangs on a cord at
  mid span under the flags, so a garland of flags has glow. `paper_lantern`: a
  lantern (slot `glow`) on a cord under a cap.
- Two ends of a ribbon (slot `cloth`) hang from each end of the wire, so every
  item has cloth.
- The origin is under mid span at the garland's lowest point (the lowest item,
  or the lamp under the flags); a garland is hung by its two connectors.
- Light: one point frame `light` with the kit's starting values at mid span,
  0.22 m toward +Z of the wire, beside what hangs there.
- The parts are the wire, four ribbon ends, and two to a bulb, one to a flag
  (and three of the lamp), three to a paper lantern.

Derive ranges: `span` 3 - 6 modules (step 0.5), `sag` 0.05 - 0.15 (0.01),
`count` 6 - 12, `item` all values. `sag` is in the default mask.

- A bulb and a paper lantern are at most 0.9 of the step to the next one wide,
  so crowded ones stand apart (bulbs at steps under 0.044 m, paper lanterns under
  0.089 m).

At the defaults it has 492 triangles (budget 500); the most is 1884 (24 paper
lanterns). Built from `res/editor/kit_shapes/light.garland.json`.

## Industrial kit

`kit_shapes_extra_09_16.cpp` and `kit_shapes_extra_25_32.cpp`.

### Pipe

`industrial.pipe` is a pipe piece lying on the ground from its start at -X.
Parameters `form` (`straight`, `elbow`, `tee`; default `straight`), `diameter`
(0.4 m, 0.1 - 0.5), `length` (2 modules, 1 - 16 m), `bend_angle` (how far an
elbow turns, 15 - 90 degrees, default 90), `flanges` (`none`, `ends`; default
`ends`), `seed` and `segments` (points around the pipe, 6 - 16, default 10);
slot `metal`; connectors start, end and branch; a triangle mesh body; tags
`industrial` and `pipe`. Built from `res/editor/kit_shapes/industrial.pipe.json`.
Handles: `length` as faces (x) for `straight` and `tee` on the end's ring
above the bore and a proportional one (-x, the leg's end ring) for `elbow`;
`diameter` as lines from the axis (z both ways for `straight`, +z for `elbow`
and `tee`, whose other side holds the leg or branch), on the pipe between the
flanges.

- A tube of rings of `segments` points, a side of each ring down, with open
  ends: a bore 0.8 of the radius wide reaches 0.9 radii into each end. It maps
  around from the seam underneath; along, a band of the bend at its outer
  side's length, the centres' chord times (bend + radius) / bend.
- `straight`: along X, the length long. `elbow`: two legs of half the length
  meet at the origin; the pipe turns toward -Z by the bend angle about an
  upright axis, in six bands, its bend 1.5 diameters in radius (less where the
  legs are short, never under 0.75 diameters). `tee`: a straight run with a
  branch from its middle toward -Z, half the length long, a second closed
  part.
- `ends`: a flange 1.35 radii in radius stands at every end, and the pipe rests
  on its flanges; a flanged tee has a collar around its branch's root. `none`:
  the pipe lies on its side.
- Connectors: start at the start's mouth facing -X; end at the end's mouth
  facing along the last leg, so pieces chain end to start; branch at a tee's
  branch mouth facing -Z, on a straight pipe's side facing -Z, and on the
  outside of an elbow's bend.

Derive ranges: `form` all values, `diameter` 0.3 - 0.5 m (step 0.1), `length`
2 - 4 modules (1), `bend_angle` 45 or 90 degrees, `flanges` all values. No
parameter is in the default mask.

At the defaults it has 196 triangles (budget 210); the most is 568 (a flanged
tee of 16 points).

### Tank

`industrial.tank` is a tank at its origin. Parameters `radius` (1 module,
0.3 - 8 m), `height` (1 wall height, 1 - 32 m), `pose` (`upright`, `lying`;
default `upright`), `ends` (`flat`, `dome`, `cone`; default `dome`), `bands`
(0 - 4, default 2), `seed` and `segments` (points around the drum, 8 - 24,
default 12); slots `metal` and `trim`; connectors base and top; a convex hull
body; mirror plane z; tags `industrial` and `tank`.
Handles: `upright` a face of `height` (+y) and proportional ones of `radius`
(x), `lying` faces of `height` (x, the two ends) and proportional ones of
`radius` (z). Built from
`res/editor/kit_shapes/industrial.tank.json`.

- One closed drum with `bands` bands (slot `trim`) standing out of it, evenly
  along it. Its ends are flat, domed (0.35 radii deep) or pointed (0.55 radii
  deep), at most a third of the tank each.
- `upright`: it stands on four legs (slot `trim`) and is the height high with
  them. `lying`: it lies along X, the height long, on two saddles (slot
  `trim`), a side of its rings down; the top connector is on its upper side.
- The legs or the saddles are trim at every band count.

Derive ranges: `radius` 0.75 - 1.5 modules (step 0.25), `height`
0.75 - 1.5 wall heights (0.25), `pose` and `ends` all values, `bands` 0 - 4. No
parameter is in the default mask.

At the defaults it has 380 triangles (budget 400); the most is 1100 (an upright
domed tank of 24 points with four bands).

### Truss

`industrial.truss` is a lattice beam along X. Parameters `length` (4 modules,
1 - 32 m), `width` (0.5 modules, 0.2 - 4 m), `height` (0.5 modules, 0.2 - 4 m),
`bays` (2 - 16, default 6), `pattern` (`warren`, `pratt`, `cross`; default
`warren`) and `seed`; slot `metal`; connectors start and end (at the base's
ends, facing -X and +X), base and top; a triangle mesh body; mirror plane z;
tags `industrial`, `truss`, `beam` and `tiles`.
Handles: faces of `length` (x), `width` (z), on the lower chords, and `height`
(+y, on an upper one). Built from
`res/editor/kit_shapes/industrial.truss.json`.

- Four chords run the length at the corners of the width by the height, tied
  at every node by a strut across over the bottom chords and one under the top
  chords.
- The lattice lies in the two faces toward +Z and -Z. `warren`: a diagonal to
  a bay, each the other way from the last. `pratt`: a post at every node and
  diagonals that fall toward the middle. `cross`: two diagonals to a bay.
- The truss fills its length, width and height; trusses chain end to start,
  and one turned upright is a mast.
- Every part is a box: 4 chords, 2 struts to a node, a Pratt truss's 2 posts
  to a node, and 2 diagonals to a bay (4 crossed).

Derive ranges: `length` 3 - 8 modules (step 1), `width` and `height`
0.5 - 1 modules (0.25), `bays` 4 - 8, `pattern` all values. No parameter is in
the default mask.

At the defaults it has 360 triangles (budget 370); the most is 1248 (a Pratt
truss of 16 bays).

### Container

`industrial.container` is a shipping container along X, 2.4 m wide and 2.6 m
high. Parameters `length` (`short`, `standard`, `long`: 3, 6 or 12 m; default
`standard`), `ribs` (ribs of a side to every 3 m, 2 - 6, default 4), `door`
(`closed`, `ajar`, `open`; default `closed`), `door_angle` (5 - 60 degrees,
default 25) and `seed`; slots `metal` and `trim`; connectors base, top, front
and back (the long sides, facing +Z and -Z); a box body with the doors
closed, a triangle mesh body with a door ajar or open; tags
`industrial`, `container` and `stack`.
Handles: none: `length` is an enum (3, 6 or 12 m) and the 2.4 m and 2.6 m sizes
are fixed. Built from
`res/editor/kit_shapes/industrial.container.json`.

- A frame (slot `trim`) of four posts and eight rails holds two sides, a roof,
  a floor and a back; the container is hollow. Ribs stand out of both sides
  between the posts.
- Two door leaves hang on the posts at the +X end, each under two locking bars
  (slot `trim`). `closed`: both shut. `ajar`: the leaf at +Z stands open by
  the door angle. `open`: both stand open by a quarter turn and the door
  angle.
- Containers stack base on top and stand side by side by front and back.
- Every part is a box: 23 and the ribs.

Derive ranges: `length` all values, `ribs` 2 - 6, `door` all values,
`door_angle` 5 - 60 degrees (step 5). `door_angle` is in the default mask.

At the defaults it has 468 triangles (budget 480); the most is 852 (12 m with
six ribs to every 3 m).

### Vent

`industrial.vent` is a rooftop unit at its origin, within its width and
height. Parameters `form` (`louvre_box`, `fan`, `stack`, `duct_elbow`; default
`louvre_box`), `width` (1 module, 0.3 - 4 m), `height` (1 module, 0.3 - 4 m),
`slats` (3 - 8, default 5) and `seed`; slot `metal`; connector base; a box
body for the louvre box, a convex hull body for the other forms; tags
`industrial`, `vent` and `roof`.
Handles: faces of `width` (x, on the curb, for `stack` on the cap) and
`height` (+y). `slats` is a count. Built from
`res/editor/kit_shapes/industrial.vent.json`.

- `louvre_box`: a box on a curb under a cap, with `slats` slats on its faces
  toward +Z and -Z, leaning out and down.
- `fan`: a drum on a curb with `slats` blades across its mouth around a hub,
  whose point is the height.
- `stack`: a pipe on a flange under a rain cap the width wide, on `slats`
  struts around the pipe's mouth.
- `duct_elbow`: a duct up from a curb at the back, turning toward +Z to a
  mouth of `slats` slats; the riser and the arm are one prism of an L
  section.
- The parts are three (two of a duct elbow) and the slats (on two faces of a
  louvre box).

Derive ranges: `form` all values, `width` and `height` 0.5 - 1.5 modules (step
0.25), `slats` 3 - 8. `width` and `height` are in the default mask.

At the default seed it has 156 triangles (budget 170); the most is 228 (a
louvre box of eight slats).

### Antenna

`industrial.antenna` is an antenna mast on a plate at its origin. Parameters
`form` (`dish`, `whip`, `array`; default `dish`), `height` (1 wall height,
1 - 20 m), `elements` (1 - 5, default 2), `tilt` (0 - 40 degrees, default 15)
and `seed`; slot `metal`; connector base; a triangle mesh body; seeded; tags
`industrial`, `antenna` and `roof`.
Handles: a nominal line of `height` (+y, up the mast at the origin; a whip's
rod leans away from it, and an array's rolled bars stand a few millimeters
over it, so no face).

- `dish`: the mast reaches the height; each element is a dish with a feed on
  the mast's side, one under the other, at a seeded heading and of a seeded
  size, its axis tilted up by `tilt`. With more than one dish a dish's radius
  is at most what keeps it clear of the next one 0.15 heights down.
- `whip`: the mast reaches 0.55 of the height; each element is a rod from the
  mast's head, leaning out by `tilt` at a seeded heading; the first reaches
  the height.
- `array`: the mast reaches the height; each element is a bar across the
  mast, one under the other, level along a seeded heading and rolled by
  `tilt`.
- The parts are the plate, the mast and the elements (a dish is two).

Derive ranges: `form` all values, `height` 0.75 - 1.5 wall heights (step
0.25), `elements` 1 - 5, `tilt` 0 - 40 degrees (5). `elements` and `tilt` are
in the default mask.

At the default seed it has 208 triangles (budget 220); the most is 472 (five
dishes). Built from
`res/editor/kit_shapes/industrial.antenna.json`.

## Machine kit

`kit_shapes_machine_01_08.cpp` and `kit_shapes_machine_09_18.cpp`: gears,
fasteners, the crank train, bearings, a spring and the cam train.

- Every length is in meters (`Kit_default_scale::meters`); none follows the
  level's module or wall height. The defaults are oversized decorative parts
  that read at level scale (a gear about half a meter across).
- A part lies or stands on the ground as a prop does: a gear, a cam, a
  bearing, a pulley, a washer and a nut lie flat with their axis along Y; a
  bolt stands on its tip, a piston on its skirt; the shafts (crankshaft,
  camshaft, worm) lie along X on stands or on their thread.
- No generator draws from the seed and no parameter is in the default mask;
  every parameter but the seed and the two angles (`cone`, `step`) is
  derivable. Every shape takes `shading` ("Shading").
- Slots: `metal` (cast iron, Kit Metal) and `steel` (machined surfaces, Kit
  Steel).
- Construction: a lathe is rings about an axis, each band planar quads
  (`add_lathe()`); a gear tooth is a prism of a six-point outline standing on
  the pitch circle, an involute's stand-in: 2.1 modules wide a little inside
  the root circle, half a pitch wide on the pitch circle and 0.8 modules wide
  at its tip, one module beyond the pitch circle (`add_gear_tooth()`; a
  worm wheel's teeth lean, a helical gear's); a bored prism is a prism of m
  sides with a round bore of 2m points (`add_bored_prism()`); a wire is a
  tube of four corners along a path, in triangles, between two end faces
  (`add_wire()`; the corners along its two cross directions may stand off
  differently): a spring's wire, a worm's thread, a lock washer.
- Connectors: `base` is at the origin facing -Y. `axis` is on a shaft or bore
  axis, at the part's top for a part lying flat. `mesh` is a point on a pitch
  circle or pitch line where teeth engage: every `mesh` connector has a tooth
  centered a quarter pitch from it, so two parts of one `module` joined mesh
  to mesh have their teeth half a pitch apart and engage, whatever their
  tooth counts. A gear, a bevel gear and a worm wheel carry four such
  boundary connectors: `mesh` on +X and `mesh_2`, `mesh_3` and `mesh_4` at
  the teeth at or before one, two and three quarter turns from it toward -Z
  (the tooth count times the quarter turns over four, rounded down, teeth
  from +X), each with a tooth a quarter pitch before it as before `mesh`
  (U53). Two gears of one module joined by any two of them engage with
  their axes parallel and the sum of the pitch radii apart; two bevel gears
  joined by them engage as by `mesh`, their axes at the sum of the cone
  angles; a worm wheel's take its worm at any of the four places. Across
  kinds (a gear and a bevel gear, a gear or another wheel and a worm
  wheel's leaning teeth) the connectors join without engaging.

The parts that mate:

- Gear trains: two gears, a gear and a rack, a bevel gear pair and a worm
  and its wheel engage when their `module` is equal. The pitch is pi times
  the module; a gear's, a bevel gear's (at its large end) and a worm
  wheel's pitch diameter is its teeth times the module (16 teeth at 0.03 m:
  0.48 m); a worm's lead is pi times the module for each start.
- Fasteners: a bolt, a nut and a washer of one `diameter` fit: the nut's
  bore is the thread's minor diameter (0.84 of the diameter) and the
  washer's bore 1.1 diameters. A nut joined by its `bolt` connector to a
  bolt's `nut` connector stands around the shank, its bored body between the
  bolt's tip and the connector (one diameter up the shank): upright, or a cap
  nut upside down with its dome over the tip; the bolt's `seat` is the
  surface the head is tightened against.
- Crank train: a piston's `pin` joins a connecting rod's `small_end`, the
  rod's `big_end` a crankshaft's `pin`. A bore's flats are its diameter
  across: at the defaults the rod's small bore (0.05 m) takes the piston's
  wrist pin (0.048 m across its corners) and its big bore (0.08 m) the crank
  pin (the `journal`, 0.08 m across its corners). A cylinder of the piston's
  diameter as its `bore` takes the piston, its rings inside the liner's
  flats.
- Cam train: a cam's `follower` connector joins a follower's `contact`; the
  follower's stem then points away from the cam and a roller's axis lies
  along the cam's. A camshaft's lobes are pear cams.

### Gear

`machine.gear` is a spur gear lying flat: teeth around a rim on a solid
body, a web or spokes, with a bored hub that stands over the face.
Parameters `teeth` (16, 8 - 40; derived 10 - 24), `module` (0.03 m, 0.005 -
0.2; derived 0.02 - 0.04, step 0.01), `face_width` (the teeth's thickness
along Y, 0.08 m, 0.01 - 1; derived 0.06 - 0.12, step 0.02), `bore` (0.08 m,
0.01 - 1; derived 0.06 - 0.1, step 0.02), `body` (`solid`, `web`, `spokes`;
default `web`), `spokes` (5, 3 - 8; derived 4 - 6) and `seed`; slot `metal`;
connectors base, axis (the hub's top), mesh (on the pitch circle at +X,
half the face up, facing +X) and mesh_2 - mesh_4 (the boundary connectors,
on the pitch circle half the face up, facing out); a triangle mesh body;
tags `decoration`,
`obstacle`, `machine` and `gear`.
Handles: a line of `face_width` (+y, up the rim at 0.84 of the bounds' x, to
the face's top: the hub stands over it, so no face). `bore` has none: it is
clamped to 0.3 of the root circle, so at small gears the row is not the bore.
`module` and `teeth` set the pitch circle and locate nothing a pointer can
grab. Built from `res/editor/kit_shapes/machine.gear.json`.

- The pitch radius is half the teeth times the module, the root circle 1.25
  modules inside it. The bore's radius is at most 0.3 of the root's, the hub
  1.6 bores (at least 0.4 modules more, at most 0.55 of the root) and the
  rim's inside 1.2 modules inside the root circle (at least 0.7 of it). The
  hub stands a quarter of the face over it.
- `solid`: one lathe from the bore to the root circle. `web`: a web a third
  of the face thick between the hub and the rim. `spokes`: the rim and the
  hub as two lathes and a box to a spoke between them, half the face thick.
- The body has two points to a tooth (16 - 48) around; tooth i stands at
  (i - 0.25) of a tooth's angle from +X.

Budget 1100 triangles.

### Gear rack

`machine.rack` is a bar along X lying flat, with teeth toward +Z from the
root line on z = 0, the teeth times the pitch long. Parameters `teeth` (12, 4
- 40; derived 8 - 20), `module`, `face_width` (both as the gear's), `height`
(the bar behind the root line along Z, 0.08 m, 0.01 - 1; derived 0.06 -
0.12, step 0.02) and `seed`; slot `metal`; connectors start and end (the
bar's ends on the root line, facing -X and +X), base and mesh (on the pitch
line 1.25 modules from the root line, a quarter pitch beside the middle,
facing +Z); a triangle mesh body; origin rule `base_contains_origin`;
mirror plane x; tags `decoration`, `obstacle`, `machine`, `gear` and `rack`.
Racks chain end to start with their teeth in step. Budget 260 triangles.
Handles: a face of `face_width` (+y) and a line of `height` (-z, from the root
line z = 0 back through the bar to its back face: a `from_base` face stands on
+y alone). `module` has none. Built from
`res/editor/kit_shapes/machine.rack.json`.

### Bevel gear

`machine.bevel_gear` is a bevel gear lying flat: teeth on a cone that
narrows upward. Parameters `teeth` (16, 8 - 32; derived 10 - 24), `module`
(at the large end, as the gear's), `face_width` (the teeth's length along the
cone, as the gear's), `cone` (degrees between the axis and the pitch cone,
45, 30 - 60; fixed), `bore` (0.08 m, at most half the small end; derived
0.06 - 0.1, step 0.02) and `seed`; slot `metal`; connectors base, axis (the
top), mesh (on the large end's pitch circle at +X, outward across the
cone, up along it toward the apex) and mesh_2 - mesh_4 (the boundary
connectors: mesh turned about Y); a triangle mesh body; tags `decoration`,
`obstacle`, `machine`, `gear` and `bevel`.
Handles: none. `face_width` runs along the cone, so the bounds' height follows
it by as little as 0.35 of the drag; `bore` is clamped to half the small end. Built from
`res/editor/kit_shapes/machine.bevel_gear.json`.

- The large end's pitch circle stands 0.6 modules, a tenth of the face width
  and 1.1 modules times the sine of the cone over the ground. The body is a
  lathe up the root cone, 1.25 modules inside the pitch cone at the large
  end and through its apex, to the small end, whose size is 1 less the face
  width times the sine of the cone over the pitch radius (0.4 - 0.95 of the
  large end); the axis connector is on the body's top.
- A tooth is a trapezoid across the cone at the large end (2.1 modules wide
  at its foot 1.4 modules inside the pitch cone, 0.8 at its tip one module
  out) scaled toward the cone's apex to the small end.
- Two gears of 45 degrees joined by their mesh connectors turn shafts at a
  right angle; each one's tooth tips stay a quarter module out of the other's
  body.

Budget 520 triangles.

### Worm

`machine.worm` is a worm, or the worm wheel it drives. Parameters `form`
(`worm`, `wheel`), `module` (as the gear's), `diameter` (the worm's pitch
diameter, 0.12 m, 0.02 - 1, at least three modules; derived 0.1 - 0.16,
step 0.02), `starts` (threads, 1 - 3; derived 1 - 2), `turns` (of each
thread, 4, 2 - 6; derived 3 - 5), `teeth` (of the wheel, 24, 16 - 40; derived
20 - 30) and `seed`; slots `metal` and `steel`; a triangle mesh body; origin
rule `base_contains_origin`; tags `decoration`, `machine`, `gear` and `worm`.
Handles: none. `diameter` is the worm's pitch diameter, which changes nothing
under three modules, and the wheel's width; `module` locates nothing. Built from
`res/editor/kit_shapes/machine.worm.json`.

- `worm`: a shaft (slot `steel`) along X under `starts` helical threads (slot
  `metal`), each a wire twelve stretches to a turn whose section is a module
  wide along the axis and reaches a module out of the pitch cylinder and
  1.25 modules into it, as a rack's tooth does. The shaft's corners are 1.15
  modules inside the pitch cylinder (on the thread's inner chords), under a
  joined wheel's tooth tips. The threaded part is the lead times the turns
  long, shifted along X by less than half an axial pitch so that the thread
  crosses the top a quarter pitch beside a gap's middle; the shaft reaches
  two shaft radii and that shift beyond it at both ends. No point of a turn
  lies straight under the axis, so the worm rests on two lines of its
  thread. Connectors base, axis (the shaft's end at +X, facing +X) and mesh
  (on the pitch cylinder over the middle, facing up, up along Z).
- `wheel`: lying flat, a ring from a bore of 0.15 of the root circle to the
  root circle, 1.2 of the worm's radius thick, with teeth and a bush (slot
  `steel`) in its bore that stands a quarter of the face over it. A tooth
  leans along the pitch circle by the worm's lead over the worm's pitch
  circumference for each unit up, centered on its spur position halfway up
  the face. Connectors base, axis (the bush's top), mesh (on the pitch
  circle at +X, facing +X) and mesh_2 - mesh_4 (the boundary connectors).
- A worm joined to its wheel mesh to mesh at twist 0 lies with its axis
  across the wheel's, along the wheel's tangent; a wheel tooth stands in a
  gap of the thread, and the teeth's tips clear the shaft.

Budget 800 triangles.

### Pulley

`machine.pulley` is a belt pulley with V grooves, or a chain sprocket, lying
flat. Parameters `form` (`pulley`, `sprocket`), `diameter` (a pulley's
outside, a sprocket's pitch diameter; 0.3 m, 0.08 - 4; derived 0.2 - 0.4,
step 0.05), `width` (along Y, 0.06 m, 0.02 - 1; derived 0.04 - 0.1, step
0.02), `grooves` (of a pulley, 1, 1 - 4; derived 1 - 3), `teeth` (of a
sprocket, 16, 8 - 32; derived 12 - 24), `bore` (0.05 m, 0.01 - 1; derived
0.04 - 0.08, step 0.01) and `seed`; slot `metal`; connectors base and axis
(the top); a triangle mesh body; tags `decoration`, `machine`, `pulley` and
`sprocket`.
Handles: `width` as a face (+y, between the bore and the rim) for `pulley` and
a line (+y, up the axis in the hub) for `sprocket`, lines of `bore` (x,
inside, half way up the hub), and `diameter` as faces (x, on the lower flange)
for `pulley` and proportional ones (x, the teeth's tips) for `sprocket`. Built from
`res/editor/kit_shapes/machine.pulley.json`.

- `pulley`: one lathe of 24 points, the width cut into `grooves` cells, each
  with a V groove 0.35 of the cell deep (at most 0.4 of the rim's depth).
- `sprocket`: a toothed plate 0.3 of the width thick under a hub up to the
  width; its module is the diameter over the teeth, and its teeth are the
  gear's.

Budget 700 triangles.

### Bolt

`machine.bolt` is a bolt standing on its tip at the origin, its head up; without
a head it is a stud. Parameters `head` (`hex`, `socket`, `round`,
`countersunk`, `none`), `diameter` (of the shank, 0.06 m, 0.01 - 0.5; derived
0.04 - 0.08, step 0.01), `length` (from the tip to under the head, 0.3 m,
0.05 - 4; derived 0.2 - 0.5, step 0.05), `thread` (the share of the length
that is threaded, 0.6, 0.2 - 1; derived 0.4 - 1, step 0.1), `turns` (ridges of
the thread, 10, 4 - 40; derived 8 - 16), `thread_style` (`helix`, `rings`;
default `helix`) and `seed`; slot `steel`; connectors
base, seat (under the head, facing the tip) and nut (on the axis one
diameter up the shank, at most the length, facing the tip); a convex hull
body; no mirror plane (a helix has no mirror image); tags `decoration`,
`machine`, `fastener` and `bolt`. Built from
`res/editor/kit_shapes/machine.bolt.json`.
Handles: a line of `length` (+y, up the axis to under the head, the seat
connector) and a nominal line of `diameter` (x, centered, 0.3 of the bounds'
height up the shank: the thread's crest; the head is wider than the shank in
every head form, so no face).

- The thread covers 0.88 of the threaded length from a chamfered tip (a ring
  of 0.7 of the radius), a ridge to a turn: the root at 0.84 of the radius,
  the ridge at the radius, then plain up to the head.
- `helix`: a right-hand thread (U53). The root and the ridge rise a turn for
  each turn about Y from +X toward -Z, in triangles; the ridge winds one
  whole turn fewer than `turns`, from 0.65 of a turn over the tip, and at
  +X the thread starts in a planar face. Over its last turn the ridge runs out
  into the root, where a band rises to the plain shank. A turn has 16
  points, fewer above 28 turns (1880 over four times one more than the
  turns, at least 10), so that with the largest head the bolt stays within
  the kit's ceiling; the shank is four triangles for each point of a turn
  and each turn, and one turn more.
- `rings`: the shank is a lathe of ten points, a minor ring and a ridge ring
  to a turn.
- `hex`: a hexagon 1.8 diameters across the corners and 0.55 diameters high
  under a chamfer. `socket`: a round head 1.5 diameters wide and one diameter
  high with a socket in its top. `round`: a dome to 0.52 diameters.
  `countersunk`: a cone widening up to a flat top 1.84 diameters wide, sunk
  into the shank by up to 0.45 diameters (0.4 of a short bolt's length).

Budget 760 triangles (the defaults: 736).

### Nut

`machine.nut` is a nut lying flat, bored along Y for a bolt of its diameter.
Parameters `form` (`hex`, `square`, `wing`, `cap`), `diameter` (of the bolt,
0.06 m, 0.01 - 0.5; derived 0.04 - 0.08, step 0.01), `height` (0.05 m, 0.005
- 0.5; derived 0.04 - 0.06, step 0.01) and `seed`; slot `steel`; connectors
base, top (at the whole nut's top) and bolt (on the bored body's top, the
height up, facing up; a cap nut's on its base, facing down); a convex hull
body; mirror planes x and z;
tags `decoration`, `machine`, `fastener` and `nut`.
Handles: a nominal line of `diameter` (x, centered, half way up the body: the
bore, a cap nut's blind hole) and a line of `height` (+y, up the +z flat of
the body to its top, in every form: the wings and the dome stand over it, so
no face). Built from
`res/editor/kit_shapes/machine.nut.json`.

- `hex`: a bored prism of six sides, its corners 0.92 diameters from the
  axis. `square`: four sides, 1.05 diameters. `wing`: a round nut of twelve
  points with a wing leaning out of each side toward +X and -X; its top is
  1.9 heights. `cap`: the hexagon under a sleeve and a dome around a blind
  hole that goes on from the bore, 0.98 of its width (so that no point of
  the two parts meets), up to a ceiling 1.15 diameters over the base (at
  least 0.15 diameters over the hexagon). The sleeve is 0.76 diameters in
  radius, from inside the hexagon up to 0.45 diameters under the ceiling
  (at least to the hexagon's top), and the dome rises from there by 0.76
  diameters over rings of 0.66 and 0.38 diameters. Joined by its bolt
  connector to a bolt of its diameter it hangs upside down: the bolt's tip,
  a diameter beyond the connector, lies in the blind hole, and the thread's
  ridge stays inside the sleeve and the dome (U53).
- The bore is 0.84 diameters wide, the bolt thread's minor diameter.
- The hexagon and the square rims have a point at the middle of each
  side, so each annulus between a rim and the bore is quads.

Budget 100 triangles.

### Washer

`machine.washer` is a washer lying flat for a bolt of its diameter.
Parameters `form` (`flat`, `lock`, `toothed`), `diameter` (of the bolt, as
the nut's), `thickness` (of a flat washer, 0.01 m, 0.002 - 0.1; derived
0.008 - 0.012, step 0.002), `teeth` (of a toothed washer, 10, 6 - 16; derived
8 - 12) and `seed`; slot `steel`; connectors base and top; a convex hull body;
origin rule `base_contains_origin`; tags `decoration`, `machine`, `fastener`
and `washer`.
Handles: `thickness` as a face (+y) for `flat` and `toothed` and a
proportional one (+y, beside the split) for `lock`; proportional ones of
`diameter` (x) for `flat` and `toothed`: it is the bolt's, with the outer size
by form. The lock washer's `diameter` has none: its wire sets a varying part
of the outer size, and the side follows by as little as 0.42. Built from
`res/editor/kit_shapes/machine.washer.json`.

- `flat`: a ring of 16 points from 0.55 to 1.1 diameters in radius.
  `toothed`: the ring with `teeth` boxes standing out of it to 1.4
  diameters.
- `lock`: a split ring: a wire of a square section 2.5 thicknesses across
  over 340 degrees of a turn, its first seven of twelve stretches on the
  ground and the rest rising by 0.6 sections; its top is 1.6 sections over
  the ground.

Budget 260 triangles.

### Spring

`machine.spring` is a coil spring, its wire along a helix of twelve
stretches to a coil. Parameters `form` (`compression`, `extension`,
`torsion`), `diameter` (of the coil at the wire's middle, 0.2 m, 0.04 - 2;
derived 0.15 - 0.3, step 0.05), `wire` (its thickness, 0.02 m, 0.004 - 0.1;
derived 0.015 - 0.03, step 0.005), `coils` (8, 3 - 16, a compression spring's
two end coils among them; derived 5 - 10), `length` (a compression spring's
height, 0.4 m, 0.05 - 4, at least its closed height; derived 0.3 - 0.6, step
0.05) and `seed`; slot `steel`; connectors start and end (its two ends); a
convex hull body; origin rule `base_contains_origin`; tags `decoration`,
`machine` and `spring`.
Handles: a face of `length` (+y, on the top coil) for `compression`, and
proportional ones of `diameter` across the coil: x on the lowest coil for
`compression` and `torsion`, z for `extension`. The length of the torsion and
the extension spring follows their coils and has none; `wire` is a thickness. Built from
`res/editor/kit_shapes/machine.spring.json`.

- `compression`: standing on the origin, its length high; its first coil
  lies flat on the ground and its last flat at the top, the coils between
  rising evenly. Start is on the ground facing down, end at the top facing
  up.
- `extension`: lying along X, wound tight (a coil's pitch 1.08 wires), with
  a hook at each end: half a ring of the coil's radius from the coil's end
  point, the same wire as the coil through a mitred joint, in the plane
  through the axis and that point, so it rises from the coil's lowest side
  and reaches no lower than the coils. No point of a coil lies straight
  under the axis, so it rests on two lines. Start and end are the hooks' far
  points.
- `torsion`: standing, wound tight, with a leg 1.5 coil diameters long from
  each end along the wire's tangent, the wire's own first and last stretch:
  toward +Z on the ground and toward -Z at the top. Start and end are the legs' ends.

Budget 780 triangles.

### Bearing

`machine.bearing` is a rolling bearing lying flat. Parameters `form`
(`ball`, `roller`, `needle`), `bore` (0.1 m, 0.01 - 2, at most 0.8 of the
diameter; derived 0.08 - 0.12, step 0.02), `diameter` (outside, 0.3 m, 0.05 -
4; derived 0.25 - 0.4, step 0.05), `width` (along Y, 0.08 m, 0.01 - 1;
derived 0.06 - 0.1, step 0.02), `elements` (rolling elements, 10, 6 - 20;
derived 8 - 14) and `seed`; slots `steel` (the races and the elements) and
`metal` (the cage); connectors base and axis (the top); a convex hull body;
mirror plane z; tags `decoration`, `machine` and `bearing`.
Handles: faces of `diameter` (x) and a face of `width` (+y, on the outer race),
and lines of `bore` (x, inside, half way up: the inner race's inner surface).
Built from `res/editor/kit_shapes/machine.bearing.json`.

- The inner race fills 0.22 of the space between the bore and the outside
  from the bore, the outer race 0.22 from the outside, both of 16 points; the
  cage is a thin ring between them over the middle of the width.
- The elements stand on the middle circle, each no wider than its
  neighbours leave room for: a ball of eight points 0.6 of the space across
  (at most 0.92 of the width), a roller 0.58 of the space, a needle 0.28;
  rollers and needles are 0.8 of the width long.

Budget 880 triangles.

### Pillow block

`machine.pillow_block` is a housing around a shaft along Z on a pedestal
and a footed base along X held by bolts. Parameters `bore` (the shaft's
diameter, 0.1 m, 0.02 - 2, at most the height; derived 0.08 - 0.12, step
0.02), `height` (of the axis, 0.15 m, 0.05 - 2; derived 0.15 - 0.2, step
0.05), `width` (the base along X, 0.4 m, 0.1 - 4; derived 0.4 - 0.5, step
0.1), `depth` (along the shaft, 0.1 m, 0.03 - 1; derived 0.08 - 0.12, step
0.02), `bolts` (`two`, `four`; default `two`) and `seed`;
slots `metal` and `steel` (the bush and the bolts' heads); connectors base
and axis (on the axis at the +Z face, facing +Z); a triangle mesh body;
mirror planes x and z; tags `decoration`, `obstacle`, `machine` and
`bearing`.
Handles: faces of `width` (x) and `depth` (z), on the foot, and a proportional
one of `height` (+y, the housing's top: the axis stands 39 % of the size under
it). `bore` is a circle about that axis, over the origin plane. Built from
`res/editor/kit_shapes/machine.pillow_block.json`.

- The base is a quarter of the height high; the pedestal stops under the
  bush; the housing is a ring of 16 points around Z, 0.3 heights thick; the
  bush (slot `steel`) has twelve flats at the bore. A hexagonal bolt head
  stands on each end of the base, or two on each end half the depth
  apart.

Budget 320 triangles.

### Piston

`machine.piston` is a piston standing on its skirt at the origin.
Parameters `diameter` (0.3 m, 0.05 - 2; derived 0.2 - 0.4, step 0.05),
`height` (0.3 m, 0.05 - 2; derived 0.25 - 0.4, step 0.05), `rings` (piston
rings, 3, 1 - 4; derived 2 - 4) and `seed`; slots `metal` and `steel` (the
rings and the wrist pin); connectors base, crown (the top, facing up) and pin
(the wrist pin's middle, facing down); a convex hull body; mirror planes x
and z; tags `decoration`, `obstacle`, `machine` and `piston`.
Handles: a nominal line of `diameter` (x, centered, half way up the skirt: the
polygon's x extent is up to 2 mm under the diameter, so no face) and a face of
`height` (+y, the crown). Built from
`res/editor/kit_shapes/machine.piston.json`.

- One lathe of 16 points (a side across +X): from the hollow's ceiling at
  0.62 of the height down its wall (0.8 of the radius), around the skirt's
  foot, up the outside over the rings, which stand 0.8 percent out of their
  grooves between 0.66 and 0.93 of the height (inside the flats of a
  cylinder of the diameter), to the crown's chamfer.
- The wrist pin lies along Z at 0.42 of the height, an octagon whose corners
  are 0.16 of the piston's radius from its axis (at most 0.12 of the
  height); its ends show on the skirt.

Budget 600 triangles.

### Connecting rod

`machine.connecting_rod` is a connecting rod lying flat, its eyes' axes
along Y: the small end at -X, an I-section shank, and the big end with its
cap's two bolts (slot `steel`) at +X. Parameters `length` (between the eyes'
axes, 0.5 m, 0.1 - 4; derived 0.4 - 0.7, step 0.1), `small_bore` (a piston's
wrist pin, 0.05 m, 0.01 - 1; derived 0.04 - 0.06, step 0.01), `big_bore` (a
crank pin, 0.08 m, 0.02 - 1; derived 0.08 - 0.1, step 0.01), `thickness`
(along Y, 0.06 m, 0.01 - 1; derived 0.04 - 0.08, step 0.02) and `seed`; slots
`metal` and `steel`; connectors base, small_end and big_end (the eyes'
middles, facing -X and +X along the rod, up along the eye's axis); a triangle
mesh body; origin rule `base_contains_origin`; mirror plane z; tags
`decoration`, `machine`, `piston` and `rod`.
Handles: a nominal line of `length` (x, centered, along the middle: the eyes'
axes, the eyes' outer sides lie 0.04 - 0.06 m past them) and a face of
`thickness` (+y, on the small eye). `small_bore` and `big_bore` have none: the
eyes stand off the origin and a line starts on the origin plane. Built from
`res/editor/kit_shapes/machine.connecting_rod.json`.

- The eyes are rings, the small one of 12 points 1.8 bores wide, the big
  one of 16 points 1.6 bores wide; a bore's flats are its diameter across,
  so a pin of that diameter fits; on a short rod the bores are at most 0.2
  and 0.32 of the length, so the eyes stay apart. The shank is a web between
  two flanges from inside one eye's wall to inside the other's; the flanges
  start on the eyes' outlines at their outer sides.

Budget 400 triangles.

### Crankshaft

`machine.crankshaft` is a crankshaft along X on two stands. Parameters
`throws` (2, 1 - 6; derived 1 - 4), `stroke` (twice the crank pins' distance
from the axis, 0.2 m, 0.05 - 2; derived 0.15 - 0.3, step 0.05), `journal`
(the journals' and the pins' diameter, 0.08 m, 0.02 - 1; derived 0.08 - 0.1,
step 0.01), `web` (a web's thickness, 0.04 m, 0.01 - 0.5; derived 0.03 -
0.05, step 0.01), `phase` (`flat`, `cross`) and `seed`; slots `metal` (the
webs and the stands) and `steel` (the journals and the pins); connectors
start and end (the shaft's ends on the axis), base and pin (the first
throw's pin, facing up, up along the shaft); a triangle mesh body; origin
rule `base_contains_origin`; tags `decoration`, `obstacle`, `machine`,
`piston` and `crankshaft`. Built from
`res/editor/kit_shapes/machine.crankshaft.json`.
Handles: none. The axis stands over the origin plane by a height that follows
the stroke and the journal, so no line from the plane ends on a throw or a
journal, and the bounds' top follows `stroke` by 0.40 - 0.64 only; `web` is a
thickness.

- Main journals 1.5 journals long alternate with throws; a throw is two webs,
  each a box from its counterweight past the axis out to the pin, and a crank
  pin one journal long half the stroke off the axis. The length is the
  journals and the throws end to end.
- The first throw's pin stands up; the next throws follow half a turn apart
  (`flat`) or a quarter turn apart (`cross`). The axis stands high enough for
  the webs to clear the ground; a stand stands under each end journal.

Budget 400 triangles.

### Cylinder

`machine.cylinder` is a cylinder sleeve standing on its foot flange.
Parameters `bore` (the diameter of the piston it takes, 0.3 m, 0.05 - 2;
derived 0.2 - 0.4, step 0.05), `height` (0.5 m, 0.1 - 4; derived 0.4 - 0.7,
step 0.1), `fins` (cooling fins, 6, 0 - 10; derived 4 - 8), `wall` (0.03 m,
0.01 - 0.5; derived 0.02 - 0.04, step 0.01) and `seed`; slots `metal` (the
jacket) and `steel` (the liner); connectors base and top; a triangle mesh
body; mirror planes x and z; tags `decoration`, `obstacle`, `machine`,
`piston` and `cylinder`.
Handles: a line of `bore` (x, centered, half way up: the liner's inner
surface) and a face of `height` (+y, on the wall beside the bore). `wall` has
none: a line starts at another parameter's reach only for a `from_base`
parameter, and the bore is centered. Built from
`res/editor/kit_shapes/machine.cylinder.json`.

- The liner (a ring of 16 points, 0.6 walls thick, the full height) has a
  bore 1.03 of the piston's diameter, so a piston of the bore slides in it.
  The jacket stands around it from the ground to 0.97 of the height: a foot
  flange 1.5 walls out and 0.08 heights high, and `fins` fins 1.2 walls out,
  evenly between 0.14 and 0.94 of the height.

Budget 1100 triangles.

### Cam

`machine.cam` is a plate cam lying flat, its axis along Y through the
origin. Parameters `profile` (`eccentric`, `pear`, `heart`, `snail`; default
`pear`), `radius` (of the base circle, 0.15 m, 0.03 - 2; derived 0.1 - 0.2,
step 0.05), `lift` (how far the profile reaches beyond the base circle, 0.1
m, 0.01 - 1; derived 0.06 - 0.12, step 0.02), `thickness` (of the plate, 0.06
m, 0.01 - 1; derived 0.04 - 0.08, step 0.02), `bore` (0.06 m, at most the
radius; derived 0.04 - 0.08, step 0.02) and `seed`; slots `metal` (the
plate) and `steel` (the collar); connectors base, axis (the collar's top) and
follower (where the profile crosses +X, half the plate up, facing +X); a
triangle mesh body; origin rule `base_contains_origin`; tags `decoration`,
`machine` and `cam`.
Handles: a line of `lift` (+x, from `radius`'s reach to the nose: the reach in
every profile), a proportional one of `radius` (-x: the base circle's side, 1.3
times it for `snail`) and a line of `thickness` (+y, at the plate's +z edge,
0.9 of the bounds' z). `bore` has none: the line crosses the axis at the
bounds' middle z, which the snail's z extent moves off the axis. Built from
`res/editor/kit_shapes/machine.cam.json`.

- The plate is 32 points around the bore; its reach is the base circle's
  radius plus the lift toward +X. `eccentric`: a circle whose middle stands
  half the lift off the axis. `pear`: the base circle and a nose circle of
  0.45 radii on +X joined by the two lines that touch both. `heart`: the
  reach falls evenly to the far side and rises evenly back. `snail`: the
  reach falls evenly around the turn and steps back up before +X.
- The collar is a sleeve of 16 points in the bore, 1.7 times the bore across, standing
  0.6 thicknesses over the plate.
- Texture coordinates: the plate is `add_kit_bored_plate()`: the rim wall
  maps around by the profile's own arc length, the bore wall by its circle,
  and the plate's top and underside planar.

Budget 400 triangles.

### Cam follower

`machine.follower` is a cam follower standing on its contact at the origin
under a stem in a guide sleeve. Parameters `form` (`knife`, `roller`, `flat`;
default `roller`), `stem` (the stem's length over the head, 0.4 m, 0.05 - 4;
derived 0.3 - 0.5, step 0.1), `diameter` (of the stem, 0.04 m, 0.01 - 0.5;
derived 0.03 - 0.05, step 0.01) and `seed`; slots `steel` and `metal` (the
fork and the sleeve); connectors base, contact (at the origin, facing down)
and top (the stem's end); a convex hull body; origin rule
`base_contains_origin`; mirror planes x and z; tags `decoration`, `machine`,
`cam` and `follower`.
Handles: proportional ones of `stem` (+y, the stem's top; the head under it is
0.11 - 0.19 m high by form at the default diameter) and of `diameter` (x, at
the sleeve, which is wider than it). Built from
`res/editor/kit_shapes/machine.follower.json`.

- `knife`: a wedge 1.5 diameters high whose edge, a land 0.1 diameters wide,
  lies along Z on the ground. `roller`: a roller of twelve sides twice the
  stem's diameter across whose axis lies along Z, a side of it on the
  ground, on an axle (slot `metal`, eight sides 0.4 diameters across) that
  spans the fork of two plates under a flange. `flat`: a disc three
  diameters across.
- The guide sleeve (slot `metal`) holds the stem between 0.45 and 0.75 of its
  length; its bore of ten points lies inside the stem's (0.96 of its
  diameter).

Budget 260 triangles.

### Camshaft

`machine.camshaft` is a camshaft along X on two stands. Parameters `lobes`
(4, 1 - 8; derived 2 - 6), `length` (of the shaft, 1 m, 0.2 - 8; derived 0.8
- 1.6, step 0.2), `lift` (of a lobe, 0.04 m, 0.005 - 0.5; derived 0.03 -
0.05, step 0.01), `radius` (of the lobes' base circle, 0.06 m, 0.02 - 1;
derived 0.05 - 0.08, step 0.01), `step` (degrees between a lobe and the next,
90, 0 - 180; fixed) and `seed`; slots `metal` (the stands) and `steel` (the
shaft and the lobes); connectors start and end (the shaft's ends on the
axis) and base; a triangle mesh body; origin rule `base_contains_origin`;
tags `decoration`, `machine`, `cam` and `camshaft`.
Handles: faces of `length` (x, the shaft's ends; the stands lie inside them).
`radius` and `lift` have none: the axis stands over the origin plane by a
height that follows the radius, so no line from the plane ends on a lobe, and
the bounds' top, a nose, follows either by about half only. Built from
`res/editor/kit_shapes/machine.camshaft.json`.

- The shaft is 0.6 radii thick, its axis 1.3 radii and the lift over the
  ground. The lobes are pear cams of 16 points, each 0.4 of its share of the
  length wide, evenly along the shaft and each turned by the step from the
  one before; the first lobe's nose stands up.
- Texture coordinates: a lobe is `add_kit_bored_plate()` (as the cam's
  plate); its two faces take world up, so their image stands upright.

Budget 620 triangles.

## Future work

- [Level kit: more shapes](../plans/level_kit_more_shapes.md)
- [Level kit: extra shapes](../plans/level_kit_extra_shapes.md)
- [Level kit: machine elements](../plans/level_kit_machine_elements.md)
- [Level kit texture coordinates](../plans/level_kit_texcoords.md)
