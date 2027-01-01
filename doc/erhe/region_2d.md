# 2D regions

Stability: experimental

`erhe::geometry::Region_2d` (`src/erhe/geometry/erhe_geometry/region_2d.hpp`) is
a set of outlines with holes in the xy plane, with booleans, offsets, fillets,
named edges and a triangulation. Equal inputs give equal regions to the bit, on
every thread, and but for offsets on every platform ("Repeatability"). The booleans are those of
[Clipper2](https://github.com/PolyClipping/Clipper2), and so are the offsets.
Only `region_builder.cpp` and `region_2d.cpp` include it; no Clipper2 type is in a
header.

The steps that use regions in the geometry graph are in
`doc/plans/geometry_graph/regions_tags_selections.md`.

## Region

- A point is a pair of 64 bit integers, 1 unit = 2^-20 m (about 0.001 mm). Input in meters is rounded to the nearest unit. A `float` or
  `double` holds every multiple of 2^-20 in its precision exactly, so 0.25 stays 0.25 and 0.1 moves by less than half a unit.
- The range is 2^42 units, 4194304 m, to each side of the origin. A point beyond it is refused with `out_of_range`, a number that is not
  finite with `not_finite`, also where an operation makes the point. Nothing is clamped.
- Outers are counter-clockwise, holes clockwise: the inside is on the left of every edge. `Region_loop::parent` is the outer of a hole, or the
  hole that an island is in.
- Every loop is a simple polygon: it has a point once. Loops, and only different ones, may touch, at points that both have: where a corner of one
  lies on an edge of another, that edge has a point there too. No two edges cross or lie on each other.
- The region is immutable. The default one is empty, which is a valid result of a boolean or an offset.

### Canonical form

A region is a function of its set of points in the plane and the names on its border, not of how it was made:

1. Clipper2's result is taken as a set of directed edges. Edges are cut where another one ends on them, and an edge used once in each direction
   is dropped: the inside is on both of its sides.
2. A point on a straight line is dropped when nothing else meets there and the names before and after it are equal.
3. The loops are traced from the set alone. Where several meet at a point, the walk turns to the first edge clockwise, which keeps to one corner
   of the inside, and it is cut where it comes back to a point.
4. A loop starts at its least point (x, then y). Outers are in the order of their points, each followed by its holes in the same order. Names
   are numbered by first use.

Two regions of the same shape and names that were rounded alike are therefore `==`.

### Results

Every function returns a `Region_status`; on another one than `ok` the output is untouched, and `c_str()` gives a reason for the user.

### Snapping

**An input edge that passes an input point within 1 unit goes through that point.** It is a rule of the grid, as the rounding of a crossing is,
and is applied to all edges of the operands before the boolean in every function that builds a region.

- The reason: the crossing of two slanted edges is rounded, so it lies up to 0.71 units beside both. When a result is combined with one of its
  operands again, that operand's edge would pass the point on one side or the other, and the two outlines would cross along their common line.
- The edge is cut at the point, and both parts keep its name and number. Each edge is cut once per operation, so it moves by at most 1 unit;
  the rounding of its crossings adds 0.71. An edge and its opposite are cut alike.
- A point farther away changes nothing. Input whose points and edges are either in contact or more than a unit apart is taken to the bit.
- Slits and slivers up to a unit wide close. A polyline of which nothing is left is refused with `no_area`.
- union, intersection and xor of `a, b` and `b, a` give the same outline; names can differ where edges of both coincide.
- Exception to keep in mind: the edges of a result can be within a unit of its own other points, and then the next operation snaps them. So
  `r | b | b == r | b`, and `a | (empty) == a`, hold but for outlines with such details. Of 8000 cases each with random curves of 20 points,
  the first failed in 0 at 10 m, 15 at 10 cm and 75 at 1 cm.

### Refusals

`self_intersection`: each result is tested with exact arithmetic, and one that crosses itself is refused, never repaired. With snapping it takes
several crossings within a few units of each other. Measured:

| Input | Boolean refused | Union of the result with `b` again refused |
|---|---|---|
| xor of random closed curves of 20 points, 10 m | 0 of 2000 | 0 of 2000 |
| the same at 10 cm | 0 of 1999 | 0 of 1999 |
| the same at 1 cm | 3 of 1995 | 1 of 1992 |
| two triangles with corners on a lattice of 1 m, 10 cm or 1 cm, all four operations | 0 of 77244 | 0 of 77244 |
| two curves of 6 points that cross themselves, the same lattices | 0 of 95372 | 0 of 95372 |

### Exact arithmetic

Sides, areas and the order of edges around a point are decided in integers: in 64 bits where the differences of the coordinates fit 32, else
with `Int128` (`int128.hpp`), which is the same code on every compiler. `region_twice_area()` is exact. So
`area(a) + area(b) == area(union) + area(intersection)` holds exactly when no crossing has to be rounded and nothing snaps.

## Functions

| Function | Notes |
|---|---|
| `region_from_polylines()`, `region_from_polyline()` | Closed curves in meters, in any direction, with a name per edge or none. They may cross themselves and each other: the fill rule says what is inside (`nonzero`, which takes the loops of `region_to_polylines()` back, or `even_odd`). That round trip gives an equal region but where a crossing was rounded: the rounded outline is combined anew, and details within a unit of each other can come out otherwise. A curve that encloses nothing is refused with `no_area`. |
| `region_boolean()` | union, difference, intersection, xor |
| `region_offset()` | below |
| `region_fillet()`, `region_chamfer()` | below |
| `region_simplify()` | Drops points while the outline stays within `tolerance` of them (Douglas-Peucker). Ends of names and points where loops touch stay. A loop thinner than the tolerance can vanish. |
| `region_transform()` | Any invertible affine transform: rigid, scaled, mirrored. A mirrored region keeps its orientation rule and its names. `no_area` when nothing is left. |
| `region_area()`, `region_twice_area()`, `region_bounds()` | |
| `region_shared_points()` | For each point the first index with its position, to weld by, and the number of positions that several loops have. A solid that has one vertex at such a position has a non-manifold edge there; `region_convex_pieces()` tells its corners apart. |
| `region_direction()`, `region_ellipse_points()` | for sources: below |

### Chord error

Curved edges take their number of points from `chord_error`, in meters: the largest distance between an edge and the arc it stands for. The
smallest one is 1 unit. Points lie on the arc. In sources and fillets an arc is halved until the error is met, so a quarter turn has 1, 2, 4, ... edges; the round
joins of an offset take equal steps of the largest angle that meets it, and a shorter last one. An arc may have 2^16 edges; more are refused
with `too_many_points`, and a round offset is refused when half a turn of its radius would need more.

### Offset

Each edge moves by `delta` to the outside, or to the inside when it is negative, by Clipper2's `ClipperOffset` for closed polygons; the result then
goes through the same steps as that of a boolean. What shrinks to nothing disappears, and parts that grow into each other join. Holes shrink where
outers grow. Loops that touch are handled as what they enclose together. A `delta` of less than half a unit moves nothing.

The corners that open get a join:

- `miter`: the edges are made longer. Where the corner would be more than `miter_limit` times `delta` away, it is cut at the distance `delta` instead,
  square to its middle; the ends of that cut are up to 1.42 times `delta` from the corner, also with a smaller limit.
- `round`: an arc, within `chord_error`. Every corner gets one, so an outline of many points gets about twice as many: a circle of 128 points has 256.
- `bevel`: a straight edge between the ends. A corner that turns by less than 2.5 degrees is a miter.

Clipper2's `ArcTolerance` is `chord_error`. `PreserveCollinear` is on, since a name can end at a point on a straight line, and `NonNegativeInput`, which a
region fulfils.

`out_source_edges` gives for each edge of the result the index of the edge it is the offset of, and `region_no_source` for a join. The first point of a
loop can be another corner after the offset, so this is how two outlines are paired. Where edges became one line, it is the first of them that
has a source.

**What a taper can rely on**, with `miter` and a limit that no corner exceeds:

- Shrinking (`delta` negative): each edge that is left has one edge in the result, in the same order, and nothing else is there, so the loops have
  equal numbers of points. Of 4500 outlines with and without holes 10 differed: a hole reached the outer, or two edges of a fine curve came to
  lie on one line.
- Growing: the same for outlines whose concave corners turn much. At a shallow concave corner, as of a round hole that gets smaller, Clipper2 can leave
  extra short edges, which have the source of a neighbour or none; most are 1 or 2 units long, the longest of 10953 was 161 units (0.15 mm). 363 of
  1500 plates with an elliptic hole had some. A taper between two outlines is therefore best made by shrinking the larger one.
- With `round` and `bevel` the corners that open have more points.

### Fillet and chamfer

Each corner is cut on its own: a fillet of radius `size` is the arc that touches both edges, a chamfer takes `size` of both edges. The rest of
the outline does not move. `corners` selects convex corners, concave ones or both.

- Less turn than `min_turn_degrees` (25) is part of a curve and no corner, so the points of a round hole stay. A circle of fewer than 15 edges
  has corners.
- A corner within `chord_error` of its arc stays, as it is the arc already.
- **A corner that its edges cannot hold stays sharp**, and `Region_corner_report::kept_count` counts it, for the caller to show. An edge holds
  its two corners when both of what they take fits into it (up to a unit); when it does not, both stay. What a corner takes counts also when
  that corner stays for its other edge, so the result does not depend on an order.
- A point between two names on a straight line ends an edge here too.
- An arc that reaches another loop opens it, as a union or difference would.

Offsetting by `-r` and then `r` rounds corners too, but moves every edge by rounding, loses the names there, and removes each part that is
thinner than `2 r`.

## Edge names

An edge may have a name, an index into `get_names()`; `get_edge_name(i)` is that of the edge from point `i` to the next one of its loop.
A solid made of the region has them as facet tags (`doc/editor/geometry_nodes.md` "Facet tags").

Names are found by position after each operation, not carried by Clipper2's `Z` values: a `Z` belongs to a point, and the edge after a point is
another one when a loop is walked backwards, as that of a subtracted operand is. Each result edge lies on edges of the input, and takes their
name:

- An input edge that was cut gives its name to all of its parts, in whichever direction the result walks them.
- A result edge that lies on several input edges one after the other is cut between two names, and is one edge where the names are equal.
  So an L made of two rectangles has six points when both have the same name or none, and seven when they are `foot` and `leg`: the point
  on the straight line is where the name changes, and a solid of the region has a face for each name there.
- Where input edges lie on each other, one with a name wins over one without, and then the first operand over the second.
- An edge that snapped counts as the edge it became, so edges of both operands along one line still lie on each other.
- An edge whose end is a rounded crossing takes the closest input edge, within 2 units.

An offset edge has the name of its edge. A join, the arc of a fillet and the cut of a chamfer have the name of the two edges they are between
when it is the same one, and else none.

`ClipperOffset` does not tell where an edge of its result came from. It is found by position here too: both ends of the edge lie within 4 units of a
shifted source edge that runs the same way, or else of a join, which is the band of distances from the corner that the kind of join has, between the
normals of its two edges. The closest one counts, shifted edges before joins. A shifted edge is taken longer by what a miter adds, and at a shallow
corner by what rounding can move a crossing along it. An edge of a few units at a corner can thus count as its neighbour, or have no name.

## Repeatability

- **Offsets** are equal for every call and on every thread of one platform. Between platforms a point can differ by a unit, and an arc in its number
  of points, as `ClipperOffset` uses `std::sin`, `std::cos`, `std::acos` and `std::atan2`, whose last bit is the platform's. This is accepted until a
  fork of Clipper2 changes it. What is made from an offset inherits it. The rest of this section is about everything else.
- Only `+ - * /` and `sqrt` are used on floating point numbers, which IEEE 754 rounds in one way, and erhe builds without fused multiply-add
  (`doc/cmake_conventions.md` "CMake"). `std::sin` and the like differ in the last bit between platforms.
- Arcs are made by halving the angle between two directions, which needs a square root only.
- A source that needs an angle calls `region_direction(turns)` (a Taylor series; exact at quarter turns) and one that needs a circle or an ellipse
  `region_ellipse_points()`. A caller that computes points with the standard library brings that platform's last bits in; they show only
  when a coordinate lies within them of the middle between two units.
- Clipper2 sorts with stable sorts where the order of equals shows in the result, and its `double` arithmetic is of the same kind.
- `Region_2d.equal_bits_on_every_platform_and_thread` compares a chain of operations without offsets with a stored hash, and so does
  `Region_triangulate.repeatable`. `Region_2d.offsets_are_equal_on_every_thread_and_call` compares offsets among themselves.

## Triangulation

`region_triangulate()` (`region_triangulate.hpp`) gives counter-clockwise triangles as indices into `get_points()`. It adds no points, uses each
loop edge once and each inner edge once in both directions, and its areas sum to that of the region exactly; the result is tested for the area. A
point where loops touch goes by its first index, so triangles on both sides share it.

It is Geogram's constrained Delaunay triangulation (`GEO::CDT2d`) with the loops as constraints. The inside is found from the direction of the loop
edges.

- **Repeatable**: Geogram shuffles the points and starts each search for a triangle at random, but its exact predicates break ties between
  points on one circle by their coordinates, so there is one triangulation, and the triangles are sorted. Coordinates are integers below 2^43,
  exact in `double`. The test compares 20 random states and 8 threads.
- **Lock**: the random state is one variable of the process, so this call and `region_convex_pieces()` take `geogram_lock()` (`doc/erhe/geogram.md`), and `GEO::initialize()`
  has to have run. Every other function here runs on any thread without a lock.
- The triangulation of points and edges and the joining of triangles are in `planar_mesh.hpp`, internal to the library, which
  `divide_concave_facets()` uses as well (`doc/erhe/geometry.md` "Dividing concave facets").
- Delaunay triangles are as far from slivers as the outline allows, which an ear clipping would not give.

### Convex pieces

`region_convex_pieces()` gives the region in convex polygons, and its outlines as a solid needs them (`Region_pieces`).

- The inner edges of the triangulation go, the longest first, where the corners at both of its ends stay convex: it turns by more
  than 0.0001 radians and is farther than `least_corner_height` (in units) from the line through its neighbors. The caller sets that to a few steps of
  `float` at the place of its solid, as an angle alone says nothing of a corner with a short edge. Where a corner is flatter the edge stays. A triangle
  can be as thin as the region is, which a caller checks. A convex outline is one piece; a round hole keeps an edge at each of its points.
- It adds no points and is exact and repeatable as the triangulation is; `Region_convex_pieces.repeatable` compares it with a stored hash.
- **A corner of the inside** is the fan of pieces at a point from the edge that leaves it around to an edge that arrives. It has the number of the
  point whose edge leaves it. Where no loops touch, that is the point, and the outlines are the loops.
- **Where loops touch**, the position has a corner for each fan, and an outline goes from the edge that arrives at a fan to the one that leaves it,
  which can be an edge of another loop: a hole that touches its outer is one outline with it, and two holes that touch each other are one, while
  two outers that touch stay two. A loop itself can have two fans at one of its points, as a simple polygon does not turn off where another touches it.
- A solid with one vertex for each corner at each of its ends is therefore closed and manifold for every region. Its genus is the number of holes
  that are outlines of their own.
