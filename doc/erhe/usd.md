# erhe::usd

Stability: mostly stable

## Purpose

`erhe::usd` is the only erhe library that includes LightUSD headers. It wraps
the USD library behind erhe types so that the rest of erhe - and the editor -
never names a LightUSD type. It exists so that USD support can be built or
left out at configure time (`ERHE_USD_LIBRARY`) without any other subsystem
noticing.

The library is built only when `ERHE_USD_LIBRARY=lightusd`; with `none` the
directory is not added at all (`src/erhe/CMakeLists.txt`), so a `none` build
contains no USD code, no LightUSD sources and no `erhe_usd` target. Editor
code that uses the library is compiled under
`#if defined(ERHE_USD_LIBRARY_LIGHTUSD)`.

## Public API (`erhe_usd/usd.hpp`)

- `class Stage` - one composed USD stage, a pimpl over the LightUSD stage.
  Non-copyable and non-movable; `get_source_path()` returns the file it came
  from.
- `load_stage(const std::filesystem::path&) -> Load_stage_result` - loads and
  composes a `.usd` / `.usda` / `.usdc` / `.usdz` file (format detected from
  content). `Load_stage_result::stage` is null exactly when `error` is
  non-empty; `warning` can be set either way. Failures are values, not
  exceptions.
- `describe_stage(const Stage&) -> Stage_description` - prim count, per-schema
  -type prim counts sorted by type name (`Prim_type_count`), the layers the
  stage names (`Layer_reference`: `root` for the loaded file, `sublayer` for a
  root-layer `subLayers` entry, `reference` and `payload` for the arcs a prim
  authored), plus up axis, default prim and metersPerUnit.

- `load_usd(Usd_load_arguments) -> Usd_load_result` - load a file and convert
  its composed stage into erhe scene content. `convert_stage(stage, arguments)`
  is the same conversion over a stage the caller already loaded.
  `Usd_load_arguments::stage_metrics` says which of the two the file is: a
  `Stage_metrics::root` load is the root layer of its stage and its `upAxis` /
  `metersPerUnit` become the transform on the top-level prims, while a
  `Stage_metrics::referenced` load is a file composed under another stage as a
  reference or payload target, whose own `upAxis` / `metersPerUnit` USD never
  re-applies - it gets the identity, and the composing stage's correction
  reaches the content through the carrier prim. `Usd_data::up_axis` /
  `meters_per_unit` report the file's own values either way.
- `Usd_data` - what one USD file contributes: `nodes`, `meshes`, `cameras`,
  `lights`, `materials`, `images`, `material_texture_bindings`, plus the
  stage's `up_axis` and `meters_per_unit`. It is deliberately the shape of
  `erhe::gltf::Gltf_data` where the two formats overlap, so the editor's
  import path is the same one glTF import takes.

`erhe_usd/usd_log.hpp` declares `log_usd` (`erhe.usd`) and
`initialize_logging()`, called from the editor's logging init.
`erhe_usd/usd_impl.hpp` is the internal header holding `Stage::Impl`; it
includes LightUSD headers and is included only by this library's own
translation units.

## Import

`usd_import.cpp` converts a composed stage through LightUSD's Tydra
`RenderSceneConverter`. The decisions the conversion rests on:

- The converter runs with triangulation and vertex-index building off. That
  keeps the authored `faceVertexCounts` / `faceVertexIndices` and the
  authored primvar variability, which is what the geometry-normative path
  needs; the element table of `doc/erhe/usd_compatibility.md` maps the
  variability onto erhe's element domains.
- A `Mesh` prim whose `subdivisionScheme` is `none` becomes an
  `erhe::geometry::Geometry` built straight from those arrays, processed
  with connect + build edges + smooth vertex normals (the processing the
  editor's glTF finalize pass runs for imported geometry without edges).
  Every other mesh becomes an `erhe::primitive::Triangle_soup` with one
  vertex per polygon corner and polygons fanned into triangles, the carrier
  glTF primitives use.
- The UsdGeom primitive schemas - `Cube`, `Sphere`, `Cone`, `Cylinder`,
  `Capsule` and the `Cylinder_1` / `Capsule_1` schema variants - import as
  the meshes they describe, so the erhe item is an `erhe::scene::Mesh` and a
  save writes `def Mesh` with points: the file's `Cube` spelling is not kept.
  The geometry is built from the prim's own schema attributes by the erhe
  generator of that shape (`erhe::geometry::shapes::make_box` /
  `make_sphere` / `make_cone` / `make_cylinder` / `make_conical_frustum` /
  `make_capsule`) rather than from Tydra's tessellation of the same prim,
  which is a triangle list with no shared vertices and therefore no usable
  topology. The tessellation is fixed and documented at the constants
  (32 slices around the axis, 16 stacks for a sphere, 8 per capsule cap, one
  along a cone or cylinder, whose side is ruled), the `axis` token is baked
  into the geometry rather than into the node transform so the prim's own
  xformOps stay what the file authored, and the geometry is normative the
  way a `subdivisionScheme = none` mesh is, so the item carries a `Geometry`
  and its edges. `Capsule_1` needs a tangent cone between its two cap
  spheres, so radii further apart than the height cost one warning and
  become a capsule of the larger radius. The prim binds a material the way
  any Gprim does; it holds no `GeomSubset`, so the mesh has one primitive.
  A size no shape can be made of (not finite, over 1e12, or a radius of zero
  or less where the shape needs one) gives a warning and a mesh without
  geometry.
- Numbers that cannot be used are left out where they are read, with a
  warning: a time sample at a time that is not finite, a spline with such a
  knot, and a `timeCodesPerSecond` or `metersPerUnit` that is not above zero
  (24 and 1 are used). What the reading throws is the `error` of the result,
  and the nodes added so far are removed.
  Its `primvars:displayColor` / `primvars:displayOpacity` become the corner
  color of every corner of the generated geometry, the same attribute a
  `Mesh` prim's primvars fill: a schema prim authors no topology, so the
  first element colors the whole surface and a prim authoring more than one
  element is named in a warning.
  The first save is a change of representation, so the round trip is a fixed
  point from the first reload on rather than from the first save.
- Tydra's `GetPropertyNames` knows a fixed set of prim types and answers
  "TODO: Prim type <name>" for the primitive schemas, so the authored
  property names of one of those prims are read from the prim itself: the
  attributes every `GPrim` carries and the custom properties of its `props`
  map. That is what lets `visibility`, `purpose` and the `erhe:` custom
  attributes of a `Cube` prim be read at all.
- `visibility` and `purpose` are read from the concrete LightUSD prim class,
  because Tydra's `GetProperty` reaches a prim's own schema attributes but
  not the ones it inherits from `GPrim` or from a light base. The lookup
  therefore names every prim type the conversion makes a prim for - the
  `GPrim`-derived geometry, point, curve and instancer types, the camera,
  the UsdSkel `SkelRoot` and `Skeleton`, and the UsdLux types - and a type
  missing from that list reports "visibility and purpose are not readable
  from a '<type>' prim" and keeps the defaults.
- Every prim the conversion gives a transform to keeps the xformOp stack it
  was authored with, next to the transform Tydra composed for it
  (`doc/erhe/usd_compatibility_design.md` M8, `doc/erhe/scene.md` "Authored
  xformOp stacks"). Tydra reports the composed `local_matrix` only, so the
  ops come off the raw prim's `lightusd::Xformable::xformOps` - the composed
  prim the authored-opinion reader below already looks up. Each op keeps its
  type, its suffix and its `!invert!` flag as authored, and its value in
  double precision with the authored value type (`half3` / `float3` /
  `double3`, `half` / `float` / `double`, `quath` / `quatf` / `quatd`,
  `matrix4d`) kept as the op's precision, so the export writes the type name
  the file used. `!resetXformStack!` is the stack's flag rather than an op.
  A prim that authored no ops gets an empty stack, which composes to identity
  and exports as no `xformOp`s at all, so a saved layer says exactly what the
  loaded one did. An op whose value is time-sampled carries its samples too
  ("Time samples" below).
  An op the order names that the prim itself does not author is one a
  composition arc of the prim supplies: USD composes the target's own opinion
  into the referencing prim, so the op is resolved against the prim's arc
  targets before the stack is reconstructed - the arcs in the order they
  resolve to, the first one authoring the property winning, and a target that
  is a carrier itself followed, so a chain of internal references resolves
  (`full_assets/Teapot/DrawModes.usd` gives each duplicate the order
  `["xformOp:transform", "xformOp:transform:duplicate1"]` and authors only the
  second). An arc into another file is not followed - opening that file is a
  load of its own - so an op only such a target could supply stays missing.
  A save authors a resolved op as a local value of the carrier: that composes
  to the same transform the file did, so the round trip is a fixed point from
  the first save on rather than a copy of what the source authored.
  Four cases keep the composed matrix and no stack, each reported in the
  log: a prim the stage lookup does not answer for or whose class carries no
  `xformOps`, an op of a value type erhe has no counterpart for (one
  warning), an op of the order that neither the prim nor any of its arcs
  supplies (one warning naming the ops), and a stack whose composition disagrees with the transform the
  stage evaluates by more than 1e-5 (one warning - the two agreeing is what
  `erhe_usd_tests` asserts for every prim of the fixtures). A stack that
  carries time samples skips that last comparison, for the reason "Time
  samples" gives. The root stage's
  `upAxis` / `metersPerUnit` correction reaches the top-level prims of a
  non-Y-up or non-metre stage; those prims write a transform that is not what
  their ops say, so they keep the composed matrix too (logged at debug
  level). A `Stage_metrics::referenced` load applies no correction, so the
  prims of a reference or payload target keep their authored stacks.
- The erhe class of a prim is the class its `typeName` names
  (`doc/erhe/usd_compatibility_design.md` C5, the object-model table of
  `doc/erhe/usd_compatibility.md`): a `Mesh` prim becomes an
  `erhe::scene::Mesh`, a `Camera` prim an `erhe::scene::Camera` and a UsdLux
  prim an `erhe::scene::Light`, each carrying its own transform; `Xform`
  becomes an `erhe::scene::Xform`, `Scope` becomes an `erhe::Scope`, and
  every other `typeName`, a typeless `def` included, becomes an
  `erhe::Typed` carrying that token. The `typeName` comes from the composed
  prim: a generic `Model` prim carries the authored token, every typed prim
  is named by its schema class. A prim outside `Xformable` carries no
  transform, so the transform that reached it composes with its children,
  and a transform authored on such a prim is dropped with one warning
  naming the prim.
- A `Material` prim becomes the erhe material prim, parented where the
  stage puts it (`doc/erhe/usd_compatibility_design.md` U4): a stage keeping its
  materials in `/Looks` gives erhe a `Scope` named `Looks` holding them, and
  the prim name is the material's name, so two materials of one name in two
  scopes stay apart by their place. A `material:binding` names a path, so
  the binding follows the prim rather than the name. Every `Scope` is an
  `erhe::Scope`, an empty one included.
- A `Shader`, `NodeGraph`, `GeomSubset` or `DomeLight` prim whose subtree
  carries no mesh, camera, punctual light, skeleton or volume contributes no
  erhe prim: the shading network is namespace, a subset's facets already ride
  a primitive of its mesh and a dome light is the scene's ambient light, yet
  Tydra lists each as a transform node.
- A `DomeLight` is the scene's ambient light, not an `erhe::scene::Light`:
  erhe has no environment map, so the dome's constant radiance
  (`inputs:color * inputs:intensity * 2^inputs:exposure`) becomes
  `Usd_data::ambient_light` and the prim itself is recorded in
  `Usd_data::dome_lights`. The first dome of a file sets the ambient light; a
  second one is a warning. `inputs:texture:file` is named in a warning and
  not sampled - an environment map is future work
  (doc/plans/usd_compatibility.md, "An environment map from a DomeLight
  texture"), and until it exists a textured dome contributes its constant
  color only. A save writes the
  records of `Usd_save_arguments::dome_lights` back as `DomeLight` prims at
  the stage root, which is where the editor sends the domes the scene was
  opened from (`Scene_root::get_usd_dome_lights`); a scene that read no dome
  writes none and carries its ambient light in the `customLayerData` scene
  block instead.
- A face named by `holeIndices` is not drawn: the importer claims it before
  any subset sees it, so it lands in no facet group and neither the
  geometry-normative build nor the triangle-soup build emits it. Tydra
  removes hole faces only when it triangulates, which the conversion does not
  ask it to, and says so in a warning per mesh.
- A face with fewer than three different corners in a row, or with a point
  that is missing or not a finite number, is claimed the same way, with one
  warning per mesh that has the count. In the geometry-normative build a
  corner that repeats the one before it is dropped, and a face that comes
  back to a point later (the seam of a polygon with a hole) gets a second
  vertex there, since a Geogram facet needs different vertices.
- Each materialBind `GeomSubset` becomes one primitive of the erhe mesh,
  with the facets no subset claims forming one more - the same shape a glTF
  mesh's primitive list has. A vertex is emitted for a group only if one of
  its facets uses it.
- The render-scene converter runs with `load_texture_assets` off, so an
  image arrives as a resolved file path (`Usd_image`) with no texel read,
  and the caller decodes it with erhe's own image loading. The converter
  resolves image asset paths with the same erhe asset-resolution handler the
  sublayer walk uses (`configure_file_asset_resolver()`), so a `..` segment
  resolves and the path is absolute; an asset path that does not resolve is
  reported joined with the stage file's directory. (The
  `LIGHTUSD_WITH_BUILTIN_IMAGE_LOADER` option does not compile Tydra's
  decoder out; the flag is what keeps it idle.) `erhe::usd` creates no GPU
  object at all, which is what lets the conversion run off the main thread.
  `Usd_image::srgb` is the authored color space; for `auto`, the schema
  fallback, it is the UsdPreviewSurface rule applied to the image's own
  header (`image_header.hpp`: sRGB when 8-bit with 3 or 4 components, data
  otherwise; PNG, JPEG, BMP and TGA headers are read, any other file is
  data).
- Values are read at the stage's default time code, and the `UsdPhysics`
  prims and API schemas become the file's physics description ("Physics"
  below).
- A local value is an authored value (`doc/erhe/property_system.md` D32). Tydra
  reports a schema fallback the same way it reports an authored opinion, so
  the conversion asks the composed prim instead: LightUSD's typed attribute
  wrappers answer `authored()`, and Tydra's `GetPropertyNames` collects the
  names that answer true plus every custom attribute the prim carries. An
  opinion arriving over a reference or a sublayer is authored on the
  composed prim, so it counts. `Importer::is_authored` gates every field the
  conversion writes: `visibility` and `purpose` (M3, onto the node the prim
  becomes); `doubleSided`, onto the geometry prim's `Gprim.double_sided`
  property; the `UsdPreviewSurface` inputs `diffuseColor`, `emissiveColor`,
  `metallic`, `roughness`, `opacity`, `opacityThreshold`, `ior` and
  `occlusion`, read from the Shader prim the material's `outputs:surface`
  connects to; the camera's `clippingRange`, `focalLength`, the apertures
  and `exposure`; and the light's `inputs:color`, `inputs:intensity`,
  `inputs:exposure`, `inputs:colorTemperature`, `inputs:shaping:cone:*` and
  `inputs:shadow:enable`. What a prim leaves at its fallback is not written,
  so the erhe property keeps the ERHE default - which differs from the USD
  fallback where the two schemas disagree (`base_color` stays white where
  `diffuseColor` falls back to 0.18); `doc/erhe/usd_compatibility.md` states that
  per row.
- `erhe::property::clear_default_valued_local_properties` still runs over the
  converted nodes, meshes, lights, cameras and materials at the end of the
  conversion. It is the safety net for what is still written
  unconditionally: the light type, which comes from the prim's schema type
  rather than from an attribute, and the values an item's own constructor
  seeds.
- A namespaced custom attribute under the `erhe` namespace is an erhe
  property value: `custom float erhe:Light:temperature = 5000`. USD reserves
  `.` for the property separator of a path, so the erhe qualified name
  `Owner.name` (D30) is spelled `erhe:Owner:name`, and `erhe:name` names a
  property of the item's own class. The name is resolved against the prim
  the `typeName` made (a `Material` prim resolves against the material
  alone), both as a holder addresses the name and as that class's own
  property. The USDA
  literal is stripped of brackets, commas and quotes and parsed with the
  property type's `from_string` (D16). A name that resolves to no property,
  and a value that fails to parse or to validate, are skipped with one
  warning each.

### Texture coordinates

USD's `st` primvar has its origin at the bottom-left of the image (the
OpenGL convention); erhe's texture coordinates - and its image loading and
sampling - follow glTF, whose origin is the top-left. The two spaces differ
by `v' = 1 - v` alone, so one involution converts either way and
`flip_texcoord_v` is used by the importer on every texcoord it reads and by
the writer on every texcoord it writes. A vec2 primvar the file authors
under another name follows the same rule wherever it is used as a texcoord.

