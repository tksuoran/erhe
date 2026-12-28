#pragma once

#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/draw_mode_description.hpp"
#include "erhe_scene/instance_override.hpp"
#include "erhe_scene/physics_description.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe {
    class Item_base;
    class Typed;
}
namespace erhe::geometry {
    class Geometry;
}
namespace erhe::primitive {
    class Material;
}
namespace erhe::scene {
    class Animation;
    class Camera;
    class Light;
    class Mesh;
    class Skin;
    class Xformable; using Node = Xformable;
    using Layer_id = uint64_t;
}

namespace erhe::usd {

// The `UsdPreviewSurface` schema fallback for `inputs:diffuseColor`. erhe's
// own `base_color` default is white, so this is the one surface input whose
// unauthored value the importer has to write as a local value for the
// composed result to be the one USD specifies (doc/erhe/usd_compatibility_design.md
// I2), and the one the writer authors even for an erhe default.
inline const glm::vec3 c_usd_diffuse_color_fallback{0.18f, 0.18f, 0.18f};

// The OpenPBR `base_color` fallback, treated the way
// `c_usd_diffuse_color_fallback` is treated for `UsdPreviewSurface`: it
// composes to 0.8 grey for every other reader and erhe's own default is
// white, so the importer writes it as a local value and the writer authors
// the input whatever the erhe value is. `specular_roughness` is the other
// OpenPBR input whose fallback (0.3) is not an erhe default, and it is
// likewise read and written in every case. An input whose fallback does
// agree is left unauthored in both directions.
inline const glm::vec3 c_open_pbr_base_color_fallback{0.8f, 0.8f, 0.8f};

// erhe's anisotropic `roughness` and OpenPBR's `specular_roughness` plus
// `specular_roughness_anisotropy` are the same surface under two
// parameterizations, and this pair converts between them. The forward
// direction is MaterialX's own `roughness_anisotropy` node - the node a
// MaterialX surface reaches this value through, and the one LightUSD's
// renderer implements: with `alpha = roughness * roughness` and
// `aspect = sqrt(1 - clamp(anisotropy, 0, 0.98))` the two alphas are
// `min(alpha / aspect, 1)` and `alpha * aspect`. erhe stores roughness rather
// than alpha, so it carries the square roots of those.
class Open_pbr_roughness final
{
public:
    float roughness {0.3f};
    float anisotropy{0.0f};
};

[[nodiscard]] inline auto to_anisotropic_roughness(const float roughness, const float anisotropy) -> glm::vec2
{
    if (anisotropy == 0.0f) {
        return glm::vec2{roughness, roughness};
    }
    const float alpha   = roughness * roughness;
    const float aspect  = std::sqrt(1.0f - std::clamp(anisotropy, 0.0f, 0.98f));
    const float alpha_x = std::min(alpha / aspect, 1.0f);
    const float alpha_y = alpha * aspect;
    return glm::vec2{std::sqrt(alpha_x), std::sqrt(alpha_y)};
}

// The inverse of the forward direction above, which the two alphas invert
// exactly wherever the forward `min` did not clamp: `alpha_x * alpha_y` is
// `alpha * alpha`, so `roughness = sqrt(rx * ry)`, and `alpha_y / alpha` is
// the aspect, so `anisotropy = 1 - (ry / rx)^2`.
// The parameterization runs one way only: `anisotropy` is not negative, so it
// says the X direction is the rougher one. An erhe roughness whose Y component
// is the larger one is not expressible, and the isotropic X roughness is what
// the network then carries (the exact pair rides as the material's own
// `erhe:Material:roughness`, which a reload applies after the network).
[[nodiscard]] inline auto from_anisotropic_roughness(const glm::vec2 roughness) -> Open_pbr_roughness
{
    if ((roughness.y >= roughness.x) || (roughness.x <= 0.0f)) {
        return Open_pbr_roughness{.roughness = roughness.x, .anisotropy = 0.0f};
    }
    const float ratio = roughness.y / roughness.x;
    return Open_pbr_roughness{
        .roughness  = std::sqrt(roughness.x * roughness.y),
        .anisotropy = std::clamp(1.0f - (ratio * ratio), 0.0f, 0.98f)
    };
}

// The `erhe:graph:format` marker token of each kind of erhe node graph
// (doc/erhe/usd_node_graphs.md 2.1, section 4). The token is the graph
// kind, spelled the way the glTF `ERHE_node_graphs` `format` field spells it,
// and the caller names it: erhe::usd carries a graph's nodes without knowing
// what any of them mean.
constexpr std::string_view c_texture_graph_format          {"erhe_texture_graph"};
constexpr std::string_view c_geometry_graph_format         {"erhe_geometry_graph"};
// The schematic of the scene, whose nodes are geometry graph nodes (doc/editor/schematic_view.md).
constexpr std::string_view c_schematic_format              {"erhe_schematic"};

// The `info:id` namespace prefix the nodes of a graph of each format are
// written under. A node of a texture graph is `erhe:texture:<type name>` and
// a node of a geometry graph `erhe:geometry:<type name>`, the type name being
// the factory type name the caller makes the node with; a `Shader` child whose
// `info:id` is under another prefix is no node of that graph.
constexpr std::string_view c_texture_graph_node_id_prefix  {"erhe:texture:"};
constexpr std::string_view c_geometry_graph_node_id_prefix {"erhe:geometry:"};

// The prefix the nodes of a graph of `format` take, empty for a format
// erhe::usd has no prefix for - a graph of such a format carries no node.
[[nodiscard]] auto node_graph_node_id_prefix(std::string_view format) -> std::string_view;

// USD's `st` primvar has its origin at the bottom-left of the image; erhe's
// texture coordinates follow glTF, whose origin is the top-left. The two
// spaces differ by `v' = 1 - v` alone, so one involution converts either way
// (doc/erhe/usd.md, "Texture coordinates").
[[nodiscard]] auto flip_texcoord_v(const glm::vec2& uv) -> glm::vec2;

// A `UsdTransform2d` shader: `st_out = R(rotation) * (st_in * scale) +
// translation`, with the rotation in degrees, counter-clockwise about the st
// origin.
class Usd_uv_transform_2d final
{
public:
    float     rotation_degrees{0.0f};
    glm::vec2 scale           {1.0f, 1.0f};
    glm::vec2 translation     {0.0f, 0.0f};
};

// An erhe texture slot transform: `uv_out = R(rotation) * S(scale) * uv_in +
// offset`, with the rotation in radians (Material_texture_sampler, and the
// `rotation_scale` / `offset` the material record carries to the shader).
class Erhe_uv_transform final
{
public:
    float     rotation{0.0f};
    glm::vec2 scale   {1.0f, 1.0f};
    glm::vec2 offset  {0.0f, 0.0f};
};

// The two transforms across the `v` flip, so that sampling composes to the
// same texel: the erhe transform applies to the flipped texcoord the importer
// stores, the USD one to the `st` the file authors. The formula is stated
// once in doc/erhe/usd.md, "Texture coordinates".
[[nodiscard]] auto to_erhe_uv_transform  (const Usd_uv_transform_2d& usd)  -> Erhe_uv_transform;
[[nodiscard]] auto to_usd_uv_transform_2d(const Erhe_uv_transform&   erhe) -> Usd_uv_transform_2d;

// One composed USD stage. The USD library that produced it is an
// implementation detail: nothing in this header names a LightUSD type, and
// erhe::usd is the only erhe library that includes LightUSD headers.
class Stage final
{
public:
    class Impl;

    explicit Stage(std::unique_ptr<Impl>&& impl);
    ~Stage() noexcept;

