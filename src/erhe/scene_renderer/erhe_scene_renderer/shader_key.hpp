#pragma once

#include "erhe_hash/hash.hpp"
#include "erhe_primitive/enums.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace erhe::dataformat { class Vertex_format; enum class Format : unsigned int; }
namespace erhe::primitive  { class Material; }
namespace erhe::graphics   { class Shader_define_constants; }
namespace erhe::scene {
    class Mesh;
    class Light;
    class Light_layer;
    enum class Light_type : unsigned int;
}

namespace erhe::scene_renderer {

// Per-viewport debug-visualization selection that replaces the
// shader ERHE_DEBUG_* defines. Each enum value compiles a distinct
// variant of the shader that overrides the final fragment color.
// Keep in sync with the ERHE_SHADER_DEBUG_* macros in shader and with
// the c_shader_debug_strings table consumers (editor UI).
enum class Shader_debug : uint16_t
{
    none               = 0,
    vertex_normal      = 1,
    fragment_normal    = 2,
    normal_texture     = 3,
    tangent            = 4,
    vertex_tangent_w   = 5,
    bitangent          = 6,
    texcoord_0         = 7,
    texcoord_1         = 8,
    base_color_texture = 9,
    vertex_color_rgb   = 10,
    vertex_color_alpha = 11,
    aniso_strength     = 12,
    aniso_texcoord     = 13,
    vdotn              = 14,
    ldotn              = 15,
    hdotv              = 16,
    joint_indices      = 17,
    joint_weights      = 18,
    omega_o            = 19,
    omega_i            = 20,
    omega_g            = 21,
    vertex_valency     = 22,
    polygon_edge_count = 23,
    metallic           = 24,
    roughness          = 25,
    occlusion          = 26,
    emissive           = 27,
    shadowmap_texels   = 28,
    misc               = 29,
    shadow_visibility  = 30,
    vdotn_dim          = 31,
    texcoord_2         = 32,
    ddgi_irradiance    = 33,
    joint_weight_ramp  = 34,
    vdotn_tinted       = 35,
    world_position     = 36,
    base_color         = 37,
    detail_blend_weight = 38,
    terrain_checker    = 39,
    terrain_height_map = 40,
    terrain_layer_weights = 41,
    terrain_layer_blend_weights = 42,
    terrain_walkability = 43,
    normal_curvature = 44
};

// The value a debug mode shows at full color (normal_curvature: 1 / world length); a value outside is refused.
inline constexpr float c_shader_debug_range_default = 1.0f;
inline constexpr float c_shader_debug_range_min     = 1.0e-6f;
inline constexpr float c_shader_debug_range_max     = 1.0e6f;
[[nodiscard]] constexpr auto is_valid_shader_debug_range(const float range) -> bool
{
    return (range >= c_shader_debug_range_min) && (range <= c_shader_debug_range_max); // false for NaN
}
[[nodiscard]] constexpr auto uses_shader_debug_range(const Shader_debug shader_debug) -> bool
{
    return shader_debug == Shader_debug::normal_curvature;
}

// User-visible display strings matching the Shader_debug enum, in
// enum order. Used by the Scene_view_config_window combo.
inline constexpr const char* c_shader_debug_strings[] = {
    "None",
    "Vertex Normal",
    "Fragment Normal",
    "Normal Texture",
    "Tangent",
    "Vertex Tangent W",
    "Bitangent",
    "TexCoord 0",
    "TexCoord 1",
    "Base Color Texture",
    "Vertex Color RGB",
    "Vertex Color Alpha",
    "Aniso Strength",
    "Aniso TexCoord",
    "V.N",
    "L.N",
    "H.V",
    "Joint Indices",
    "Joint Weights",
    "Omega o",
    "Omega i",
    "Omega g",
    "Vertex Valency",
    "Polygon Edge Count",
    "Metallic",
    "Roughness",
    "Occlusion",
    "Emissive",
    "Shadowmap Texels",
    "Debug Miscellaneous",
    "Shadow Visibility",
    "V.N (dim)",
    "TexCoord 2 (Lightmap)",
    "DDGI Irradiance",
    "Joint Weight Ramp",
    "V.N (tinted)",
    "World Position",
    "Base Color (resolved)",
    "Detail Blend Weight",
    "Terrain Checker",
    "Terrain Height Map",
    "Terrain Layer Weights",
    "Terrain Layer Blend Weights",
    "Terrain Walkability",
    "Normal Curvature"
};

// The variant axes (doc/erhe/shader_variants.md "Axis classes"): X(NAME, CLASS) for a bool axis,
// X(NAME, CLASS, VALUE_COUNT) for an int axis, VALUE_COUNT 0 for a count.
#define ERHE_SHADER_BOOL(X) \
    X(USE_BASE_COLOR_TEXTURE,           primitive)    \
    X(USE_METALLIC_ROUGHNESS_TEXTURE,   primitive)    \
    X(USE_NORMAL_TEXTURE,               primitive)    \
    X(USE_OCCLUSION_TEXTURE,            primitive)    \
    X(USE_EMISSION_TEXTURE,             primitive)    \
    X(USE_DETAIL_BLEND,                 compile_time) \
    X(USE_DETAIL_BLEND_TEXTURE,         compile_time) \
    X(USE_DETAIL_BLEND_NOISE,           compile_time) \
    X(USE_CIRCULAR_BRUSHED_METAL,       compile_time) \
    X(IDENTITY_TEXTURE_TRANSFORM,       compile_time) \
    X(USE_SKINNING,                     compile_time) \
    X(WORLD_SPACE_VERTICES,             compile_time) \
    X(USE_WIND,                         compile_time) \
    X(USE_WIND_VERTEX_STREAM,           compile_time) \
    X(USE_VERTEX_VARYING_NORMAL,        compile_time) \
    X(USE_VERTEX_VARYING_TANGENT,       compile_time) \
    X(USE_VERTEX_VARYING_BITANGENT,     compile_time) \
    X(USE_VERTEX_VARYING_TEXCOORD0,     compile_time) \
    X(USE_VERTEX_VARYING_TEXCOORD1,     compile_time) \
    X(USE_VERTEX_VARYING_TEXCOORD2,     compile_time) \
    X(USE_VERTEX_VARYING_NODE_POSITION, compile_time) \
    X(USE_VERTEX_VARYING_COLOR,         compile_time) \
    X(USE_VERTEX_VARYING_ANISO_CONTROL, compile_time) \
    X(VARIANT_DEPTH_ONLY,               compile_time) \
    X(VARIANT_ID_RENDER,                compile_time) \
    X(VARIANT_BRUSH_PREVIEW,            compile_time) \
    X(VARIANT_SHADOW_DISTANCE,          compile_time) \
    X(VARIANT_SHADOW_CUBE,              compile_time) \
    X(VARIANT_POINTS,                   compile_time) \
    X(SOLID_WIREFRAME,                  compile_time) \
    X(USE_DDGI,                         environment)  \
    X(LIGHT_SHADING_CLUSTERED,          compile_time) \
    X(USE_LIGHTMAP,                     environment)  \
    X(VARIANT_PVS_DEPTH,                compile_time) \
    X(VARIANT_PVS_ID,                   compile_time) \
    X(FLAT_DRAW_COLOR,                  compile_time) \
    X(VARIANT_SHADOW_TINT,              compile_time) \
    X(USE_SHADOW_TINT,                  environment)  \
    X(USE_LAYER_MATERIALS,              compile_time) \
    X(USE_LAYER_HEIGHT_BLEND,           compile_time) \
    X(USE_LAYER_WEIGHT_STREAM,          compile_time) \
    X(USE_WIREFRAME_STREAM,             compile_time) \
    X(USE_LAYER_WETNESS,                compile_time) \
    X(USE_MACRO_VARIATION,              compile_time) \
    X(VARIANT_SDF_RAYMARCH,             compile_time) \
    X(GENERIC,                          compile_time)

#define ERHE_SHADER_INT(X) \
    X(LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED,     environment,  0)   \
    X(LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED, environment,  0)   \
    X(LIGHT_COUNT_SPOT_SHADOWMAPPED,            environment,  0)   \
    X(LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED,        environment,  0)   \
    X(LIGHT_COUNT_POINT_SHADOWMAPPED,           environment,  0)   \
    X(LIGHT_COUNT_POINT_NOT_SHADOWMAPPED,       environment,  0)   \
    X(BXDF_MODEL,                               primitive,    6)   \
    X(MATERIAL_BLENDING_MODE,                   primitive,    7)   \
    X(SHADER_DEBUG,                             compile_time, 45)  \
    X(SHADOW_FILTER,                            compile_time, 7)   \
    X(SHADOW_BIAS,                              compile_time, 3)   \
    X(SHADOW_TECHNIQUE,                         compile_time, 2)   \
    X(SHADOW_DEPTH_BITS,                        environment,  33)  \
    X(SHADER_MULTIVIEW_COUNT,                   compile_time, 0)   \
    X(BASE_COLOR_TEXGEN_MODE,                   compile_time, 11)  \
    X(METALLIC_ROUGHNESS_TEXGEN_MODE,           compile_time, 11)  \
    X(NORMAL_TEXGEN_MODE,                       compile_time, 11)  \
    X(NORMAL_TEXTURE_ENCODING,                  compile_time, 6)   \
    X(OCCLUSION_TEXGEN_MODE,                    compile_time, 11)  \
    X(EMISSIVE_TEXGEN_MODE,                     compile_time, 11)  \
    X(CIRCULAR_BRUSHED_METAL_TEXGEN_MODE,       compile_time, 11)  \
    X(DETAIL_BLEND_TEXGEN_MODE,                 compile_time, 11)  \
    X(DETAIL_BLEND_NOISE_SPACE,                 compile_time, 2)   \
    X(VERTEX_POSITION_ENCODING,                 compile_time, 2)   \
    X(VERTEX_TEXCOORD_ENCODING,                 compile_time, 2)   \
    X(VERTEX_TBN_ENCODING,                      compile_time, 2)   \
    X(VERTEX_JOINT_WEIGHTS_ENCODING,            compile_time, 2)   \
    X(SPECULAR_ANTI_ALIASING,                   compile_time, 3)   \
    X(OVERDRAW,                                 compile_time, 4)   \
    X(OVERDRAW_WEIGHT,                          compile_time, 0)   \
    X(FP16_PATHS,                               compile_time, 256)

enum class Shader_bool : uint32_t {
#define ERHE_X(PARAM, CLASS) PARAM,
    ERHE_SHADER_BOOL(ERHE_X)
#undef ERHE_X
    count
};

enum class Shader_int : uint32_t {
#define ERHE_X(PARAM, CLASS, VALUE_COUNT) PARAM,
    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X
    count
};

// A set of Shader_bool axes, one bit per axis.
using Shader_bool_mask = uint64_t;

[[nodiscard]] inline auto make_shader_bool_mask(const Shader_bool param) -> Shader_bool_mask
{
    return Shader_bool_mask{1} << static_cast<uint32_t>(param);
}

// Where the value of an axis comes from: the source (a define), or at run time
// the draw's key or the pass's environment key.
enum class Shader_axis_class : uint8_t
{
    compile_time = 0,
    primitive    = 1,
    environment  = 2
};

class Shader_axis_declaration
{
public:
    Shader_axis_class axis_class {Shader_axis_class::compile_time};
    uint32_t          value_count{0}; // one past the largest value; 0 for a count axis
};

// A declaration and, for a run-time axis, its bits in the packed words of its class.
class Shader_axis_info
{
public:
    Shader_axis_class axis_class {Shader_axis_class::compile_time};
    uint32_t          value_count{0};
    uint32_t          word       {0};
    uint32_t          shift      {0};
    uint32_t          width      {0}; // 0: no packed bits
};

inline constexpr std::size_t shader_bool_axis_count  = static_cast<std::size_t>(Shader_bool::count);
inline constexpr std::size_t shader_int_axis_count   = static_cast<std::size_t>(Shader_int::count);
inline constexpr std::size_t shader_axis_word_count  = 2;

using Shader_axis_words             = std::array<uint32_t, shader_axis_word_count>;
using Shader_bool_axis_declarations = std::array<Shader_axis_declaration, shader_bool_axis_count>;
using Shader_int_axis_declarations  = std::array<Shader_axis_declaration, shader_int_axis_count>;

inline constexpr Shader_bool_axis_declarations c_shader_bool_axis_declarations{{
#define ERHE_X(PARAM, CLASS) Shader_axis_declaration{Shader_axis_class::CLASS, 2u},
    ERHE_SHADER_BOOL(ERHE_X)
#undef ERHE_X
}};

inline constexpr Shader_int_axis_declarations c_shader_int_axis_declarations{{
#define ERHE_X(PARAM, CLASS, VALUE_COUNT) Shader_axis_declaration{Shader_axis_class::CLASS, VALUE_COUNT},
    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X
}};

class Shader_axis_table
{
public:
    [[nodiscard]] constexpr auto get(const Shader_bool axis) const -> const Shader_axis_info& { return bool_axes[static_cast<std::size_t>(axis)]; }
    [[nodiscard]] constexpr auto get(const Shader_int  axis) const -> const Shader_axis_info& { return int_axes [static_cast<std::size_t>(axis)]; }
    [[nodiscard]] constexpr auto is_run_time(const Shader_bool axis) const -> bool { return get(axis).axis_class != Shader_axis_class::compile_time; }
    [[nodiscard]] constexpr auto is_run_time(const Shader_int  axis) const -> bool { return get(axis).axis_class != Shader_axis_class::compile_time; }