A `UsdTransform2d` composes `st_out = R(r) * (st_in * scale) + T`, with `r`
in degrees counter-clockwise; the erhe slot transform composes
`uv_out = R(rotation) * S(scale) * uv_in + offset`, with `rotation` in
radians. The erhe transform acts on the already-flipped texcoord, so with
`F(x) = (x.u, 1 - x.v)` the requirement is `M * F(st) + O = F(R * S * st + T)`
for every `st`, whose solution is

    rotation = -radians(r)
    scale    = scale
    offset   = (Tx - sin(r) * scale.y, 1 - Ty - cos(r) * scale.y)

and, the other way (`r = -rotation`),

    T        = (offset.x + sin(r) * scale.y, 1 - offset.y - cos(r) * scale.y)

`to_erhe_uv_transform` / `to_usd_uv_transform_2d` are these two formulas and
nothing else. The USD identity maps onto the erhe identity, so a texture with
no `UsdTransform2d` leaves the slot at its defaults, and the writer authors a
`UsdTransform2d` prim only for a slot whose transform is not the identity.

The reference renderer's own composition is the one above: usdview's Storm
generates `translation + mat2(cos, sin, -sin, cos) * (scale * in)` for a
`UsdTransform2d`. `test_usd_texture_channels.cpp` walks the six materials of
the USD working group's `TextureTransformTest` asset over a set of `st`
points and asserts that formula against `to_erhe_uv_transform` composed the
way `Material_buffer` and `erhe_texture.glsl` apply it, which is where any
future change to either end has to stay true.

### Tangents

USD has no schema attribute for tangents; `primvars:tangents` and
`primvars:bitangents` are the names other tools use, and erhe reads and
writes no others of its own.

Written, both as `float3[]` at `faceVarying` interpolation:

- the tangent, and the bitangent `cross(N, T) * w` of the corner's shown
  frame, so the handedness `w` is the side the bitangent is on. There is no
  attribute for the sign itself;
- only for a mesh with a corner, facet or vertex tangent stored in one of its
  primitives. Such a mesh writes its `normals` too, since the handedness is
  read against them;
- the value each corner shows under the primitive's `Normal_style`
  (`resolve_raw_corner_frame()`, `doc/erhe/geometry.md` "Corner frames"), for
  the normals as well. Where only some corners store a value, the others write
  the facet, vertex or computed one they show, so the loaded mesh looks the
  same and stores a value on every corner;
- a tangent along the normal has no side, so the orthonormalized frame shown
  for it is written instead;
- a zero vector for the corners of a primitive that stores no tangent, beside
  one that does.

Read by `read_mesh_tangents()`, off the prim rather than through Tydra, which
fails the whole stage on an array of the wrong size and mixes in tangents it
computed:

- `primvars:tangents` of three or four components, in half, float or double
  and any role type. The sign of the fourth component is the handedness; a
  three component tangent takes it from the side of `primvars:bitangents` (or
  `primvars:binormals`, the name Tydra reads), and is right handed without
  one;
- every interpolation, indexed or not. An array of the wrong size, an index
  out of range or another value type is one warning in the log, and the
  primvar is ignored;
- a zero tangent leaves the corner without one;
- `normals` or `primvars:normals` of the wrong size are one warning and are
  ignored too, by `load_stage()` before Tydra sees them: it fails the whole
  stage on some and reads others short. The mesh gets the normals of its
  surface. Sampled normals are ignored when one sample has the wrong size;
- the normals are taken as authored whatever the `orientation`, the
  transforms, `upAxis` and `metersPerUnit` are, and so are the tangents. The
  handedness is measured between the vectors, so none of these changes it.

The `t` of USD runs up the image and erhe's bitangent does too (its `v` runs
down), so no sign changes with the texture coordinate flip. A geometry stores
the frames as corner attributes; a triangle soup as its `tangent` vertex
attribute, which the builder uses in place of generated tangents.

### UsdPreviewSurface fallbacks and channel outputs

An unauthored UsdPreviewSurface input is the schema fallback, not an erhe
default (`doc/erhe/usd_compatibility_design.md` I2). Of the inputs erhe carries only
`diffuseColor` differs: USD's fallback is the 0.18 grey usdview shows against
erhe's white `base_color` (`roughness` 0.5, `metallic` 0, `opacity` 1, `ior`
1.5, `emissiveColor` black all agree). So `c_usd_diffuse_color_fallback` is
written as a local value when the file authors no `diffuseColor`, and the
writer authors `inputs:diffuseColor` from the effective value whenever that
differs from the fallback - an erhe default white included, which is also
what makes a save reproduce itself.