    Stage           (const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;
    Stage           (Stage&&) = delete;
    Stage& operator=(Stage&&) = delete;

    [[nodiscard]] auto get_source_path() const -> const std::filesystem::path&;
    [[nodiscard]] auto get_impl       () const -> const Impl&;

private:
    std::unique_ptr<Impl> m_impl;
};

// How many prims of one schema type the stage holds. `type_name` is the USD
// schema type name ("Xform", "Mesh", "Material", ...); a prim without a type
// name is counted under an empty string.
class Prim_type_count final
{
public:
    std::string type_name;
    std::size_t count{0};
};

// One layer the stage names. `kind` is "root" for the file that was loaded,
// "sublayer" for a `subLayers` entry of the root layer, and "reference" or
// "payload" for a composition arc a prim authored.
class Layer_reference final
{
public:
    std::string kind;
    std::string asset_path;
};

class Stage_description final
{
public:
    std::size_t                  prim_count{0};
    std::vector<Prim_type_count> prim_types;
    std::vector<Layer_reference> layers;
    std::string                  up_axis;
    std::string                  default_prim;
    double                       meters_per_unit{1.0};
};

// Which composition arc a Usd_reference came from. A payload is read as a
// reference: erhe loads every arc when the stage is read and has no deferred
// loading (doc/erhe/usd_compatibility_design.md, "Out of scope").
enum class Usd_reference_kind : unsigned int {
    reference = 0,
    payload   = 1
};

// One entry of a `variants` selection: the variant of `set_name` chosen for
// the prim `relative_path` names. The path is relative to the root prim of
// the selection (Usd_variant_selections::root_prim_path), an empty path
// being that prim itself.
class Usd_variant_selection final
{
public:
    std::string relative_path;
    std::string set_name;
    std::string variant_name;
};

// A `variants` selection made from outside the prims that declare the sets:
// the selection an arc carrier authors for the target it brings in, which
// LIVRPS resolves stronger than the target's own
// (doc/erhe/usd_compatibility_design.md C7). A load consults it before the prim's
// own `variants` metadatum, so two carriers selecting different variants of
// one target load two stages, which is what USD composes - two prim indexes.
class Usd_variant_selections final
{
public:
    // The stage path of the prim `relative_path` is measured from: the target
    // prim of the arc. Empty is the arc that names no prim path, which targets
    // the layer's `defaultPrim`: load_stage() fills the root in from the
    // layer's own metadata before it validates anything, so a caller that
    // cannot know the target prim leaves this empty and the stage records the
    // prim it resolved to. A layer that declares no `defaultPrim` leaves the
    // root empty and a relative path is then the stage path without its
    // leading '/'.
    std::string                        root_prim_path;
    std::vector<Usd_variant_selection> entries;