    std::array<Shader_axis_info, shader_bool_axis_count> bool_axes{};
    std::array<Shader_axis_info, shader_int_axis_count>  int_axes {};
};

// Not constexpr, so that a constant evaluated table that overflows fails to compile.
void fail_shader_axis_words_overflow();

// Assigns the packed bits of the run-time axes, per class, bool axes first, no axis straddling two words.
[[nodiscard]] constexpr auto make_shader_axis_table(
    const Shader_bool_axis_declarations& bool_declarations,
    const Shader_int_axis_declarations&  int_declarations
) -> Shader_axis_table
{
    Shader_axis_table table{};
    std::array<uint32_t, 3> next_bit{}; // per Shader_axis_class
    const auto place = [&next_bit](Shader_axis_info& info, const Shader_axis_declaration& declaration) {
        info.axis_class  = declaration.axis_class;
        info.value_count = declaration.value_count;
        if ((declaration.axis_class == Shader_axis_class::compile_time) || (declaration.value_count < 2)) {
            return;
        }
        const uint32_t width = static_cast<uint32_t>(std::bit_width(declaration.value_count - 1u));
        uint32_t&      bit   = next_bit[static_cast<std::size_t>(declaration.axis_class)];
        if (((bit % 32u) + width) > 32u) {
            bit = ((bit / 32u) + 1u) * 32u;
        }
        if ((bit + width) > (32u * shader_axis_word_count)) {
            fail_shader_axis_words_overflow();
        }
        info.word  = bit / 32u;
        info.shift = bit % 32u;
        info.width = width;
        bit += width;
    };
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        place(table.bool_axes[i], bool_declarations[i]);
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        place(table.int_axes[i], int_declarations[i]);
    }
    return table;
}

