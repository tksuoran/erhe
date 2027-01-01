# Geometry graph: mesh report, 2D regions, tags and selections, modifiers

Status: in progress

> Built, with tests, demonstration graphs (`res/editor/graphs/demo/`), kit shapes (`architecture.window_row`, `architecture.gutter`, `prop.bracket`,
> `prop.cog_wheel`, `prop.crate_open`) and a demonstration scene. What is left is the user's review of the decisions below. How it works:
> `doc/editor/geometry_nodes.md`, `doc/erhe/geometry.md`, `doc/erhe/region_2d.md`, `doc/editor/level_kit_graph_shapes.md`. The repairs of bevel
> and inset have their cases and decisions in [bevel_edges.md](bevel_edges.md) and [inset_faces.md](inset_faces.md).

The user looks at the demonstration scene with `scripts/creations/creation_28_region_workshop.py --windowed` (`doc/agents/creations.md`).

## Left out

Text-to-graph MCP tool, localized booleans, the content-keyed result cache (step C2 of `evaluation_speed.md`), analytic surface tags and STEP export, print / FEM / sheet metal. Each can be a later plan.

## Rulings of the user

- Offsets use Clipper2's `ClipperOffset`, and results that differ between platforms are accepted; a fork with a fix of its trigonometry comes
  later (2027-01-01).

## Questions for the user

Asked on 2027-01-01; the user chose the defaults for now and reviews later.

- The fixed-point scale of regions: default 2^-20 m, fixed. Alternative: a parameter.
- Tags: default 64 bits per geometry with a name table. Alternative: free text attributes.
- The five kit shapes and their kits: default as listed under "Kit shapes".
- Clipper2 source: default upstream at a fixed commit. Alternative: a `tksuoran` fork from the start.
- `extrusion`: default keeps both forms (pieces and region).

## Decisions for review

- `get_geometry_graph` gives the mesh report only with the argument `mesh_report: true`, because scripts call the tool as an evaluation barrier.
- `closed` also asks for consistent orientation: an edge used twice in the same direction has its own count, `inconsistent_edge_count`.
- `require_closed` does not check the ghost of the Output node, and overlapping closed parts of a kit shape count as closed.
- Meshes that touch overlap (distance 0), and so does a mesh inside a closed one.
- A demonstration graph is a group file with mesh and value outputs, as a file the graph editor loads cannot hold an Output node.
- Regions snap: an input edge within 1 unit (about 0.001 mm) of an input point goes through it. Without the rule a graph that uses a region twice was refused in 1837 of 2000 random cases at 10 m.
- Fillets and chamfers work on each corner, not by offsetting; a corner whose edges are too short stays sharp and is counted.
- Regions with loops that touch at a point are valid, and a solid of one is closed and manifold, with two vertices at the same place. The kit's mesh check refuses that, so the loops of a kit shape keep apart.
- The taper of `extrude_region` is a length in meters, made by shrinking the wider end.
- `region_to_sdf2d` takes up to 64 points per outline, the limit of the function node.
- In the geometry graph an operation tags its new faces (`bevel`, `rim`, `side`) also on a mesh without tags, but for the seam of a Boolean, which needs a tag in one of its inputs. The mesh tools and the C++ kit builders add none to such a mesh.
- Where a cut joins flat faces of two meshes, a triangle can have the tags of both.
- No selection of edges takes an edge inside a flat face, also where two tags meet in it, so that tagging a face never changes what "all" means.
- A selection of faces, as edges, is all edges of those faces; the outline is a node of its own, `select_outline`.
- A linked selection without a value refuses the node that reads it; an unlinked one means all, but for `delete_faces`.
- The file format of the selection nodes (names, parameters, pins) is fixed from the first saved file on.
- `architecture.window_row` refuses a sill and window too high for the wall, as `architecture.window_wall` does, and adapts the count and width of windows to the length.
- `set_material` sets the kit's material slot of the faces. The Output node still publishes one material per mesh: several need a primitive and a material per slot in the published products, the bake and the node push, and a list of materials on the Output node. Bevel, inset, subdivide and boolean drop the slots, so materials are set last, by tag.
- The preview of a node with a selection shows the result with what was taken in the highlight colour; without a link nothing is highlighted.
- The free and the vertex normal modes of the Extrude tool keep one copy of a vertex where two groups of faces touch only in that point, which makes a non-manifold edge; the node and the mode along the group normals make separate copies.
- `bevel_edges`, `inset_faces` and `extrude_faces` limit an amount that has no room and warn ([bevel_edges.md](bevel_edges.md), [inset_faces.md](inset_faces.md), [extrude_faces.md](extrude_faces.md)).
- `shell` marks the surface at the inner side of the material `inner` and the rim `rim`, so that "outer" is `not` of both; it tells edges that turn back, and not distant parts that meet. `mirror` does not cut a mesh that crosses the plane: it warns.
- `bend`, `twist` and `taper` are one node class with three types. `decimate` is not for level kit shapes, as meshoptimizer's result is not equal on every platform.
- `kit_map` maps each face in its own plane, so a round part made of a region solid and bevelled is flat shaded in a kit shape. A mode that unrolls a run of faces would allow smooth ones.
- `decimate` checks the topology of meshoptimizer's result and asks for more triangles when a closed mesh was pinched, with a warning. Meshoptimizer has no option to keep topology; a check of the link condition in a fork of it, or a simplifier of our own, would reach lower counts.