    [[nodiscard]] auto is_empty              () const -> bool;
    // The stage path of the prim one entry names.
    [[nodiscard]] auto get_absolute_prim_path(const Usd_variant_selection& entry) const -> std::string;
    // The variant this selection names for `set_name` of the prim at
    // `absolute_prim_path`, or null when it names none.
    [[nodiscard]] auto find                  (std::string_view absolute_prim_path, std::string_view set_name) const -> const std::string*;
};

// One `references` or `payload` arc a prim authors. An empty `asset_path` is
// an internal reference - a prim of the same layer - and an empty `prim_path`
// names the target layer's default prim.
class Usd_reference final
{
public:
    std::string        asset_path;
    std::string        prim_path;
    Usd_reference_kind kind{Usd_reference_kind::reference};
    // The `variants` selection the referencing prim authors for what the arc
    // brings in, shared by every arc of that prim: the selection applies to
    // the target's variant sets whichever arc declared them. The sets the
    // referencing prim declares itself are not among the entries - those are
    // its own selection, which the reader applies to its own blocks.
    std::vector<Usd_variant_selection> variant_selections;
    // The variant block that authored the arc, both empty when the prim
    // authored it itself (doc/erhe/usd_compatibility_design.md C6). A variant's arcs reach
    // the prim carrying the set because only the selected variant contributes
    // them, and this is what a save needs to write them back inside the block
    // they came from.
    std::string        variant_set;
    std::string        variant_name;
};

// The composition arcs one prim authors, and the erhe prim they were authored
// on: the prim is the carrier of the instances the arcs name, in the order the
// prim's list-edited `references` and `payload` ops resolve to
// (doc/erhe/usd_compatibility_design.md X1).
class Usd_prim_references final
{
public:
    std::shared_ptr<erhe::Item_base> item;
    std::string                      stage_path;
    std::vector<Usd_reference>       references;
    // The `over` prims the referencing layer authors below this prim: the
    // sparse overrides of the instances the arcs bring in
    // (doc/erhe/usd_compatibility_design.md X2). The reader records them and applies
    // nothing - the instance content does not exist until the caller attaches
    // the arcs' targets.
    std::vector<erhe::scene::Instance_override> overrides;
};

// One `class` prim of the root layer (doc/erhe/usd_compatibility_design.md X3). A
// class prim defines no scene content: it holds the opinions its `inherits`
// arcs hand to the prims that name it, which is what an erhe style holds
// (doc/editor/style_library.md D25). erhe::usd records what the layer authored and
// creates no item - the class prim becomes an editor Style item.
class Usd_class_prim final
{
public:
    std::string                                       stage_path;
    std::string                                       name;
    // The `inherits` targets as absolute prim paths, in the order USD
    // composes the list-edited ops into.
    std::vector<std::string>                          inherits;
    // The prim's authored opinions in the neutral name / text form: the
    // qualified `Owner.name` of an `erhe:Owner:name` custom attribute and the
    // bare `visible`, `purpose` and `active` of the native ones.
    std::vector<erhe::scene::Instance_override_value> values;
    // The prims the class holds. Every descendant of a class prim is itself
    // a class, whatever specifier it spells, so a class holding classes is a
    // scope of styles.
    std::vector<Usd_class_prim>                       children;
};

// One prototype held abstract by a `class` prim (doc/erhe/usd_compatibility_design.md
// X3): a `def` descendant of a class prim. USD's class abstraction is what
// keeps such a prim out of the render, so it is imported as an ordinary prim
// with `Item_flags::content` clear, and a reference that names it clones it
// into the referencing prim as content. The item is parented where the class
// prim's own holder is - the class prim itself becomes a Style item, which is
// the caller's to make, and the caller moves the prototype under it.
class Usd_class_prototype final
{
public:
    std::shared_ptr<erhe::Item_base> item;
    std::string                      stage_path;
    // The absolute stage path of the `class` prim holding this prototype.
    std::string                      class_path;
};

// The `inherits` arcs one imported prim authors (X3), and the erhe item the
// prim became. The first target that names a class prim becomes that item's
// style.
class Usd_prim_inherits final
{
public:
    std::shared_ptr<erhe::Item_base> item;
    std::string                      stage_path;
    std::vector<std::string>         inherits;
};

// One instance a `PointInstancer` prim expands to
// (doc/erhe/usd_compatibility_design.md S1). `transform` is the instance's transform
// in the instancer's own space, composed the way USD composes it (scale, then
// orientation, then position); `proto_index` indexes
// Usd_point_instancer::prototype_paths.
class Usd_point_instance final
{
public:
    std::size_t proto_index{0};
    glm::mat4   transform  {1.0f};
};

// One `PointInstancer` prim of the file, and what it instances
// (doc/erhe/usd_compatibility_design.md S1). erhe expands an instancer into prims:
// each prototype subtree stays where the file put it and is held abstract
// (`Item_flags::content` clear, the way a `class` prim's prototype is held,
// X3), and each instance becomes a child `Xform` of the instancer carrying an
// internal reference to its prototype - one entry of `references`, which the
// caller instantiates as it does every other arc. This record is what says
// which prims those are, so a caller can tell an instancer's expansion from
// prims a user parented under it.
class Usd_point_instancer final
{
public:
    std::shared_ptr<erhe::Item_base>              item;
    std::string                                   stage_path;
    // The absolute stage paths the prim's `rel prototypes` names, in order.
    std::vector<std::string>                      prototype_paths;
    std::vector<Usd_point_instance>               instances;
    // The instance prims, one per entry of `instances`, in the same order.
    std::vector<std::shared_ptr<erhe::Item_base>> instance_items;
};

// One material binding a variant authors (doc/erhe/usd_compatibility_design.md X4).
// `relative_path` is the M1 path of the bound prim below the prim carrying
// the variant set, and is empty when the binding is on that prim itself;
// `material_path` is the absolute stage path of the `Material` prim the
// binding names. The reader resolves neither to an item: the paths are what
// the caller re-resolves when the selection changes.
class Usd_variant_binding final
{
public:
    std::string relative_path;
    std::string material_path;
};

// One prim a variant adds (doc/erhe/usd_compatibility_design.md X4). The prim is in
// the tree whichever variant is selected - a switch flips `active`, it does not build or destroy prims -
// so `relative_path` is where it sits below the prim carrying the set, and
// `authored_name` is the name the variant block gave it, which the two
// variants of one set are free to share and the tree is not.
class Usd_variant_prim final
{
public:
    std::string relative_path;
    std::string authored_name;
};

// One variant of a variant set: the material bindings, the property opinions
// and the prims it adds (doc/erhe/usd_compatibility_design.md X4). An opinion is
// recorded the way an `over` below a reference carrier is (X2): by the path
// it has below the prim carrying the set, an empty path being that prim
// itself, in the neutral name / text form. `material:binding` is not among
// the values - `bindings` is what carries it - and the `def` children of the
// variant are not among the opinions either: each is a prim of the tree of
// its own, listed in `prims`, carrying its own attributes.
class Usd_variant final
{
public:
    std::string                                 name;
    std::vector<Usd_variant_binding>            bindings;
    std::vector<erhe::scene::Instance_override> overrides;
    std::vector<Usd_variant_prim>               prims;
    // The `references` and `payload` arcs the variant block authors, in the
    // order they resolve to. Only the selected variant's arcs are listed: they
    // are the ones the prim carrying the set holds, so they are the ones erhe
    // can write back. An unselected variant's arcs are counted in the set's
    // `unsupported_opinion_count`.
    std::vector<Usd_reference>                  references;
    // The opinions and the bindings whose path names no prim of the load's
    // own tree because a composition arc supplies that prim
    // (doc/erhe/usd_compatibility_design.md C6). erhe resolves arcs after the load
    // returns - the caller instantiates each one - so a path the reader
    // cannot reach yet is not a path that names nothing: the entry is kept
    // here for the caller to apply once the arcs are in the tree, and no
    // base value of it is captured here either, the prim it names being the
    // caller's to find. A path that crosses no prim authoring arcs stays
    // dropped and counted.
    std::vector<erhe::scene::Instance_override> pending_overrides;
    std::vector<Usd_variant_binding>            pending_bindings;
};

// One `variantSet` a prim of the stage authors, and the erhe item that prim
// became. `selected` is the layer's `variants` selection for the set, or the
// first variant when the layer authors none - LightUSD composes nothing, so
// the reader is what applies the selected variant's bindings to the imported
// result.
//
// A `variantSet` a variant block itself declares is a set of the prim
// carrying the outer set, tabled beside it and naming the block it is
// declared in (`enclosing_set_name` / `enclosing_variant_name`, both empty
// for a set the prim declares itself). Its blocks contribute only while that
// enclosing variant is the selected one, so a switch of the outer set
// re-applies the inner one. Nesting repeats: an enclosing set is free to be
// a nested set itself, named by its own two fields.
class Usd_variant_set final
{
public:
    std::shared_ptr<erhe::Item_base> prim;
    std::string                      stage_path;
    std::string                      set_name;
    std::string                      enclosing_set_name;
    std::string                      enclosing_variant_name;
    std::vector<Usd_variant>         variants;
    std::string                      selected;
    // What the prims held before the selected variant's opinions were applied,
    // for every path and property name any variant of the set authors: a
    // switch to another variant restores these first, so a property the new
    // variant leaves unsaid goes back to what the file authored outside the
    // variant blocks. A property that had no local value there is a `cleared`
    // entry.
    std::vector<erhe::scene::Instance_override> base_values;
    // How many opinions of the set are not carried: a property the value
    // reader cannot express, and a `def` prim a variant authors somewhere the
    // hoist does not reach (below an `over` child of the variant, or in a
    // file whose layer could not be re-read). Reported once for the set.
    std::size_t                      unsupported_opinion_count{0};
};

// Result of load_stage(). `stage` is null exactly when `error` is non-empty;
// `warning` can be non-empty either way. erhe::usd reports failures as values
// rather than exceptions, the way LightUSD itself does.
class Load_stage_result final
{
public:
    std::unique_ptr<Stage> stage;
    std::string            error;
    std::string            warning;
};

// Load a .usd / .usda / .usdc / .usdz file. The file format is detected from
// its content. Composition arcs are not composed away: a referencing prim
// arrives as it was authored, and the arcs it names are read from its metadata
// (doc/erhe/usd_compatibility_design.md X1).
[[nodiscard]] auto load_stage(
    const std::filesystem::path&  path,
    const Usd_variant_selections& variant_selections = Usd_variant_selections{}
) -> Load_stage_result;

// Summarize a loaded stage: prim count, per-schema-type prim counts sorted by
// type name, and the layers the stage names.
[[nodiscard]] auto describe_stage(const Stage& stage) -> Stage_description;

// One image the stage's materials reference. LightUSD's built-in image
// loaders are off in erhe's build (they duplicate what erhe::graphics
// already decodes), so an image arrives as a resolved file path and the
// caller loads the pixels with erhe's own image loading.
class Usd_image final
{
public:
    std::string           name;
    std::filesystem::path path;
    // Whether the texels are sRGB-encoded: the authored USD color space, or
    // for `auto` the UsdPreviewSurface rule read off the image's own header
    // (8-bit with 3 or 4 components; erhe_usd/image_header.hpp).
    bool                  srgb{true};
    // The image file's bytes when it is packed inside the `.usdz` the stage
    // was loaded from; empty when the image is a loose file, which `path`
    // then names. A packed image has no file of its own, so `path` is where
    // the archive-relative name would sit beside the archive and nothing
    // opens it: the bytes are the only source.
    std::vector<std::uint8_t> bytes;
};

// The five texture slots of erhe::primitive::Material_texture_samplers, in
// the same order as the glTF importer's Gltf_material_texture_slot.
enum class Usd_material_texture_slot : unsigned int {
    base_color         = 0,
    metallic_roughness = 1,
    normal             = 2,
    occlusion          = 3,
    emissive           = 4
};

// Which image belongs in which texture slot of which material. erhe::usd
// creates no GPU object, so the slots themselves stay empty and the caller
// fills them once it has created the textures.
class Usd_material_texture_binding final
{
public:
    std::size_t               material_index{0};
    Usd_material_texture_slot slot{Usd_material_texture_slot::base_color};
    std::size_t               image_index{0};
};

// One `Brush`-typed prim of the root layer (doc/erhe/usd_compatibility_design.md
// E4a). A brush is editor state a USD file carries as a prim of its own type:
// the geometry is the prim's child `Mesh`, and the density, the normal style
// and the material a placed instance gets are its own attributes. erhe::usd
// records what the layer authored and creates no item - the caller makes the
// editor Brush, as it does for a class prim (X3).
class Usd_brush_prim final
{
public:
    std::string                               stage_path;
    std::string                               name;
    // The `def Mesh "geometry"` child, converted the way every other mesh of
    // the file is. Null when the prim has no such child, which is one warning
    // and no brush.
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    float                                     density{1.0f};
    // The `erhe:Brush:normal_style` token, spelled as the glTF field is; empty
    // when the prim authors none.
    std::string                               normal_style;
    // The absolute stage path of the `Material` prim `material:binding` names,
    // empty when the prim binds none.
    std::string                               material_path;
    // Every other authored opinion of the prim in the neutral name / text
    // form, the way a class prim carries its own (X2, X3).
    std::vector<erhe::scene::Instance_override_value> values;
};

// One pin of a node graph (doc/erhe/usd_node_graphs.md 2.2). A pin is an
// `inputs:<name>` / `outputs:<name>` attribute of a `Shader` prim, and
// the graph's interface outputs have the same shape. `source_node` and
// `source_pin` name the link into an input pin - the source node's name below
// the graph and the output pin of it the connection targets - and are empty
// when the pin carries no link.
class Usd_node_graph_pin final
{
public:
    std::string name;
    // The USD value type of the pin, which the mapping gives per pin kind
    // (doc/erhe/usd_compatibility.md, "Texture node graphs" and "Geometry node
    // graphs"): `float`, `color3f` or `color4f` for a texture pin, and
    // `float` / `int` / `bool` / `float3` / `float4` / `matrix4d` or the
    // opaque `token` for a geometry pin.
    std::string value_type;
    std::string source_node;
    std::string source_pin;
};

// One parameter of a graph node: an `inputs:<name>` attribute carrying a
// value. `usd_type` is one of `float`, `int`, `bool`, `token`,
// `string`, `float2`, `color3f`, `color4f`, and `value` is the USD literal
// spelling of the value in that type (`1.5`, `3`, `true`, `(1, 2)`,
// `(0.1, 0.2, 0.3)`) - except a `string` and a `token`, which carry their own
// text with no quotes around it, so a text of any content crosses verbatim and
// the USDA quoting and escaping stays inside erhe::usd. A type with no USD
// form - a gradient, a
// curve - travels as its D16 text in a `string`, which is one rule for both:
// erhe::usd needs no node vocabulary (R6), so the caller decides the mapping
// and the writer authors exactly the (type, text) pair it is given.
class Usd_node_graph_parameter final
{
public:
    std::string name;
    std::string usd_type;
    std::string value;
};

// One node of a node graph: a `Shader` child of the `NodeGraph` prim.
// `type_name` is the `info:id` with the prefix its graph's format names
// stripped, which is the factory type name the caller makes the node with.
class Usd_node_graph_node final
{
public:
    // What the links of the record name; the prim's name in the file.
    std::string                           name;
    // The `erhe:ui:name` attribute: the node's own name, authored when the prim name spells another. Empty when the prim has none.
    std::string                           display_name;
    std::string                           type_name;
    // The `erhe:ui:position` of the node in the graph editor, present exactly
    // when the prim authors the attribute.
    bool                                  has_position{false};
    float                                 position_x  {0.0f};
    float                                 position_y  {0.0f};
    std::vector<Usd_node_graph_parameter> parameters;
    std::vector<Usd_node_graph_pin>       inputs;
    std::vector<Usd_node_graph_pin>       outputs;
};

// One node graph a USD file carries as a `NodeGraph` prim marked with
// `erhe:graph:format` (doc/erhe/usd_node_graphs.md R1, section 4).
// erhe::usd creates no item - the caller rebuilds the graph asset from this
// record, as it makes the Brush of a `Brush` prim - and a `NodeGraph` without
// the marker is left to the material conversion (R5).
class Usd_node_graph final
{
public:
    std::string                        stage_path;
    std::string                        name;
    // The `erhe:graph:format` token: which kind of graph this is, spelled the
    // way the glTF `ERHE_node_graphs` `format` field spells it.
    std::string                        format;
    // The graph's interface outputs, each connected to an output pin of one
    // of its nodes: the value a material slot can name (R2).
    std::vector<Usd_node_graph_pin>    outputs;
    std::vector<Usd_node_graph_node>   nodes;
    // The `erhe:graph:descriptors` string: the JSON text of the node
    // descriptors the graph owns (a texture graph's "descriptors" array);
    // empty when the prim carries none.
    std::string                        descriptors;
    // The `erhe:graph:groups` string: the JSON text of the group assets the
    // graph owns (a texture graph's "groups" array); empty when the prim carries none.
    std::string                        groups;
    // The `erhe:graph:time` float: the value a texture graph's `$time` reads; 0 when the prim carries none.
    float                              time{0.0f};
    // The evaluated geometry of a geometry graph: the prim's child
    // `def Mesh "result"`, converted the way a brush's geometry child is, so
    // a viewer without erhe sees what the graph makes. Null for a texture
    // graph, which has no such child, and for a geometry graph the file wrote
    // without one; a reload reads it only when the graph carries no node.
    std::shared_ptr<erhe::geometry::Geometry> geometry;
};

// A material slot fed by a texture node graph instead of by an image
// (doc/erhe/usd_node_graphs.md R2): the material's own `UsdPreviewSurface`
// input connects to the marked `NodeGraph`'s interface output. The keying is
// the one Usd_material_texture_binding uses; `graph_path` is the stage path of
// the `NodeGraph` prim, which is the `Usd_node_graph` of that path.
class Usd_material_graph_binding final
{
public:
    std::size_t               material_index{0};
    Usd_material_texture_slot slot          {Usd_material_texture_slot::base_color};
    std::string               graph_path;
};

// One `DomeLight` prim the file authors. erhe has no environment map, so a
// dome is imported as the scene's ambient light
// (`color * intensity * 2^exposure`, see Usd_data::ambient_light) and the
// prim is recorded here so a save spells it back (doc/erhe/usd.md).
class Usd_dome_light final
{
public:
    std::string name;
    // Absolute stage path of the prim.
    std::string stage_path;
    glm::vec3   color    {1.0f, 1.0f, 1.0f};
    float       intensity{1.0f};
    float       exposure {0.0f};
    // `inputs:texture:file` as the file spells it, empty when the dome
    // authors none. The image is not sampled - erhe has no environment map -
    // and the load names it in a warning.
    std::string texture_file;
};

// The `PhysicsScene` prim of a USD file (doc/erhe/usd_compatibility.md, "Physics"):
// the gravity of the physics world the file describes. USD's own fallbacks
// stand for the values the prim leaves unauthored - a direction of
// `(0, 0, 0)` is the negative up axis of the stage and a magnitude of `-inf`
// is earth gravity - so each is reported only when the file authors it and
// the caller supplies its own value for the rest.
class Usd_physics_scene final
{
public:
    bool                     present{false};
    std::string              stage_path;
    std::optional<glm::vec3> gravity_direction;
    std::optional<float>     gravity_magnitude;
};

// One erhe property a physics prim authors that
// `erhe::scene::Physics_description` has no field for: the qualified erhe
// property name (`Owner.name`) and the value as property text. The caller
// sets it on the item it makes for the record
// (`erhe::property::parse_value`). The `erhe:Owner:name` custom attributes of
// the mapping arrive this way, and so do the schema attributes whose only
// erhe home is a property (`physics:density` of a material).
class Usd_physics_property final
{
public:
    std::string name;
    // The USD type the attribute was spelled with (`float`, `bool`,
    // `string`, ...), which is what a writer needs to author it again; it is
    // the same pair a node-graph parameter travels as.
    std::string usd_type;
    std::string value;
};

// Where one record of `erhe::scene::Physics_description` sits on the stage,
// and the properties the record itself does not carry. One entry per record,
// index for index with the list named in `Usd_physics`.
class Usd_physics_record final
{
public:
    std::string                       stage_path;
    std::vector<Usd_physics_property> properties;
};

// The USD half of the physics content of a file: what
// `erhe::scene::Physics_description` is not shaped to hold. The lists are
// index for index with the lists of `Usd_data::physics`, so a caller that
// makes an item per record knows the prim path to place it at and the
// properties to set on it.
class Usd_physics final
{
public:
    Usd_physics_scene               scene;
    // Index for index with `Physics_description::node_physics`.
    std::vector<Usd_physics_record> bodies;
    // Index for index with `Physics_description::materials`.
    std::vector<Usd_physics_record> materials;
    // Index for index with `Physics_description::collision_filters`.
    std::vector<Usd_physics_record> collision_filters;
    // Index for index with `Physics_description::joints`, which holds one
    // joint-settings record per joint-settings prim and per joint prim that
    // authors its limits and drives inline.
    std::vector<Usd_physics_record> joint_settings;
    // The prims that carry a body's implicit collision shape and nothing
    // else: a `purpose = guide` primitive-schema prim below a body. Their
    // shape folds into the body's compound, so the caller takes them out of
    // the scene tree once it has built the bodies.
    std::vector<std::shared_ptr<erhe::scene::Node>> guide_collider_prims;
};

// The `UsdGeomModelAPI` of one prim (doc/erhe/usd_compatibility.md, "Draw modes"):
// where it sits on the stage, the item that prim became, and the
// format-neutral record of the schema's attributes. The reader makes one per
// prim that applies the schema and per prim that authors a `model:` attribute
// without it, which is what usdview honours as well.
class Usd_draw_mode final
{
public:
    std::string                            stage_path;
    // The prim of the tree the record sits on, null when the conversion made
    // no item for that prim.
    std::shared_ptr<erhe::Item_base>       prim;
    erhe::scene::Draw_mode_description     description;
};

// The stage's time coordinates (doc/erhe/usd.md, "Time samples").
// A time code becomes seconds by dividing by `time_codes_per_second`, whose
// USD fallback is 24 when no layer of the stack authors one;
// `start_time_code` / `end_time_code` are the clip range the layer authors.
// The `*_authored` flags say which of the three the file actually spelled, so
// a save writes back what the file had rather than erhe's fallbacks.
class Usd_time_codes final
{
public:
    double time_codes_per_second{24.0};
    double start_time_code      {0.0};
    double end_time_code        {0.0};
    bool   time_codes_per_second_authored{false};
    bool   start_time_code_authored      {false};
    bool   end_time_code_authored        {false};
};

// Everything one USD file contributes to a scene, in erhe types - the USD
// counterpart of erhe::gltf::Gltf_data, and deliberately the same shape
// where the two formats overlap. `nodes` holds every imported node (the
// top-level ones parented to Usd_load_arguments::root_node); meshes,
// cameras and lights are attached to the nodes that carry them and are
// listed here as well, the way the glTF importer lists them.
// An item the file locks (`lock_edit`) is sealed; a caller that finishes the items holds an erhe::property::Sealed_write_scope.
class Usd_data final
{
public:
    std::vector<std::shared_ptr<erhe::scene::Node>>         nodes;
    // The prims of the tree that carry no transform: the `Scope` prims and
    // the `Typed` prims a `typeName` without an erhe class becomes
    // (doc/erhe/usd_compatibility_design.md C5). They are parented into the same
    // tree `nodes` is parented into, so a caller that inserts the tree's
    // root takes them with it; the list is here for the reason `nodes` is -
    // so a caller can walk what one file contributed.
    std::vector<std::shared_ptr<erhe::Typed>>               prims;
    std::vector<std::shared_ptr<erhe::scene::Mesh>>         meshes;
    std::vector<std::shared_ptr<erhe::scene::Camera>>       cameras;
    std::vector<std::shared_ptr<erhe::scene::Light>>        lights;
    // The materials the file's `Material` prims became. Each is parented
    // where its prim sits on the stage (doc/erhe/usd_compatibility_design.md U4), so
    // a caller that inserts the tree's root takes them with it; a material
    // the conversion found no prim for has no parent, and it is the caller
    // that decides where such a material goes.
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    std::vector<Usd_image>                                  images;
    std::vector<Usd_material_texture_binding>               material_texture_bindings;
    // The composition arcs the file's prims author, one entry per prim that
    // authors at least one, in the order the prims were visited
    // (doc/erhe/usd_compatibility_design.md X1). The prims a referencing prim's arcs
    // name are NOT in the lists above: the caller instantiates each arc's
    // target under the carrier.
    std::vector<Usd_prim_references>                        references;
    // The `class` prims the root layer authors, the top-level ones sorted by
    // name and every nested one in the order the layer spells them
    // (doc/erhe/usd_compatibility_design.md X3). A class prim is never a prim of the
    // lists above: Tydra's render-scene conversion never walks one, and the
    // caller turns each into a Style item at the path the class prim has.
    std::vector<Usd_class_prim>                             classes;
    // The `def` descendants of the file's class prims, in the order they were
    // converted (doc/erhe/usd_compatibility_design.md X3). Each is an ordinary prim
    // of the lists above with `Item_flags::content` clear.
    std::vector<Usd_class_prototype>                        class_prototypes;
    // The `inherits` arcs the file's prims author, one entry per prim that
    // authors at least one, in the order the prims were visited.
    std::vector<Usd_prim_inherits>                          prim_inherits;
    // The `variantSet`s the file's prims author, one entry per set, in the
    // order the prims were visited and by set name within one prim
    // (doc/erhe/usd_compatibility_design.md X4). The selected variant's material
    // bindings are already applied to the meshes above; the entry is what
    // lets the caller offer the other selections.
    std::vector<Usd_variant_set>                            variant_sets;
    // The `PointInstancer` prims the file authors, one entry per instancer,
    // in the order the prims were visited (doc/erhe/usd_compatibility_design.md S1).
    // The instance prims of an entry are prims of `nodes` like any other and
    // their internal references are entries of `references`.
    std::vector<Usd_point_instancer>                        point_instancers;
    // The `Brush` prims the root layer authors, in the order the layer spells
    // them (doc/erhe/usd_compatibility_design.md E4a). A brush prim is never a prim
    // of the lists above: the conversion stops at it, so its child mesh is no
    // scene content, and the caller makes one Brush item per record at the
    // path the prim has.
    std::vector<Usd_brush_prim>                             brushes;
    // The marked `NodeGraph` prims of the composed layer, in the order the
    // layer spells them (doc/erhe/usd_node_graphs.md R1). A graph prim is
    // never a prim of the lists above: the conversion stops at it, so its
    // `Shader` children are no scene content, and the caller rebuilds one
    // graph asset per record at the path the prim has.
    std::vector<Usd_node_graph>                             node_graphs;
    // Which material slot reads which graph (R2), keyed the way
    // `material_texture_bindings` is keyed. The slot is left unset by the
    // material conversion - the connection targets no `UsdUVTexture` - and
    // the caller binds it to the graph it rebuilt.
    std::vector<Usd_material_graph_binding>                 material_graph_bindings;