inline constexpr Shader_axis_table c_shader_axis_table = make_shader_axis_table(c_shader_bool_axis_declarations, c_shader_int_axis_declarations);

// How the standard vertex shader reaches world space from a mesh's vertices
// (doc/erhe/shader_variants.md "World-space vertices"): through the node's
// world_from_node, through the skin's joints (USE_SKINNING, when the vertex
// format carries the joint attributes), or not at all - the mesh carries
// Item_flags::world_space (WORLD_SPACE_VERTICES). Mutually exclusive.
enum class Vertex_space : uint8_t
{
    node    = 0,
    skinned = 1,
    world   = 2
};

[[nodiscard]] auto c_str(Vertex_space vertex_space) -> const char*;

// The mesh's Vertex_space from its skin, its wind response and its Item_flags::world_space.
[[nodiscard]] auto get_vertex_space(const erhe::scene::Mesh& mesh) -> Vertex_space;

// Whether the standard vertex shader displaces the node-space position by the
// wind (USE_WIND, doc/erhe/scene_renderer.md "Wind response"): a mesh with a
// wind response sways; only with Vertex_space::node.
enum class Vertex_motion : uint8_t
{
    rest = 0,
    wind = 1
};

[[nodiscard]] auto c_str(Vertex_motion vertex_motion) -> const char*;

