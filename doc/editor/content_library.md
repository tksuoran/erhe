# content_library/

Stability: mostly stable

## Purpose

Indexes a scene's reusable resources - materials, brushes, styles, textures, physics items, animations, skins and node graphs - which live as prims in the scene's own tree.

## Key Types

- **`Content_library`** -- The per-scene index of a scene's resources
  (materials, textures, brushes, styles, physics materials, collision
  filters, joint settings, animations, skins, geometry and texture graphs).
  It owns no resource: a resource is an `erhe::Typed` prim of the scene's
  prim tree (`doc/erhe/usd_compatibility_design.md` C5, U4), under the `Scope`
  named for its kind or under any other prim the user puts it under, and
  reports the owning `Scene_root` from `erhe::Item_base::get_item_host()`.
  Each `Scene_root` has its own `Content_library` and gives it the scene root
  node (`set_owner(this, root_node)`); a library with no scene (the
  `Scene_builder` template palette) keeps its own detached root scope and
  hosts its prims itself, so one hook maintains the index in both cases.
  A resource is a member of exactly one library - scenes seed their own
  libraries with copies (`copy_content_library`,
  `Brush::make_shared_payload_copy` shares the expensive payload), and
  `copy_library_item_to_library` copies one resource across libraries (also
  exposed as the `copy_library_item` MCP tool and the "Copy to Scene" context
  menu). A material the scene RENDERS but does not own - a prefab template's,
  or one a mesh brought with it - is listed by nobody: the mesh binding is
  what gives it a slot in the scene's `Material_set`, through that set's own
  per-object membership, which `Scene_root::enqueue_mesh_materials` feeds
  from `register_mesh` / `unregister_mesh` / `on_mesh_material_changed` /
  `on_mesh_primitives_changed`. Which container DEFINES a listed resource is
  recorded manager state (`Scene_root::is_asset_definition`), never derived
  from the listing: a scene lists a material another container defines (an R6
  asset reference), and the glTF exporter writes a proxy for it.

- **Kind scopes** -- `get_scope(kind_type_bit)` answers the `erhe::Scope` a
  resource of that kind is placed under (`Materials`, `Textures`, `Brushes`,
  `Styles`, `Physics Materials`, `Collision Filters`, `Physics Joints`,
  `Animations`, `Sequences`, `Skins`, `Graph Meshes`, `Graph Textures`), creating it on
  the first resource of that kind and keeping it afterwards - a kind no
  resource ever reached adds no prim, and a folder the user made under a
  scope survives emptying it. A kind scope is a child of the prim root,
  except `Graph Textures`, which is a child of the `Textures` scope
  (`get_kind_parent_type_bit()`, `get_kind_scope_parent()`); an operation
  that needs both places `Textures` first. A glTF file carries no kind
  scopes, so its load puts graph textures in `Textures/Graph Textures`; a USD
  stage's `Graph_Textures` scope is adopted as the kind scope where it
  stands. A kind scope and the resource prims below it
  carry `Item_flags::show_in_ui` but not `Item_flags::content`, which is what
  keeps the glTF node writer from writing them as nodes
  (`doc/editor/scene_serialization.md`). A scene loaded from a file brings its kind
  scopes back as the prims they are: a `Scope` of the tree whose name is a
  kind's scope name, in the editor's spelling or in the identifier spelling a
  stage carries (`Graph_Textures` for `Graph Textures`), IS that kind's scope.
  `adopt_kind_scopes(subtree)` records them, and the USD load calls it before
  it builds the attach operations of the resources it read
  (`doc/erhe/usd_compatibility_design.md` E4d); `get_scope()` looks for one in the
  tree, nearest the prim root first, before it creates one, and the record is
  dropped again when the prim leaves the tree.

- **A kind scope belongs to the operation that needed it.** A resource whose
  insertion is undoable asks `get_existing_scope()` and, when the kind has no
  scope standing, `make_kind_scope()`, and composes the returned scope's
  placement as a `Kind_scope_operation` step BEFORE its own insert in the same
  compound - which `make_library_insert_operation()`
  (`operations/library_attach_operation.hpp`) does for every resource creator,
  the glTF and USD imports included. Undo then runs the steps in reverse: the
  resource leaves, and the scope it needed leaves after it. The scope's undo
  removes the scope only while the scope is childless, because a later
  operation may have placed other resources under it, and its redo finds a
  scope already standing and does nothing - so two operations may each carry
  the placement of one scope, and whichever is undone last is the one that
  removes it. `make_kind_scope()` registers the scope as the kind's before it
  is placed, so every resource of the kind built into the same compound
  targets that one scope. `get_scope()` remains the answer for a caller that
  places a resource straight into the tree.