    // Stage constants the import consumed (see load_usd): the up axis and
    // metersPerUnit are applied to the top-level nodes as a root transform,
    // and reported here for the caller's log / UI.
    std::string up_axis{"Y"};
    double      meters_per_unit{1.0};
    // The root layer's `defaultPrim`, empty when the file names none: the prim
    // a reference without a prim path targets.
    std::string default_prim;
    // The asset paths of the root layer's `subLayers`, in the order the layer
    // spells them (strongest first). Their content is part of the composed
    // stage this load converted, so the list is what a caller needs to say
    // where the content came from - a save writes the composed content into
    // one layer (doc/erhe/usd.md).
    std::vector<std::string> sublayers;

    // The `DomeLight` prims the file authors, in the order the conversion
    // visited them. A dome is never a light of `lights`: erhe has no
    // environment map and the dome becomes ambient light.
    std::vector<Usd_dome_light> dome_lights;

    // The stage's time coordinates, as authored.
    Usd_time_codes time_codes;
    // The animation the file's time-sampled `xformOp:*` attributes become:
    // one Animation named after the file, holding one channel per sampled op
    // of every prim whose stack the channels can express
    // (doc/erhe/usd.md, "Time samples"). Empty when the file samples no
    // transform. It is a library item like the animations of a glTF file, and
    // the caller attaches it to the content library the same way.
    // A file with `Animation` prims (doc/erhe/usd.md, "Animation and sequence
    // prims") has one Animation per prim instead, each with the channels it
    // names, and the one named after the file last when channels are left.
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations;
    // The prim path of each of `animations`, empty for the file's own one.
    std::vector<std::string> animation_stage_paths;
    // The `Animation_sequence` prims of the file. The caller places each at
    // the path its prim has and judges its arrangement.
    std::vector<erhe::scene::Loaded_animation_sequence> sequences;
    // The skins the file's skinned meshes bind
    // (doc/erhe/usd_compatibility_design.md K1). One skin per (`Skeleton`,
    // `primvars:skel:geomBindTransform`) pair: the meshes one skeleton skins
    // through the same geometry bind transform share a skin, and a mesh with
    // a bind transform of its own gets a skin of its own. A skin's joints are
    // the `Xform` prims the skeleton's `joints` became, in that order, and
    // its pivot is the prim the `Skeleton` became. The meshes of `meshes`
    // already name their skin; the list is here for the reason `nodes` is -
    // so the caller can register what one file contributed.
    std::vector<std::shared_ptr<erhe::scene::Skin>>      skins;
    // The ambient light the first dome of `dome_lights` composes to
    // (`color * intensity * 2^exposure`), black when the file authors none.
    glm::vec3 ambient_light{0.0f, 0.0f, 0.0f};