// The mesh's Vertex_motion from its wind response.
[[nodiscard]] auto get_vertex_motion(const erhe::scene::Mesh& mesh) -> Vertex_motion;

class Shader_key
{
public:
    static_assert(
        static_cast<uint32_t>(Shader_bool::count) <= 64,
        "Variant_key: boolean axes must fit in a Shader_bool_mask"
    );

    Shader_key();
    ~Shader_key() noexcept;

    // The key's defines, with the ERHE_HAS_ / ERHE_IS_ / ERHE_VALUE_ forms of every axis
    // (doc/erhe/shader_variants.md "Axis forms"); table is replaced by tests only.
    [[nodiscard]] auto get_defines(const Shader_axis_table& table = c_shader_axis_table) const -> std::vector<std::pair<std::string, std::string>>;

    // The named constants of the enum-valued int axes of get_defines()
    // (Shader_stages_create_info::define_constants).
    [[nodiscard]] auto get_define_constants() const -> std::vector<erhe::graphics::Shader_define_constants>;

    [[nodiscard]] auto describe() const -> std::string;

    [[nodiscard]] auto get(const Shader_bool param) const -> bool
    {
        const Shader_bool_mask bit = make_shader_bool_mask(param);
        return (bool_mask & bit) == bit;
    }
    void set(const Shader_bool param, const bool value)
    {
        const Shader_bool_mask bit = make_shader_bool_mask(param);
        if (value) {
            bool_mask |= bit;
        } else {
            bool_mask &= ~bit;
        }
    }