A mesh with no material binding at all is not given a `Material` - that would
author a binding the file never had - and renders through the scene renderer's
reserved default material slot, whose base color is the same 0.18 grey (see
`doc/erhe/scene_renderer.md`). A mesh's `primvars:displayColor` arrives
through Tydra as vertex colors; on an unbound mesh the fragment shader takes
them as the albedo (Storm's shading of a mesh with no binding), under a bound
material they multiply into its base color. A `displayColor` authored at
constant interpolation - one value for the whole surface - is in addition the
mesh's `Gprim.display_color` local value, so the whole-surface color is a
property like every other one: an `over` inside a variant that authors it is
carried as an override of that property, and the writer authors a local value
back as the constant primvar rather than as a per-corner array. A
`displayColor` that varies stays vertex color data alone.

A scalar input is connected through a named output of its `UsdUVTexture`
(`outputs:r` / `g` / `b` / `a`), and that names the channel to read.
`erhe::primitive::Texture_channel` carries it per scalar slot on the material
(`metallic_channel`, `roughness_channel`, `occlusion_channel`,
`opacity_channel`); the defaults are glTF's fixed packing, so a glTF-derived
file leaves them all at the default. A scalar input connected to a
multi-channel output names no channel, so the default stands and the material
is named in one warning. erhe takes its fragment alpha from the base color
texture, so an `inputs:opacity` that reads an image of its own is one warning
and no channel.

`inputs:metallic` and `inputs:roughness` are separate UsdPreviewSurface
inputs of what erhe holds in one metallic-roughness slot, so a file may
texture one of them and give the other a plain value. The input that names no
texture then reads `Texture_channel::none`: it takes no channel of the bound
image and its own factor stands (the shader multiplies by one, and the writer
leaves that input unconnected and off the texture's `inputs:scale`). Without
it, a roughness map would modulate a constant metallic through whatever the
image holds in the channel the glTF default names - which is what
`test_assets/RoughnessTest` authors.

A `UsdPreviewSurface` input a `UsdPrimvarReader` feeds reads the mesh's own
data rather than a texture, which Tydra models no more than it models a graph
output: it leaves the input at its schema fallback and warns. So `load_stage`
records the material prim, the input and the primvar name off the composed
layer for the importer, which is what applies them; the rest of the material
converts with Tydra.

`inputs:diffuseColor` and `inputs:opacity` are the two inputs erhe reads that
way. A reader of `displayColor` (or `displayOpacity` for `opacity`) sets the
material's `base_color_source` / `opacity_source` to
`Material_input_source::vertex_color`: the mesh's vertex colors are that
input, and neither the factor nor the slot's texture is read (see
`doc/erhe/primitive.md`). Nothing of that input is then written as a
local value, and the writer authors the `UsdPrimvarReader` prim and the
connection back in place of a value, so a file round-trips to itself. Any
other primvar name is one warning naming the material, the input and the
primvar, and the input keeps its own value. Only the `UsdPreviewSurface` path
reads the sources; the OpenPBR terminal has no such form.

A material's `outputs:surface` may be forwarded through a `NodeGraph` before
it names the `Shader` prim - which is how the usd-wg Teapot and
SubdivisionSurfaces assets spell a UsdPreviewSurface network - so
`find_surface_shader_path` follows the terminal until it reaches a `Shader`
prim. That path is where the importer asks which inputs the file authors, so
without following it every input of such a material read as its fallback.

### OpenPBR networks

A `Material` prim can offer more than one surface terminal, and Tydra reports
each it converted: a `UsdPreviewSurface` in `RenderMaterial::surfaceShader`,
and an `OpenPBRSurface` / `ND_open_pbr_surface_surfaceshader` /
`ND_standard_surface_surfaceshader` network in
`RenderMaterial::openPBRShader`. Both are inline `UsdShade` networks that
Tydra converts in every build; `LIGHTUSD_WITH_USDMTLX` (off in erhe's build)
only concerns reading a separate `.mtlx` document as an asset.

The importer reads the OpenPBR network wherever there is one, and names a
material that offers both in one line saying which was read. It is the richer
terminal: `specular_roughness` with `specular_roughness_anisotropy` (or the
Standard Surface `specular_anisotropy`, the same knob) is the pair erhe holds
in its anisotropic `roughness`, and `transmission_weight` is the one erhe-only
material field a surface schema carries an input for. An anisotropy that is
not zero also names `Bxdf_model::anisotropic_brdf`, the model whose shading
reads both roughness components.

The two directional roughnesses come out of MaterialX's own
`roughness_anisotropy` node - the node a MaterialX surface reaches this value
through, and the one LightUSD's renderer implements: with `alpha = roughness *
roughness` and `aspect = sqrt(1 - clamp(anisotropy, 0, 0.98))` the alphas are
`min(alpha / aspect, 1)` and `alpha * aspect`. erhe stores roughness rather
than alpha, so it carries the square roots of those. OpenPBR's emission is a
`emission_luminance` times an `emission_color`, and erhe's `emissive` is the
linear color the shader adds, so the luminance scales the color. OpenPBR has
no opacity threshold, so an opacity below one is blended and a cutout is not
expressible.

The authored-opinion rule is the UsdPreviewSurface one (I2), and two OpenPBR
fallbacks are not erhe defaults: `base_color` composes to 0.8 grey and
`specular_roughness` to 0.3, so both are written as local values whatever the
file authors. Tydra's `GetPropertyNames` reaches the typed inputs of a
`UsdPreviewSurface` only - an OpenPBR network's inputs live in the struct
LightUSD parsed them into - so `read_open_pbr_property_names` asks those
structs for the inputs erhe reads, the way a GPrim's attributes are asked for
by name. An `erhe:Material:<name>` custom attribute is a local value the file
authored and is applied after the network either way, so the erhe-only fields
no OpenPBR input carries (`reflectance`, the brushed-metal block,
`use_aniso_control`) keep travelling that way.

An erhe texture graph binds a material slot through a `UsdPreviewSurface`
input, so the graph bindings are read on the path that reads that shader.

A save authors the network for exactly the materials that need one: a
roughness whose two components differ, or a transmission that is not zero
(`needs_open_pbr_network`). Such a material offers the network through its
`outputs:mtlx:surface` - the terminal `find_open_pbr_shader_path` prefers -
as a `Shader` prim named `open_pbr` beside the `surface` prim, while
`outputs:surface` keeps the `UsdPreviewSurface`; every other material writes
the one terminal it always wrote, so a file of ordinary materials is the file
it was. The preview surface is written first, so the OpenPBR inputs connect to
the `UsdUVTexture` prims it made rather than to a second set, and a slot fed by
a texture graph reads the same interface output. The inputs carry the
material's effective values, authored where they differ from their OpenPBR
fallback except `base_color` and `specular_roughness`, which are authored in
every case (the mirror of the read rule above). An emission is written as the
`emission_color` erhe's `emissive` is with `emission_luminance` one.

Inverting the roughness parameterization is exact wherever the forward `min`
did not clamp: `alpha_x * alpha_y` is `alpha * alpha`, so the roughness is
`sqrt(rx * ry)`, and `alpha_y / alpha` is the aspect, so the anisotropy is
`1 - (ry / rx)^2` (`from_anisotropic_roughness`). The parameterization runs
one way only - the anisotropy is not negative, so it always says X is the
rougher direction, and the node clamps it at 0.98 - so a pair whose Y
component is the larger one, or whose ratio is below `sqrt(0.02)`, is not
spelled exactly. The material therefore also authors its own
`erhe:Material:roughness` with the exact pair, which a reload applies after the
network (I2): the network is what another reader shades with, the attribute is
what keeps the erhe round trip bit-exact. It is the one place the writer
authors an `erhe:` attribute for a value that also has a native carrier, and it
is written only where the roughness is a local value - a roughness a style or
an inheritance supplies is that chain's to give, so such a material carries it
in the network alone.

### Sublayers

A root layer's `subLayers` are the weakest layers of its layer stack (the `L`
of USD's LIVRPS), and LightUSD composes nothing at load, so the stage its
reader builds holds the root layer alone - a file whose content lives in a
sublayer would arrive empty. `erhe::usd::load_stage` composes the stack itself
before anything converts the stage: it reads the file as a `lightusd::Layer`
(once), hands it to LightUSD's `CompositeSublayers` (which resolves
each asset path against its own layer's directory, follows nested `subLayers`,
detects cycles and merges per property, so an `over` in a stronger layer lands
on the `def` of a weaker one as one prim) and turns the composed layer back
into the stage with `LayerToStage`, keeping a copy of that composed layer as
the one layer the importer reads (see below). Everything downstream - the Tydra
conversion, the prim tree, a referenced or payload file loaded through this
same function - sees that one composed stage.

- Strength is local-first: the root layer's own opinions beat every sublayer,
  and within the `subLayers` array the earlier entry is the stronger one. A
  prim absent from the stronger layers is added whole.
- A relationship (`rel foo = ...`) is composed across the stack as a list op:
  the weaker layer's composed target list stands, and the stronger layer's
  qualifier edits it - a stronger `prepend` puts its targets in front of the
  weaker ones, a stronger `append` after them, a stronger `delete` removes
  them, and an unqualified opinion replaces the list outright. A single-target
  opinion (`prepend rel foo = </path>`) is an operand of the same kind as a
  multi-target one and contributes its target the same way. A stronger opinion
  that only declares the relationship (`rel foo`) is not an authored empty list
  and lets the weaker one stand; a blocked opinion (`rel foo = None`) clears
  what is below it. This is LightUSD's `ComposeRelationshipTargets`
  (`src/composition.cc`), a fork fix.
- Stage metadata (`defaultPrim`, `upAxis`, `metersPerUnit`,
  `timeCodesPerSecond`, `framesPerSecond`, `startTimeCode` / `endTimeCode`,
  `kilogramsPerUnit`, `customLayerData`) takes the root layer's value where it
  authors one and the strongest sublayer that authors one otherwise.
  `CompositeSublayers` keeps the root layer's metadata and drops every
  sublayer's, so erhe walks the sublayer tree a second time for the fields the
  root leaves unauthored, stopping as soon as all of them are answered. That
  walk parses those files again; the layers that author stage metadata are the
  small ones, because a stack's heavy content sits below a reference or a
  payload.
- The composed stage keeps the root layer's `subLayers` list as the record of
  which layers went into it. `Usd_data::sublayers` reports it, and
  `describe_stage` lists the entries as `sublayer` layer references.
- The composed top-level prims are sorted by name. A composed layer stack has
  no single authored top-level order - each layer authors its own - and
  `lightusd::Layer` holds its prim specs in a hash map, so sorting is what
  makes the composed tree the same on every run and every platform.
- The layer the stage was built from is kept on the stage
  (`Stage::Impl::layer`): the composed layer stack, with the prims of the
  variant blocks hoisted into it. It is the source of everything LightUSD does
  not compose, so every read that asks which layer authored a thing goes to it
  rather than parsing the file again: the class prims and `inherits` arcs of
  X3, the `Brush` prims of E4a and the `variantSet` blocks of X4 all go
  through `find_layer_primspec` or walk the layer directly. A prim any layer of
  the stack authors therefore contributes those the way a root-layer prim does
  - a sublayer's `class` prim is a style, its `over` below a reference carrier
  is an instance override, its `Brush` prim is a brush, and its `variantSet`
  block gets its table entry. (The `xformOp` stacks of M8 and the
  authored-opinion pass of I2 read the composed prims of the stage instead, so
  they see every layer either way.)
- `LayerToStage` consumes the layer it builds from, so the kept layer is one
  copy of the composed spec tree, taken per load. On the largest sublayer
  stack of the survey (`intent-vfx/scenes/teapotScene.usd`, four sublayers,
  ~4000 prim specs) the copy is ~14 ms of a ~32 s open in a Debug build.
- Provenance (X5) names the scene's own file as the layer of a value the
  composed layer supplies. `CompositeSublayers` merges per property and keeps
  no per-property source layer, so which layer of the stack authored a value
  is not recoverable without walking the stack again, which the tooltip does
  not do.
- A sublayer's asset path is resolved the way a `references` asset path is,
  parent-relative segments included: the composition resolver is given an
  erhe asset-resolution handler that anchors the path against the layer's
  directory and normalizes it. LightUSD's own file resolver refuses any path
  holding a `..` segment (`io::FindFile`), which is exactly how a stack that
  keeps its shared layers beside the tree names them.
- A sublayer inside a `.usdz` archive is not composed. The composition
  resolver reaches the file system, not the archive; such a file loads with
  the root layer's own content and one warning naming the entries.
- A save writes ONE layer holding the composed content and authors no
  `subLayers`. erhe edits the flattened stage, so it has no layer to write an
  edit back to; a sublayer stack the editor could edit layer by layer is
  future work (doc/plans/usd_compatibility.md, "Layer-stack editing"). The
  save logs one
  line naming the sublayers the file it was opened from had
  (`editor::begin_scene_save_usd`, from `Scene_root::get_usd_sublayers()`).

### Composition arcs

LightUSD composes nothing on load: `LoadUSDFromFile` reads the root layer and
leaves every `references` / `payload` arc in the prim's metadata (its
`do_composition` option is declared but not implemented). That is what the
importer wants (doc/erhe/usd_compatibility_design.md X1): a prim that authors arcs
arrives as it was authored, and the arcs it names are reported in
`Usd_data::references` as `Usd_prim_references` - the erhe prim the arcs were
authored on, its stage path, and one `Usd_reference` per arc. The caller
instantiates each arc's target under that prim, so the erhe scene keeps the
instance structure instead of a flattened copy; in the editor an arc becomes
one record of the carrier prim's own composition arc list
(`doc/erhe/item.md`, "Composition arcs").

- `asset_path` empty means an internal reference - a prim of the same layer -
  and `prim_path` empty means the target layer's default prim, which
  `Usd_data::default_prim` names.
- `Usd_reference::variant_selections` is the `variants` selection the
  referencing prim authors for what its arcs bring in, as
  `Usd_load_arguments::variant_selections` spells it. The selection reaches
  the variant sets of whatever the arcs compose in, so every arc of one prim
  carries the same entries; a set the referencing prim declares itself is its
  own selection and is not among them. A `variants` metadatum on an `over`
  prim below the carrier is the entry of that prim's path below the target,
  read the walk `read_instance_overrides` takes.
- The carrier of an arc is transformable. USD gives a typeless referencing
  prim the type of the composed target, and LightUSD composes nothing, so the
  prim erhe reads is typeless; a typeless or `Scope` prim that authors an arc
  therefore imports as an `erhe::scene::Xform`, which is what holds the
  instances the arcs become and which carries the prim's own authored
  transform (the identity when it authors none). LightUSD reconstructs a
  typeless prim as a `Model` whose attributes stay raw properties - it
  builds no xformOps for it and Tydra evaluates the identity for it - so
  the importer reconstructs the carrier's `xformOp:*` properties itself
  (`ReconstructXformOpsFromProperties`, the reader an `over`'s xformOps go
  through) and takes that stack as the transform, resolving an op of the
  order the carrier does not author against its own arc targets ("Import",
  the M8 bullet). The item
  remembers nothing of having been typeless: the writer spells it
  `def Xform`, a legal and more explicit spelling of the same composition, and
  that spelling is the round trip's fixed point from the first save on. A
  carrier of a type that carries no transform - a `Material`, a `Cube` - stays
  the prim it is and its arcs are dropped, with one warning naming the type.
- The TARGET of an arc is any prim: an `Xformable`, a `Scope`, the `Typed`
  prim a typeless `def` or an unrecognized `typeName` becomes, or a prototype
  a `class` prim holds. A target that carries no transform composes what
  reached it through to its children, which is what the editor's template
  wrapper reproduces (`doc/editor/parsers.md`).
- An undefined prim - one the composed stage gives the specifier `over`,
  because no layer defines it - is a prim of the tree like any other. A prim
  that authors a `references` or `payload` arc is defined by the arc's
  target, so `over "x" (references = @f.usda@)` is defined whatever the
  layer's specifier says (LightUSD composes no arcs, so the layer spec is all
  the importer can read; a target that fails to resolve is the arc
  resolution's report, not an undefined prim). Otherwise:
  LightUSD reconstructs it whatever its specifier, so a reference to it and to
  its `def` descendants resolves. It imports with `defined = false`, which
  takes it and its whole subtree out of render, pick and simulation through
  the derived `Item_flags::active` bit, the way USD's default traversal
  predicate reaches neither an undefined prim nor anything below one. The
  writer spells the specifier from `defined`, the round trip's fixed point.
  This is the shape a file uses when its own prims reference a root-level
  `over` holding the assets they instance.
- A payload is reported with kind `payload` and is otherwise a reference: erhe
  reads every arc when the file is read and has no deferred loading (plan
  section 5). `references` arcs come before `payload` arcs, the arc order of
  LIVRPS.
- A list-edited op resolves the way USD composes it: an unqualified op
  replaces the list, `prepend` inserts at the front, `append` and the
  deprecated `add` at the back, `delete` removes every entry naming the same
  target, and `order` is ignored. LightUSD keeps its own resolution private (a
  static helper of `composition.cc`), so `usd_import.cpp` repeats the rule.
- Only the arcs a prim itself authors count. An arc authored inside a
  referenced layer is part of that target, and the target's own instantiation
  is what reproduces it.
- An `over` prim the referencing layer authors below a referencing prim is
  the sparse override of one instance item (doc/erhe/usd_compatibility_design.md X2),
  reported in `Usd_prim_references::overrides` as an
  `erhe::scene::Instance_override`: the item's path below the carrier, its
  values as name / D16 text pairs, its authored xformOp stack, and the
  absolute stage path its `material:binding` relationship names. What an
  override is - and so what the writer authors - is stated once, in
  `src/erhe/scene/erhe_scene/instance_override.hpp`. LightUSD does not report
  which layer an opinion on a composed prim came from, so the prim specs of
  the composed layer below the referencing prim are what is read: the specifier is
  what tells an `over` from a `def`. A prim spec is what a layer authored, so every property it
  carries is an authored opinion and no `authored()` test is needed; the
  `erhe:Owner:name` custom attributes, `visibility`, `purpose`, the `active`
  metadatum, the xformOps (through LightUSD's own
  `ReconstructXformOpsFromProperties` and then the M8 reader) and the
  `material:binding` relationship are what is taken. The `MaterialBindingAPI`
  the `over` applies is what makes the relationship a binding and carries no
  value of its own, so it is not read as one. An `over` on a GeomSubset is an
  entry whose path ends in the subset's name, which is how the group of facets
  a binding covers is named. The reader applies nothing: the instance content
  does not exist until the caller attaches the arcs' targets, and a binding
  can name a material another carrier's arc supplies, so the caller applies
  every carrier's overrides once every arc of the file is instantiated.
- A typed `def` below a referencing prim adds a prim to a reference, which a
  reference does not allow (doc/erhe/usd_compatibility_design.md, "Out of scope"):
  it is named in one warning and dropped. A typeless `def` names an existing
  child of the target and is read as the override of that child, the way an
  `over` is.

### Class prims and inherits arcs

A `class` prim defines no scene content: it holds the opinions its `inherits`
arcs hand to the prims that name it, which is what an erhe style holds
(`doc/editor/style_library.md` D25). Tydra's render-scene conversion reports a class
prim as a transform node all the same, so the reader takes the class prims off
the composed layer's own prim specs and the conversion skips the class prims
themselves (doc/erhe/usd_compatibility_design.md X3).

A class prim's `def` descendants are prototypes: prims the class holds
abstract, which a reference names and clones. Each is converted as an ordinary
prim with `Item_flags::content` clear - that is what USD's class abstraction
means, so the render, pick and shadow filters leave it out - and is reported in
`Usd_data::class_prototypes` with its stage path and the path of the class prim
holding it. The prototype is parented where the class prim's own holder is,
because `erhe::usd` cannot make the Style item; the caller moves it under the
Style, which is what gives it the path the stage spells. A reference into a
prototype clones it, and the clone carries `content` again. A `class`
descendant of a class prim is a class of its own.

`read_layer_composition()` walks the composed layer once, before the prims are
converted, and fills two things:

- `Usd_data::classes`, one `Usd_class_prim` per `class` prim: its stage path,
  its name, its `inherits` targets as absolute prim paths, its authored
  opinions in the same neutral name / text form an `over` prim's are read in,
  and the classes it holds. Every descendant of a class prim is itself a
  class, so a class holding classes is a scope of styles; a `def` descendant
  is a prototype rather than a class. The layer keeps its top-level prim specs in a hash map and the
  ascii reader fills no ordering metadatum for a layer, so the top level is
  read in name order; the children of a prim spec keep the order the layer
  spells them in.
- `Usd_data::prim_inherits`, one entry per non-class prim that authors
  `inherits`: the erhe item the prim became, its stage path and the targets.
  A material prim is one of these, so a `Material` prim can name a class too.

The list-edit rule is the one the arc reader repeats, over target paths.
`erhe::usd` creates no item for a class: it cannot name `editor::Style`, so
the caller makes the Style items, applies the values with
`erhe::scene::apply_property_values` and sets the styles.

### Point instancers

A `PointInstancer` prim is expanded into prims
(doc/erhe/usd_compatibility_design.md S1). The prim itself is an
`erhe::scene::Point_instancer` - a boundable prim, which is what USD's
`UsdGeomPointInstancer` is - carrying its own transform, and below it:

- every prototype the prim's `rel prototypes` names, converted where the file
  put it and held abstract with `Item_flags::content` clear, the way a class
  prim's prototype is;
- one child `Xform` per instance, named `<prototype name>_<index>` (or
  `<prototype name>_<id>` when the prim authors `ids`), carrying the instance
  transform and an INTERNAL reference to its prototype - an entry of
  `Usd_data::references` with an empty asset path. The caller instantiates it
  the way it instantiates every other arc, so every instance of one prototype
  shares one prefab template and the clones share their GPU primitives.

`Usd_data::point_instancers` records what the expansion made: the instancer
item and its stage path, the prototype paths, and one entry per instance with
its prototype index and its transform. The transforms come from LightUSD's own
`ComputeInstanceTransformsAtTime` at the default time, so the composition is
USD's (scale, then orientation, then position) and an `invisibleIds` /
`inactiveIds` entry is skipped.

The instance prims are the only record of `positions`, `orientations`,
`scales` and `protoIndices`: a save recomputes all four from them - the first
three from their local transforms and the fourth from the prototype each one
references - so an instance the user moved, deleted, duplicated or reordered
persists and no copy of an array can drift out of step with the tree.
`erhe::scene::Point_instancer` therefore holds no array of its own.
`orientations` and `scales` are written when any instance needs them, so an
instancer of plain translations stays as compact as the file that authored it.

Which prototype an instance references is read off its first composition
arc: the arc target ends with the prototype's path below the
instancer (`Prototypes/teapot`, `Pawn`), longest match first. An instance
whose arc names none of the instancer's prototypes is one warning and is not
written.

`rel prototypes` is written from the tree: the prims below the instancer that
carry no content, in tree order. That is exactly what the load holds abstract,
so the two agree - and it is why the load remaps the authored `protoIndices`
onto the tree order rather than keeping the relationship's. A prototype the
stage does not answer for is one warning and its instances are left out; a
prototype the instancer does not hold is one warning saying that a save
relocates it under the instancer.

An instance whose `protoIndices` entry names no usable prototype - an index
past the composed `prototypes` list, or a prototype the stage does not answer
for - instances nothing, and the instancer reports how many of its instances
that was in one warning naming the prim. The count is what makes a composition
defect legible: an instancer whose `prototypes` is composed from several
layers loses instances silently when a target is dropped, one per authored
index rather than one per file, and the whole loss reads as a smaller scene.

The prototype's own arcs are instantiated where the prototype sits, so the
prim keeps them and a save writes them back, but the content they bring in is
held abstract with the rest of the prototype - only the instances' clones of
it draw. The editor tells an instance from a prototype by those two facts: an
instance is a content child of the instancer carrying a composition arc, and
a prototype is an abstract one.

Not carried: time-sampled instancer arrays (the arrays are read at the default
time), `velocities` / `accelerations` / `angularVelocities`, per-instance
primvars, and `ids` beyond naming the instance prims. erhe draws one instance
per prim - there is no GPU instancing - so a large instancer costs one draw
per instance over one shared set of GPU primitives.

### Brush prims

A brush is editor state a USD file carries as a prim of its own type
(doc/erhe/usd_compatibility_design.md E4a): `def Brush "<name>"` where the brush sits
in the tree, holding `erhe:Brush:density` and `erhe:Brush:normal_style` custom
attributes, a `material:binding` to the material a placed instance gets, and
its geometry as a child `def Mesh "geometry"` written with
`subdivisionScheme = none`, so a viewer without erhe sees a prim of unknown
type with a mesh below it. The spellings are `usd_impl.hpp` constants, which
the reader and the writer share.

The same composed-layer walk that takes the class prims records a `Brush`-typed
prim into `Usd_data::brushes`: the stage path and name, the density and the
normal-style token pulled out of the neutral value list, the absolute path the
`material:binding` names, and every other authored opinion in the neutral
form. The geometry follows once the meshes are converted - the child mesh is
converted the way every other mesh of the file is, and its geometry is taken
off the first primitive. The scene conversion stops at a `Brush` prim the way
it stops at a class prim, so the brush geometry is no mesh of the scene and
the prim becomes no `Typed` item; a `Brush` prim without a `geometry` child is
one warning and no brush record. `erhe::usd` creates no item: the caller makes
the editor Brush at the path the prim has.

### Node graphs

A node graph is a `NodeGraph` prim carrying the custom attribute
`erhe:graph:format`, which is the marker that says the network is erhe's
(doc/erhe/usd_node_graphs.md). A `NodeGraph` without it is a foreign
shading network and is left to the material conversion. The marker's token
says which kind of graph it is: `erhe_texture_graph` for a texture graph and
`erhe_geometry_graph` for a geometry graph, spelled the way the glTF
`ERHE_node_graphs` `format` field spells them. Each node of the graph is a
generic `Shader` child whose `info:id` is the factory type name the caller
makes the node with, under the namespace prefix the format names -
`erhe:texture:` or `erhe:geometry:`, which `node_graph_node_id_prefix` is the
one place that pairs the two - carrying its editor position as
`custom float2 erhe:ui:position`, and each link is an attribute connection.
The format is read before the children for that reason. The tokens are
`usd.hpp` constants, the caller names them too; the rest of the spellings are
`usd_impl.hpp` constants, which the reader and the writer share.

- A geometry graph carries its evaluated geometry as a child
  `def Mesh "result"` written with `subdivisionScheme = none`, the way a brush
  writes its geometry, so a viewer without erhe sees what the graph makes. The
  child is converted the way every other mesh of the file is and its geometry
  is taken off the first primitive into `Usd_node_graph::geometry`; the scene
  conversion stops at the graph prim, so the result is no mesh of the scene.
  A reload rebuilds the graph from the nodes and re-evaluates it, and reads
  the child mesh only when the graph carries no node. A texture graph has no
  such child, and a geometry graph that has evaluated nothing hands the writer
  none, which writes none.

- The `inputs:` / `outputs:` properties of a node are read by one rule: an
  `inputs:` attribute carrying a value is a parameter, an `inputs:` attribute
  carrying a connection or nothing at all is an input pin, and every
  `outputs:` attribute is an output pin. So a pin without a link is still in
  the file, as the typed attribute alone.
- A parameter travels as its USD type and the USD literal spelling of its
  value (`float` `1.5`, `int` `3`, `bool` `true`, `float2` `(1, 2)`,
  `color3f` / `color4f`, `float3` / `float4` for a tuple that is a quantity
  rather than a color). A `token` and a `string` are the exception: they
  carry their own text, with no quotes around it, so a text of any content
  crosses verbatim in both directions and the USDA quoting and escaping stays
  inside `erhe::usd`. `erhe::usd` knows no node vocabulary: the caller decides
  which USD type a parameter takes, and the writer authors exactly the
  (type, text) pair it is handed. A value with no USD form - a gradient, a
  curve - travels as its text in a `string`, one rule for both: the editor
  hands over the nested value's JSON text as it stands, quotes included, and
  the writer escapes what the file format asks for. The editor's read side
  parses such a text strictly as JSON first and reads a text that parse
  rejects as the older spelling that puts single quotes in place of the
  value's own double quotes, so a file written in either spelling loads.
- The graph's own `outputs:<pin>` connections are its interface outputs: the
  value a material can name. A `UsdPreviewSurface` input connected to one is
  recorded in `Usd_data::material_graph_bindings` as (material, slot, graph
  path), keyed the way a texture binding is, and the writer connects a slot
  named in `Usd_save_arguments::material_graph_bindings` to the graph's first
  interface output instead of writing a `UsdUVTexture` for it. The baked image
  is not written: a graph loads born dirty and the first evaluation re-bakes
  it.
- The same composed-layer walk that takes the class prims records a marked
  `NodeGraph` into `Usd_data::node_graphs`, and the scene conversion stops at
  the prim the way it stops at a `Brush` prim, so no node becomes a scene prim.
  A `Shader` child whose `info:id` is not under the prefix its graph's format
  names is one warning and no node, and the links into it are dropped with it,
  as is a connection that leaves the graph.
- A `UsdPreviewSurface` input wired to a graph output is an input Tydra
  resolves to no `UsdUVTexture`: the `tksuoran/LightUSD` fork leaves such an
  input at its schema fallback and warns, naming the input and the connection
  target, so the stage is built from the composed layer as it stands and the
  material converts with the rest of its inputs. The caller binds the slot to
  the rebuilt graph asset, which is what supplies the input's value. This holds
  for a graph in a `.usdz` archive too - the conversion reads the wiring the
  same way there.
- `erhe::usd` creates no graph asset: the caller rebuilds it from the record,
  and hands the writer one `Usd_save_node_graph` per graph prim. Being named
  in that list is what makes an item a graph prim to the writer - a graph
  carries no class token of its own, the way a brush does - and the node prims
  are named by the identifier rule and the M2 sibling-unique rule, in the
  record's order, so a second save spells the same file.

### Variant sets

A variant set is resolved in composition, and LightUSD composes nothing, so a
variant contributes nothing to the composed prim: the `variantSet` blocks are
read off the composed layer's own prim specs the same walk takes the class
prims from - so a set any layer of the stack authors is in the table - and the
reader is what applies the selection
(doc/erhe/usd_compatibility_design.md X4). Material bindings, property opinions and
the prims a variant adds are all carried.

The prims come across at load: `load_stage` copies the `def` children of every
variant block into the prim carrying the set - `hoist_variant_prims`, on the
composed layer before it is built into a stage, so Tydra and everything
downstream see ordinary prims - and gives each the sibling-unique name of the
M2 rule,
because two variants of one set are free to author the same name and the tree
is not. The prims of the variant that is not selected are marked
`active = false`, which prunes each one and its subtree from the render, the
pick and the simulation the way USD's own `active` does (X2). So every
variant's prims are in the tree whichever variant is selected, and a switch is
a property write like every other one rather than a rebuild of the tree.
`Stage::Impl::variant_prims` records what was hoisted where, and `Usd_variant`
carries it as `prims`: the name below the carrier and the name the file gave
it. A `def` the hoist does not reach - one below an `over` child of a variant,
or any of them in a `.usdz` archive, whose asset paths resolve through the
archive rather than the file system - is counted for the set instead.

`Usd_data::variant_sets` holds one `Usd_variant_set` per set: the erhe item
the carrying prim became, the prim's stage path, the set name, the block the
set is declared inside, one `Usd_variant` per variant, and the selection.

A `variantSet` a variant block itself declares is a set of the same prim,
tabled beside the set that carries the block and naming it
(`enclosing_set_name` / `enclosing_variant_name`, both empty for a set the
prim declares itself); nesting repeats, and an enclosing set is free to be a
nested set of its own. Such a set's blocks are read off the enclosing block's
spec, and they contribute only while that block is the selected one: their
prims are hoisted like any other but are active only when every block of the
chain is selected, their opinions and bindings are applied only then, their
arcs are counted for the set otherwise, and nothing of an unselected branch is
captured as a base value - a switch of the enclosing set is what brings the
inner set in. A carried selection names a nested set the same way it names a
top-level one, so `load_stage`'s validation looks for the set among the prim's
own and among every set its blocks declare.

The selection is resolved in the LIVRPS order by
`resolve_selected_variant_name`, which the hoist and the reader both call: the
`variants` selection a composition arc carried into this load, then the
`variants` metadatum of the block a nested set is declared inside, then the
prim's own `variants` metadatum, then the first variant when none names one. A prim that
references or payloads a target may author `variants` for the sets the target
declares, and USD resolves that selection stronger than the target's own, so
two carriers of one target prim compose two different prim trees.
`Usd_load_arguments::variant_selections` is how a caller loading a target for
one such carrier hands the selection in: `root_prim_path` is the stage path of
the prim the arc targets, and each entry names a variant set of a prim at a
path relative to it, an empty path being that prim itself. An arc that names
no prim path targets the layer's `defaultPrim`, and a caller cannot know which
prim that is before the file is read, so it leaves `root_prim_path` empty and
`load_stage` fills it in from the layer's metadata - before it validates or
hoists anything, so the root is resolved once and the stage records it. A
layer that declares no `defaultPrim` keeps the empty root, which is the stage
itself: a relative path is then the stage path without its leading '/'.
`load_stage`
validates the entries against the layer the prims come from - the prim must
exist, declare the set and hold the variant, and each entry that fails is one
warning and is dropped - and records what it kept on the stage, which is what
the hoist and the reader both take, so an entry is checked once. A
`convert_stage` of a stage `load_stage` was given no selection for selects
nothing of its own.

A `Usd_variant` carries two things. Its `bindings` are the
`material:binding` relationships it authors, each as the M1 path of the bound
prim below the carrying prim and the absolute stage path of the `Material`
prim. A path a variant authors names the prims of its own chain of blocks by
the names the file gave them, and the hoist's M2 rule renames one whose name
another variant claimed first, so the first segment below the carrying prim is
resolved through the prims that chain hoisted: the `Look` of the selected
block is `Look_1` in the tree when another block took `Look`. Its `overrides` are the property opinions it authors, recorded exactly
the way an `over` below a reference carrier is (X2): one
`erhe::scene::Instance_override` per path, an empty path being the carrying
prim itself, holding the `erhe:Owner:name` custom attributes, `visibility`,
`purpose`, the `active` metadatum and the authored xformOps in the neutral
name / text form. `material:binding` is never among the values - `bindings`
is what carries it, so nothing binds a material twice - and only the `over`
children of a variant contribute opinions: a `def` child is a prim of the tree
carrying its own attributes.

A variant block authors composition arcs of its own, and only a selected
variant contributes them, so the arcs of the selected variant of every set are
part of what the prim carrying the set holds: `read_prim_references` resolves
them off the layer's own variant block after the prim's own list ops - the
prim's are the stronger opinion - and every `Usd_reference` names the
`variant_set` and `variant_name` it came from, empty for an arc the prim
authored itself. The same arcs are on `Usd_variant::references`, which is what
lets a save put them back inside their block. A prim carries one list of arcs
and not one per variant, so the arcs of an unselected variant are counted in
`unsupported_opinion_count` instead.

The `def` children a variant block authors are the variant's own content, not
an edit made over someone else's structure, so a prim carrying both a
reference and a variant set converts them: the reference-structure rule that
drops a typed `def` below a referencing prim does not apply to a hoisted one,
and the carrier converts exactly its hoisted children while its arcs supply the
rest.

`Usd_variant_set::base_values` is what the prims held for every path and
property name any variant of the set authors, read before the selected
variant's opinions were applied. It is read through the same
`erhe::scene::find_override_property_target` the application uses, so a value
of an applied API schema is read off the prim itself and put back there,
and a `Draw_mode.<property>` name a variant authors is a value of the prim
whichever variant is selected. A property with no local value there is a
`cleared` entry, so putting it back clears rather than writes. This is what
a switch to another variant restores first: a property the chosen variant
leaves unsaid goes back to what the file authored outside the variant blocks.

`unsupported_opinion_count` is what stays uncarried, reported once for the
set: a property the value reader has no place for, and a `def` prim of a
variant the hoist did not reach. An override whose path reaches no prim of the
tree is dropped when the base values are captured, and counted the same way.

An opinion or a binding whose path a composition arc still owes is the
exception. erhe composes no arc: the caller instantiates each one after the
load returns (doc/erhe/usd_compatibility_design.md C6), so a path this tree cannot
reach is not a path that names nothing. Such an entry is moved onto the
variant's `pending_overrides` / `pending_bindings` instead of being applied,
dropped or counted, and the caller applies it once the arcs are in the tree,
resolving the path through the clone of every carrier it crosses and
capturing the base value there. The test is the path itself: the prim
carrying the set, or a prim the path crosses, authors arcs of its own. Every
variant is triaged, not only the selected one, because the caller carries the
pending entries into the scene's variant table for a later switch. A path
that crosses no prim authoring arcs stays dropped and counted, which is what
`test/data/variant_pending_opinions.usda` holds both of.

A carried selection names a variant, and two blocks of one set are free to
declare a nested set of the same name holding variants of their own, so
`load_stage` validates the selection against every set of that name the prim
declares - its own and the ones its blocks declare, at any depth - and keeps
the selection when any of them holds the variant. Validating against the
first set of the name alone dropped the `shadingVariant` selection of
`full_assets/Teapot/DrawModes.usd`, whose `modelVariant` blocks each declare
a `shadingVariant` with different variants.

The reader then binds the selected variant's materials itself: a binding at a
`Mesh` prim's path covers the mesh's primitives that the same variant does not
bind by subset, and a binding at a `GeomSubset` path covers that subset's
primitive. Tydra converts the materials the composed stage's meshes bind and no others,
so a `Material` prim only a variant binds - or one no mesh of the file binds at
all, which is every material of a file whose meshes live in another layer -
would reach the tree as nothing. Every `Material` prim of the stage is wanted:
a material is a prim of the erhe tree (U4) and a reference into the file is
what gives it its meshes, so the `Material` prims the render-scene conversion
left out are converted one by one with
`RenderSceneConverter::ConvertMaterial` and appended to the render scene
before the materials are converted. The converter is handed the render
scene's texture and image lists for those conversions and they are taken back
after, so an id `ConvertMaterial` reports is an index into the render scene as
it stands and nothing has to be moved afterwards. That is what the converter's
own caches require: `imageMap` and `textureMap` outlive the conversion that
filled them, while `ConvertToRenderScene` moved the arrays they index into the
render scene, so a material reading an image an earlier material already read
- two materials of one file reading one ARM map, which
`full_assets/Teapot/Teapot_Materials.usd` authors once per `modelVariant`
block - is handed the id of the image already in the scene, and only a file no
material read yet makes an entry the extra conversion adds. Shifting those ids
by the scene's size instead pushed the reused ones past the end of the image
list, and the material then had a texture Tydra reported but no image: its
`metallic` and `roughness` kept the connected texture's scale of one while no
image reached the slot, which is a white fully-metallic surface - near-black
under a single light.

How a bound texture is sampled and how its texels are read comes across with
it:

- `inputs:wrapS` / `inputs:wrapT` become the slot's `wrap_u` / `wrap_v`.
  `repeat` and `mirror` map onto the erhe address mode of the same name;
  `clamp`, `black` and the `useMetadata` default all become clamp-to-edge,
  because erhe has no border color, so `black` samples the edge texel rather
  than transparent black.
- A `UsdTransform2d` feeding the texture's `st` becomes the slot's rotation,
  offset and scale. USD composes `in * scale`, then the rotation, then the
  translation, which is the order the erhe slot transform applies, so the
  three values map across unchanged apart from the degrees USD spells the
  rotation in.
- A connected UsdPreviewSurface input takes its value from the texture, so
  the erhe factor - which the shader multiplies the texel with - is the
  texture's `inputs:scale`, on the channel the surface reads that input
  through, and never the plain value the connected input still carries. That
  is what makes a textured `emissiveColor` visible: erhe's emissive factor is
  zero by default, so an emissive texture without it renders black.
- The normal slot carries the texel decode itself:
  `inputs:scale` and `inputs:bias` become `Material::normal_texture_decode_scale`
  and `normal_texture_decode_bias`, which the shader applies as
  `texel * scale + bias`.
- A `bias` on any other slot, and a `scale` on a slot with no factor, is one
  warning naming the material and the input.

A texture packed inside a `.usdz` is read out of the archive: LightUSD takes
only the root layer out of the package when it opens the stage, so the import
reads the archive a second time (`ReadUSDZAssetInfoFromFile`) and hands the
entry's bytes over in `Usd_image::bytes`. A packed image has no file of its
own, so `Usd_image::path` names no existing file and the bytes are the only
source; the caller decodes them with the memory overload of
`erhe::graphics::Image_loader::open`.

The archive key is the packaged asset path exactly as the file authors it,
relative to the archive root and directory components included, so a texture
packed under `0/` is the entry `0/texture.png` (a leading `./` is not part of
the key). The converter reads no texel, so it never tries to open that path;
its identifier is what reaches `convert_images`, which looks the entry up.

Not yet imported: blend shapes, animation clips, volumes, a `.mtlx` document
as an asset, and texture filter state.

### Skinning

UsdSkel poses a bound point as `skelLocalToWorld * sum_j w_j *
jointSkelSpace_j * inverse(bind_j) * geomBindTransform * p`, and the mesh's
own transform plays no part; erhe's `Joint_buffer` poses it as `sum_j w_j *
world_from_joint_j * inverse_bind_j * p`, the glTF rule. The two agree when
every joint is a prim whose world transform is `skelLocalToWorld *
jointSkelSpace_j` and the mesh's inverse bind matrix for joint `j` is
`inverse(bind_j) * geomBindTransform` (doc/erhe/usd_compatibility_design.md K1), so
the conversion builds exactly that.

- A `Skeleton` prim is a transformable prim of the tree carrying the authored
  `Skeleton` token, the way a generic `Model` prim carries its own. The
  `SkelRoot` stays the `Typed` prim it is: it carries no transform of its own
  and encapsulates nothing erhe needs.
- Each entry of the skeleton's `joints` is an `erhe::scene::Xform` prim under
  the skeleton along the joint path, so `Bone_1/Bone_001_1` is `Bone_001_1`
  under `Bone_1`, and its local transform is the joint's `restTransforms`
  entry. A joint is a prim of the erhe tree rather than a row of an array,
  which is what lets a joint channel of an animation drive it the way it
  drives any other prim.
- A skinned `Mesh` prim names an `erhe::scene::Skin` whose joints are those
  prims in `joints` order, whose pivot is the skeleton prim and whose
  `inverse_bind_matrices[j]` is `inverse(bind_j) * geomBindTransform`. That
  depends on the mesh's own `geomBindTransform` alone, so the meshes one
  skeleton skins through the same bind transform share a skin and a mesh with
  a bind transform of its own gets a skin of its own. `Usd_data::skins` lists
  them.
- `primvars:skel:jointIndices` / `jointWeights` are vertex-variability
  primvars, so they land on the vertex the USD point became - on the geogram
  vertex for a geometry-normative mesh and on every corner of that point for a
  soup mesh, whose joint indices are uint16; an influence that names a joint
  past 65535 is left out with a warning. erhe carries two sets of four influences per vertex; the strongest
  `4 * set_count` of the `elementSize` USD authors are kept, their weights
  normalized to sum to one, and an `elementSize` above eight is one warning
  per mesh.
- Tydra reorders the skin primvars only when it builds vertex indices, which
  this conversion leaves off, so an influence is addressed by the USD point
  index the way `points` is. Tydra also remaps a mesh-local `skel:joints`
  order onto the skeleton's own, so a joint index is a skeleton joint index.
- A `SkelAnimation` becomes joint channels of the file's one
  `erhe::scene::Animation` ("Time samples" below), targeting the joint prims,
  with translation, rotation and scale per joint. Tydra keys a skeletal
  sampler in the file's time codes, so the channels are divided by
  `timeCodesPerSecond` into seconds exactly as the sampled `xformOp`s are, and
  a `quatf` sample arrives as its four floats in `(x, y, z, w)` order. A
  skeleton with no animation source contributes no channel and its joints stay
  at the rest pose, which is what pxr renders too.

A save writes that model back. `Mesh::skin` is all the writer reads: a skin
names its joints in `joints` order and its pivot, and that pivot is the prim
the `Skeleton` is written on, so `Usd_save_arguments` carries no skin list.
The one exception is the joint channels, which are channels of an
`erhe::scene::Animation` rather than of the tree, so the caller hands the
scene's animations over in `Usd_save_arguments::animations`.

- The prim that is a skin's pivot is written as a `Skeleton` prim - as is a
  prim still carrying the authored `Skeleton` token that skins nothing, then
  with no joint arrays and one warning. Its `joints` are the joint prims'
  paths below it, sanitized segment by segment, its `restTransforms` are the
  joint prims' own local transforms, and its `bindTransforms` are recomputed
  from the skin. A joint is not a prim of the written stage - USD carries it
  as those array entries - so the planning pass leaves the joint prims out;
  a prim the user parented under a joint is written where the joint sits,
  with the joint's local transform composed into it, the way an `import_root`
  container's children are.
- erhe keeps only the product `inverse_bind_j = inverse(bind_j) *
  geomBindTransform`, never the two factors, so the writer picks the split:
  the first skin registered for a skeleton is written through the identity
  geometry bind transform, with `bindTransforms[j] = inverse(inverse_bind_j)`,
  and every further skin of that skeleton keeps those bind transforms and
  carries the difference as its own `primvars:skel:geomBindTransform`,
  `bind_0 * inverse_bind_0`. Reading either back gives exactly the inverse
  bind matrices the skins hold, which is what makes a save a fixed point
  although the file's original bind pose is not kept; UsdSkel poses the mesh
  the same way either split is written.
- A skinned `Mesh` prim applies the `SkelBindingAPI` next to its
  `skel:skeleton` relationship - usdchecker fails a prim that has one without
  the other - and writes `primvars:skel:jointIndices` / `jointWeights` as
  `vertex` primvars indexed by the point index, which is the domain erhe
  carries them in. `elementSize` is the narrowest width that holds every
  influence of the mesh: erhe pads a vertex out to the width of the sets it
  fills and reading a narrower `elementSize` back pads it again, so the
  narrowest width is what makes a second save byte-identical. The weights are
  the normalized ones erhe holds, not the file's own.
- The joint channels of `Usd_save_arguments::animations` are written as one
  `SkelAnimation` prim below the skeleton, which names it in
  `skel:animationSource`. USD keys the translation, rotation and scale of
  every joint of a skeleton on one shared timeline, so the time codes written
  are the union of the times those channels key and a joint no channel
  reaches contributes its rest pose at each of them. The prim is rebuilt from
  the channels rather than written from the tree - Tydra hands the import the
  channels, not the prim, so the tree's `SkelAnimation` prim carries nothing -
  and it keeps the name the file authored. A skeleton no channel drives
  writes neither the prim nor the relationship.

### Time samples

A stage is evaluated at one time code: the root layer stack's
`startTimeCode` when it authors one, else the earliest time any prim of the
stage keys one of the attributes below at - a sample of an `xformOp` or of one
of the attributes "Beyond the transform" names, or the first knot of a `Ts`
spline on one of those - else USD's default time code. That is the time
a viewer opens a stage at, so the pose the import gives the scene is the
reference frame of its clips. Tydra's render-scene conversion, the
`xformOp` stacks and every value the conversion reads use that one time code.

A time-sampled `xformOp` attribute carries its samples on the erhe op
(`erhe::scene::Xform_op::samples`), in the file's own time codes and with the
op's own value type, and `Xform_op::value` is its value at the evaluation time
code. The samples are what the file authored, so:

- The samples win over the attribute's `default`, which is what USD says at
  every time code they reach. LightUSD evaluates an op that carries both at
  its `default` whatever time code it is asked for, so a prim whose stack
  carries samples keeps its stack without the composition comparison above:
  the stack is the authority and the composed matrix is not.
- A save writes the samples back as `timeSamples` beside the value, and
  authors `timeCodesPerSecond`, `startTimeCode` and `endTimeCode` exactly when
  it wrote at least one sampled op, with the range the samples span.
  `Usd_save_arguments::time_codes_per_second` supplies the rate, which the
  caller carries from the load, so a file keeps its own.
- The transform the writer writes for a prim is the one the prim authored -
  `Xformable::authored_parent_from_node_transform()`, the base under the
  animated layer (`doc/erhe/property_system.md` D5) - so a save made while an
  animation plays writes the same stage a save made when it is stopped does.
  A sampled stack is written whatever that transform says: the samples are the
  authority over the stack's composition.

The playable projection of the samples is an `erhe::scene::Animation` - one
per file, named after the file, unless the file says which animations they came
from ("Animation and sequence prims" below) - listed in `Usd_data::animations` and attached
to the content library the way a glTF file's animations are. It holds one
channel per sampled op, keyed in seconds (`time code / timeCodesPerSecond`)
and interpolated linearly, which is what USD does with the time samples of a
floating-point attribute; USD authors no per-attribute interpolation for a
reader to pick another one from. A `rotate*` op's Euler samples and an
`orient` op's quaternions both become a quaternion rotation channel, with the
sampled quaternions kept on one hemisphere so the interpolation never takes
the long way round.

erhe applies a channel by writing the component into the target's TRS, so a
stack the channels can drive op by op is one whose composition is that TRS: at
most one `translate`, one rotate and one `scale` op, in that order, none
inverted and none suffixed. A stack outside that - a sampled `transform` matrix
op, a pivot pair, an op order like `[orient, translate]`, two ops of one kind -
is baked instead (`bake_stack_animation`): at the union of its ops' sample
time codes the whole stack is posed (each op at its interpolated value, a
matrix op at its earlier sample) and composed, and the matrix decomposed into
translation, rotation and scale becomes three channels - exact at every
sample, linear between them. One info line per prim names the reason. The
samples still travel through a save either way.
An edited clip writes back into the ops. A save is handed the scene's
animations in `Usd_save_arguments::animations`, and for every prim whose stack
carries samples it asks whether the channels driving that prim still key the
projection of those samples - the same key times, at `time *
timeCodesPerSecond`, and the same values, to within one part in 1e5. They do
for a clip nothing edited, and then the authored samples are what the save
writes, so a file a save only passed through stays byte for byte what it was.
They do not for an edited clip, and then the op's `timeSamples` are derived
from the keys: one sample per key, at the key's time code and in the op's own
value type and precision. USD interpolates the samples of a floating-point
attribute linearly and authors no per-attribute interpolation, so a channel
erhe holds as `STEP` or `CUBICSPLINE` writes its keys and reads back `LINEAR`.
The samples of `visibility` hold and read as `STEP`.

A stack the channels drive op by op takes the keys of the channel driving each
op. A baked stack takes the composed pose instead: at each key time the pose
the three channels ask for is solved into the stack left to right, each op
taking what its type can hold of what is left to account for - the translation
column, the column lengths, the orthonormalized basis, the whole matrix for a
`transform` op - and the rest travelling on to the next op. An op the
write-back may not touch, an inverted or suffixed one (a pivot pair) or one
the file authored a single value for, keeps that value and takes its part out
all the same. What is left after the last op has to be the identity: when it
is not - an edit a pivot pair cannot pivot into, a rotation a single-axis
`rotateX` cannot turn - the prim keeps its authored samples and one warning
names it.

An edit and playback are independent: playback holds its pose in the animated
layer (`doc/erhe/property_system.md` D5) while the keys hold the edit, so a save
made while a clip plays writes the same samples a save made after stopping
does.

A `UsdSkel` `SkelAnimation` contributes its joint channels to this same
animation ("Skinning" above).

#### Beyond the transform

A closed list of attributes beyond the `xformOp`s travels the same way, each
one an attribute the static conversion already reads one erhe property from,
so the samples and the pose the import gives the scene say the same thing:

| prim | attribute | erhe property |
|---|---|---|
| a UsdLux light | `inputs:color` | `Light.color` |
| a material's `UsdPreviewSurface` | `inputs:diffuseColor` | `Material.base_color` |
| a material's `UsdPreviewSurface` | `inputs:roughness` | `Material.roughness` |
| a material's `UsdPreviewSurface` | `inputs:metallic` | `Material.metallic` |
| a material's `UsdPreviewSurface` | `inputs:opacity` | `Material.opacity` |
| any prim | `visibility` | `Item_base.visible` |
| a UsdLux light | `inputs:colorTemperature` (with `inputs:enableColorTemperature`) | `Light.temperature`, Kelvin |
| a material's `UsdPreviewSurface` | `inputs:emissiveColor` | `Material.emissive` |
| a material's `UsdPreviewSurface` | `inputs:ior` | `Material.ior` |

The static and sampled paths share the conversions in
`erhe_usd/usd_conversions.hpp`. A computed channel has a key at each sample
time of its source attributes. Each source without samples holds its static
value. USD interpolates the source attributes and erhe interpolates the
converted value, so a nonlinear conversion can differ between keys.

| USD attributes | erhe channels | conversion |
|---|---|---|
| a light's `inputs:intensity` and `inputs:exposure` (stops) | `Light.intensity` | intensity times `exposure_from_stops()`; a save writes the combined value as `inputs:intensity` |
| a spot light's `inputs:shaping:cone:angle` (degrees) and `inputs:shaping:cone:softness` | `Light.outer_spot_angle`, `Light.inner_spot_angle` (radians) | `spot_angles_from_cone()`: outer = angle, inner = outer * (1 - softness); a save writes both attributes at every key time of either channel, softness = 1 - inner / outer |
| a camera's `focalLength`, `horizontalAperture`, `verticalAperture` | `Camera.fov_x`, `Camera.fov_y` | `fov_from_aperture()`, 2 atan(aperture / 2 focalLength); a save keeps the fixed focal length and keys the aperture as `aperture_from_fov()` |
| a camera's `clippingRange` (`float2`, near and far) | the near and far plane of the camera's projection (perspective or orthographic, as the static value) | none; a save writes the pair at every key time of either plane |
| a camera's `exposure` (a stop) | `Camera.exposure` (the multiplier) | `exposure_from_stops()` and its inverse; a save leaves a clip with a key of zero or less unwritten and says so |

The samples are read raw off the composed layer's prim spec: LightUSD
evaluates an attribute carrying both a `default` and samples at its `default`
whatever time code it is asked for, so the schema value is the pose at the
evaluation time code and the layer is the authority on the keys. A blocked
sample is skipped, and samples of a value type erhe has no counterpart for
cost one warning and leave the attribute unanimated. Each attribute becomes
one more channel of the file's animation, keyed in seconds and interpolated
linearly. erhe's roughness is anisotropic and a `UsdPreviewSurface` roughness
is one number, so each sample fills both components; `visibility` becomes the
boolean `visible`, which has nothing between two keys and so holds the
previous one (`doc/erhe/scene.md`, "Animation playback").

A save writes these attributes' `timeSamples` from the clip's keys alone -
there is no authored-sample record beside them, unlike `Xform_op::samples` -
one sample per key, at `key time * timeCodesPerSecond` and beside the default
the writer already wrote from the item's own value. The samples extend the
same `startTimeCode` / `endTimeCode` range the sampled `xformOp`s do. A
channel driving any property outside the table is not written; one warning per
animation names every channel the stage holds no keys of ("Animation and
sequence prims" below). A channel of the other projection's
field of view or clip planes, or a spot angle channel on a light that is not a
spot light, is named in one warning too. The orthographic extents, a sampled
orthographic aperture and a sampled light `inputs:exposure` are not carried.

Not carried: time samples on any attribute other than those above, an
`xformOp` or a `SkelAnimation` array.

#### Animation and sequence prims

The stage holds one set of time samples per attribute, and no word on which of
several animations they came from. A save of a tree that holds an
`erhe::scene::Animation_sequence`, or of more than one animation, therefore
writes each animation of the tree as a prim where it sits; a single animation
with no sequence is written as its samples alone.

```
def Animation "Walk"
{
    def Animation_channel "channel_0"
    {
        custom string erhe:Animation_channel:property = "intensity"
        custom rel erhe:Animation_channel:target = </World/Lamp>
    }
}
def Animation_sequence "Main"
{
    custom float erhe:Animation_sequence:frame_rate = 24
    def Animation_track "track_0"
    {
        custom bool erhe:Animation_track:muted = 0
        custom string erhe:Animation_track:name = "Body"
    }
    def Animation_clip "clip_0"
    {
        custom rel erhe:Animation_clip:animation = </World/Animations/Walk>
        custom float erhe:Animation_clip:start = 0
        custom int erhe:Animation_clip:track = 0
    }
}
```

- An `Animation` prim names the samples that are its own, by the prim and the
  erhe property, and holds no keys. The first animation of
  `Usd_save_arguments::animations` that drives a property owns its samples. The
  samples a load makes beside them - the other components of a prim's
  transform, the other joints of the skeleton, the other half of a converted
  pair - belong to the same animation. A joint is named by its path below the
  `Skeleton`.
- Every channel without samples of its own is named in one warning per
  animation: a second animation of the property, a property with no attribute,
  and a transform whose prim has no sampled `xformOp` of it. The animation keeps
  its prim, an empty one too.
- An `Animation_sequence` prim has its own values as `erhe:` attributes and its
  tracks and clips as child prims, in order. A clip carries every value of
  `for_each_clip_file_value()` (`doc/erhe/scene.md` "Animation sequence"), the
  index of its track, and its animation as a relationship, which two animations
  of one name and a rename do not disturb. Without the relationship the clip is
  one of a missing animation. A float reads back to the same bits; the time
  samples themselves are printed by LightUSD with six digits.
- Another USD reader sees each animation at its own times and no arrangement;
  the save says so in one info line per sequence.

A load shares the channels of the file's animation out to the `Animation` prims
that name them; `Usd_data::animation_stage_paths` holds the prim of each. What
no prim names, such as the samples another tool added, stays in the animation
named after the file, the last of the list. `Usd_data::sequences` holds the
sequences with their arrangements to be judged by the caller
(`Animation_sequence::set_accepted_arrangement()`), which also places both kinds
of item, as it does a brush. A clip without a track is dropped, a relationship
to no `Animation` prim loads as a missing animation, and a value that does not
parse keeps its default; one warning per sequence counts them.

#### Ts splines

A `Ts` spline (`<type> <attr>.spline = { ... }`) is a scalar value source, so
six scalar attributes carry one: `inputs:intensity`,
`inputs:colorTemperature`, `inputs:roughness`, `inputs:metallic`, `inputs:opacity`
and `inputs:ior`. Constant light exposure scales an intensity spline's keys
and tangents. With sampled exposure, the spline is evaluated at the union
of its knot times and the exposure sample times, and the combined values
are interpolated linearly. A spline on another attribute produces one
warning per prim naming it. The attribute keeps its authored `default` or
`timeSamples`. An attribute authoring both samples
and a spline keeps its samples, which is the order USD resolves them in, and
the spline is warned about.

The USDA parser reads a spline into the attribute's own `PrimVar`, beside the
default and the samples, so the reader takes it off the composed layer's prim
spec the way it takes the samples. Its knots become the channel's keys, keyed
in seconds; a knot value is the key's value, and a tangent slope - value units
per time code - becomes erhe's tangent in value units per second by multiplying
by `timeCodesPerSecond`. That is the same convention on both sides: a Hermite
segment scales its tangents by the key delta, which is the delta in time codes
either way.

The interpolation each segment names decides the sampler:

- Segments that are all `held` make a STEP sampler, and segments that are all
  `linear` a LINEAR sampler. Both are exact, and both key the plain value.
- Anything else makes a CUBICSPLINE sampler, keying
  `[in tangent, value, out tangent]` at a value offset of one value, the way a
  glTF cubic channel does. A `linear` segment inside it is exact - a Hermite
  segment whose two tangents are the chord slope is that chord. A `held` or
  `none` segment is not: it gets zero tangents, which eases from one key to the
  next rather than holding, and costs one warning naming the approximation.
- A `bezier` spline is read through its slopes, which is exact when every
  tangent width is a third of its segment - the width at which a Bezier tangent
  is the Hermite tangent of the same slope. Any other width is one warning.
- Dual-valued knots keep the value each knot leaves with, extrapolation other
  than `held` (erhe's own clamp to the end keys) and inner loops are held to
  the end keys, and each costs one warning.

A save writes a CUBICSPLINE channel on one of those four attributes back as a
`hermite` spline of one knot per key, at `key time * timeCodesPerSecond`, with
`held` extrapolation and the key's tangents divided by that same rate. The knot
values beside it are the clip's - no authored spline record stands beside them -
and they extend the same `startTimeCode` / `endTimeCode` range the samples do.
The spline is authored as a property of the light prim or of the
`UsdPreviewSurface` shader node rather than as the schema attribute, which
carries no spline; the default written next to it is the item's own value, or
the first knot when the item authors none, so a reader without spline support
still sees the attribute and its type. A LINEAR or STEP channel writes
`timeSamples` instead, so a spline of `linear` or `held` knots alone reloads as
a plain sampler and saves back as time samples: the same values, spelled the way
erhe keys them.

### Physics

`usd_import_physics.cpp` reads the `UsdPhysics` prims and API schemas of the
composed stage into `Usd_data::physics`, the format-neutral
`erhe::scene::Physics_description` the glTF reader fills too, and into
`Usd_data::physics_prims` beside it, which says where each record sits on the
stage and carries the values the neutral record has no field for. The mapping
is the "Physics" table of `doc/erhe/usd_compatibility.md`; the rules the read
follows are:

- A joint prim and the `PhysicsScene` prim are physics content rather than
  prims of the scene tree: a joint is written below the prim it joins and
  the scene prim is the physics world's gravity, so the conversion leaves
  both out of the tree and the physics record is where they travel. Every
  other physics prim - a body, a collider, a physics material, a collision
  group, a joint-settings prim - is a prim of the tree like any other.
- A prim carrying `PhysicsRigidBodyAPI` is a body, and a prim carrying
  `PhysicsCollisionAPI` is a collider; each becomes one
  `Physics_node_description` naming the prim of the erhe tree it sits on, and
  a prim that is both gets one entry holding both. `physics:rigidBodyEnabled
  = false` and a collider with no body prim above it are static bodies, which
  is an entry with a collider and no motion. Nothing folds here: the entries
  say where the values are, and the physics import folds each body's
  colliders into its compound by scene-graph ancestry, the same code the glTF
  import uses.
- A collider prim of a primitive schema (`Cube`, `Sphere`, `Capsule`,
  `Capsule_1`, `Cylinder`, `Cylinder_1`) is an implicit shape appended to
  `Physics_description::shapes`, with the schema's own dimensions and the
  `erhe:Physics_shape:radius_bottom` / `radius_top` of a tapered one. The
  shapes are Y-aligned and origin-centered on both sides, so the shape record
  carries the schema dimensions as authored - a `Cube size = 1` is a box of
  `1 x 1 x 1` - and the prim's own scale stays on the prim: the shape belongs
  to the prim it sits on, whose transform the physics import applies, which is
  the rule a glTF collider on a scaled node follows as well. That is what
  makes a box of unequal extents (a unit `Cube` scaled per axis, the form the
  writer authors) a fixed point. A prim aligned along another axis is one
  warning. A
  collider prim of any other type - a `Cone` among them - is one warning and
  no collider. A collider prim whose `purpose` is `guide` carries the shape
  and nothing else, so it is listed in
  `Usd_physics::guide_collider_prims` for the caller to take out of the tree
  once the bodies are built; `erhe::usd` removes no prim itself.
- A `Mesh` collider prim names the mesh its prim became, and
  `PhysicsMeshCollisionAPI` `physics:approximation` says whether it is a
  convex hull: `none` is the triangle mesh, `convexHull` the hull, and every
  other approximation is one warning and the hull.
- A body prim carrying `erhe:Node_physics:is_trigger` is a trigger rather
  than a collider: the shapes are the same and the description states them as
  `Physics_node_trigger`, which is the form the physics import builds a
  sensor body from. The flag is the record's own, so it is not one of the
  record's property values.
- The physics material of a collider is the `Material` prim its own
  `material:binding:physics` names, else the one an ancestor up to and
  including its body prim binds. The collision filter of a collider is the
  `PhysicsCollisionGroup` whose `collection:colliders:includes` names it or
  names its body prim.
- Angles are degrees in UsdPhysics and radians in erhe: a rotational limit,
  a spherical joint's cone angles, an angular drive's targets and a body's
  `physics:angularVelocity` are converted. A drive's `stiffness` and
  `damping` are per unit of the axis on both sides and travel as they are.
- A prim applying `PhysicsLimitAPI:<axis>` or `PhysicsDriveAPI:<axis>` and
  carrying no joint type is a joint-settings item, one
  `Physics_joint_description` the joints naming it through
  `rel erhe:Joint:joint_settings` share. Instances of identical value
  join back into one erhe limit, the inverse of the writer's one instance per
  axis. A joint prim that names no settings prim gets a settings record of
  its own, from the instances it applies itself and from what its class
  states: `PhysicsRevoluteJoint` and `PhysicsPrismaticJoint` are one limit on
  `physics:axis`, `PhysicsFixedJoint` one limit at zero over all six axes,
  `PhysicsSphericalJoint` the two cone angles on the two axes beside
  `physics:axis`, and `PhysicsDistanceJoint` one linear limit over all three.
- A joint prim's `physics:body0` (its holding prim when it names none) names
  the first body and `physics:body1` the second. erhe takes a joint's two
  frames from two nodes - the joint prim's `body_0` and `body_1` - so each
  frame the prim authors is a node: an identity
  `localPos0` / `localRot0` makes `body_0` the first body's prim,
  and a frame of its own puts it on an `Xform` frame node below that prim
  carrying the frame, named `<joint prim name>_frame0`;
  `localPos1` / `localRot1` and the second body give the connected node the
  same way, with `_frame1`. A prim of that name already sitting below the
  body whose local transform is the frame is that frame node, so reloading a
  file erhe wrote finds the node the write left rather than making a second
  one. A subclass joint's `physics:axis` is an axis of the frame, so a
  `localRot` orienting the axis reaches the limit through the frame node.
- The `PhysicsScene` prim gives `Usd_physics::scene` the gravity it authors.
  USD's fallbacks stand for what it leaves unauthored (a direction of
  `(0, 0, 0)` is the stage's negative up axis, a magnitude of `-inf` is earth
  gravity), so each is reported only when the file authors it.
- Every `erhe:<Owner>:<name>` custom attribute of a physics prim that the
  neutral record has no field for becomes a `Usd_physics_property` of that
  record: the qualified erhe property name and the value as property text,
  for the caller to set through `erhe::property::parse_value`. A material's
  `physics:density` travels the same way.

LightUSD's prim reconstruction keeps an applied API schema's attributes on
the composed prim and drops its relationships, so every relationship of the
mapping is read off the composed layer's prim spec, which carries what the
file spells; the attributes a concrete schema declares (a joint's frames, a
revolute joint's limits, the scene's gravity, a group's `filteredGroups`)
are read from the typed prim struct, and the rest from the prim's generic
property map.


### Draw modes

`read_draw_modes` walks the stage's own prims - `UsdGeomModelAPI` is applied
to a prim rather than defining one - and records a `Usd_draw_mode` for every
prim that applies the schema and for every prim that authors a `model:`
attribute without it, the second with one info line, because usdview honours
the draw mode either way. The record names the stage path, the item the prim
became and the format-neutral `erhe::scene::Draw_mode_description`; the
mapping is the "Draw modes" table of `doc/erhe/usd_compatibility.md`. Every
attribute is read off the composed prim through Tydra's `GetAttribute` and the
`authored_property_names` set that decides authoredness everywhere else, so an
opinion arriving over a reference or a sublayer is read the way a local one
is. A card texture's asset path is resolved against the stage file's own
directory, as an image's is; one packed inside a `.usdz` is named in a warning
and left as the path beside the archive, since the record carries no bytes.

The attributes are draw-mode values of the prim, so a variant block or an
`over` carries one under the name `Draw_mode.<property>` - the spelling
`erhe::scene::find_override_property_target` resolves on the prim. `is_carried_spec_property`
admits them, so a `GeomModelAPI` opinion inside a variant block is a carried
opinion rather than one counted in
`Usd_variant_set::unsupported_opinion_count`. `extentsHint` carries the min
and the max in one `float3[]`, so it reads as the two values
`Draw_mode.extents_hint_min` and `Draw_mode.extents_hint_max` and is written
back from the pair. A value of this family travels in the record's own
vocabulary - erhe's three draw-mode enumerations spell USD's tokens verbatim -
so both the read and the write spell the text themselves rather than asking
the property registry, which the editor owns.


## Export

`usd_export.cpp` writes one `.usda` layer through LightUSD's `SaveAsUSDA`.
`save_usda(const Usd_save_arguments&) -> Usd_save_result` takes erhe content
rather than a `Usd_data` - the caller hands the writer the scene it holds -
and reports failures as values. `sanitize_usd_identifier(name)` is public
because the same spelling rule decides what an item is called on a stage, and
`plan_usd_prim_paths(const Usd_save_arguments&)` runs the write's pass one
alone and hands back each item's planned stage path. A caller that has to name
a prim in what it writes INTO the file (the editor's scene block naming the
prim a geometry graph drives, or the prim a variant selection is on) plans
first, fills its own state with those paths, then hands the same arguments to
`save_usda`, which plans identically and lands every prim where the plan said
it would - the `World` wrapper, the identifier spelling and the sibling-unique
suffix included. The two calls plan the same tree twice; the plan is a walk
over the tree with no file work in it.

### Saving on a worker thread

`Usd_save` is `save_usda` in two steps. Its constructor runs on the thread
that owns the scene and makes every prim of the layer, with all its values
except the vertex data of the meshes; `write()` runs once, on any thread,
adds the vertex data, prints the layer and writes the file. `write()` reads no
scene item, so a scene that changes meanwhile does not change the file. A
second `write()` is refused with an error.

- A mesh prim without its vertex data carries a number in LightUSD's
  `prim_id`, which moves and copies with the prim, and which names the record
  of its geometries or triangle soups and skin influences.
- The names of a mesh's `GeomSubset` prims are taken in the scope of the mesh's
  children before the children take theirs. A primitive that gives no facets
  has no subset in the file.
- That data is shared, not copied: the caller sees to it that nobody writes a
  `Geometry` or a triangle soup until `write()` returns. `Usd_save_arguments`
  outlives the object, which is destroyed on the thread that owns the scene.
- A mesh whose released triangle data does not read back fails the save before
  the file is replaced; `Usd_save_result::error` names the meshes and their
  sources.

### Lost content

`Usd_save_result::warning` has everything the writer reports.
`Usd_save_result::lost_content` is the part of it that a reload does not give
back, one entry each: a prim, a value, a binding or keys that the file does not
have. Each entry names its prim, node or material. In `usd_export.cpp`
`add_loss()` reports such content and `add_note()` the rest, which the file
says another way or the scene has no use for:

- a material rougher along Y than along X: `erhe:Material:roughness` has the
  exact pair;
- a brush without a geometry, which has none to lose;
- a graph value of a type without a USD form, written as a string;
- a graph format without a node id prefix;
- the result geometry of a graph, which the graph makes again;
- keys of the spot angles of a light that is no spot, and of the planes and
  the field of view of a camera's other projection;
- a display color beside vertex colors, which are what the mesh is drawn with;
- the scale of a joint's frame, which a joint does not use;
- a skeleton that skins no mesh: its joints are prims below it, and the arrays
  that a skin would give are left out;
- a transform override on an item without a transform.

One entry names an item with all of its settings that the file cannot hold:

- A property that points to another object, since the reader takes none from an
  `erhe:` attribute; the writer leaves the attribute out. A reference that the
  file stores in another way (a relationship, a binding, a connection) is in
  the table of `native_usd_property_name()`, the one list that decides both.
- An item flag that is set (see "Item flags") on an item whose prim cannot carry
  it: one that is no prim (the root node, an import root, a joint, an instance of
  a point instancer), the clone of an arc's target, which is one prim with its
  carrier, and an item made from a record of its own (a node graph, a texture, a
  physics joint). `report_unwritten_flags()` walks the tree after the prims are
  written, so an item of a new kind is reported too.
- Every value of a joint but its name and rest transform, which the arrays of
  its skeleton hold.

Two items of one prim that author the same value lose nothing, and neither do
keys with another interpolation than linear when there is one key.

### Item flags

A flag of the user (`Property_flags::is_user_flag()`: the locks, `ik_lock`,
`bone`, `foliage_animation`) is a bool attribute like any other erhe property,
`erhe:Item_base:lock_edit`, on a prim of every class. Every such flag goes one
way, so a new one needs no code here.

- Only a set flag is written; an unset one is the default. A flag with
  `Property_flags::set_by_program` (`show_in_ui`, `exclude_from_prefab`,
  `show_debug_visualizations`, ...) is neither written nor reported: the program
  sets it on the items it makes.
- `bone` is left out where a skin marks the item.
- In an instance, a flag that differs from the template's is on the `over` of
  its item, with the value 0 when the template has it
  (`Instance_flag_overrides::collect`). An instance that the editor seals
  writes none.
- A flag that names no property, or has a value of another type, gives a
  warning and the file opens.
- `lock_edit` seals the item when it is read, and values of the item still come:
  `load_usd()` and the editor's functions that finish the items hold an
  `erhe::property::Sealed_write_scope` (`doc/erhe/item.md` "Locks of a loaded
  tree").
- The reader takes the attributes of a prim by name, not in the order of the
  file, so the place of `lock_edit` among them says nothing. Version 0.1.0 has no
  such scope: it reads `lock_edit` and refuses each `erhe:` value of the item
  whose name comes after it.

### Layer content

- Prim layout. The root node is not a prim: an erhe item path excludes the
  root's own name (M1), so the root's children are the stage's top-level
  prims. The prim's `typeName` is the one its erhe class names: an
  `erhe::Scope` writes a `Scope` prim, an `erhe::Typed` writes
  `def <token> "name"` - a typeless `def` when the token is empty - with its
  children and none of its attributes, and a transformable prim writes the
  prim its own class names, each with its own `xformOp`s: an
  `erhe::scene::Mesh` writes `Mesh`, an `erhe::scene::Camera` writes
  `Camera`, an `erhe::scene::Light` writes the UsdLux type its `light_type`
  names (`DistantLight` or `SphereLight`), and an `erhe::scene::Xform`
  writes `Xform`. That is what the importer inverts, so a file round-trips
  without gaining a level. The layer carries the items the file authored plus
  the ones the user created: an item flagged
  `erhe::Item_flags::session_only` - the editor's default camera, injected so
  that a camera-less file has something to render through, and re-injected on
  every open - is left out, so such a file saves back with the top-level prims
  it authored and keeps its own root. A prim of a class that carries no transform gets
  none, and the transform that reached it composes with its children. A mesh
  with one primitive binds its material directly; several primitives become
  one `materialBind` `GeomSubset` each, over the concatenated `points` /
  `faceVertexCounts` / `faceVertexIndices` of every primitive, with the
  primvars written `faceVarying`. Every prim the writer gives a
  `material:binding` - a mesh, a subset, a brush, an `over`, a variant block -
  also applies the `MaterialBindingAPI` in its `apiSchemas`
  (`apply_material_binding_api`, called wherever `bind_material` /
  `add_material_binding` reports a binding written): usdchecker's
  `MaterialBindingAPIAppliedChecker` fails a prim that has the relationship
  without the applied schema. `subdivisionScheme` is always `none`: the
  authored polygons are the mesh. A material is written as a `Material` prim
  where the material sits in the scene tree, holding its
  `UsdPreviewSurface` `Shader`, one `UsdUVTexture` shader per bound slot and
  one `UsdPrimvarReader_float2` for their UVs; those shader prims occupy the
  material prim's namespace, so a prim the user parented to a material is not
  written. Every `Scope` of the tree is written where it sits whatever it
  holds - a content-library folder, a kind scope and an authored `Scope` are
  one kind of prim - so an empty folder is a prim of the layer and the folder
  tree survives a save (doc/erhe/usd_compatibility_design.md E4d,
  doc/editor/content_library_folders.md). A skin and an animation are library
  resources carried by what they drive - the `Skeleton` prim's arrays and the
  skinned mesh's primvars (K1), and the sampled `xformOp`s of the prims an
  animation drives - so the item itself is not written wherever it sits, but
  for "Animation and sequence prims" above. The
  stage names one `defaultPrim`: the single top-level prim, the single
  top-level prim that is not a `Scope` when the folder scopes sit beside it,
  or a `World` `Xform` gathering the top-level prims when the scene has
  several of its own. A top-level `Scope` never forces that wrapper, which is
  what keeps a save from adding a level to the tree it read.
- A prim's transform. A prim that carries the xformOp stack it was imported
  with writes that stack: one attribute per op in the authored value type its
  precision names, the `xformOpOrder` token list carrying the suffixes, the
  `!invert!` flags and a leading `!resetXformStack!`. An empty stack writes no
  `xformOp` at all. Every other prim writes its composed matrix as a single
  `xformOp:transform`, and an identity matrix writes nothing - so a prim erhe
  created is written the way it always was. The stack is used only when it
  composes (within 1e-5) to the matrix being written, which is what keeps it
  out of the two cases where the matrix is not the prim's own: an
  `import_root` container whose transform is pre-multiplied into its
  children, and a stage the importer applied an `upAxis` / `metersPerUnit`
  correction to. erhe keeps every op value in double precision, so a `half`
  op round-trips through the nearest half - the value it was read from.
- Which prims are written. A prim is written when it is scene content
  (`Item_flags::content`), or when it is a resource the file carries or holds
  one below it - a resource prim is shown in the UI and is not content, so
  that widening is what puts a material and the scopes down to it on the
  stage, and it leaves an empty kind scope out of the file. Every resource
  kind travels: materials, styles, brushes and node graphs as prims of their
  own, the physics items as the `UsdPhysics` prims and API schemas they are,
  and the folder tree as its `Scope` prims; a skin rides what it drives rather
  than being written as a prim, and so does an animation outside "Animation and
  sequence prims".
- Two passes. The first decides every prim's stage path - the sanitized,
  sibling-unique name under each parent, and the `World` wrapper when the
  scene has several top-level prims - and records where each material and
  each style landed; the second writes the prims, so a mesh binds its
  material, and a prim names its style's `class` prim, by the path that prim
  actually got. `Usd_save_arguments::materials` is
  the caller's texture index, not a placement list: a material of that list
  which is not a prim of the tree is not written, and a material a mesh
  binds but the scene does not own has no prim, so its binding is dropped
  with one warning naming it (a prefab template's materials live in the
  template's own file, which is what the arc names).
- Values. Only a local value is written (D32). A property the mapping gives a
  USD attribute goes into that attribute (the closed list is
  `is_native_usd_property`, the exact inverse of what the import reads);
  every other serializable local value becomes an `erhe:Owner:name` custom
  attribute whose USD type follows the erhe property type and whose value is
  the D16 `to_string` form. A quaternion travels as a `float4` in erhe's
  `x y z w` order, because that is what the import's parse expects. Bridged
  properties are skipped: the node transform, the item name and the tags have
  a USD form that owns them. `visible` and `purpose` are read from the node,
  which is where the import puts them.
- `doubleSided` of a geometry prim. `Gprim.double_sided` is written into the
  `Mesh` prim's own `doubleSided` attribute when the value is local, which is
  the authored-only rule every native attribute follows, so a prim erhe never
  made double sided carries no `doubleSided` line. `is_native_usd_property`
  lists it under the `Gprim` owner, so it never also travels as an
  `erhe:Gprim:double_sided` custom attribute - except on an `over` prim, which
  is typeless and carries no schema attribute at all.
- Prim `active` metadata (`doc/erhe/usd_compatibility_design.md` X2). The item's
  `active` property is USD's prim `active` metadatum: written through
  `PrimMeta::set_active` when the value is local, so a prim erhe never
  deactivated carries no `active` line, and read back through
  `has_active()` / `get_active()`, which is what says the metadatum was
  authored (metadata has no `authored()` wrapper). It is metadata, not an
  attribute, so it never travels as an `erhe:` custom attribute
  (`is_native_usd_property` lists it). USD prunes the whole subtree of an
  inactive prim; erhe carries that as the derived `Item_flags::active` bit
  rather than as a property value, so only the item's own opinion is
  written. `Prim::IsActive` notes that inactive prims are pruned from
  traversal, but the Tydra render-scene conversion the importer walks does
  not prune them - the item is created inactive, which is what lets the
  opinion round-trip.
- The prim's specifier is the item's `defined` property, and is its own
  carrier - it never travels as metadata or as an `erhe:` custom attribute.
  The importer reads it from the composed layer's `PrimSpec::specifier()`
  (`find_layer_primspec`), never from the stage `Prim`: LightUSD's
  `LayerToStage` copies the specifier into the typed prim struct only and
  leaves `Prim::specifier()` at `Specifier::Invalid`, so every stage prim
  answers `Invalid`. The writer lowers the typed struct's `spec` field from
  `def` to `over` for an item whose `defined` is false, for the same reason;
  `class` prims are Style items (X3) and keep their specifier.
- The name a value is authored under. `native_usd_property_name` is the one
  list of the erhe properties a prim carries in an attribute of its schema and
  of the USD spelling each of them gets (`surface.inputs:diffuseColor`,
  `clippingRange`, `inputs:shaping:coneAngle`, ...); the writer's
  custom-attribute pass asks it whether to spell a value `erhe:Owner:name`
  instead. `get_usd_authored_as` is that question as a public answer, for the
  Properties window's composition-provenance line
  (`doc/erhe/usd_compatibility_design.md` X5); `Native_property_form` says which of
  the two forms the prim being written offers.
- Name sanitizing. `sanitize_usd_identifier` replaces every character outside
  `[A-Za-z0-9_]` with `_` and prefixes `_` to a name starting with a digit.
  Sanitizing can map two distinct item names onto one spelling, so the writer
  then applies erhe's own sibling-unique suffix rule (M2, `<base>_<n>` from
  1). The prim name is the item name: an item whose name needed sanitizing
  comes back under the sanitized spelling.
- Styles and inherits arcs (doc/erhe/usd_compatibility_design.md X3). A style item is
  written as a typeless `class` prim where it sits in the tree, and every prim
  that has a style names that class prim in one explicit `inherits` list op -
  the same way a mesh binds a material, by the path the prim actually got. The
  writer recognizes a style by the class token `erhe::Typed` fixes for it
  (`"Style"`), because `erhe::usd` depends on no editor type. A class prim
  carries no schema, so every one of its values travels as an
  `erhe:Owner:name` custom attribute - `is_native_usd_property` is asked with
  the `custom_attributes` form, which answers only for `visible`, `purpose`
  and `active` - and `visibility` / `purpose` travel as the plain token
  attributes a typeless prim spells them with. The style property itself is
  bridged and so never becomes an `erhe:Item_base:style` attribute; the arc is
  the only thing written. A style whose item is not a prim of the written tree
  - a style of another scene - is one warning and no arc.
- Brushes (doc/erhe/usd_compatibility_design.md E4a). A brush item is written as the
  `Brush`-typed prim of the "Brush prims" section above, where it sits in the
  tree. The writer recognizes a brush by the class token `erhe::Typed` fixes
  for it (`"Brush"`), for the reason it recognizes a style that way, and takes
  what the prim carries from `Usd_save_arguments::brushes` - `erhe::usd` names
  no editor type, so the caller hands over the geometry, the density, the
  normal-style token and the material. `Brush.material` is in
  `native_usd_property_name`, so the material travels as the prim's
  `material:binding` and not also as a custom attribute. The geometry child is
  written by `write_geometry_mesh_prim`, which shares the vertex-array fill and
  the `subdivisionScheme = none` rule with the mesh writer; an erhe geometry
  binds no material of its own, so the child carries no `GeomSubset`. A brush
  prim of the tree the caller did not list is written without its geometry, and
  named in a warning.
- Composition arcs. `Usd_save_reference::variant_selections` is written as the
  carrier's `variants` metadatum for the entries of the empty path and inside
  the `over` prim of its relative path for a deeper one, the `over` being
  authored for the selection alone when nothing else overrides that path. The
  metadatum is merged, never replaced: a carrier is free to declare variant
  sets of its own, whose selection `write_variant_sets` authors into the same
  place.
- Composition arcs. A prim the caller names in
  `Usd_save_arguments::references` is written as the referencing prim it is:
  its own class, name, transform and authored values, plus one explicit
  `references` list op holding its reference arcs and one `payload` list op
  holding its payload arcs, each in the order the caller gave. The prims below
  it are not written - the arcs' targets supply them - so the file keeps the
  instance structure instead of the flattened subtree
  (doc/erhe/usd_compatibility_design.md X1). An arc's `asset_path` is
  `Usd_save_reference::source_path` relative to the file being written, and
  empty when the two are the same file (compared after `weakly_canonical`),
  which is USD's spelling of an internal reference; its `prim_path` is empty
  when the arc names the target's default prim. A child of a carrier that
  names no template counterpart is one the user parented there: it is left out
  too, and the writer names it in a warning - a reference protects its
  structure (doc/erhe/usd_compatibility_design.md, "Out of scope"). `erhe::usd`
  knows nothing of prefabs: the editor
  fills the arcs from the carrier prim's own composition arc record.
- An `over` prim is typeless, so it carries no schema attribute: every value
  of an overriding item travels as an `erhe:Owner:name` custom attribute -
  `is_native_usd_property` is asked with the `custom_attributes` form, which
  answers only for `visible`, `purpose` and `active` - and that is what lets a
  schema-named value of a resource inside an instance travel. A `Material`
  item's `roughness` is `erhe:Material:roughness` on its `over`, because the
  `inputs:` a `UsdPreviewSurface` carries live on the def'd `Shader` prim
  below a `Material` prim, which an `over` of that material does not have.
  The X2 reader reads that form back into the item's local layer.
- What a carrier does write of the instance below it is the overrides its
  items hold (doc/erhe/usd_compatibility_design.md X2), collected through
  `erhe::scene::collect_instance_override_items`, which owns the rule for what
  an override is. The clone of an arc's target prim is the carrier prim itself
  - X1 gives the instance one level more than USD's own composition - so its
  values are authored on the carrier prim, below the carrier's own: an
  attribute both author is the carrier's, with a warning naming it, and a
  transform the target clone overrides is not writable at all, because the
  carrier prim's own xformOps occupy that slot. Every deeper item becomes an
  `over` prim at the path it has below the carrier, with an attribute-less
  `over` for an item on the way down that holds none, so the path exists. An
  `over` is written as a prim with no typeName, which contributes opinions and
  defines nothing: the local values as the same `erhe:Owner:name` custom
  attributes an authored prim carries, `visibility` and `purpose` as the plain
  token attributes they are, `active` as the prim metadatum, an overridden
  transform as the `xformOp:*` attributes and `xformOpOrder` a typed prim
  writes from its `xformOps`, and an overridden material as a
  `material:binding` relationship with the `MaterialBindingAPI` applied. A
  mesh of several groups of facets binds on the `over` of the GeomSubset prim
  of each group, and a mesh of one group binds on its own `over`; a binding
  the clone of an arc's target holds is the carrier prim's own the same way
  its values are. The material is named by the path the writer planned for it,
  which for a material an instance's content supplies is the carrier's path
  plus the path the material has below the arc's target clone - the path the
  composed stage gives it.
- Variant sets. `Usd_save_arguments::variant_sets` names the prim carrying
  each set, its variants with their material bindings and property opinions,
  the block the set is declared inside and the selection; the writer gives the
  prim an `append variantSets` list op, a `variants` selection and one
  `variantSet` block per set the prim declares itself, and writes a set naming
  an enclosing block inside that block - its own list op and selection on the
  block - which is where the reader found it. A binding or
  an opinion of the carrying prim itself is written on the variant, and a
  deeper one on an `over` prim at its relative path, exactly as the X2
  override writer spells them: `visibility` and `purpose` as the native
  tokens, `active` as prim metadata, the xformOps of an overridden transform,
  and every other value as an `erhe:Owner:name` custom attribute. An opinion
  travels as text, so the property registry is what types it again; a name
  that reaches no property, or text that does not parse, is one warning and
  no attribute. The prim's own attributes outside the variants are what the
  writer writes for the state the scene holds today, which the selected
  variant's opinions equal. A prim a variant adds
  (`Usd_save_variant::prims`) is written inside that variant's block as the
  `def` it is, with its whole subtree, under the name the file gave it rather
  than the name it has in the tree, and is not among the plain children of the
  prim carrying the set. Its `active` metadatum is written only for the
  selected variant's prims: a prim of another variant is inactive because its
  variant is not the selection, which USD says by not building the prim at
  all. The composition arcs of a variant (`Usd_save_variant::references`) are
  written as the block's own `references` and `payload` list ops rather than on
  the prim carrying the set, so a file whose arcs a variant authored is a fixed
  point. glTF has no counterpart for any of this: a scene saved to glTF writes
  those prims as plain children with their `active` flags, and the membership
  is lost.
- Item tags become `UsdCollectionAPI` collections on the default prim, one
  per tag, whose `includes` names every prim carrying it.
- `Usd_save_arguments::custom_layer_data` is written verbatim as the root
  layer's `customLayerData`, one string entry per pair, and `Usd_data`
  reports the string entries of a loaded layer back. That pair is how the
  editor carries its own scene state in a USD file.
- Textures. `erhe::usd` decodes nothing and creates no GPU object, so the
  caller resolves each bound slot to a file (`Usd_save_texture`); the path is
  written relative to the `.usda`. A slot with a local texture value the
  caller could not resolve - a generated texture - is left out of the
  network with one warning. Each written `UsdUVTexture` carries the slot's
  wrap modes and its `inputs:scale`: the scale is the erhe factor of the
  surface input the slot feeds (base color and emissive on rgb, roughness on
  green and metallic on blue), and for the normal slot it is the texel decode,
  written with `inputs:bias`. All of them are written whatever the erhe value
  is, because USD's fallbacks are not erhe's and an unwritten value would not
  read back. A wrap value on a slot with no texture has no `UsdUVTexture` to
  ride on and is not written. The texture coordinate a `UsdUVTexture` reads
  is written as the schema's `float2 inputs:st` - the `tksuoran/LightUSD`
  fork types the member that holds it `float2` rather than the role type
  `texCoord2f`, which usdchecker's `ShaderPropertyTypeConformanceChecker`
  rejects; a file that authors the role type keeps that spelling, since the
  parse records the authored type name.

### Physics

The writer takes the physics of a scene as `Usd_save_arguments::physics`: the
same format-neutral `erhe::scene::Physics_description` the reader fills, one
`Usd_save_physics_record` per material, collision filter, joint-settings item
and body naming the prim of the tree that record sits on, and the physics
world's gravity. Where a record's prim lands is the two-pass planner's answer
like every other prim's, so a record's schema is authored on the prim its item
becomes. The rules the write follows:

- A body prim carries `PhysicsRigidBodyAPI`, and `PhysicsMassAPI` beside it
  when the body states a mass, a center of mass or an inertia. A body with no
  motion is a static body, which is the collision schema alone.
  `physics:kinematicEnabled`, `physics:velocity`, `physics:angularVelocity`
  (in degrees) and the erhe-only `erhe:Node_physics:gravity_factor` are
  written only where they differ from the fallback, the authored-only rule
  every native attribute follows.
- A collider whose shape is implicit is a child prim named `collider`
  (sibling-unique) of its body prim: a `Sphere`, `Cube`, `Capsule` or
  `Cylinder` with `purpose = guide`, `PhysicsCollisionAPI` and the schema's
  own dimensions. A box of unequal extents is a `Cube` of `size = 1` with the
  extents as its `xformOp:scale`, the form USD's own physics tooling authors;
  a cubical one is `size = s` and no scale. A tapered capsule or cylinder
  writes the larger radius on the schema attribute and the exact pair as
  `erhe:Physics_shape:radius_bottom` / `radius_top`, so a reader without erhe
  simulates a shape of the right size. A synthesized collider - a shape of a
  compound that no prim of the tree carries - is the same prim with its own
  translation, rotation and scale as its `xformOp`s.
- A body that states a trigger rather than a collider writes the trigger's
  geometry as the same collider prim, each prim a compound trigger names as
  one collider prim below the body, and `custom bool
  erhe:Node_physics:is_trigger = 1` on the body itself: UsdPhysics has no
  schema for a body that detects overlaps rather than colliding.
- A collider whose shape is the prim's own mesh is `PhysicsCollisionAPI` plus
  `PhysicsMeshCollisionAPI` on the `Mesh` prim, with
  `physics:approximation` saying which of the two forms it is. A body whose
  shape was built from a mesh prim below it states that collider as an entry
  of its own, on that mesh prim, so the schemas land where the geometry is and
  the body prim above states its motion alone - the caller's
  `Physics_description` names the prim, and the write puts the schemas where
  the entry says.
- A collider that names a physics material applies `MaterialBindingAPI` and
  writes `rel material:binding:physics` on the prim carrying the collider.
- A physics material is `PhysicsMaterialAPI` on the prim of its record, with
  `physics:staticFriction`, `physics:dynamicFriction`, `physics:restitution`
  and `physics:density`; the combine modes and every other erhe-only value
  are `erhe:Physics_material:` custom attributes, in the USD type the record
  carries. A record whose item is a physics material of its own - the item an
  editor holds, rather than the shading material of a `Material` prim - is
  written as a `Material` prim with no surface output carrying that schema.
- A physics material, a collision filter and a joint-settings item are
  library resources and carry no content flag, so the plan holds them the way
  it holds a material or a brush: each is a prim where it sits, and the record
  names it.
- A collision filter is a `PhysicsCollisionGroup` prim: the three
  `erhe:Collision_filter:` string arrays state the lists exactly,
  `collection:colliders:includes` names the prims of the bodies using the
  filter, and `physics:filteredGroups` names the groups of the scene its
  `not_collide_with_systems` names.
- A joint-settings item is a typeless prim applying one
  `PhysicsLimitAPI:<axis>` instance per axis of each limit - a limit over
  several axes is several instances of one value, which the reader joins back
  - and one `PhysicsDriveAPI:<axis>` instance per drive. Rotational values are
  degrees.
- A joint is a `PhysicsJoint` child prim of the prim it sits on, named after
  its settings item. Each of its two bodies is the nearest prim at or above
  the node holding that side of the joint that carries a body, and each frame
  is that node's transform in its body's space: `physics:body0` with
  `physics:localPos0` / `localRot0` for the node the joint sits on, and
  `physics:body1` with `physics:localPos1` / `localRot1` for the connected
  node. A node that is its body's prim states the identity, which is left
  unwritten. A side with no body at or above it names the node itself and
  states the identity - erhe's constraint reads that side's frame off the
  node's own transform either way. The prim also carries
  `physics:collisionEnabled`, the settings' limit and drive instances inline,
  and `custom rel erhe:Joint:joint_settings` naming the settings prim
  when the settings are a prim other joints share. A frame node is an
  ordinary `Xform` prim of the tree, written where it sits, so the reload
  finds it again.
- The physics world's gravity is one `PhysicsScene` prim below the prim the
  stage names as its defaultPrim, with the direction and the magnitude the
  caller has; a value the caller leaves unset is USD's own fallback.

A collider entry names the prim its shape belongs to, so the guide prims a
load reports in `Usd_physics::guide_collider_prims` are dropped and their
shapes fold onto their body entry before a save - the shape of a collider is
`Physics_shape`, and the mesh a guide prim carries is the tessellation of it
the import built.

### Draw modes

`Usd_save_arguments::draw_modes` is one entry per prim carrying a draw mode:
the item, which the two-pass planner turns into a path, and the description to
author. The writer applies `GeomModelAPI` to that prim and spells exactly the
values the description marks authored, in the schema's own types
(`uniform token`, `uniform bool`, `uniform float3`, `asset`, `float3[]`) -
USD's fallbacks stand for the rest, so a file that authored none keeps none
and a save is a fixed point. A card texture is written relative to the written
file, the way an image is. A `Draw_mode.<property>` opinion of a variant block
is authored as its `model:` attribute inside the block, with the two
`extentsHint` values held and written together; the text is the authored one,
so a card texture opinion keeps the path the file spelled.

### String attributes

A string attribute keeps its exact text over a save and a load. The writer
escapes a quote or backslash at the places LightUSD misreads.

## Dependency

LightUSD (Apache 2.0, C++17, dependency-free) through `CPMAddPackage` in the
root `CMakeLists.txt`, linked as `lightusd::lightusd_static`. The pin is a tag
on the `erhe-fixes` branch of the erhe fork `tksuoran/LightUSD`, which carries
the build fixes, Tydra behavior, USDA parsing and writer type conformance
upstream does not have yet - each one named where the behavior it produces is
described below. The pin is a tag rather than the branch name, so the build
does not move when the branch does, and the fork is dropped once an upstream
release carries the same fixes. `GIT_SHALLOW` is off because a shallow clone
cannot fetch a raw commit id.

Tydra, the composition cache (`LIGHTUSD_WITH_PCP`) and the OpenVDB reader
(`LIGHTUSD_WITH_USDVOL`) are enabled. Every other optional module is off, for
two reasons: none of them is on the path from a USD file to an erhe scene, and
several vendor copies of libraries erhe already compiles.

`LIGHTUSD_WITH_USDVOL` is on only because Tydra's `RenderSceneConverter`
calls `usdVol::ReadVDBFromMemory` unconditionally (`ConvertVolume` in
`tydra/render-data.cc`), so any link that pulls that translation unit needs
the module even though erhe imports no volumes. Without it the link fails with
one `LNK2019` for that symbol - and only for a target that actually calls the
converter, which is why the option can look unnecessary until the first such
link. Turn it off again when upstream guards the call.

### Duplicate symbols

A static link of both libraries would define the same symbols twice where
LightUSD vendors what erhe already builds. Three options remove that before
any rename or fork is needed, and no other duplicate was found - the editor
links with zero `LNK2005` / `LNK1169` in every configuration listed below:

- `LIGHTUSD_WITH_BUILTIN_IMAGE_LOADER OFF` drops LightUSD's `fpng.cpp`; erhe
  compiles fpng into `erhe::graphics`.
- `LIGHTUSD_WITH_MESHOPT OFF` drops LightUSD's vendored meshoptimizer; erhe
  fetches meshoptimizer itself.
- `LIGHTUSD_WITH_ZSTD_COMPRESSION OFF` drops LightUSD's amalgamated `zstd.c`;
  erhe compiles the copy bundled with basis_universal into `erhe::graphics`.
  USDC crate payloads use LZ4, which LightUSD vendors under its own names.

LightUSD's `miniz.c` and `lz4.c` have no counterpart in an erhe build (`spng`
is present in the tree but not built), so they stay.

### Warnings and the C++ standard

erhe compiles with `/W4 /WX` and LightUSD does not; `erhe_target_settings`
applies those flags to erhe targets only, so LightUSD keeps its own. Its
headers are included as a SYSTEM include directory by `erhe_usd` (LightUSD
keeps that directory PRIVATE to its own targets, so it is named explicitly).
`LIGHTUSD_NO_WERROR ON` keeps its self-selected `-Weverything` (any clang,
clang-cl included) from being fatal, and `LIGHTUSD_CXX_RTTI ON` avoids a
`/GR-` that MSVC reports as `D9025` once per translation unit.

Added through `add_subdirectory`, LightUSD sets no C++ standard of its own and
documents that the parent project names one. The erhe root scope names none,
so the root `CMakeLists.txt` sets C++20 around the `CPMAddPackage` and
restores the previous (usually unset) value afterwards. Without it clang-cl
compiles LightUSD at its C++14 default and `core/property.hh` fails on
`std::variant`; naming C++20 on both sides also keeps the vendored `nonstd::`
types, which pick their implementation from `__cplusplus`, at one definition
across `erhe::usd` and LightUSD.

## MCP

The editor exposes `describe_usd_file(path)` (`src/editor/mcp/mcp_server_file_io.cpp`).
The tool is listed in `config/editor/mcp_tools.json` in every build; in a
`none` build it answers with the error `USD support not built
(ERHE_USD_LIBRARY=none)` so a script gets a clear message rather than an
unknown-tool reply.

## Survey of the USD Assets Working Group repository

`doc/agents/usd_wg_assets.md` records what this library and the editor make of every
entry asset of github.com/usd-wg/assets - the load result, the counts, the
warnings and errors, a capture framed through the MCP `frame_scene` tool, the
renders the repository ships beside the asset, and a verdict per asset, with
the gaps that list orders by how many assets each affects;
`scripts/usd_wg_asset_survey.py` regenerates it against a local clone.

The OpenUSD binary distribution (NVIDIA's pre-built OpenUSD, unpacked to a
folder the docs call `<usd_root>`, its wrappers under `<usd_root>/scripts/`)
is the reference implementation to compare against, and every tool below
runs headless on Windows:

- `usdrecord.bat <file> <out.png>` renders the composed stage with Storm
  (skinning, instancing and variants applied), which is the reference image
  for an asset that ships none, and the image a capture is compared with
  when the shipped screenshot was made from another version of the file.
- `usdchecker.bat <file>` validates a file erhe wrote; the round-trip script
  runs it when `ERHE_USDCHECKER` names the wrapper.
- `set_usd_env.bat && python <script.py>` runs a script against the `pxr`
  module: `UsdGeom.XformCache` gives every prim's local and world matrix,
  `UsdSkel.Cache` / `SkinningQuery.ComputeSkinnedPoints` the skinned
  points, which is how a "wrong transform" report is split into the node
  chain (compare per prim with `get_node_details`) and the deformation.
- `usdtree.bat`, `usdcat.bat` (also `.usdz` and `.usdc` to text),
  `usddiff.bat` and `usdview.bat` for the rest.

## Configurations

`scripts\configure_ninja_win_vulkan.bat`, `scripts\configure_ninja_win_clang.bat`
and `scripts\configure_vs2026_vulkan.bat` pass
`-DERHE_USD_LIBRARY=lightusd`.

The Android build passes it too, from the `externalNativeBuild` CMake
argument list of `defaultConfig` in `android-project/app/build.gradle`, so
both the `mobile` and the `quest` flavor carry USD. It is a build argument
there rather than a forced value in the root `CMakeLists.txt` Android block,
which keeps the option selectable the way the Windows wrappers keep it.
LightUSD compiles on the NDK toolchain (clang, arm64-v8a, `c++_static`)
without a change on either side.

What the option costs the Quest Debug APK, measured as two clean native
builds of the `quest` flavor on one machine:

| `ERHE_USD_LIBRARY` | Build | APK | `lib/arm64-v8a/libmain.so` |
|---|---|---|---|
| `none` | 6 m 5 s | 145 279 989 B | 102 339 416 B |
| `lightusd` | 7 m 7 s | 182 340 597 B | 139 405 592 B |

So USD adds about 37 MB to the stripped native library and the same to the
APK, and about a minute to a from-scratch build. Compare APK sizes only
against a freshly packaged APK: AGP packages incrementally and leaves the
previous `libmain.so` bytes orphaned in the file, which inflates the size on
disk well past the sum of the archive's entries.

## Tests

`src/erhe/usd/test/` builds `erhe_usd_tests` behind `-DERHE_BUILD_TESTS=ON`
(and `-DERHE_USD_LIBRARY=lightusd`). It imports `test/data/cube.usda` - a
cube with a materialBind `GeomSubset`, two `UsdPreviewSurface` materials, a
camera and a distant light - and checks the node names, the geometry-normative
split by subset, the material values, the camera projection and the light.
`test/data/authored.usda` covers the authored / fallback rule: an authored
`visibility` and `purpose`, a material with only `diffuseColor` authored, and
a light with an `erhe:Light:temperature` custom attribute next to a bogus
`erhe:Light:nope`, asserted through `get_value_source`.

`test/data/active.usda` covers the prim `active` metadatum: an inactive
`Xform` with a child and an active sibling. `test_usd_active.cpp` asserts
that the inactive prim still becomes an item, that the metadatum lands as a
local `active` value, that the child of an inactive prim is inactive without
a local value of its own, that a prim without the metadatum has none, and
that all of it survives a `save_usda` / `load_usd` round trip.

`test/data/double_sided.usda` covers `doubleSided`: three `Mesh` prims, one
authoring `1`, one authoring `0` and one authoring nothing.
`test_usd_double_sided.cpp` asserts that both authored opinions land as local
`Gprim.double_sided` values (including the `0` that equals the default), that
the unauthored prim has none, that a save writes exactly the two attributes
and no `erhe:Gprim:double_sided`, that the values survive a reload, and that
a second save is byte-identical.

`test/data/physics.usda` covers the `UsdPhysics` read: a `PhysicsScene`, a
dynamic body with a `guide` `Cube` collider bound to a physics `Material`, a
kinematic body with a `Sphere` collider, a static `Mesh` collider, a dynamic
body whose `convexHull` `Mesh` collider is a tetrahedron, a body carrying
the erhe-only `gravity_factor` and `is_trigger` with a tapered `Capsule`
collider, two
`PhysicsCollisionGroup` prims (one stating its lists the USD way and one the
erhe way), a joint-settings prim applying two limit instances of equal value
and one drive instance, and three joints: one naming those settings, a
`PhysicsRevoluteJoint` and a `PhysicsFixedJoint`. `test_usd_physics.cpp`
asserts the shapes and their dimensions, the motion values and their unit
conversions, the material and filter each collider resolves to, the guide
prim list, the joined limits and the drive, and the joint each body carries.

`test_usd_physics_export.cpp` covers the write: the physics of
`physics.usda` is folded the way the editor folds it - the guide collider
prims leave the tree and their shapes land on their body - written back,
loaded again and asserted value for value, and the second write of the
reloaded physics is byte for byte the first. `usdchecker` passes on the
written file. The fixture itself is not in the writer's spelling: it binds a
physics material on a body prim rather than on the collider below it, states
one collision group the USD way through `physics:filteredGroups`, and spells
one joint as a `PhysicsRevoluteJoint`, all of which the reader reads and the
writer writes in its own one form.

`test/data/looks.usda` covers where materials sit: two `Scope`s below one
`Xform` holding three materials, two of them named alike, each bound by a
mesh of its own. `test_usd_materials.cpp` asserts that the material prims
land at their stage paths, that the binding follows the path rather than the
name, that a save writes each `Material` prim back where it sits (and invents
no `Materials` scope) and that the second save is byte-identical.

`test/data/variants.usda` covers material-binding variant sets: an `Xform`
with a two-variant `look` set selecting `"blue"`, whose variants bind the
`Mesh` below it and that mesh's `GeomSubset` to two materials, one of which
nothing outside the variants binds; and a second `Xform` whose set authors
`visibility` rather than a binding, for the unsupported-opinion report.
`test_usd_variants.cpp` asserts the recorded table, that the selected
variant's materials are the ones the mesh's primitives bind, that the
non-binding opinions are reported once for their set, that a save writes the
`variantSets` / `variants` / `variantSet` lines back and that the second save
is byte-identical.

`test/data/xform_ops.usda` is the authored-xformOp-stack case, written in the
writer's own output spelling so a load and save has to reproduce it line for
line: a three-op `translate` / `rotateXYZ` / `scale` stack in mixed
`double3` / `float3` precision, a pivot stack (`translate:pivot`,
`!invert!translate:pivot`, `!resetXformStack!`), a `matrix4d` `transform` op
and a prim with no ops. `test_usd_xform_ops.cpp` asserts the round trip is
byte-identical and is a fixed point (a second load and save reproduces it),
that every imported prim's stack composes to the transform the stage
evaluates, and that a `set_parent_from_node` with a changed translation lands
in the `translate` op while the other ops come back unchanged.

`test/data/references.usda` and `test/data/reftarget.usda` are the composition
arc case: a reference to another file's default prim, a reference naming a prim
path in it, an internal reference to a prim of the same layer, a list-edited
`prepend` / `append` pair and a payload. `test_usd_references.cpp` asserts the
arcs are reported in the order they resolve to, with the right targets and
kinds, that the carrier prims are imported with their own transforms, and that
the prims the arcs name are not.

`test/data/primitives.usda` holds one prim of each UsdGeom primitive schema -
a `Cube` with a `displayColor` and `displayOpacity`, a `Sphere`, a `Cone` and
a `Capsule` on Z, a `Cylinder` on Y bound to a material, and a `Cylinder_1`
with a radius per end.
`test_usd_primitives.cpp` asserts that each becomes a `Mesh` prim with one
primitive, facets and edges, that the size / radius / height / `axis`
attributes land where the generator puts them, that the binding reaches the
primitive, that the cube's display color and opacity reach every corner while
the uncolored sphere carries none, that a save writes `def Mesh` with points and no `Cube` or
`Cylinder` spelling, and that the round trip settles after the first reload
(save two and save three are byte-identical).

`test/data/folders.usda` is the folder-tree case: an empty `Scope`, a nested
`Scope` holding a material and an empty sibling `Scope` below the same parent.
`test_usd_folders.cpp` asserts that every `Scope` becomes an `erhe::Scope`
item in its place, that a save writes each of them back once, that the reload
gives the same tree with the material still inside its folder and that the
second save is byte-identical. It also builds the editor's own shape - folder
scopes carrying `show_in_ui` and no content flag - and asserts that a folder
holding nothing the file carries is written and read back all the same.

`test/data/textured.usda` binds an image file through a `UsdUVTexture`
network; it is the round-trip script's texture case rather than a unit-test
input.

`test/data/point_instancer.usda` holds one `PointInstancer` with two
prototypes - an `Xform` holding a `Cube` and one holding a `Sphere` - and four
instances with per-instance scales. `test_usd_point_instancers.cpp` asserts
that the prim becomes an `erhe::scene::Point_instancer` carrying no array of
its own, that the record names the prototypes and the four instance
transforms, that every instance is a child prim carrying an internal reference
to its prototype, that the prototype subtree is held abstract while the
instances are content, that a save writes the arrays back with the prototypes
as plain children and the instance prims left out, that a moved instance
persists through the save, and that the round trip settles after the first
reload the way the primitive-schema one does.

`test/data/open_pbr.usda` holds three materials whose surface is an
`ND_open_pbr_surface_surfaceshader` network: one with an anisotropic
roughness, a transmission and an emission, one that also offers a
`UsdPreviewSurface` with a different roughness, and one whose base color is a
`UsdUVTexture`. `test_usd_open_pbr.cpp` asserts the two directional
roughnesses and the BXDF model the anisotropy names, the transmission and the
luminance-scaled emission, the base layer and the blended opacity, that the
material offering both networks reads the OpenPBR one, and that a texture on
`base_color` binds the erhe slot with its wrap modes and its `inputs:scale`
factor.
The same file is the export fixture: `Open_pbr_export` saves it and asserts
that the anisotropic and transmissive material offers both terminals with the
network's input values and the exact `erhe:Material:roughness`, that the
material the preview surface carries writes no network, that an OpenPBR input
reads the one `UsdUVTexture` prim of its slot, and that the file reads back
and saves again identically. `Open_pbr_roughness_conversion` converts a few
pairs both ways, including one the parameterization cannot spell.

`test/data/brushes.usda` holds a `Brushes` scope with two `Brush` prims - one
binding a material from a `Looks` scope, one not - and a third without a
`geometry` child. `test_usd_brushes.cpp` asserts the two are recorded with
their geometry counts, density, token and material path, that the third is one
warning and no brush, that no brush geometry is scene content, and that a
brush item is written back as the same prim, twice byte for byte.

`test/data/skinning.usda` is the skinning case: a `SkelRoot` holding a
two-joint `Skeleton` whose `bindTransforms` put the tip twice as far out as
its `restTransforms` do, and a `Mesh` with the `SkelBindingAPI`, `elementSize`
2 skin primvars whose weights are unnormalized and out of order, and a
non-identity `geomBindTransform`. `test/data/skel_animation.usda` is the same
rig with a `SkelAnimation` and no `geomBindTransform`.
`test_usd_skinning.cpp` asserts the `SkelRoot` / `Skeleton` prim classes and
tokens, the joint prim paths and rest transforms, the skin's joints, pivot and
inverse bind matrices, the normalized per-vertex influences, and the joint
channels with their samples in seconds. It round-trips both files as well:
that the `Skeleton` prim comes back with its joint arrays and that no joint
is written as a prim of its own, that the mesh applies the `SkelBindingAPI`
next to its `skel:skeleton` relationship and carries the influences at the
`elementSize` erhe uses, that the reload gives the same skin and the same
per-vertex influences, that the joint channels come back keyed at the same
seconds with the same values, and that a second save is byte-identical.

`test_usd_export.cpp` round-trips both data files through `save_usda` and
`load_usd` and asserts that the node names, the mesh topology, the subset
material bindings, the material local sets, the camera and light values,
`visibility` / `purpose` and an `erhe:`-carried value all survive, plus the
identifier sanitizing and the suffix rule for two names that collapse onto
one spelling.

`test_usd_tangents.cpp` covers "Tangents": edited frames, partly stored ones
and a triangle soup through a save and a load, and written files with every
interpolation, indexed and not, the value types, arrays of the wrong size,
the orientation, a mirrored transform and the up axis.

Live verification of the whole USD path - open a file as a scene, edit it
through MCP, save, reload, diff, save again and compare the two files, plus
`usdchecker` when an OpenUSD build is available - is the `usd-roundtrip`
section of `scripts/scene_roundtrip_verify.py`
(doc/editor/scene_serialization.md, "Verifying round-trips"). Its
`--only-corner-frames` group does the same for edited normals and tangents.

The editor side of the import - the undoable operation, the texture creation
and the entry points (asset browser, viewport drag-and-drop, MCP `import_usd`)
- lives in `src/editor/parsers/usd.{hpp,cpp}`; see `doc/editor/parsers.md`.

## Future work

- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "Asynchronous
  load" - `load_usd` runs on the calling thread.
- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "Binary and
  packaged output" - the writer emits `.usda` only.
- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "A writer finding
  of usdchecker" - a texture out of a `.usdz` is written as a path that
  names no file.
- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "Node-held
  secondary values" - a value of another class held by a node does not come
  back.
- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "Camera
  infinite_z_far" - no USD form; the finite `clippingRange` is written.
- [plans/usd_compatibility.md](../plans/usd_compatibility.md) "macOS and Linux
  wrappers" - they leave `ERHE_USD_LIBRARY` at `none`.