    // The physics content of the file (doc/erhe/usd_compatibility.md, "Physics"),
    // in the format-neutral record the glTF reader fills too: the bodies the
    // `UsdPhysics` API schemas describe, the shapes their colliders name, the
    // physics materials, the collision groups and the joints. `physics_prims`
    // holds the USD half of the same content - where each record sits on the
    // stage, and the properties the neutral record has no field for.
    erhe::scene::Physics_description physics;
    Usd_physics                      physics_prims;

    // The draw modes the file's prims author, in the order the prims were
    // visited (doc/erhe/usd_compatibility.md, "Draw modes"). A draw-mode record is
    // never a prim of its own: it is an applied schema of the prim it names.
    std::vector<Usd_draw_mode> draw_modes;

    // The root layer's `customLayerData`, string entries only: what an erhe
    // save put there (the editor's scene state) and what another writer left
    // for a reader that understands it. Non-string entries are not reported.
    std::map<std::string, std::string> custom_layer_data;
};

// Whether the file being loaded is the root layer of the stage it belongs
// to, or a file composed under another stage as a reference / payload target
// (doc/erhe/usd_compatibility.md, stage-level constants). USD applies the root
// stage's `upAxis` and `metersPerUnit` and no other layer's, so only a `root`
// load turns those into the transform it puts on the top-level prims; a
// `referenced` load applies the identity, and the composing stage's own
// correction - which reaches the content through the carrier prim - is the
// only one there is. `Usd_data::up_axis` / `meters_per_unit` report the
// file's own values either way.
enum class Stage_metrics : unsigned int {
    root       = 0,
    referenced = 1
};

class Usd_load_arguments final
{
public:
    std::filesystem::path                    path;
    std::shared_ptr<erhe::scene::Node>       root_node;
    erhe::scene::Layer_id                    mesh_layer_id{0};
    Stage_metrics                            stage_metrics{Stage_metrics::root};
    // The `variants` selection a composition arc carries into this load, its
    // relative paths measured from the prim the arc targets. load_usd() hands
    // it to load_stage(), which validates it against the layer and records the
    // entries it kept on the stage; the conversion reads them from there, so a
    // convert_stage() of a stage loaded without them selects nothing.
    Usd_variant_selections                   variant_selections;
};

// Result of load_usd(). `error` is non-empty exactly when the load failed,
// in which case `data` is empty; `warning` can be non-empty either way.
class Usd_load_result final
{
public:
    Usd_data    data;
    std::string error;
    std::string warning;
};

// Load a USD file (through load_stage) and convert its composed stage into
// erhe scene content: nodes and transforms, meshes, materials, image
// references, cameras and lights, and the physics of `UsdPhysics` prims and
// API schemas. Values are read at the stage's default time code.
[[nodiscard]] auto load_usd(const Usd_load_arguments& arguments) -> Usd_load_result;

// Convert an already loaded stage. load_usd() is this plus load_stage().
[[nodiscard]] auto convert_stage(const Stage& stage, const Usd_load_arguments& arguments) -> Usd_load_result;

// ---------------------------------------------------------------------------
// Export (doc/erhe/usd_compatibility_design.md E1)
// ---------------------------------------------------------------------------

// A USD identifier: the C identifier grammar, no other characters. Every
// character outside [A-Za-z0-9_] becomes '_', and a name that starts with a
// digit gets a leading '_'. An empty name becomes "_". The writer applies
// this to every prim name and then makes the result sibling-unique with the
// same suffix rule erhe uses for item names (M2), so two names that sanitize
// onto one spelling still yield two prims.
[[nodiscard]] auto sanitize_usd_identifier(std::string_view name) -> std::string;

// How the prim an item is written as carries a property value. A prim of a
// USD schema - a Material, a Camera, a UsdLux light - spells the fields its
// schema owns natively, while a typeless prim (an `over` of
// doc/erhe/usd_compatibility_design.md X2, a `class` of X3) has no schema at all, so
// every value of it travels as an `erhe:Owner:name` custom attribute.
enum class Native_property_form : unsigned int {
    schema_attributes = 0,
    custom_attributes = 1
};

// The name the writer authors the property `owner`.`name` under on such a
// prim: the USD schema's own spelling where the prim carries the value
// natively, and `erhe:<owner>:<name>` everywhere else. The Properties
// window's composition-provenance line (doc/erhe/usd_compatibility_design.md X5)
// reads it, so the writer's naming rule is stated once, here. A bridged
// property - the transform, the item name, the tags - is not asked: it
// travels in the USD form that owns it, which the caller names.
[[nodiscard]] auto get_usd_authored_as(std::string_view owner, std::string_view name, Native_property_form form) -> std::string;

// One image the writer binds into a material's shading network. The caller
// resolves the image to a file: erhe::usd creates no GPU object and decodes
// nothing, so a texture without a source file (a generated one) has no entry
// here and the writer warns for that slot.
class Usd_save_texture final
{
public:
    std::size_t               material_index{0};
    Usd_material_texture_slot slot          {Usd_material_texture_slot::base_color};
    std::filesystem::path     path          {};
    // The USD color space of the source asset; a normal / occlusion map is raw.
    bool                      srgb          {true};
};

// One composition arc the writer authors on a prim. `source_path` names the
// file the arc targets as a path of the local file system; the writer writes
// it relative to the file it is saving, and writes no asset path at all when
// the two are the same file - the USD spelling of an internal reference. An
// empty `prim_path` names the target layer's default prim.
class Usd_save_reference final
{
public:
    std::filesystem::path source_path;
    std::string           prim_path;
    Usd_reference_kind    kind{Usd_reference_kind::reference};
    // The `variants` selection the carrier authors for what this arc brings
    // in. Every arc of one carrier holds the same entries; the writer writes
    // the entry of the empty path as the carrier's own `variants` metadatum
    // and a deeper one on the `over` prim at its relative path.
    std::vector<Usd_variant_selection> variant_selections;
};

// The composition arcs one prim of the scene carries. The prim is written as
// the referencing prim it is - its own class, name, transform and authored
// values, plus the `references` and `payload` list ops these arcs give it -
// and the prims below it are not written, because the arcs' targets supply
// them (doc/erhe/usd_compatibility_design.md X1). The caller names the arcs: the
// editor fills them from the carrier prim's own composition arc record
// (doc/erhe/item.md "Composition arcs").
class Usd_save_prim_references final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::vector<Usd_save_reference>        references;
    bool                                   is_sealed{false}; // the caller locks the content of the instance, not the user
};

// One material binding of one variant the writer authors
// (doc/erhe/usd_compatibility_design.md X4). `relative_path` is the path of the
// bound prim below the prim carrying the set, empty for that prim itself, and
// `material` is bound by the path the writer gives that material's prim.
class Usd_save_variant_binding final
{
public:
    std::string                                      relative_path;
    std::shared_ptr<const erhe::primitive::Material> material;
};

// One prim of the tree that belongs to one variant, written inside that
// variant's block as a `def` under `authored_name` and left out of the
// carrying prim's plain children. Its subtree goes with it.
class Usd_save_variant_prim final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::string                            authored_name;
};