    [[nodiscard]] auto get(const Shader_int param) const -> uint32_t
    {
        return int_values.at(static_cast<size_t>(param));
    }
    void set(const Shader_int param, const uint32_t value)
    {
        int_values.at(static_cast<size_t>(param)) = value;
    }

    [[nodiscard]] auto operator==(const Shader_key& other) const noexcept -> bool = default;

    [[nodiscard]] auto get_hash() const -> uint64_t
    {
        constexpr std::uint64_t seed = 14695981039346656037ull;
        std::uint64_t hash = erhe::hash::hash(&bool_mask, sizeof(bool_mask), seed);
        hash = erhe::hash::hash(int_values.data(), sizeof(int_values), hash);
        if (blending_mode.has_value()) {
            hash = erhe::hash::hash(static_cast<uint8_t>(blending_mode.value()), hash);
        }
        return hash;
    }

    // The erhe::primitive::Blending_class of blending_mode; a key no
    // material was derived into classifies like the default material
    // record, opaque (erhe::primitive::get_blending_class(const Material*)).
    [[nodiscard]] auto get_blending_class() const -> erhe::primitive::Blending_class;

    [[nodiscard]] auto derive(
        const erhe::primitive::Material*       material,
        const erhe::dataformat::Vertex_format* vertex_format,
        Vertex_space                           vertex_space,
        Vertex_motion                          vertex_motion
    ) const -> Shader_key;

    Shader_bool_mask                                             bool_mask{0};
    std::array<uint32_t, static_cast<size_t>(Shader_int::count)> int_values;
    std::optional<erhe::primitive::Material_blending_mode>       blending_mode;
};

class Shader_key_hash
{
public:
    [[nodiscard]] auto operator()(const Shader_key& key) const noexcept -> std::size_t;
};

// Light type bucket index used by Light_count_limits / Light_layer_partition:
// directional, spot, point, other. "other" is never shaded by the standard
// shader (its light loops cover the first three).
[[nodiscard]] auto light_type_index(erhe::scene::Light_type type) -> std::size_t;
inline constexpr std::size_t light_type_count = 4;

// How the standard shader loops the shaded lights (doc/plans/clustered_lights.md
// C1, C5). loops: per type loops whose bounds are the six LIGHT_COUNT_*
// shader key axes. clustered: the directional loops take the light block's
// runtime counts and the spot / point loops take the fragment's light cluster
// list; the LIGHT_SHADING_CLUSTERED axis is set and the six count axes stay 0.
// automatic is a Light_count_limits value only: compute_light_layer_partition
// resolves it to clustered when more than automatic_clustered_light_count
// lights are active, else to loops, so a Light_layer_partition never carries
// it.
enum class Light_shading : unsigned int
{
    loops     = 0,
    clustered = 1,
    automatic = 2
};
inline constexpr std::size_t automatic_clustered_light_count = 16;
[[nodiscard]] auto c_str(Light_shading light_shading) -> const char*;

// Per light type limits on how many lights are shaded, from the active
// graphics preset (Graphics_preset_entry::*_shadow_light_count /
// *_unshadowed_light_count): per_type_shadow[t] lights of type t are
// shadow-mapped, and per_type_unshadowed[t] more are shaded without a shadow
// map. Lights are handed out in input order: an active light takes a shadow
// slot of its type while it casts shadows and the shadow limit has room,
// otherwise an unshadowed slot while the unshadowed limit has room, otherwise
// it is not shaded at all (no UBO slot). This is applied identically by
// compute_light_layer_partition (shader variant light loop bounds) and
// Light_projections::apply (UBO slot / shadow layer assignment), so the
// forward pass, Light_buffer and Shadow_renderer always agree.
//
// The shadow limits also size the shadow maps: directional + spot shadow
// lights share the 2D shadow map array (layer count = their sum), each point
// shadow light gets a cube of the cube-map array. Callers with no shadow map
// pass zero shadow limits: every light within the unshadowed limits is then
// shaded unshadowed. Default = no lights shaded.
//
// When light_shading is (or resolves to) clustered, the unshadowed limits
// are not used: every active light is shaded up to max_light_count, and the
// shadow limits pick the shadow-mapped ones.
// Item_flags masks that keep active lights out of the shaded set
// (doc/erhe/scene_renderer.md "Muted and solo lights"): while any light
// carries a solo bit only those lights are shaded, otherwise a light
// carrying a muted bit is not. The application names the bits.
class Light_filter
{
public:
    [[nodiscard]] auto operator==(const Light_filter& other) const -> bool = default;

    uint64_t muted_flag_bits{0};
    uint64_t solo_flag_bits {0};
};