## The index

The index lists what the scene OWNS and answers the queries consumers ask
without a tree walk. One list per
resource kind is filled and emptied by `register_prim()` / `unregister_prim()`
- `erhe::Item_host`'s prim hook (`doc/erhe/item.md` "Prim classes"),
which the owning `Scene_root` forwards here. Each kind's list carries a serial
that moves whenever the list does, and `get_all<T>()` returns a reference to a
typed vector it rebuilds only when that serial moved, so a per-frame consumer
(`App_scenes::update_material_sets` reconciling the scene's `Material_set`)
walks nothing while the library is unchanged. `has_item()` answers from a
by-item set and `get_all_of_kind()` gives one kind's resources without naming
their class (the asset manager's `scene_local` resolution asks by kind bit,
`Content_library::get_kind_type_bit_of_type`). A move between scopes of one
scene keeps the prim's item host, so the hook does not fire and the index is
untouched - a move is not a removal. A prim that carries `Item_flags::session_only` when it
enters is not listed: the materials a render proxy owns (draw mode cards, the
navigation mesh visualization) sit under their mesh and render through the
material set's per-object membership, and are no resource of the scene.
Editor furniture is session_only too: the Hotbar's radial menu disc and a
`Rendertarget_mesh`'s material sit in the home scene's Materials scope
unlisted, so the scene save, which writes every listed material and texture
(`doc/editor/scene_serialization.md`), never writes them.

`Resource_metadata` is what the library keeps beside a resource: where it came
from (`gltf_source`, a texture's retained `image_source`) and how its defining
container addresses it (`asset_key`) - which the asset manager reads at attach
to decide whether this scene defines the resource or only lists it. The
declared usership (R5.6) lives in the manager itself, keyed by the resource.
It is bookkeeping of the LIBRARY,
keyed by the resource and guarded by a `weak_ptr`, and it outlives the index
entry: an undo takes a resource prim out of the tree and a redo puts it back,
and the bookkeeping must survive that.

- **`Material_library`** (`material_library.hpp`) -- Helper functions for populating default materials in a content library.

## Default materials

`add_default_materials` gives every new scene's library, in this order,
"Default": a plain dielectric (base color 0.8 grey, roughness 0.5,
metallic 0, isotropic BRDF) with no style; twelve metals sharing the
"Brushed metal" style; and the leaf materials (the "Leaf" style). Being
first, "Default" is where the material pickers start.
`Content_library::get_default_material()` is the material used where
nothing chose one: the geometry graph output's mesh, the tools'
`get_default_material()` after the selected material, MCP `place_brush` /
`create_shape` / `bind_mesh_to_bones` without a material, "Place in Scene"
and the geogram import. It returns the first material named "Default",
else - a library saved before "Default" existed - the first material.

## Folders

A folder is an `erhe::Scope` below a kind scope
(`doc/editor/content_library_folders.md`). Folders are selectable, the Properties
window shows them as items (name row, class-chain properties, Add Property),
and their `inherits`-flagged property values reach the resources below them by
the ordinary tree parent - a resource prim's inheritance parent is its scope,
so no library-specific inheritance link exists. A `Scope`'s secondary owner
type is the root owner type, so it holds any class's values by qualified name
and its Add Property list offers the classes of the prims below it first
(`doc/editor/content_library_folders.md` D8): a Materials folder offers
`Material.base_color` and the other `Material` values, and a material below it
without a local value reads them. Resource and folder names are
sibling-unique (`doc/erhe/item.md` "Sibling-unique names") by the tree.
The editor creates folders (the Hierarchy "Create" > Scope on any prim, MCP `create_scope`), moves
resources between them and under any other prim (the Hierarchy move drop,
MCP `reparent_item`; `Item_parent_change_operation`) and persists where each
resource sits through `ERHE_scene` `library_folders`, whose `path` names the
prim that holds it - a folder scope, an `Xform`, the `Mesh` that binds it
(`doc/gltf_extensions/ERHE_scene.md`). A resource directly under its kind
scope needs no entry: that is where a load puts the ones no entry names.

## Styles

The Styles scope holds `Style` items (`style.{hpp,cpp}`,
`doc/editor/style_library.md`): a style's secondary owner type is the root
owner type, so its own local values of any class are the style
(`Material.roughness`, `Light.color`) and the Properties window edits it
with the generic rows.
An item names its style through the `Item_base::style_property` row
(`Item_base::style_applies` decides which styles it can take); the
default metals share the "Brushed metal" style `add_default_materials`
creates here. The Hierarchy "Create" > Style (under the clicked prim) and the MCP
`create_style` make an empty style. `make_style_from_values`
(`operations/style_set_operation.hpp`) turns a bag of values into a style
item plus its assignment for "Paste Properties as Style" and the MCP
`set_item_style`; `copy_library_item_to_library` remaps or copies a
material's style into the target library. Styles save through
`ERHE_scene` `styles`; materials, nodes and folders name theirs.

## Importing texture files

Image files the editor can decode (`.png` / `.jpg` / `.jpeg` / `.ktx2` / `.dds`, see `is_texture_file_extension`) appear in the Asset Browser as `Asset_file_texture` items, and enter a scene's library through `import_texture_into_scene` (`assets/asset_workflow.hpp`) two ways:

- the browser's **"Import to content library texture"** context menu item - a plain item when one scene is open, a submenu of scene names when several are;
- **dropping** the file onto any row of the target scene in the Scene Hierarchy window, which places the texture as the hovered prim's last child (`doc/editor/windows.md` "Scene Hierarchy drag and drop").

Both queue an undoable insert through `make_library_attach_operation` once the texture is resident. Every import creates a FRESH texture: an owned resource is a prim of its scene's tree and reports that scene as its `Item_host`, so two libraries must never own the same object - importing the same file into two scenes gives each its own GPU texture.

A `.ptex` row (Material Maker graph) has two context menu verbs, "Import as Material" and "Import as Graph Texture", laid out by scene as the image verb is (one helper, `Asset_browser::add_per_scene_menu_item()`: a plain item for one scene, a submenu of scenes for several, disabled for none); a double click on the row does nothing.

A Material Maker `.ptex` row dropped on any row of a scene's hierarchy imports the graph into that scene's content library as a Graph Texture with its Material (`doc/editor/texture_graph.md` "Material Maker import").

Decoding and uploading go through `Texture_file_loader` (`graphics/texture_file_loader.hpp`): the decode runs on `App_context::get_streaming_executor()` (the foreground executor during a scene load, the background executor otherwise; owner `texture_file_loader`, `doc/editor/editor.md` "Worker executors"), and `Editor::frame_prepare_phase()` (M2, `doc/editor/editor.md` "Frame phases and the render thread") creates the texture and records its upload into the upload command buffer, inside a `Background_apply_meter` scope. The same loader keeps a bounded LRU cache of previews for the Asset Browser's file tooltip; the Hierarchy window's texture tooltip needs no cache, its texture is already resident. Both draw through `draw_texture_preview`.

A standalone image file carries no usage information, so it is decoded as **sRGB**. A normal / ORM map imported this way is decoded as color data.

A KTX2 file of raw GPU blocks (a non-zero `vkFormat`: ASTC, BC7, BC5) is derived data - a transcode for one GPU family, which an Export makes as a Texture item (`doc/editor/prepared_assets.md`) - and is not accepted as a texture source: the import logs "a raw block KTX2 file is raw GPU block data, derived data that is not accepted as a texture source" and adds nothing (R1.1 of `doc/plans/prepared_assets.md`). A Basis Universal KTX2 file imports as any other image. The Asset Browser's hover preview shows either kind (`Texture_file_use::preview`).

## Public API / Integration Points

- `Content_library::add<T>()` / `make<T>()` -- place a resource prim under its kind scope
- `Content_library::remove<T>()` -- take a resource out of the tree (or out of the referenced listings)
- `Content_library::get_all<T>()` / `get_all_of_kind()` / `has_item()` -- the index
- `Content_library::get_scope()` / `get_existing_scope()` / `make_kind_scope()` / `find_scope()` / `find_scope_kind()` -- the kind scopes
- `Content_library::combo<T>()` -- ImGui combo box for selecting a resource
- Used by `Scene_root`, `Scene_builder`, `Properties`, `Brush_tool`

## Dependencies

- erhe::item (Hierarchy, Item_base)
- erhe::scene (Animation, Camera, Light, Mesh, Skin)
- erhe::primitive (Material)
- editor: Icon_set (for combo box icons)