// One variant the writer authors: its material bindings, the property
// opinions it holds in the same neutral form the reader recorded them in, and
// the prims it adds.
class Usd_save_variant final
{
public:
    std::string                                 name;
    std::vector<Usd_save_variant_binding>       bindings;
    std::vector<erhe::scene::Instance_override> overrides;
    std::vector<Usd_save_variant_prim>          prims;
    // The composition arcs the variant block authors, written inside the block
    // as its own `references` and `payload` list ops rather than on the prim
    // carrying the set.
    std::vector<Usd_save_reference>             references;
};

// One `variantSet` the writer authors on a prim: the `variantSets` list op,
// the `variants` selection and the variant blocks. A binding or an opinion at
// the empty relative path is written on the variant itself and a deeper one
// as an `over` prim at its relative path, the way X2 writes an override below
// a reference carrier. The prim's own attributes stay what the writer writes
// for the state the scene holds today, which the selected variant's opinions
// equal. A set naming an enclosing set and variant is written inside that
// variant's block - its `variantSets` list op and its `variants` selection on
// the block rather than on the prim - which is where the reader found it.
class Usd_save_variant_set final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::string                            set_name;
    std::string                            enclosing_set_name;
    std::string                            enclosing_variant_name;
    std::vector<Usd_save_variant>          variants;
    std::string                            selected;
};