// Whether some light of `lights` carries a solo bit of `filter`.
[[nodiscard]] auto has_solo_light(std::span<const std::shared_ptr<erhe::scene::Light>> lights, const Light_filter& filter) -> bool;
// Light::is_active() and not silenced by the filter; `solo` is has_solo_light() of the lights.
[[nodiscard]] auto is_light_shaded(const erhe::scene::Light& light, const Light_filter& filter, bool solo) -> bool;

class Light_count_limits
{
public:
    std::size_t per_type_shadow    [light_type_count] {0, 0, 0, 0}; // directional, spot, point, other
    std::size_t per_type_unshadowed[light_type_count] {0, 0, 0, 0};
    // Bound on the number of shaded lights of all types together (the light
    // array capacity); a light that finds the total full is not shaded.
    std::size_t max_light_count{std::numeric_limits<std::size_t>::max()};
    Light_shading light_shading{Light_shading::loops};
    Light_filter  filter{};

    // Number of 2D shadow map array layers (directional + spot shadow lights).
    [[nodiscard]] auto shadow_map_2d_layer_count() const -> std::size_t
    {
        return per_type_shadow[0] + per_type_shadow[1];
    }
    // Number of point light shadow cubes.
    [[nodiscard]] auto point_shadow_cube_count() const -> std::size_t
    {
        return per_type_shadow[2];
    }
    // Same unshadowed limits, no shadow-mapped lights: what a renderer with
    // no shadow map (or shadows disabled) shades with.
    [[nodiscard]] auto without_shadows() const -> Light_count_limits
    {
        Light_count_limits result{};
        for (std::size_t t = 0; t < light_type_count; ++t) {
            result.per_type_unshadowed[t] = per_type_unshadowed[t];
        }
        result.max_light_count = max_light_count;
        result.light_shading   = light_shading;
        result.filter          = filter;
        return result;
    }
    // Same shadow / unshadowed limits for directional, spot and point.
    [[nodiscard]] static auto uniform(const std::size_t shadow_count, const std::size_t unshadowed_count) -> Light_count_limits
    {
        return Light_count_limits{
            .per_type_shadow     = {shadow_count,     shadow_count,     shadow_count,     0},
            .per_type_unshadowed = {unshadowed_count, unshadowed_count, unshadowed_count, 0}
        };
    }
};

class Light_layer_partition
{
public:
    [[nodiscard]] auto operator==(const Light_layer_partition& other) const -> bool = default;

    std::size_t   per_type_shadow   [light_type_count] {0, 0, 0, 0};
    std::size_t   per_type_nonshadow[light_type_count] {0, 0, 0, 0};
    // From the limits the partition was computed with, automatic resolved:
    // loops or clustered.
    Light_shading light_shading{Light_shading::loops};
};

// Sets the light axes of an environment key from the partition: the six
// LIGHT_COUNT_* axes for Light_shading::loops, LIGHT_SHADING_CLUSTERED (and
// the counts 0) for Light_shading::clustered. Every builder of a color pass
// environment key calls this.
void set_light_partition_axes(Shader_key& key, const Light_layer_partition& partition);

// Counts the active lights that get shaded, per type, into shadow-mapped /
// non-shadow buckets, walking lights in input order against light_count_limits
// (see Light_count_limits for the rule). This is the canonical partition:
// Light_projections::apply() assigns UBO slots and shadow layers from it.
// light_array_capacity is the light array the shaded lights are written to
// (Light_interface::max_light_count): the shaded total stops at the smaller
// of it and light_count_limits.max_light_count.
[[nodiscard]] auto compute_light_layer_partition(
    std::span<const std::shared_ptr<erhe::scene::Light>> lights,
    const Light_count_limits&                            light_count_limits,
    std::size_t                                          light_array_capacity
) -> Light_layer_partition;

// Specular anti-aliasing of anisotropic_brdf() in standard.frag
// (doc/erhe/scene_renderer.md "Specular anti-aliasing"), the
// SPECULAR_ANTI_ALIASING variant axis; the values match the
// ERHE_SPECULAR_ANTI_ALIASING_* constants of res/shaders/erhe_bxdf.glsl.
enum class Specular_anti_aliasing : uint32_t
{
    off               = 0, // no kernel
    normal_kernel     = 1, // per fragment, from the shading normal's screen space derivatives
    finite_difference = 2  // per light, from the half vector at the fragment and at its x / y neighbours
};

// Sets the SPECULAR_ANTI_ALIASING axis of a key whose material and varying
// axes are already set: mode when the key's shader calls anisotropic_brdf()
// (BXDF_MODEL anisotropic_brdf or anisotropic_engine_ready with the tangent
// and bitangent varyings), off otherwise, so only those variants multiply.
// Shader_key::derive() applies it to the environment's value; a caller that
// sets the environment axes on a derived key, or changes its varying bits
// (the force masks), calls it again afterwards with the environment's
// value, so the axis always follows the key's final bits.
void set_specular_anti_aliasing_axis(Shader_key& key, Specular_anti_aliasing mode);

// The varyings a shader debug variant shows (SHADER_DEBUG != none): every
// one the vertex format can supply, whatever the material consumes.
// Shader_key::derive() applies it when the environment carries a debug
// mode; a caller that sets SHADER_DEBUG on a derived key (the draw-list
// color resolution) applies it with the primitive's vertex format, before
// set_specular_anti_aliasing_axis() and set_fp16_paths_axis().
void apply_shader_debug_varyings(Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format);

// Overdraw counting of a variant (doc/erhe/shader_variants.md "Overdraw"),
// the OVERDRAW variant axis; the values match the ERHE_OVERDRAW_* constants
// of res/shaders/erhe_standard_variant.glsl.
enum class Overdraw_count : uint32_t
{
    off        = 0, // no counting
    shaded     = 1, // the invocations that pass the early depth and stencil tests (the shader work)
    rasterized = 2, // every rasterized fragment, before the depth test
    cost       = 3  // as shaded, adding the OVERDRAW_WEIGHT axis (the variant's static cost) instead of 1
};

// The SPECULAR_ANTI_ALIASING axis value of a key.
[[nodiscard]] auto get_specular_anti_aliasing(const Shader_key& key) -> Specular_anti_aliasing;

// The fp16 paths of standard.frag (doc/plans/shader_fp16.md), the
// FP16_PATHS variant axis: a bit mask, one bit per path, matching the
// ERHE_FP16_PATH_* bits of res/shaders/erhe_fp16_paths.glsl. A set bit
// computes that path in float16_t on a device with shaderFloat16; the
// shader compiles the fp32 chain for every bit on a device without it.
enum class Fp16_path : uint32_t
{
    material    = 1u << 0, // P1 material inputs after the texture fetches
    brdf        = 1u << 1, // P2 isotropic BRDF
    accumulate  = 1u << 2, // P3 light accumulation (exposure folded in)
    attenuation = 1u << 3, // P4 range and spot attenuation polynomials
    visibility  = 1u << 4, // P5 shadow visibility factor after the compare
    frame       = 1u << 5, // P6 normal and tangent frame (not built)
    anisotropic = 1u << 6, // P7 anisotropic BRDF (not built)
    vertex      = 1u << 7  // P8 vertex stage (not built)
};
// The paths of the low-end configuration (P1 - P5).
inline constexpr uint32_t fp16_paths_low_end_set = 0x1fu;
// Every bit a mask may carry; set_fp16_paths_axis() masks the rest off.
inline constexpr uint32_t fp16_paths_all = 0xffu;

// Sets the FP16_PATHS axis of a key whose material and variant bits are
// already set: mask on the lit color variants (BXDF_MODEL not unlit, no
// position-pass variant bit, SHADER_DEBUG 0), 0 on every other key, so the
// depth, shadow, ID, unlit and debug variants never multiply. Applied where
// set_specular_anti_aliasing_axis() is applied.
void set_fp16_paths_axis(Shader_key& key, uint32_t mask);

// ORs force_enable into the key's bools and clears force_disable; USE_WIND_VERTEX_STREAM goes with USE_WIND.
void apply_shader_bool_force_masks(Shader_key& key, Shader_bool_mask force_enable, Shader_bool_mask force_disable);

// The FP16_PATHS axis value of a key.
[[nodiscard]] auto get_fp16_paths(const Shader_key& key) -> uint32_t;

// ERHE_SHADOW_DEPTH_BITS variant axis value of a shadow map depth format:
// the depth bit count of a fixed-point (UNORM) format (16 or 24), 32 for a
// floating-point format (D32_SFLOAT, D32_SFLOAT_S8_UINT) and 0 for a format
// with no depth (no shadow map). The bit count alone identifies the encoding:
// every float depth format has 32 bits and there is no 32-bit UNORM depth
// format, so a value can never name a UNORM map as float or the reverse.
// erhe_light.glsl snaps the hard-path reference depth to the UNORM grid for
// 16 and 24 and does not snap for 32 and 0. Callers pass the format of the
// shadow map texture actually created, never a requested bit count.
[[nodiscard]] auto get_shadow_depth_bits_axis(erhe::dataformat::Format depth_format) -> uint32_t;