// One brush of the scene the writer authors as a `Brush` prim
// (doc/erhe/usd_compatibility_design.md E4a). erhe::usd names no editor type, so the
// caller hands over what the brush holds: `item` is the brush prim itself,
// whose place in the tree decides where the prim goes, and the rest is what
// the prim carries. A brush prim of the tree the caller does not list here is
// written without geometry, and named in a warning.
class Usd_save_brush final
{
public:
    std::shared_ptr<const erhe::Item_base>           item;
    std::shared_ptr<const erhe::geometry::Geometry>  geometry;
    float                                            density{1.0f};
    // The `erhe:Brush:normal_style` token, spelled as the glTF field is.
    std::string                                      normal_style;
    std::shared_ptr<const erhe::primitive::Material> material;
};

// One node graph of the scene the writer authors as a marked `NodeGraph`
// prim (doc/erhe/usd_node_graphs.md 2.4, section 4). erhe::usd names no
// editor type (R6), so the caller hands the graph over as a neutral record:
// `item` is the graph asset prim itself, whose place in the tree decides where
// the `NodeGraph` prim goes (an item without a parent becomes a top-level
// prim), and the rest is what the prim carries. Being
// named here is what makes the item a graph prim to the writer, so a graph the
// caller does not list is written as the plain prim its class says it is.
class Usd_save_node_graph final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    // The `erhe:graph:format` marker token.
    std::string                            format;
    std::vector<Usd_node_graph_pin>        outputs;
    // The nodes in the order they are written, which is the order a reload
    // reads them back in (R4).
    std::vector<Usd_node_graph_node>       nodes;
    // Written as the `erhe:graph:descriptors` string when not empty.
    std::string                            descriptors;
    // Written as the `erhe:graph:groups` string when not empty.
    std::string                            groups;
    // Written as the `erhe:graph:time` float when not 0.
    float                                  time{0.0f};
    // The evaluated geometry of a geometry graph, written as the child
    // `def Mesh "result"` a brush's geometry is written as. A texture graph
    // and a geometry graph that has evaluated nothing hand over none, and
    // then no child is written.
    std::shared_ptr<const erhe::geometry::Geometry> geometry;
};

// One material slot the writer feeds from a texture node graph instead of
// from an image (doc/erhe/usd_node_graphs.md R2): the slot's
// `UsdPreviewSurface` input is connected to the graph's first interface
// output and no `UsdUVTexture` is written for it. The keying is the one
// Usd_save_texture uses, and `graph` is the item of the Usd_save_node_graph
// entry the connection names.
class Usd_save_material_graph_binding final
{
public:
    std::size_t                            material_index{0};
    Usd_material_texture_slot              slot          {Usd_material_texture_slot::base_color};
    std::shared_ptr<const erhe::Item_base> graph;
};

// One instance prim of a point instancer the writer is handed
// (doc/erhe/usd_compatibility_design.md S1): the prim, and which of the instancer's
// prototypes it instances - the index into the prototypes the writer names in
// `rel prototypes`, which is the abstract children in tree order. The caller
// derives it from what the instance actually references, so it follows the
// tree the way the transform does.
class Usd_save_point_instance final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::size_t                            proto_index{0};
};

// One `PointInstancer` prim of the scene and the prims that are its
// expansion (doc/erhe/usd_compatibility_design.md S1). `instances` names the
// instancer's instance children, in instance order: the writer leaves them
// out of the prims it writes and recomputes `positions`, `orientations`,
// `scales` and `protoIndices` from them, so an instance a user moved,
// deleted or duplicated persists. Every other child of the instancer is a
// prototype, written where it sits and named by `rel prototypes` in tree
// order. erhe::usd names no editor type, so the caller is what decides which
// children are instances and which prototype each one instances (the editor:
// the children carrying a composition arc, resolved against the prototype
// children).
class Usd_save_point_instancer final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::vector<Usd_save_point_instance>   instances;
};

// What save_usda() writes. The content is erhe's own - the writer is handed
// the scene it is to write, not a Usd_data - and the stage constants are the
// caller's choice (the defaults are what erhe means: Y up, metres).
// One physics record on the write side: the prim of the tree the record sits
// on, and the erhe-only values of it the neutral description has no field for
// (`Usd_physics_property`, in the same erhe property text the read side
// hands back). The writer authors the record's schema on the prim the item
// becomes, so the two-pass planner decides where it lands. A joint-settings
// record with no item has no prim of its own: its limits and drives are
// written inline on every joint that uses it.
class Usd_save_physics_record final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    std::vector<Usd_physics_property>      properties;
};