// The environment axes of a color pass, values only (doc/erhe/shader_variants.md
// "Environment key"); each renderer fills it from its own sources.
class Color_pass_environment
{
public:
    Light_layer_partition  light_partition       {};
    Shader_debug           shader_debug          {Shader_debug::none};
    Overdraw_count         overdraw              {Overdraw_count::off};
    uint32_t               shadow_filter         {0};
    uint32_t               shadow_bias           {0};
    uint32_t               shadow_technique      {0};
    uint32_t               shadow_depth_bits     {0};
    Specular_anti_aliasing specular_anti_aliasing{Specular_anti_aliasing::off};
    uint32_t               fp16_paths            {0};
    uint32_t               multiview_count       {0}; // 0 single view, N >= 2 multiview
    bool                   ddgi_enabled          {false}; // USE_DDGI: the probe volume is active
    bool                   lightmap_enabled      {false}; // USE_LIGHTMAP: a lightmap atlas is bound
    bool                   flat_draw_color       {false}; // FLAT_DRAW_COLOR: unlit palette color per record (a measurement mode)
    bool                   shadow_tint_enabled   {false}; // USE_SHADOW_TINT: Light_projections::has_shadow_tint()
};

// The environment key every color pass derives its draws' keys over.
[[nodiscard]] auto make_environment_key(const Color_pass_environment& environment) -> Shader_key;

// The key of the generic shader that draws `key` until its specialized variant is built
// (doc/erhe/shader_variants.md "Generic key"): GENERIC set, run-time axes cleared.
[[nodiscard]] auto make_generic_key(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Shader_axis_table&               table = c_shader_axis_table
) -> Shader_key;

// The values of the run-time axes of one class, packed as the table lays them out.
[[nodiscard]] auto pack_primitive_axes  (const Shader_key& key, const Shader_axis_table& table = c_shader_axis_table) -> Shader_axis_words;
[[nodiscard]] auto pack_environment_axes(const Shader_key& key, const Shader_axis_table& table = c_shader_axis_table) -> Shader_axis_words;
// Inverses: set the run-time axes of the class in key, leaving every other axis.
void unpack_primitive_axes  (const Shader_axis_words& words, Shader_key& key, const Shader_axis_table& table = c_shader_axis_table);
void unpack_environment_axes(const Shader_axis_words& words, Shader_key& key, const Shader_axis_table& table = c_shader_axis_table);

// The run-time axis words of a pass's light block (doc/erhe/shader_variants.md "Environment words").
class Environment_axis_words
{
public:
    [[nodiscard]] auto operator==(const Environment_axis_words& other) const -> bool = default;

    Shader_axis_words environment{}; // the environment axes the pass's draws are keyed with
};

// The words of a pass whose draws derive their keys over environment_key with the force masks applied.
[[nodiscard]] auto make_environment_axis_words(
    const Shader_key&        environment_key,
    Shader_bool_mask         force_enable,
    Shader_bool_mask         force_disable,
    const Shader_axis_table& table = c_shader_axis_table
) -> Environment_axis_words;

// The key of a lit raymarched SDF draw (doc/erhe/shader_variants.md "SDF raymarch"):
// materials[0] over the environment key, VARIANT_SDF_RAYMARCH, the texture axes
// as the union over the materials. materials is not empty; an entry may be null.
[[nodiscard]] auto make_sdf_raymarch_key(
    const Shader_key&                                environment_key,
    std::span<const erhe::primitive::Material* const> materials
) -> Shader_key;

enum class Shadow_extra_caster_map : unsigned int;

// The key of a raymarched SDF shadow caster (doc/erhe/shader_variants.md "SDF raymarch"): VARIANT_SDF_RAYMARCH with
// VARIANT_DEPTH_ONLY for a 2D map, with VARIANT_SHADOW_CUBE for a point cube face. No material axis.
[[nodiscard]] auto make_sdf_raymarch_caster_key(Shadow_extra_caster_map map) -> Shader_key;

// The primitive part of an occluder shadow caster's key (doc/erhe/draw_list_renderer.md R4): the axes that
// reach a position (skinning, world space, wind, the wind and layer weight streams, the position encoding).
[[nodiscard]] auto make_shadow_occluder_key(
    const erhe::dataformat::Vertex_format* vertex_format,
    Vertex_space                           vertex_space,
    Vertex_motion                          vertex_motion
) -> Shader_key;

// The key of a raymarched SDF in the id pass (doc/erhe/shader_variants.md "SDF raymarch"): VARIANT_SDF_RAYMARCH with
// VARIANT_ID_RENDER. No environment or material axis.
[[nodiscard]] auto make_sdf_raymarch_id_key() -> Shader_key;

} // namespace erhe::scene_renderer