// The physics of a scene to write (doc/erhe/usd_compatibility.md, "Physics"): the
// format-neutral description, the USD half of each of its records, and the
// physics world's gravity. The record lists are index for index with the
// description's lists, the way `Usd_physics` is on the read side; a list
// shorter than the description's leaves the records beyond it without an item
// and without erhe-only values.
class Usd_save_physics final
{
public:
    const erhe::scene::Physics_description* description{nullptr};
    std::vector<Usd_save_physics_record>    materials;
    std::vector<Usd_save_physics_record>    collision_filters;
    std::vector<Usd_save_physics_record>    joint_settings;
    std::vector<Usd_save_physics_record>    bodies;
    bool                                    has_physics_scene{false};
    std::optional<glm::vec3>                gravity_direction;
    std::optional<float>                    gravity_magnitude;
};

// One draw-mode record to write: the prim of the tree it sits on and the
// attributes to author on it. The writer applies `GeomModelAPI` to the prim
// the item becomes and spells exactly the record's authored values, so a file
// that authored none keeps none.
class Usd_save_draw_mode final
{
public:
    std::shared_ptr<const erhe::Item_base> item;
    erhe::scene::Draw_mode_description     description;
};

class Usd_save_arguments final
{
public:
    std::filesystem::path                                   path;
    // The node whose children are written. The root node itself is not a
    // prim: an erhe item path excludes the root's own name (M1), so the
    // root's children are the stage's top-level prims.
    std::shared_ptr<const erhe::scene::Node>                root_node;
    // Items the application keeps out of the stage, as the glTF exporter's
    // Gltf_export_arguments: a prim whose flag bits meet
    // excluded_item_flag_bits (the editor's rendertarget meshes) is written
    // without its mesh, and a prim whose type bits meet
    // excluded_item_type_bits (the editor's joint prims, written from the
    // physics description) is not planned as a prim.
    uint64_t                                                excluded_item_flag_bits{0};
    uint64_t                                                excluded_item_type_bits{0};
    // The scene's own materials, in the order `textures` indexes them. Where
    // a material prim goes on the stage is decided by the tree - a material
    // is a prim of it (doc/erhe/usd_compatibility_design.md U4) - so this list is
    // the texture index alone: a material listed here but absent from the
    // tree is not written, and a material of the tree that is not listed is
    // written without textures.
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    std::vector<Usd_save_texture>                           textures;
    // The prims that carry composition arcs, one entry per carrier prim. A
    // carrier is written with its arcs and nothing below it; a child of a
    // carrier that instantiation did not seal is a prim the user parented
    // there, and the writer names it in a warning and leaves it out (X1
    // protects the structure inside a reference; X2 decides what such a prim
    // becomes).
    std::vector<Usd_save_prim_references>                   references;
    // The variant sets the scene's prims carry, one entry per set. One prim
    // can carry more than one, and a set is written on the prim its `item`
    // names.
    std::vector<Usd_save_variant_set>                       variant_sets;
    // The brushes the scene's tree holds, one entry per brush prim.
    std::vector<Usd_save_brush>                             brushes;
    // The texture node graphs the scene's tree holds, one entry per graph
    // asset prim (doc/erhe/usd_node_graphs.md).
    std::vector<Usd_save_node_graph>                        node_graphs;
    // The material slots fed by one of those graphs.
    std::vector<Usd_save_material_graph_binding>            material_graph_bindings;
    // The scene's animations (doc/erhe/usd_compatibility_design.md K1). The writer
    // takes the channels of them that drive a joint prim of a skeleton it
    // writes and authors those as that skeleton's `SkelAnimation` prim; every
    // other channel is carried by the sampled `xformOp`s of the prim it
    // drives, so an animation the list does not name loses only its joint
    // channels. A tree that holds an `Animation_sequence`, or a list of more
    // than one, is written with the animations of the tree as prims of their
    // own (doc/erhe/usd.md, "Animation and sequence prims").
    std::vector<std::shared_ptr<erhe::scene::Animation>>    animations;
    // The point instancers the scene's tree holds, one entry per instancer
    // prim. An instancer prim of the tree the list does not name is written
    // with its children as plain prims and no instance arrays, and named in a
    // warning.
    std::vector<Usd_save_point_instancer>                   point_instancers;
    // Written verbatim as the root layer's `customLayerData`, one string
    // entry per pair: how the editor carries its own scene state in a USD
    // file (doc/editor/scene_serialization.md, USD-backed scenes).
    std::map<std::string, std::string>                      custom_layer_data;
    // The `DomeLight` prims to write, one top-level prim each: the domes a
    // load recorded (Usd_data::dome_lights). The scene's own ambient light is
    // carried by the `customLayerData` scene block, not by a dome, so a scene
    // that never read one writes none.
    std::vector<Usd_dome_light>                             dome_lights;
    // The rate the layer's time codes are in. The writer authors
    // `timeCodesPerSecond`, `startTimeCode` and `endTimeCode` only when it
    // wrote at least one time-sampled xformOp, and takes the range from the
    // samples it wrote; the rate is the caller's, carried from the load
    // (Usd_data::time_codes), so a file's own rate survives a round trip.
    double                                                  time_codes_per_second{24.0};
    // The physics to write, empty when the scene has none.
    Usd_save_physics                                        physics;
    // The draw modes to write, one entry per prim that carries one.
    std::vector<Usd_save_draw_mode>                         draw_modes;
    std::string                                             up_axis        {"Y"};
    double                                                  meters_per_unit{1.0};
};

// Result of save_usda(). `error` is non-empty exactly when the save failed;
// `warning` collects everything the writer had to leave out or say another way;
// `lost_content` is the part of it that a reload does not give back, one entry each.
class Usd_save_result final
{
public:
    std::string              error;
    std::string              warning;
    std::vector<std::string> lost_content;
};

// Write one `.usda` layer holding the scene under Usd_save_arguments::root_node:
// Xform / Mesh / GeomSubset / Camera / UsdLux prims per doc/erhe/usd_compatibility.md,
// a `Material` prim with its Shader network where the erhe material sits in
// the tree, local property values only (D32), erhe-only properties as
// `erhe:Owner:name` custom attributes and item tags as UsdCollectionAPI
// collections on the default prim. A prim named in
// Usd_save_arguments::references is written as a referencing prim - its arcs
// as `references` and `payload` list ops, and nothing below it. Failures are
// values, not exceptions.
[[nodiscard]] auto save_usda(const Usd_save_arguments& arguments) -> Usd_save_result;

// save_usda() in two steps, for a caller that writes on a worker thread
// (doc/erhe/usd.md, "Saving on a worker thread").
class Usd_save final
{
public:
    // Reads every item the file is written from; on the thread that owns the scene. `arguments` outlives this object.
    explicit Usd_save(const Usd_save_arguments& arguments);
    ~Usd_save() noexcept;

    Usd_save(const Usd_save&)            = delete;
    Usd_save& operator=(const Usd_save&) = delete;

    // The vertex data and the file; on any thread, while the scene may change. A second call is refused with an error.
    [[nodiscard]] auto write() -> Usd_save_result;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

// Where each prim of `arguments` lands on the stage, by the item it is: the
// paths pass one of save_usda() assigns, without writing anything. The writer
// decides a prim's path from the tree, the identifier spelling of its name,
// the sibling-unique suffix it may need and the `World` prim that gathers a
// scene's top-level prims when there is more than one of them, so a caller
// that has to name a prim in what it writes INTO the file - the editor's
// scene block naming the prim a graph drives - plans first, fills its own
// state with these paths, and hands the same arguments to save_usda(), which
// plans identically and so lands every prim where this said it would. The
// paths are stage paths (a leading `/`); a prim the write leaves out is
// absent from the map.
[[nodiscard]] auto plan_usd_prim_paths(const Usd_save_arguments& arguments) -> std::map<const erhe::Item_base*, std::string>;

} // namespace erhe::usd
