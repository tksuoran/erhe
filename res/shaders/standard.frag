// erhe_standard_variant.glsl declares ERHE_VARIANT_POSITION_PASS when
// either ERHE_VARIANT_DEPTH_ONLY or ERHE_VARIANT_ID_RENDER is set, so it
// must come before the BxDF / light includes below (the ID-render variant
// skips them entirely).
#include "erhe_standard_variant.glsl"
// The draw's run-time axes, ERHE_PRIMITIVE_AXES_* (erhe_standard_variant.glsl); ahead of the includes that read them.
#if defined(ERHE_GENERIC) && !defined(ERHE_VARIANT_POSITION_PASS) && defined(WORKAROUND_NO_VARYING_COMPONENT_ALIASING) && !defined(ERHE_VARIANT_SDF_RAYMARCH)
layout(location = 7) flat in uvec3 v_material_index_and_primitive_axes;
#  define v_material_index v_material_index_and_primitive_axes.x
#  define v_primitive_axes v_material_index_and_primitive_axes.yz
#  define ERHE_PACKED_MATERIAL_INDEX
#elif defined(ERHE_GENERIC) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 7, component = 1) flat in uvec2 v_primitive_axes; // beside v_material_index: a new location would pass 128 output components
#endif
#if ERHE_OVERDRAW != 0
#include "erhe_overdraw.glsl"
#endif
#if defined(ERHE_VARIANT_SHADOW_CUBE)
#include "erhe_point_shadow.glsl"
#endif
#if defined(ERHE_VARIANT_SHADOW_DISTANCE)
#include "erhe_shadow_distance.glsl"
#include "erhe_light_record.glsl"
#endif
#if defined(ERHE_VARIANT_SHADOW_TINT)
#include "erhe_shadow_tint.glsl"
#endif
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
// The marched surface; its globals replace the varyings below.
#include "erhe_sdf_raymarch.glsl"
#endif
// The box of an SDF draw is drawn by its back faces (doc/erhe/shader_variants.md "SDF raymarch").
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
#  define ERHE_FRONT_FACING true
#else
#  define ERHE_FRONT_FACING gl_FrontFacing
#endif
#if !defined(ERHE_VARIANT_POSITION_PASS)
#include "erhe_bxdf.glsl"
#include "erhe_camera_view.glsl"
#include "erhe_light.glsl"
#include "erhe_light_cluster.glsl"
#include "erhe_math.glsl"   // to_render_target_range()
#include "erhe_srgb.glsl"
#include "erhe_texture.glsl"
#if ERHE_HAS_USE_DDGI
#include "erhe_ddgi.glsl"
#endif
#if defined(ERHE_USE_LAYER_HEIGHT_BLEND) || defined(ERHE_USE_MACRO_VARIATION) || (defined(ERHE_USE_DETAIL_BLEND) && (ERHE_SHADER_DEBUG == 38))
#include "erhe_detail_blend.glsl"
#endif
#endif

#if defined(ERHE_VARIANT_PVS)
#include "erhe_camera_view.glsl"
#include "erhe_pvs_layer.glsl"

// Matching the layout locations standard.vert assigns under the PVS
// variants.
layout(location = 19) flat in uint  v_pvs_entry;
layout(location = 20)      in float v_pvs_depth;

// The fragment's write into the layered buffer of the potentially visible
// set bake (doc/plans/pvs.md "Bake" 4; erhe::scene_renderer::
// Pvs_layered_interface): pvs_layered.info = (face resolution, layer count,
// words per layer = resolution^2, words per region = words per layer *
// layer count) and pvs_layered.trace = (trace on, trace entries, 0, 0),
// both constant for a bake (written once before its first face), and
// pvs_layered.words = three dense regions of words per region each, word
// (layer * words per layer + y * resolution + x): depth (the closest linear
// depth's float bits, cleared to 0xffffffff), id_min (cleared to
// 0xffffffff) and id_max (cleared to 0). z_near and z_far are the face
// camera's (the camera block's view_depth_near / view_depth_far, written per
// pass from the ring buffer: a frame never reads another frame's values). A
// fragment outside [z_near, z_far] writes nothing. The depth pass keeps the closest depth of each (pixel,
// layer) with atomicMin (positive floats order like their bits); the id
// pass, a fragment whose depth bits equal that stored depth, folds its
// entry into id_min and id_max, so two entries at exactly the same depth
// are both kept. Many fragments of many draws meet at one word: GPU atomics
// are the idiom (AGENTS.md's rule on lock-free techniques is about CPU
// code).
void erhe_pvs_write()
{
#  if defined(ERHE_VARIANT_PVS_DEPTH)
    // The bake trace (trace.x != 0): every fragment the depth pass
    // rasterizes counts for its entry, in the words after the three regions
    // (trace.y entries; cleared per face by the GPU).
    if (pvs_layered.trace.x != 0u) {
        if (v_pvs_entry < pvs_layered.trace.y) {
            atomicAdd(pvs_layered.words[(3u * pvs_layered.info.w) + v_pvs_entry], 1u);
        }
    }
#  endif
    float z      = v_pvs_depth;
    float z_near = camera.cameras[c_view_index].view_depth_near;
    float z_far  = camera.cameras[c_view_index].view_depth_far;
    if (!(z >= z_near) || (z > z_far)) {
        return;
    }
    uint  resolution      = pvs_layered.info.x;
    uint  layer_count     = pvs_layered.info.y;
    uint  words_per_layer = pvs_layered.info.z;
    uint  layer           = erhe_pvs_layer_of_depth(z, z_near, z_far, layer_count);
    uvec2 pixel           = min(uvec2(gl_FragCoord.xy), uvec2(resolution - 1u));
    uint  index           = (layer * words_per_layer) + (pixel.y * resolution) + pixel.x;
    uint  depth_bits      = floatBitsToUint(z);
#  if defined(ERHE_VARIANT_PVS_DEPTH)
    atomicMin(pvs_layered.words[index], depth_bits);
#  else
    uint words_per_region = pvs_layered.info.w;
    if (pvs_layered.words[index] == depth_bits) {
        atomicMin(pvs_layered.words[words_per_region + index],        v_pvs_entry);
        atomicMax(pvs_layered.words[(2u * words_per_region) + index], v_pvs_entry);
    }
#  endif
}
#endif

#if defined(ERHE_VARIANT_FLAT_DRAW_COLOR)
// Matching the location standard.vert assigns under the flat draw color
// variant: the draw's primitive record index.
layout(location = 19) flat in uint v_flat_draw_index;

// Sixteen visually distinct colors, cycled by the draw's record index, so
// neighbouring draws differ.
vec4 erhe_flat_draw_color()
{
    const vec3 palette[16] = vec3[16](
        vec3(0.90, 0.10, 0.10), vec3(0.10, 0.70, 0.10), vec3(0.15, 0.25, 0.95), vec3(0.95, 0.85, 0.10),
        vec3(0.10, 0.85, 0.85), vec3(0.85, 0.15, 0.85), vec3(0.95, 0.50, 0.05), vec3(0.50, 0.95, 0.20),
        vec3(0.55, 0.20, 0.95), vec3(0.95, 0.40, 0.60), vec3(0.05, 0.45, 0.45), vec3(0.60, 0.40, 0.10),
        vec3(0.85, 0.85, 0.85), vec3(0.35, 0.35, 0.35), vec3(0.45, 0.65, 1.00), vec3(0.50, 0.00, 0.10)
    );
    return vec4(palette[v_flat_draw_index % 16u], 1.0);
}
#endif

#if defined(ERHE_VARIANT_ID_RENDER) && !defined(ERHE_VARIANT_SDF_RAYMARCH)
// Matching the layout locations standard.vert assigns under the
// ID-render variant.
layout(location = 19) flat in int v_primitive_index;
layout(location = 20) flat in int v_primitive_id;
#endif

#if defined(ERHE_VARIANT_ID_RENDER)
// erhe::math::vec4_from_uint(): r the top byte, a the low byte.
vec4 vec4_from_uint(uint i)
{
    uint r = (i >> 24u) & 0xffu;
    uint g = (i >> 16u) & 0xffu;
    uint b = (i >>  8u) & 0xffu;
    uint a = (i >>  0u) & 0xffu;
    return vec4(float(r) / 255.0, float(g) / 255.0, float(b) / 255.0, float(a) / 255.0);
}

// Pack draw_id + per-vertex facet id into RGBA (32 bits, r the top byte).
// The draw_id contribution comes from a per-primitive color offset assigned
// by erhe::scene_renderer::Primitive_buffer when color_source = id_offset;
// the facet id is the flat output from standard.vert (the GEO facet index,
// decoded from a_custom_0). The offset is aligned so no channel sum
// carries. Id_renderer::get() unpacks (r << 24) | (g << 16) | (b << 8) | a
// and walks the range table to recover (mesh, primitive_index, facet_id).
// The id pipelines never blend, so alpha lands as written.
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
// The draw's one id; a marched surface has no facets.
vec4 erhe_id_color()
{
    return vec4_from_uint(sdf_draw.id.x);
}
#else
vec4 erhe_id_color()
{
    uint facet_id = uint(v_primitive_id);
    vec4 id_rgba  = vec4_from_uint(facet_id);
    return id_rgba + primitive.primitives[v_primitive_index].color;
}
#endif
#endif

#if defined(ERHE_VARIANT_POINTS)
// Flat point color written by standard.vert under the points variant.
layout(location = 0) in vec4 v_point_color;
#endif

#if !defined(ERHE_VARIANT_SDF_RAYMARCH)
#if defined(ERHE_USE_VARYING_POSITION)
layout(location = 0) in vec4      v_position;
// Position relative to the pass's view origin (see standard.vert), and the
// bound on its vertices' fp32 rounding (erhe_position_rounding.glsl), which
// the shadow receiver's minimum bias reads.
layout(location = 17) in vec3     v_view_relative_position;
#if defined(ERHE_USE_VARYING_POSITION_ROUNDING)
layout(location = 18) in float    v_position_rounding;
#endif
#endif

// TODO In the future we might have alpha test which would need texcoord
//      to be passed to fragment shader
#if defined(ERHE_USE_VERTEX_VARYING_TEXCOORD0) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 1) in vec2      v_texcoord_0;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec2 v_texcoord_0 = vec2(0.5, 0.5);
#endif

#if defined(ERHE_USE_VERTEX_VARYING_TEXCOORD1) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 12) in vec2     v_texcoord_1;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec2 v_texcoord_1 = vec2(0.5, 0.5);
#endif

#if defined(ERHE_USE_VARYING_TEXCOORD2)
layout(location = 21) in vec2      v_texcoord_2;            // lightmap UVs
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec2 v_texcoord_2            = vec2(0.5, 0.5);
#endif
#if defined(ERHE_HAS_USE_LIGHTMAP_SAMPLING)
layout(location = 22) flat in vec4 v_lightmap_scale_offset; // atlas region; xy 0 = no lightmap
#endif

// Untransformed node-space position for the node_* texgen modes; only
// emitted by standard.vert when a texture slot / feature sources it.
#if defined(ERHE_USE_VERTEX_VARYING_NODE_POSITION) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 24) in vec3 v_node_position;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec3 v_node_position = vec3(0.0);
#endif

#if defined(ERHE_USE_VERTEX_VARYING_COLOR) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 2) in vec4      v_color;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec4 v_color = vec4(1.0);
#endif

#if defined(ERHE_USE_VERTEX_VARYING_ANISO_CONTROL) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 3) in vec2      v_aniso_control;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec2 v_aniso_control = vec2(0.0);
#endif

// Neutral const fallbacks (matching the lit-path defaults below) keep the
// ERHE_SELECT_TEXCOORD tangent branch compiling in variants without the
// tangent frame; the branch is dead code there.
#if defined(ERHE_USE_VERTEX_VARYING_TANGENT) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 4) in vec3      v_T;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec3 v_T = vec3(1.0, 0.0, 0.0);
#endif

#if defined(ERHE_USE_VERTEX_VARYING_BITANGENT) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 5) in vec3      v_B;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec3 v_B = vec3(0.0, 0.0, 1.0);
#endif

#if defined(ERHE_USE_VERTEX_VARYING_NORMAL) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 6) in vec3      v_N;
#endif

// Scale-only tangent frame consumed by the ERHE_SELECT_TEXCOORD tangent
// branch; standard.vert emits it whenever any texgen axis selects that mode
// (ERHE_USE_TANGENT_TEXGEN, see erhe_standard_variant.glsl). The const
// fallbacks keep the branch compiling in every other variant, where it is
// dead code.
#if defined(ERHE_USE_TANGENT_TEXGEN) && !defined(ERHE_VARIANT_POSITION_PASS)
layout(location = 25) in vec3     v_T_scale_only;
layout(location = 26) in vec3     v_B_scale_only;
// Node-space position with only the node's scale applied; the tangent texgen
// mode projects this rather than the world position.
layout(location = 27) in vec3     v_position_scale_only;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const  vec3 v_T_scale_only     = vec3(1.0, 0.0, 0.0);
const  vec3 v_B_scale_only     = vec3(0.0, 0.0, 1.0);
const  vec3 v_position_scale_only = vec3(0.0);
#endif
#endif // !ERHE_VARIANT_SDF_RAYMARCH

// Selects the texcoord source for a texture / feature from its
// compile-time ERHE_*_TEXGEN_MODE define (an ERHE_TEXGEN_MODE_* value,
// see erhe_standard_variant.glsl); the conditions fold at compile time.
// uv0..uv2 read the vertex texcoord sets, world_* project the world
// position onto an axis plane, node_* the untransformed node-space
// position, and tangent projects the scale-only node position
// (v_position_scale_only) onto the scale-only tangent frame's T/B plane
// (v_T_scale_only / v_B_scale_only). All three come from standard.vert under
// ERHE_USE_TANGENT_TEXGEN: the frame is built from the normal alone rather
// than the authored tangent, and both it and the position see only the scale
// part of world_from_node - so the tangent mode uses neither the world
// v_position nor the shading frame's v_T / v_B, and its texcoords do not
// change as the node is translated or rotated. terrain_uv scales texcoord 0 by
// the record's terrain_uv_scale, read once in main(). Every referenced varying
// has a const fallback, so the dead branches always compile.
#if defined(ERHE_USE_TERRAIN_UV_TEXGEN) && !defined(ERHE_VARIANT_POSITION_PASS)
float erhe_terrain_uv_scale = 1.0;
#elif !defined(ERHE_VARIANT_POSITION_PASS)
const float erhe_terrain_uv_scale = 1.0;
#endif
#if !defined(ERHE_VARIANT_POSITION_PASS)
#define ERHE_SELECT_TEXCOORD(mode) ( \
    ((mode) == ERHE_TEXGEN_MODE_UV1)      ? v_texcoord_1 : \
    ((mode) == ERHE_TEXGEN_MODE_UV2)      ? v_texcoord_2 : \
    ((mode) == ERHE_TEXGEN_MODE_WORLD_XY) ? v_position.xy : \
    ((mode) == ERHE_TEXGEN_MODE_WORLD_XZ) ? v_position.xz : \
    ((mode) == ERHE_TEXGEN_MODE_WORLD_YZ) ? v_position.yz : \
    ((mode) == ERHE_TEXGEN_MODE_NODE_XY)  ? v_node_position.xy : \
    ((mode) == ERHE_TEXGEN_MODE_NODE_XZ)  ? v_node_position.xz : \
    ((mode) == ERHE_TEXGEN_MODE_NODE_YZ)  ? v_node_position.yz : \
    ((mode) == ERHE_TEXGEN_MODE_TANGENT)  ? vec2(dot(v_position_scale_only, v_T_scale_only), dot(v_position_scale_only, v_B_scale_only)) : \
    ((mode) == ERHE_TEXGEN_MODE_TERRAIN_UV) ? (v_texcoord_0 * erhe_terrain_uv_scale) : \
    v_texcoord_0)
#endif
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
// The placeholder coordinate for every texgen mode.
#  undef ERHE_SELECT_TEXCOORD
#  define ERHE_SELECT_TEXCOORD(mode) v_texcoord_0
#endif

// TODO In the future we might have alpha test which would need material_index
//      to be passed to fragment shader
#if !defined(ERHE_VARIANT_SDF_RAYMARCH) && !defined(ERHE_VARIANT_POSITION_PASS) && !defined(ERHE_PACKED_MATERIAL_INDEX)
layout(location = 7) flat in uint v_material_index;
#endif

#if defined(ERHE_USE_LAYER_MATERIALS) && !defined(ERHE_VARIANT_POSITION_PASS)
#  if !defined(ERHE_USE_VARYING_POSITION)
#    error "ERHE_USE_LAYER_MATERIALS needs v_position"
#  endif
layout(location = 28) in vec4 v_layer_weights_low;
layout(location = 29) in vec4 v_layer_weights_high;

#  if defined(ERHE_USE_LAYER_HEIGHT_BLEND)
// The height blend of the interpolated weights (doc/erhe/shader_variants.md "Layer materials"): one height from the
// layered material's own detail blend slot, the shared height map. Called in uniform control flow for the fwidth()s.
float erhe_layer_height(uint material_index, vec2 p, vec2 dpdx, vec2 dpdy)
{
    vec4 texel = sample_texture_grad(
        material.materials[material_index].detail_blend_texture,
        p,
        vec4(material.materials[material_index].detail_blend_rotation_scale),
        vec2(material.materials[material_index].detail_blend_offset),
        dpdx,
        dpdy
    );
    return texture_channel_value(texel, material.materials[material_index].detail_blend_channels.y);
}

void erhe_layer_height_blend_weights(uint material_index, vec2 p, vec2 dpdx, vec2 dpdy, out float weights[8])
{
    float w[8];
    for (uint i = 0u; i < 8u; ++i) {
        w[i] = (i < 4u) ? v_layer_weights_low[i] : v_layer_weights_high[i - 4u];
    }
    float h = erhe_layer_height(material_index, p, dpdx, dpdy);
    float r[8];
    erhe_layer_coverages(w, r);
    // Each mask's pixel width is the change of its score difference across the pixel.
    float pixel_width[8];
    for (uint i = 0u; i < 8u; ++i) {
        pixel_width[i] = fwidth(erhe_layer_height_score_difference(r[i], h));
    }
    // parameters: height influence, transition width, noise amount, noise scale.
    vec4 parameters = vec4(material.materials[material_index].detail_blend_parameters);
    erhe_layer_height_blend(r, h, parameters.x, parameters.y, pixel_width, weights);
}
#  endif

// The layer mix (doc/erhe/shader_variants.md "Layer materials"): base color (factor times the base color texture at
// p in the layer's own UV transform), roughness and metallic, summed by weight. An empty entry contributes the
// layered material's own factors; a layer of weight 0 is skipped, its fetch taking the gradients computed here.
void erhe_layer_material_mix(uint material_index, vec2 p, out vec3 out_base_color, out vec2 out_roughness, out float out_metallic)
{
    vec2 dpdx = dFdx(p);
    vec2 dpdy = dFdy(p);
#  if defined(ERHE_USE_LAYER_HEIGHT_BLEND)
    float blend_weights[8];
    erhe_layer_height_blend_weights(material_index, p, dpdx, dpdy, blend_weights);
#  endif
    out_base_color = vec3(0.0);
    out_roughness  = vec2(0.0);
    out_metallic   = 0.0;
    for (uint i = 0u; i < 8u; ++i) {
#  if defined(ERHE_USE_LAYER_HEIGHT_BLEND)
        float w = blend_weights[i];
#  else
        float w = (i < 4u) ? v_layer_weights_low[i] : v_layer_weights_high[i - 4u];
#  endif
        if (w <= 0.0) {
            continue;
        }
        uint layer = (i < 4u)
            ? material.materials[material_index].layer_materials_low[i]
            : material.materials[material_index].layer_materials_high[i - 4u];
        if (layer == max_u32) {
            out_base_color += w * vec3(material.materials[material_index].base_color.rgb);
            out_roughness  += w * vec2(material.materials[material_index].roughness);
            out_metallic   += w * float(material.materials[material_index].metallic);
            continue;
        }
        vec4 texel = sample_texture_grad(
            material.materials[layer].base_color_texture,
            p,
            vec4(material.materials[layer].base_color_rotation_scale),
            vec2(material.materials[layer].base_color_offset),
            dpdx,
            dpdy
        );
        out_base_color += w * vec3(material.materials[layer].base_color.rgb) * texel.rgb;
        out_roughness  += w * vec2(material.materials[layer].roughness);
        out_metallic   += w * float(material.materials[layer].metallic);
    }
}
#endif

#if defined(ERHE_USE_MACRO_VARIATION) && !defined(ERHE_VARIANT_POSITION_PASS)
// The macro variation factor of the base color at world position p (doc/editor/terrain.md "Macro variation"): each color
// shows where the surface noise at its scale (metres, in .w) is low; strength 0 gives exactly 1.
vec3 erhe_macro_variation(vec3 p, vec4 color_scale_0, vec4 color_scale_1, float strength)
{
    float n0 = erhe_surface_noise(p / color_scale_0.w);
    float n1 = erhe_surface_noise(p / color_scale_1.w);
    vec3  m  = mix(color_scale_0.rgb, vec3(1.0), n0) * mix(color_scale_1.rgb, vec3(1.0), n1);
    return mix(vec3(1.0), m, strength);
}
#endif

// Debug-visualization varyings. Mirror the gating in standard.vert
// so the link succeeds even when the mesh lacks the underlying
// attributes. Missing attributes fall back to neutral values so the
// debug overrides degrade gracefully.
#if (ERHE_SHADER_DEBUG != 0) && !defined(ERHE_VARIANT_POSITION_PASS)
#  ifdef ERHE_ATTRIBUTE_a_tangent
layout(location =  8) in float      v_tangent_scale;
#  else
const float v_tangent_scale = 1.0;
#  endif
#  ifdef ERHE_USE_SKINNING
layout(location = 10) in vec4       v_bone_color;
#  else
const vec4 v_bone_color = vec4(0.5);
#  endif
#  ifdef ERHE_ATTRIBUTE_a_custom_2
layout(location = 11) flat in uvec2 v_valency_edge_count;
#  else
const uvec2 v_valency_edge_count = uvec2(0u);
#  endif
#  if (ERHE_SHADER_DEBUG == 43) && defined(ERHE_ATTRIBUTE_a_custom_11)
layout(location =  9) in vec4       v_terrain_walkability;
#  endif
#endif

// Single-joint weight for the joint_weight_ramp debug mode, written by
// standard.vert (sign-encoded: >= 0 weight, -1 zero-weight alert, -2 no
// target). The const fallback only makes non-skinned variants link;
// their debug branch is empty, so the value is never displayed.
#if (ERHE_SHADER_DEBUG == 34) && !defined(ERHE_VARIANT_POSITION_PASS)
#  ifdef ERHE_USE_SKINNING
layout(location = 23) in float v_weight;
#  else
const float v_weight = -2.0;
#  endif
#endif

// Solid-wireframe varyings (expanded fill mesh): per-vertex barycentric basis,
// per-triangle real-edge mask, and wireframe color / width. See standard.vert.
#if defined(ERHE_HAS_SOLID_WIREFRAME_VARYINGS)
layout(location = 13)      in vec3  v_bary;
layout(location = 14) flat in uint  v_edge_mask;
layout(location = 15) flat in vec4  v_wire_color;
layout(location = 16) flat in float v_wire_width;
#endif

// "Lit-path locals are required" gate: true when the BxDF runs lighting
// OR when a debug visualization needs N / V / T / B / sampled
// material properties. The debug overrides read those even in the
// unlit case so they can still show normals, roughness, etc.
#if (defined(ERHE_HAS_LIT_BXDF) || (ERHE_SHADER_DEBUG != 0)) && !defined(ERHE_VARIANT_SHADOW_TINT)
#  define ERHE_USES_LIT_LOCALS 1
#endif

#if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF) && defined(ERHE_USE_VARYING_POSITION)
// The direction toward the light of a 2D shadow map's record (directional, or
// spot when its projection is perspective), from the fragment.
vec3 erhe_leaf_shadow_record_to_light(uint shadow_record)
{
    Light_shadowed light = light_shadowed_array.lights[shadow_record];
    return (light.mobile_bias.y != 0.0) ? (light.position_and_inner_spot_cos.xyz - v_position.xyz) : light.direction_and_outer_spot_cos.xyz;
}
#endif

// ERHE_HAS_USES_ANISOTROPIC_BRDF / ERHE_IS_USES_ANISOTROPIC_BRDF: the BxDF
// dispatch below calls anisotropic_brdf(), which takes the specular
// anti-aliasing kernel (erhe_bxdf.glsl).
#if (ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_ANISOTROPIC_BRDF) || ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY)) && defined(ERHE_USE_VERTEX_VARYING_TANGENT) && defined(ERHE_USE_VERTEX_VARYING_BITANGENT)
#  define ERHE_HAS_USES_ANISOTROPIC_BRDF 1
#endif
#define ERHE_IS_USES_ANISOTROPIC_BRDF ((ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_ANISOTROPIC_BRDF) || (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY))

#if ((ERHE_SHADER_DEBUG == 41) || (ERHE_SHADER_DEBUG == 42)) && defined(ERHE_USE_LAYER_MATERIALS) && !defined(ERHE_VARIANT_POSITION_PASS)
// One color per layer (palette entry) mixed by the weights (doc/erhe/shader_variants.md "Terrain layer debug modes").
vec3 erhe_layer_debug_color_mix(float w[8])
{
    const vec3 layer_colors[8] = vec3[8](
        vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0), vec3(1.0, 1.0, 0.0),
        vec3(1.0, 0.0, 1.0), vec3(0.0, 1.0, 1.0), vec3(1.0, 0.5, 0.0), vec3(1.0, 1.0, 1.0)
    );
    vec3 color = vec3(0.0);
    for (uint i = 0u; i < 8u; ++i) {
        color += w[i] * layer_colors[i];
    }
    return color;
}
#endif

#if (ERHE_SHADER_DEBUG == 39) && !defined(ERHE_VARIANT_POSITION_PASS)
// The terrain checker (doc/erhe/shader_variants.md "Terrain checker").
const float c_terrain_checker_light        = 0.75;
const float c_terrain_checker_dark         = 0.45;
const float c_terrain_checker_v_dot_n_min  = 0.30;
const float c_terrain_checker_tint         = 0.25;
const vec3  c_terrain_checker_slope_hue    = vec3(1.20, 0.98, 0.78);

// The square wave of period 2 (+1 on [0, 1), -1 on [1, 2)) box filtered over width w.
float terrain_checker_wave(float x, float w)
{
    float half_w = 0.5 * w;
    float hi     = 1.0 - abs(1.0 - 2.0 * fract(0.5 * (x + half_w)));
    float lo     = 1.0 - abs(1.0 - 2.0 * fract(0.5 * (x - half_w)));
    // Faded out where a pixel spans two cells, where the box filter leaves ripples.
    return ((hi - lo) / w) * (1.0 - smoothstep(0.5, 1.0, w));
}

#  if defined(ERHE_VARIANT_SDF_RAYMARCH)
// fwidth(p) from the ray differentials, set before the call.
vec2 erhe_sdf_checker_width = vec2(0.0);
#  endif

// Taken in uniform control flow: it reads the texcoord's derivatives. One cell per unit of p.
vec3 terrain_checker_color(vec2 p, vec3 N, vec3 V, vec3 base_color)
{
#  if defined(ERHE_VARIANT_SDF_RAYMARCH)
    vec2  w        = max(erhe_sdf_checker_width, vec2(1.0e-4));
#  else
    vec2  w        = max(fwidth(p), vec2(1.0e-4));
#  endif
    float parity   = terrain_checker_wave(p.x, w.x) * terrain_checker_wave(p.y, w.y);
    float tone     = mix(c_terrain_checker_dark, c_terrain_checker_light, 0.5 + 0.5 * parity);
    float shade    = mix(c_terrain_checker_v_dot_n_min, 1.0, max(dot(V, N), 0.0));
    // The hue of the base color (the terrain's height and slope ramp), its luminance divided out.
    float lum      = dot(base_color, vec3(0.2126, 0.7152, 0.0722));
    vec3  hue      = min(base_color / max(lum, 0.05), vec3(2.0));
    float steep    = 1.0 - smoothstep(0.55, 0.85, N.y);
    vec3  tint     = mix(hue, c_terrain_checker_slope_hue, steep);
    return vec3(tone * shade) * mix(vec3(1.0), tint, c_terrain_checker_tint);
}
#endif

#if defined(ERHE_HAS_USE_LIGHTMAP_SAMPLING)
// Bicubic lightmap sampling (doc/lightmap_baking_plan.md article
// alignment): cubic B-spline reconstruction via 4 bilinear taps - hides
// the bilinear diamond pattern texel-magnified lightmaps show. The 4x4
// footprint stays inside the chart padding (dilation fills s_padding = 4
// texels; bicubic reads at most 2 outside the chart vs bilinear's 1).
vec3 sample_lightmap_bicubic(vec2 uv)
{
    vec2 texture_size = vec2(textureSize(s_lightmap, 0));
    vec2 texel_size   = vec2(1.0) / texture_size;
    vec2 coord        = uv * texture_size - 0.5;
    vec2 base         = floor(coord);
    vec2 f            = coord - base;
    vec2 f2           = f * f;
    vec2 f3           = f2 * f;
    vec2 w0           = (1.0 / 6.0) * (-f3 + 3.0 * f2 - 3.0 * f + 1.0);
    vec2 w1           = (1.0 / 6.0) * (3.0 * f3 - 6.0 * f2 + 4.0);
    vec2 w2           = (1.0 / 6.0) * (-3.0 * f3 + 3.0 * f2 + 3.0 * f + 1.0);
    vec2 w3           = (1.0 / 6.0) * f3;
    vec2 g0           = w0 + w1;
    vec2 g1           = w2 + w3;
    // Bilinear tap positions chosen so each tap integrates two texels with
    // the B-spline weight ratio baked into the sub-texel offset.
    vec2 h0           = (base + (w1 / g0) - 0.5) * texel_size;
    vec2 h1           = (base + (w3 / g1) + 1.5) * texel_size;
    vec3 t00          = textureLod(s_lightmap, vec2(h0.x, h0.y), 0.0).rgb;
    vec3 t10          = textureLod(s_lightmap, vec2(h1.x, h0.y), 0.0).rgb;
    vec3 t01          = textureLod(s_lightmap, vec2(h0.x, h1.y), 0.0).rgb;
    vec3 t11          = textureLod(s_lightmap, vec2(h1.x, h1.y), 0.0).rgb;
    return g0.y * (g0.x * t00 + g1.x * t10) +
           g1.y * (g0.x * t01 + g1.x * t11);
}
#endif

#if defined(ERHE_VARIANT_SHADOW_DISTANCE)
// Shadow_technique_mode::distance caster for directional and spot lights:
// store the light distance, on this texel's centre ray, of the caster's
// plane into the R32F distance map (doc/erhe/shadows.md "The distance
// technique"). Positions are relative to this pass's view origin, the
// light camera position (the light block's view_origin), and the ray
// comes from the light's view-relative matrices, so every quantity here
// has the magnitude of the caster's distance from the light camera. The
// fragment runs at its pixel centre, the texel centre; the texel is found
// from the interpolated position's texture coordinates, which lie within
// a small fraction of a texel of that centre. The plane is the geometric
// normal of the interpolated position's derivatives and the interpolated
// point; any point of the plane gives the same distance, so neither the
// rasterizer's placement of the interpolated point nor its depth (with
// the rasterizer depth bias) reaches the stored value. A caster within
// erhe_shadow_distance_plane_cos_min of edge-on to the ray, or with no
// plane at this footprint, stores its interpolated point's distance.
// Unrendered texels keep the large clear value, which the receiver reads
// as "lit".
float erhe_shadow_distance_caster_value()
{
    vec3  caster_position = v_view_relative_position;
#   if __VERSION__ >= 450
    vec3  caster_dp_dx = dFdxFine(caster_position);
    vec3  caster_dp_dy = dFdyFine(caster_position);
#   else
    vec3  caster_dp_dx = dFdx(caster_position);
    vec3  caster_dp_dy = dFdy(caster_position);
#   endif
    uint  light_index    = light_control_block.light_index;
    Light_shadowed light = light_shadowed_array.lights[erhe_light_shadow_record(light_index)];
    bool  is_directional = (light_index < light_block.directional_light_count);
    float resolution     = light_control_block.shadow_map_resolution;
    vec4  caster_in_texture_homogeneous = light.texture_from_view_relative * vec4(caster_position, 1.0);
    vec2  caster_texel   = clamp(floor((caster_in_texture_homogeneous.xy / caster_in_texture_homogeneous.w) * resolution), vec2(0.0), vec2(resolution - 1.0));
    vec3  ray_origin;
    vec3  ray_direction;
    get_shadow_distance_ray(
        light.view_relative_from_texture,
        light.direction_and_outer_spot_cos.xyz,
        is_directional,
        get_shadow_distance_texel_centre(caster_texel, resolution),
        ray_origin,
        ray_direction
    );
    vec3  caster_normal   = cross(caster_dp_dx, caster_dp_dy);
    float normal_length   = length(caster_normal);
    float stored_distance = get_shadow_distance_of_point(caster_position, ray_origin, ray_direction, is_directional);
    if (normal_length > 0.0) {
        vec3  plane_normal = caster_normal / normal_length;
        float ray_cos      = dot(plane_normal, ray_direction);
        if (abs(ray_cos) >= erhe_shadow_distance_plane_cos_min) {
            // The farther of the plane's distance on the centre ray and
            // the interpolated point's own distance. Coverage comes from
            // the snapped vertices, so a primitive can cover a centre up
            // to 1/256 pixel past its true edge; there its plane on the
            // ray is an extension, which at a convex crease is nearer the
            // light than the neighbour face by that step times the
            // primitive's own slope. The interpolated point lies inside
            // the primitive, on the far side of the neighbour's plane.
            // The receiver compares its own plane on the ray, which the
            // plane distance equals for its own surface, so taking the
            // farther value never shadows a lit receiver.
            stored_distance = max(dot(plane_normal, caster_position - ray_origin) / ray_cos, stored_distance);
        }
    }
    return stored_distance;
}
#endif

#if defined(ERHE_VARIANT_SHADOW_CUBE) && !defined(ERHE_VARIANT_SDF_RAYMARCH)
// Omnidirectional point-light shadow caster: store the radial distance
// from the light, on this texel's centre ray, of the caster's plane into
// the R32F cube face (doc/erhe/point_light_shadows.md "Stored distance").
// The plane is the geometric normal of the interpolated world position's
// derivatives and the interpolated point; any point of the plane gives
// the same distance, so the rasterizer's placement of the interpolated
// point (vertex snap, barycentric precision on large near-clipped
// triangles) does not reach the stored value. A caster within
// erhe_point_shadow_plane_cos_min of edge-on, or with no plane at this
// footprint, stores its interpolated point's distance. The cube face
// passes' view origin is the light position, so the view-relative
// position is the caster's offset from the light, of the magnitude of
// its distance from the light. The face resolution comes per pass in the
// light control block. Unrendered texels keep the large clear value,
// which the receiver reads as "lit".
float erhe_shadow_cube_caster_value()
{
    vec3  light_to_caster = v_view_relative_position;
#   if __VERSION__ >= 450
    vec3  caster_dp_dx = dFdxFine(light_to_caster);
    vec3  caster_dp_dy = dFdyFine(light_to_caster);
#   else
    vec3  caster_dp_dx = dFdx(light_to_caster);
    vec3  caster_dp_dy = dFdy(light_to_caster);
#   endif
    vec3  caster_normal    = cross(caster_dp_dx, caster_dp_dy);
    float normal_length    = length(caster_normal);
    vec3  centre           = get_point_shadow_texel_centre(light_to_caster, light_control_block.shadow_map_resolution);
    vec3  centre_direction = normalize(centre);
    float stored_distance  = length(light_to_caster);
    if (normal_length > 0.0) {
        vec3  plane_normal = caster_normal / normal_length;
        float centre_cos   = abs(dot(plane_normal, centre_direction));
        if (centre_cos >= erhe_point_shadow_plane_cos_min) {
            // The farther of the plane's distance on the centre ray and
            // the interpolated point's own distance, as for the 2D
            // distance caster (VARIANT_SHADOW_DISTANCE above): a primitive
            // whose snapped coverage reaches the centre past its true
            // edge stores no extension nearer than its own points.
            stored_distance = max(abs(dot(plane_normal, light_to_caster)) / centre_cos, stored_distance);
        }
    }
    return stored_distance;
}
#endif

#if !defined(ERHE_VARIANT_POSITION_PASS) && (ERHE_SHADER_DEBUG == 44) && defined(ERHE_USE_VERTEX_VARYING_NORMAL) && !defined(ERHE_VARIANT_SDF_RAYMARCH)
#  define ERHE_USE_NORMAL_CURVATURE 1
// Signed mean curvature of the interpolated vertex normals, 1 / world length (doc/erhe/shader_variants.md "Normal
// curvature"). Called in uniform control flow (its derivatives).
float erhe_normal_curvature()
{
    float normal_length = length(v_N);
    vec3  n     = (normal_length > 0.0) ? (v_N / normal_length) : vec3(0.0);
#  if __VERSION__ >= 450
    vec3  dp_dx = dFdxFine(v_view_relative_position);
    vec3  dp_dy = dFdyFine(v_view_relative_position);
    vec3  dn_dx = dFdxFine(n);
    vec3  dn_dy = dFdyFine(n);
#  else
    vec3  dp_dx = dFdx(v_view_relative_position);
    vec3  dp_dy = dFdy(v_view_relative_position);
    vec3  dn_dx = dFdx(n);
    vec3  dn_dy = dFdy(n);
#  endif
    float length_x = length(dp_dx);
    float length_y = length(dp_dy);
    if ((normal_length <= 0.0) || (length_x <= 0.0) || (length_y <= 0.0)) {
        return 0.0;
    }
    // (E N - 2 F M + G L) / (2 (E G - F F)) over unit tangents: no term depends on the scale of the scene.
    vec3  a           = dp_dx / length_x;
    vec3  b           = dp_dy / length_y;
    vec3  dn_da       = dn_dx / length_x;
    vec3  dn_db       = dn_dy / length_y;
    vec3  a_cross_b   = cross(a, b);
    float sin_squared = dot(a_cross_b, a_cross_b);
    if (sin_squared < 1.0e-6) {
        return 0.0; // edge-on: the two tangents are parallel
    }
    return (dot(dn_da, a) + dot(dn_db, b) - (dot(a, b) * (dot(dn_da, b) + dot(dn_db, a)))) / (2.0 * sin_squared);
}
#endif

void main()
{
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
#  if defined(ERHE_VARIANT_SHADOW_CUBE)
    out_color = vec4(erhe_sdf_raymarch_cube_caster_value());
    return;
#  elif defined(ERHE_VARIANT_DEPTH_ONLY)
    erhe_sdf_march(); // writes gl_FragDepth
    return;
#  elif defined(ERHE_VARIANT_ID_RENDER)
    erhe_sdf_march(); // writes gl_FragDepth
    out_color = erhe_id_color();
    return;
#  else
    erhe_sdf_raymarch_surface();
#  endif
#endif

#if ERHE_OVERDRAW == ERHE_OVERDRAW_RASTERIZED
    // Every rasterized fragment counts, before any discard
    // (erhe_overdraw.glsl).
    erhe_count_overdraw();
#endif

#if defined(ERHE_VARIANT_POINTS)
    // Points (corner points / polygon centroids) are flat-shaded with the
    // per-draw-primitive color; no lighting. The lit machinery and its
    // includes are skipped via ERHE_VARIANT_POSITION_PASS.
#  if (ERHE_OVERDRAW == ERHE_OVERDRAW_SHADED) || (ERHE_OVERDRAW == ERHE_OVERDRAW_COST)
    erhe_count_overdraw();
#  endif
    out_color = v_point_color;
    return;
#endif

#if defined(ERHE_VARIANT_ID_RENDER) && !defined(ERHE_VARIANT_ID_RENDER_ALPHA_TEST)
    // The whole surface: no lighting, no varyings, no reads beyond the
    // shared primitive block. The alpha-tested ID-render variant writes the
    // id after the material's discard below instead.
    out_color = erhe_id_color();
    return;
#endif

#if defined(ERHE_VARIANT_PVS) && !defined(ERHE_VARIANT_PVS_ALPHA_TEST)
    // The whole surface; the alpha-tested PVS variant writes after the
    // material's discard below instead.
    erhe_pvs_write();
    return;
#endif

#if defined(ERHE_VARIANT_FLAT_DRAW_COLOR)
    // The whole surface, no material, texture, light or shadow reads, and
    // no lit varyings (a position pass; an alpha-tested material draws
    // solid: its discard needs the texture).
    out_color = erhe_flat_draw_color();
    return;
#endif

#if defined(ERHE_VARIANT_SHADOW_DISTANCE) && !defined(ERHE_VARIANT_SHADOW_TINT)
    out_color = vec4(erhe_shadow_distance_caster_value());
    return;
#endif

#if defined(ERHE_VARIANT_SHADOW_CUBE) && !defined(ERHE_VARIANT_SHADOW_TINT) && !defined(ERHE_VARIANT_SDF_RAYMARCH)
    out_color = vec4(erhe_shadow_cube_caster_value());
    return;
#endif

#if defined(ERHE_VARIANT_SHADOW_TINT)
    // The value the tint depth map keeps: what the pass's own map holds for
    // an occluder. Taken here, in uniform control flow (its derivatives).
#  if defined(ERHE_VARIANT_SHADOW_DISTANCE)
    float shadow_tint_depth = erhe_shadow_distance_caster_value();
#  elif defined(ERHE_VARIANT_SHADOW_CUBE)
    float shadow_tint_depth = erhe_shadow_cube_caster_value();
#  else
    float shadow_tint_depth = gl_FragCoord.z;
#  endif
#endif

// The lit-path locals + light loops reference v_material_index,
// v_position, v_texcoord_0/1, the material/light/camera blocks, and the
// BxDF/light/srgb/texture includes -- all gated on POSITION_PASS at the
// top of this file. Gate the body on POSITION_PASS too so the ID-render
// variant does not pull them in.
#if !defined(ERHE_VARIANT_POSITION_PASS)
    Material material = material.materials[v_material_index];
#if defined(ERHE_USE_TERRAIN_UV_TEXGEN)
    erhe_terrain_uv_scale = float(material.terrain_uv_scale);
#endif

    // A material texture fetch. Under IDENTITY_TEXTURE_TRANSFORM (every bound
    // sampler of the material has rotation 0, scale 1, offset 0) the
    // transform fields are not read and the texcoord is used as is.
#if defined(ERHE_VARIANT_SDF_RAYMARCH)
    // A marched hit has no screen derivatives: the ray differentials of the texcoord.
#  if defined(ERHE_IDENTITY_TEXTURE_TRANSFORM)
#    define ERHE_SAMPLE_MATERIAL_TEXTURE(HANDLE, TEXCOORD, ROTATION_SCALE, OFFSET) sample_texture_grad((HANDLE), (TEXCOORD), vec4(1.0, 0.0, 0.0, 1.0), vec2(0.0), erhe_sdf_texcoord_dx, erhe_sdf_texcoord_dy)
#  else
#    define ERHE_SAMPLE_MATERIAL_TEXTURE(HANDLE, TEXCOORD, ROTATION_SCALE, OFFSET) sample_texture_grad((HANDLE), (TEXCOORD), (ROTATION_SCALE), (OFFSET), erhe_sdf_texcoord_dx, erhe_sdf_texcoord_dy)
#  endif
#else
#ifdef ERHE_IDENTITY_TEXTURE_TRANSFORM
#  define ERHE_SAMPLE_MATERIAL_TEXTURE(HANDLE, TEXCOORD, ROTATION_SCALE, OFFSET) sample_texture((HANDLE), (TEXCOORD))
#else
#  define ERHE_SAMPLE_MATERIAL_TEXTURE(HANDLE, TEXCOORD, ROTATION_SCALE, OFFSET) sample_texture((HANDLE), (TEXCOORD), (ROTATION_SCALE), (OFFSET))
#endif
#endif

#if ERHE_HAS_USE_BASE_COLOR_TEXTURE
    vec4 base_color_sample = vec4(1.0);
    if (ERHE_IS_USE_BASE_COLOR_TEXTURE) {
        uvec2 base_color_texture = material.base_color_texture;
        base_color_sample = ERHE_SAMPLE_MATERIAL_TEXTURE(base_color_texture, ERHE_SELECT_TEXCOORD(ERHE_BASE_COLOR_TEXGEN_MODE), vec4(material.base_color_rotation_scale), vec2(material.base_color_offset));
    }
#endif

    // material.input_sources.x names where the base color comes from. With
    // ERHE_MATERIAL_INPUT_SOURCE_VERTEX_COLOR the mesh's color attribute is
    // the base color on its own; with ERHE_MATERIAL_INPUT_SOURCE_VALUE the
    // material's factor, its base color texture and the vertex color (where
    // the mesh carries one) multiply together, which is what every glTF
    // material and every UsdPreviewSurface with a plain diffuseColor wants.
    // The material inputs after the texture fetches (base color, metallic,
    // roughness, occlusion) are held in the material path's precision
    // (mat_* of erhe_fp16_paths.glsl, ERHE_FP16_PATH_MATERIAL; doc/plans/
    // shader_fp16.md P1): unorm texture and vertex color values are exact
    // in fp16. Emissive is HDR and stays fp32.
#if defined(ERHE_USE_LAYER_MATERIALS)
    // The mix replaces the layered material's own base color factor and texture, roughness and metallic.
    vec3  layer_base_color;
    vec2  layer_roughness;
    float layer_metallic;
    // The layered material's own base color texgen mode selects the layers' texture coordinate.
    erhe_layer_material_mix(v_material_index, ERHE_SELECT_TEXCOORD(ERHE_BASE_COLOR_TEXGEN_MODE), layer_base_color, layer_roughness, layer_metallic);
#  if defined(ERHE_USE_LAYER_WETNESS)
    // The vertex color alpha is the wetness: the base color loses the share wet_darkening, the roughness goes toward
    // wet_roughness and never up; a dry fragment keeps both exactly.
    float layer_wetness = v_color.a;
    layer_base_color *= 1.0 - (layer_wetness * float(material.wet_darkening));
    layer_roughness   = mix(layer_roughness, min(layer_roughness, vec2(float(material.wet_roughness))), layer_wetness);
#  endif
#endif
    mat_vec3 base_color;
    if (material.input_sources.x == ERHE_MATERIAL_INPUT_SOURCE_VERTEX_COLOR) {
        base_color = mat_vec3(v_color.rgb);
    } else {
#if defined(ERHE_USE_LAYER_MATERIALS)
        base_color = mat_vec3(layer_base_color);
#else
        base_color = mat_vec3(vec3(material.base_color.rgb));
#endif
        // A detail blend material's vertex color holds its weight: data, not a tint.
#if defined(ERHE_USE_VERTEX_VARYING_COLOR) && !defined(ERHE_USE_DETAIL_BLEND)
        base_color *= mat_vec3(v_color.rgb);
#endif
#if ERHE_HAS_USE_BASE_COLOR_TEXTURE && !defined(ERHE_USE_LAYER_MATERIALS)
        if (ERHE_IS_USE_BASE_COLOR_TEXTURE) {
            base_color *= mat_vec3(base_color_sample.rgb);
        }
#endif
    }
#if defined(ERHE_USE_MACRO_VARIATION)
    base_color *= mat_vec3(erhe_macro_variation(
        v_position.xyz,
        vec4(material.macro_color_scale_0),
        vec4(material.macro_color_scale_1),
        float(material.macro_strength)
    ));
#endif

    // Sampled fragment alpha for alpha-test / screen-door discards and
    // for the alpha_blend pass, taken as soon as its inputs are known: the
    // discard below runs before the lighting. The contributing factors are
    // material.opacity, the vertex color alpha (if present), and the
    // base color texture's alpha (if sampled). v_texcoord_0/1 fall back
    // to (0.5, 0.5) when the corresponding varying is not present, so
    // the sample call is always legal.
    // material.input_sources.y names where the alpha comes from, the way
    // input_sources.x does for the base color.
    float sampled_alpha;
    if (material.input_sources.y == ERHE_MATERIAL_INPUT_SOURCE_VERTEX_COLOR) {
        sampled_alpha = v_color.a;
    } else {
        sampled_alpha = float(material.opacity);
        // A wet layered material's vertex color alpha is its wetness, not a coverage.
#if defined(ERHE_USE_VERTEX_VARYING_COLOR) && !defined(ERHE_USE_DETAIL_BLEND) && !defined(ERHE_USE_LAYER_WETNESS)
        sampled_alpha *= v_color.a;
#endif
#if ERHE_HAS_USE_BASE_COLOR_TEXTURE
        if (ERHE_IS_USE_BASE_COLOR_TEXTURE) {
            sampled_alpha *= texture_channel_value(base_color_sample, material.texture_channels.w);
        }
#endif
    }

#ifdef ERHE_USES_LIT_LOCALS
    vec3 view_position_in_world = vec3(
        camera.cameras[c_view_index].world_from_node[3][0],
        camera.cameras[c_view_index].world_from_node[3][1],
        camera.cameras[c_view_index].world_from_node[3][2]
    );

    vec3 V = normalize(view_position_in_world - v_position.xyz);

#  ifdef ERHE_USE_VERTEX_VARYING_TANGENT
    vec3 T = normalize(v_T);
#  else
    vec3 T = vec3(1.0, 0.0, 0.0);
#  endif
#  ifdef ERHE_USE_VERTEX_VARYING_BITANGENT
    vec3 B = normalize(v_B);
#  else
    vec3 B = vec3(0.0, 0.0, 1.0);
#  endif

#  ifdef ERHE_USE_VERTEX_VARYING_NORMAL
    vec3 N = normalize(v_N);
#  else
    vec3 N = vec3(0.0, 1.0, 0.0);
#  endif

#  if defined(ERHE_USE_NORMAL_CURVATURE)
    float normal_curvature = erhe_normal_curvature(); // ahead of the discards
#  endif

    // A back face is drawn only for a double-sided material; it shades with
    // the reversed frame (glTF doubleSided), which also mirrors the normal map.
    if (!ERHE_FRONT_FACING) {
        N = -N;
        T = -T;
        B = -B;
    }

    // The shadow lookup of every path (ERHE_SAMPLE_LIGHT_VISIBILITY /
    // ERHE_SAMPLE_POINT_LIGHT_VISIBILITY): the normal-offset lookup takes the
    // geometric normal (the interpolated normal before the normal map); the
    // derived-bound lookups take the receiver plane, taken here in uniform
    // control flow, ahead of the per-light branches, from the view-relative
    // position (its rounding scales with the distance from the camera).
    // ERHE_SHADOW_POSITION(TO_LIGHT, POINT_TO_LIGHT): the receiver of a
    // light's shadow lookup. Light from behind a leaf enters through its far
    // face, the material's thickness behind this one, and is looked up
    // there (doc/erhe/leaf_material.md "Shading").
#  if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF) && defined(ERHE_USE_VARYING_POSITION)
    vec3 leaf_far_face_offset = N * float(material.thickness);
#    define ERHE_SHADOW_POSITION(TO_LIGHT) (((ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF) && (dot(N, (TO_LIGHT)) < 0.0)) ? (v_view_relative_position - leaf_far_face_offset) : v_view_relative_position)
#  else
#    define ERHE_SHADOW_POSITION(TO_LIGHT) v_view_relative_position
#  endif
    // A draw whose bias may be normal_offset or a derived-bound one has both
    // inputs, taken here; ERHE_SELECT_SHADOW_LOOKUP picks the lookup.
#  if defined(ERHE_HAS_SHADOW_NORMAL_OFFSET)
    vec3 shadow_normal = N;
#  endif
#  if defined(ERHE_USE_VARYING_POSITION_ROUNDING)
    vec4 shadow_receiver_plane = get_receiver_geometric_normal(v_view_relative_position, v_position_rounding);
#  endif
#  if defined(ERHE_HAS_SHADOW_NORMAL_OFFSET) && defined(ERHE_USE_VARYING_POSITION_ROUNDING)
#    define ERHE_SELECT_SHADOW_LOOKUP(NORMAL_OFFSET_LOOKUP, DERIVED_LOOKUP) (ERHE_IS_SHADOW_NORMAL_OFFSET ? (NORMAL_OFFSET_LOOKUP) : (DERIVED_LOOKUP))
#  elif defined(ERHE_HAS_SHADOW_NORMAL_OFFSET)
#    define ERHE_SELECT_SHADOW_LOOKUP(NORMAL_OFFSET_LOOKUP, DERIVED_LOOKUP) (NORMAL_OFFSET_LOOKUP)
#  else
#    define ERHE_SELECT_SHADOW_LOOKUP(NORMAL_OFFSET_LOOKUP, DERIVED_LOOKUP) (DERIVED_LOOKUP)
#  endif
#  define ERHE_SAMPLE_LIGHT_VISIBILITY(LIGHT_INDEX, SHADOW_RECORD) ERHE_SELECT_SHADOW_LOOKUP( \
        sample_light_visibility_normal_offset(ERHE_SHADOW_POSITION(erhe_leaf_shadow_record_to_light(SHADOW_RECORD)), shadow_normal, (SHADOW_RECORD)), \
        sample_light_visibility(ERHE_SHADOW_POSITION(erhe_leaf_shadow_record_to_light(SHADOW_RECORD)), v_position_rounding, (LIGHT_INDEX), (SHADOW_RECORD), shadow_receiver_plane))
#  define ERHE_SAMPLE_POINT_LIGHT_VISIBILITY(SHADOW_RECORD, LIGHT) ERHE_SELECT_SHADOW_LOOKUP( \
        sample_point_light_visibility_normal_offset(ERHE_SHADOW_POSITION((LIGHT).position_and_inner_spot_cos.xyz - v_position.xyz), shadow_normal, (SHADOW_RECORD)), \
        sample_point_light_visibility(ERHE_SHADOW_POSITION((LIGHT).position_and_inner_spot_cos.xyz - v_position.xyz), v_position_rounding, (LIGHT).view_origin.xyz, (LIGHT).shadow_params.z, (LIGHT).shadow_params.x, shadow_receiver_plane))

    // What the light loops multiply a shadow-mapped light by: its
    // visibility, or with the shadow tint maps the visibility times the
    // transmittance of the tint casters in front of the fragment, a color
    // (doc/erhe/shadows.md "Transparent shadows").
    // ERHE_LIGHT_TRANSMISSION_ACC / ERHE_POINT_LIGHT_TRANSMISSION_ACC: that
    // factor as an acc_vec3, the visibility through vis_float and acc_float
    // as the loops have always formed it.
#  if ERHE_HAS_USE_SHADOW_TINT
#    define ERHE_SAMPLE_LIGHT_TRANSMISSION(LIGHT_INDEX, SHADOW_RECORD) ERHE_SELECT_SHADOW_LOOKUP( \
        sample_light_transmission_normal_offset(ERHE_SHADOW_POSITION(erhe_leaf_shadow_record_to_light(SHADOW_RECORD)), shadow_normal, (SHADOW_RECORD), shadow_receiver_transmittance), \
        sample_light_transmission(ERHE_SHADOW_POSITION(erhe_leaf_shadow_record_to_light(SHADOW_RECORD)), v_position_rounding, (LIGHT_INDEX), (SHADOW_RECORD), shadow_receiver_plane, shadow_receiver_transmittance))
#    define ERHE_SAMPLE_POINT_LIGHT_TRANSMISSION(SHADOW_RECORD, LIGHT) ERHE_SELECT_SHADOW_LOOKUP( \
        sample_point_light_transmission_normal_offset(ERHE_SHADOW_POSITION((LIGHT).position_and_inner_spot_cos.xyz - v_position.xyz), shadow_normal, (SHADOW_RECORD), shadow_receiver_transmittance), \
        sample_point_light_transmission(ERHE_SHADOW_POSITION((LIGHT).position_and_inner_spot_cos.xyz - v_position.xyz), v_position_rounding, (LIGHT).view_origin.xyz, (LIGHT).shadow_params.z, (LIGHT).shadow_params.x, shadow_receiver_plane, shadow_receiver_transmittance))
    // What this surface wrote into the tint maps as a tint caster
    // (erhe_shadow_tint_transmittance() of an opaque or alpha-tested leaf),
    // which the lookups divide out of the tint they read.
#    if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF) && \
        (ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_OPAQUE) || ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST))
    vec3 shadow_receiver_transmittance = (
        (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF) &&
        ((ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_OPAQUE) || (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST))
    )
        ? (vec3(material.diffuse_transmission.rgb) * float(material.diffuse_transmission.w))
        : vec3(1.0);
#    else
    vec3 shadow_receiver_transmittance = vec3(1.0);
#    endif
#  else
#    define ERHE_SAMPLE_LIGHT_TRANSMISSION(LIGHT_INDEX, SHADOW_RECORD) vec3(ERHE_SAMPLE_LIGHT_VISIBILITY((LIGHT_INDEX), (SHADOW_RECORD)))
#    define ERHE_SAMPLE_POINT_LIGHT_TRANSMISSION(SHADOW_RECORD, LIGHT) vec3(ERHE_SAMPLE_POINT_LIGHT_VISIBILITY((SHADOW_RECORD), LIGHT))
#  endif
#  define ERHE_VISIBILITY_TO_ACC(X) acc_vec3(acc_float(vis_float(X)))
#  define ERHE_TRANSMISSION_TO_ACC(X) acc_vec3(vec3(X))
    // A color in the debug views: the transmission, or the visibility.
#  define ERHE_DEBUG_LIGHT_TRANSMISSION(LIGHT_INDEX, SHADOW_RECORD) \
        (ERHE_IS_USE_SHADOW_TINT ? ERHE_SAMPLE_LIGHT_TRANSMISSION((LIGHT_INDEX), (SHADOW_RECORD)) : vec3(ERHE_SAMPLE_LIGHT_VISIBILITY((LIGHT_INDEX), (SHADOW_RECORD))))
#  define ERHE_DEBUG_POINT_LIGHT_TRANSMISSION(SHADOW_RECORD, LIGHT) \
        (ERHE_IS_USE_SHADOW_TINT ? ERHE_SAMPLE_POINT_LIGHT_TRANSMISSION((SHADOW_RECORD), LIGHT) : vec3(ERHE_SAMPLE_POINT_LIGHT_VISIBILITY((SHADOW_RECORD), LIGHT)))

    // Visibility phase (doc/plans/shader_fp16.md R1): a loop path with
    // literal light counts looks up every shadow-mapped light here, before
    // the material and BRDF state is live. Elsewhere (the clustered path,
    // the generic shader's run-time counts) the light loops look it up.
    // The terrain checker reads no light.
#  if defined(ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED) && defined(ERHE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED) && defined(ERHE_LIGHT_COUNT_SPOT_SHADOWMAPPED) && defined(ERHE_LIGHT_COUNT_POINT_SHADOWMAPPED)
#    define ERHE_SHADOW_RECORD_COUNT (ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_LIGHT_COUNT_SPOT_SHADOWMAPPED + ERHE_LIGHT_COUNT_POINT_SHADOWMAPPED)
#    if ERHE_SHADOW_RECORD_COUNT > 0
#      define ERHE_SHADOW_VISIBILITY_PHASE 1
#      if ERHE_HAS_USE_SHADOW_TINT
    vec3 shadow_visibility[ERHE_SHADOW_RECORD_COUNT];
#        define ERHE_SAMPLE_PHASE_LIGHT(LIGHT_INDEX, SHADOW_RECORD) ERHE_SAMPLE_LIGHT_TRANSMISSION((LIGHT_INDEX), (SHADOW_RECORD))
#        define ERHE_SAMPLE_PHASE_POINT_LIGHT(SHADOW_RECORD, LIGHT) ERHE_SAMPLE_POINT_LIGHT_TRANSMISSION((SHADOW_RECORD), LIGHT)
#        define ERHE_PHASE_TO_ACC(X) ERHE_TRANSMISSION_TO_ACC(X)
#      else
    float shadow_visibility[ERHE_SHADOW_RECORD_COUNT];
#        define ERHE_SAMPLE_PHASE_LIGHT(LIGHT_INDEX, SHADOW_RECORD) ERHE_SAMPLE_LIGHT_VISIBILITY((LIGHT_INDEX), (SHADOW_RECORD))
#        define ERHE_SAMPLE_PHASE_POINT_LIGHT(SHADOW_RECORD, LIGHT) ERHE_SAMPLE_POINT_LIGHT_VISIBILITY((SHADOW_RECORD), LIGHT)
#        define ERHE_PHASE_TO_ACC(X) ERHE_VISIBILITY_TO_ACC(X)
#      endif
    for (uint i = 0u; i < uint(ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED); ++i) {
        shadow_visibility[i] = ERHE_SAMPLE_PHASE_LIGHT(i, i);
    }
    for (uint i = 0u; i < uint(ERHE_LIGHT_COUNT_SPOT_SHADOWMAPPED); ++i) {
        uint light_index   = uint(ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED) + i;
        uint shadow_record = uint(ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED) + i;
        shadow_visibility[shadow_record] = ERHE_SAMPLE_PHASE_LIGHT(light_index, shadow_record);
    }
    for (uint i = 0u; i < uint(ERHE_LIGHT_COUNT_POINT_SHADOWMAPPED); ++i) {
        uint           shadow_record = uint(ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_LIGHT_COUNT_SPOT_SHADOWMAPPED) + i;
        Light_shadowed light         = light_shadowed_array.lights[shadow_record];
        shadow_visibility[shadow_record] = ERHE_SAMPLE_PHASE_POINT_LIGHT(shadow_record, light);
    }
#      undef ERHE_SAMPLE_PHASE_LIGHT
#      undef ERHE_SAMPLE_PHASE_POINT_LIGHT
#    endif
#  endif

    // anisotropy_strength is 1.0 (fully anisotropic / honor
    // material.roughness.y) by default; the circular-brushed-metal
    // block below modulates it down to 0.0 (isotropic) near the
    // UV origin so the singularity in normalize(brushed_uv) does
    // not flip the BRDF anisotropy axis.
    float anisotropy_strength = 1.0;

#  if ERHE_HAS_USE_CIRCULAR_BRUSHED_METAL && defined(ERHE_USE_VERTEX_VARYING_TANGENT) && defined(ERHE_USE_VERTEX_VARYING_BITANGENT) && defined(ERHE_USE_VERTEX_VARYING_NORMAL)
    if (ERHE_IS_USE_CIRCULAR_BRUSHED_METAL) {
        // Circular-brushed-metal modelling. The 8.0 multiplier was
        // chosen empirically to put the perceived "centre of the
        // disc" at length(brushed_uv) ~ 0.125 (1/8); above that
        // the surface looks fully anisotropic, below it the
        // contribution falls off so the singularity at the UV
        // origin does not flip the tangent direction. The
        // exponent (0.25) is a perceptual softening.
        const float k_circular_scale = 8.0;
        // The texcoord set holding the per-facet radial coordinates is
        // selected per material (default set 1, where
        // generate_mesh_facet_texture_coordinates writes them).
        vec2  brushed_uv = ERHE_SELECT_TEXCOORD(ERHE_VALUE_CIRCULAR_BRUSHED_METAL_TEXGEN_MODE);
        // length(brushed_uv) * k_circular_scale can be zero at
        // the UV origin; the normalize below would then be
        // undefined. Epsilon-guard the denominator and zero out
        // T_circular at the same point.
        float circular_radius              = length(brushed_uv);
        float circular_anisotropy_magnitude = pow(circular_radius * k_circular_scale, 0.25);
        vec2  T_circular                    = (circular_radius > 1e-6)
                                              ? (brushed_uv / circular_radius)
                                              : vec2(0.0, 0.0);
        // X is used to modulate anisotropy level:
        //   0.0 -- Anisotropic
        //   1.0 -- Isotropic when approaching texcoord (0, 0)
        // Y is used for tangent space selection/control:
        //   0.0 -- Use geometry T and B (from vertex attribute
        //   1.0 -- Use T and B derived from texcoord
        // GLSL mix(a, b, w) = a * (1 - w) + y * w   w == 0 -> a, w == 1 -> b
        anisotropy_strength = mix(
            1.0,
            min(1.0, circular_anisotropy_magnitude),
            v_aniso_control.y
        ) * v_aniso_control.x;
        // Mix tangent space geometric .. texcoord generated
        vec3 T0 = T;
        vec3 B0 = B;
        T = (circular_radius > 1e-6) ? mix(T0, T_circular.x * T0 + T_circular.y * B0, v_aniso_control.y) : T0;
        B = (circular_radius > 1e-6) ? mix(B0, T_circular.y * T0 - T_circular.x * B0, v_aniso_control.y) : B0;
    }
#  endif

    // The engine_ready BxDF expects very tight specular for
    // metals; ship a relaxed roughness floor (1e-7) so the
    // anisotropic GGX denominators do not blow up. All other
    // BxDFs use the standard 1e-4 floor.
#  if defined(ERHE_FP16_MATERIAL)
    // The fp16 material path (doc/plans/shader_fp16.md P1): the BRDF uses
    // roughness^4, which must stay a normal fp16 number (>= 6.1e-5), so the
    // floor is 0.09; highlights sharper than that are not resolved by the
    // fp16 BRDF anyway (its N.H resolution is 2^-11).
    const float c_roughness_floor = 0.09;
#  elif ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY)
    float c_roughness_floor = (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY) ? 1e-7 : 1e-4;
#  else
    const float c_roughness_floor = 1e-4;
#  endif
#  if defined(ERHE_USE_LAYER_MATERIALS)
    mat_float metallic    = mat_float(layer_metallic);
    mat_float roughness_x = max(mat_float(layer_roughness.x), mat_float(c_roughness_floor));
    mat_float roughness_y = max(mat_float(layer_roughness.y), mat_float(c_roughness_floor));
#  else
    mat_float metallic    = mat_float(float(material.metallic));
    mat_float roughness_x = mat_float(float(material.roughness.x));
    mat_float roughness_y = mat_float(float(material.roughness.y));
#    if ERHE_HAS_USE_METALLIC_ROUGHNESS_TEXTURE
    if (ERHE_IS_USE_METALLIC_ROUGHNESS_TEXTURE) {
    vec4 metallic_roughness = ERHE_SAMPLE_MATERIAL_TEXTURE(material.metallic_roughness_texture, ERHE_SELECT_TEXCOORD(ERHE_METALLIC_ROUGHNESS_TEXGEN_MODE), vec4(material.metallic_roughness_rotation_scale), vec2(material.metallic_roughness_offset));
    // material.texture_channels holds the component index each scalar input
    // reads: (metallic, roughness, occlusion, opacity). glTF's fixed packing
    // is the default (metallic in B, roughness in G); a UsdPreviewSurface
    // names the channel in its connection, so the index is per material.
    // The index 4 (Texture_channel::none) is the input that reads no channel
    // of this slot's texture - the file gave it a plain value while the other
    // input of the shared metallic-roughness slot is textured - so it is
    // multiplied by one and keeps its factor.
    float mr_metallic  = texture_channel_value(metallic_roughness, material.texture_channels.x);
    float mr_roughness = texture_channel_value(metallic_roughness, material.texture_channels.y);
    metallic    = mat_float(float(material.metallic) * mr_metallic);
    roughness_x = mat_float(float(material.roughness.x) * mr_roughness);
    roughness_y = mat_float(float(material.roughness.y) * mr_roughness);
    }
#    endif
    // The floor keeps the BRDF math (which divides by roughness terms) finite at 0.
    roughness_x = max(roughness_x, mat_float(c_roughness_floor));
    roughness_y = max(roughness_y, mat_float(c_roughness_floor));
#  endif
    // B6: collapse roughness_y to roughness_x when anisotropy_strength
    // drops to 0 (the circular-brush singularity falls back to
    // isotropic). When anisotropy_strength == 1 the material's own
    // roughness.y is used unchanged.
    roughness_y = mix(roughness_x, roughness_y, mat_float(anisotropy_strength));

#  if ERHE_HAS_USE_NORMAL_TEXTURE
#    if defined(ERHE_VARIANT_SDF_RAYMARCH)
    // A material of the draw that binds no normal map keeps the marched normal.
    if (ERHE_IS_USE_NORMAL_TEXTURE && (material.normal_texture.x != max_u32))
#    else
    if (ERHE_IS_USE_NORMAL_TEXTURE)
#    endif
    {
        // The texels become a tangent space normal as
        // `texel * normal_texture_decode_scale + normal_texture_decode_bias`
        // (the UsdUVTexture inputs:scale and inputs:bias of the normal slot;
        // the defaults (2,2,2,2) and (-1,-1,-1,-1) are the mapping glTF
        // fixes). A two-channel encoding takes the .xy of both, which are
        // the scale and bias of the decoded X and Y whichever channels
        // store them.
        //
        // ERHE_NORMAL_TEXTURE_ENCODING is an ERHE_NORMALMAP_ENCODING_*
        // value (see erhe_standard_variant.glsl). Two-channel encodings
        // (KTX2 normal-mode) store an X+Y map and Z is reconstructed from
        // unit length; the channel layout is part of the encoding value
        // (RG = X in R / Y in G (BC5), GA = X in RGB / Y in A (RGBA8,
        // ASTC L+A blocks)). Left-handed (Direct3D-authored) encodings
        // flip Y.
#    if ERHE_NORMALMAP_IS_TWO_CHANNEL(ERHE_NORMAL_TEXTURE_ENCODING)
#      if ERHE_NORMALMAP_IS_XY_IN_RG(ERHE_NORMAL_TEXTURE_ENCODING)
        vec2 nxy = ERHE_SAMPLE_MATERIAL_TEXTURE(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE), vec4(material.normal_rotation_scale), vec2(material.normal_offset)).rg * vec2(material.normal_texture_decode_scale.xy) + vec2(material.normal_texture_decode_bias.xy);
#      else
        vec2 nxy = ERHE_SAMPLE_MATERIAL_TEXTURE(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE), vec4(material.normal_rotation_scale), vec2(material.normal_offset)).ga * vec2(material.normal_texture_decode_scale.xy) + vec2(material.normal_texture_decode_bias.xy);
#      endif
        vec3 ntex = vec3(nxy, sqrt(max(1.0 - dot(nxy, nxy), 0.0)));
#    else
        vec3 ntex = ERHE_SAMPLE_MATERIAL_TEXTURE(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE), vec4(material.normal_rotation_scale), vec2(material.normal_offset)).xyz * vec3(material.normal_texture_decode_scale.xyz) + vec3(material.normal_texture_decode_bias.xyz);
#    endif
#    if ERHE_NORMALMAP_IS_LEFT_HANDED(ERHE_NORMAL_TEXTURE_ENCODING)
        ntex.y  = -ntex.y;
#    endif
        ntex.xy = ntex.xy * float(material.normal_texture_scale);
        ntex    = normalize(ntex);
#    if defined(ERHE_USE_VERTEX_VARYING_NORMAL) && defined(ERHE_USE_VERTEX_VARYING_BITANGENT)
        N       = normalize(mat3(T, B, N) * ntex);
#    else
        N       = ntex;
#    endif
    }
#  endif

    // BREAKING vs older standard.frag revisions: emissive is now
    // applied linearly. Earlier code squared material.emissive
    // (emissive *= emissive) to keep extreme HDR values reachable
    // without changing the small-value behaviour, but the change
    // means saved scenes / authored materials with previous
    // emissive intensities will render brighter. Tools that
    // re-export materials should keep this in mind; the linear
    // semantic is intentional and matches glTF
    // KHR_materials_emissive_strength.
    vec3 emissive = vec3(material.emissive.rgb);
#  if ERHE_HAS_USE_EMISSION_TEXTURE
    if (ERHE_IS_USE_EMISSION_TEXTURE) {
        emissive *= ERHE_SAMPLE_MATERIAL_TEXTURE(material.emissive_texture, ERHE_SELECT_TEXCOORD(ERHE_EMISSIVE_TEXGEN_MODE), vec4(material.emissive_rotation_scale), vec2(material.emissive_offset)).rgb;
    }
#  endif

#  if ERHE_HAS_USE_OCCLUSION_TEXTURE
    mat_float occlusion        = mat_float(1.0);
    mat_float direct_occlusion = mat_float(1.0);
    if (ERHE_IS_USE_OCCLUSION_TEXTURE) {
        occlusion = mat_float(texture_channel_value(
            ERHE_SAMPLE_MATERIAL_TEXTURE(material.occlusion_texture, ERHE_SELECT_TEXCOORD(ERHE_OCCLUSION_TEXGEN_MODE), vec4(material.occlusion_rotation_scale), vec2(material.occlusion_offset)),
            material.texture_channels.z
        ));
        // glTF occlusionTexture.strength: 1 + strength * (texel - 1).
        occlusion = mat_float(1.0) + mat_float(material.occlusion_texture_strength) * (occlusion - mat_float(1.0));
        // The share of the occlusion that also darkens direct light (Godot's AO light affect).
        direct_occlusion = mix(mat_float(1.0), occlusion, mat_float(material.occlusion_direct_strength));
    }
#  else
    const mat_float occlusion = mat_float(1.0);
#  endif

    float N_dot_V = clamped_dot(N, V);

#  if defined(ERHE_HAS_USES_ANISOTROPIC_BRDF)
    // Specular anti-aliasing (erhe_bxdf.glsl; SPECULAR_ANTI_ALIASING axis):
    // every derivative it needs is taken here, once per fragment, in uniform
    // control flow (the mode is the pass's), ahead of the lightmap branch and
    // the light loops. ERHE_SPECULAR_AA_KERNEL(L, point_to_light, positional)
    // is the kernel roughness of one light.
    mat3 TBN_t = transpose(mat3(T, B, N));
#    if ERHE_HAS_SPECULAR_ANTI_ALIASING(ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE) && defined(ERHE_VARIANT_LIT_COLOR)
    Specular_aa_fragment specular_aa;
    if (ERHE_VALUE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE) {
        specular_aa = specular_aa_begin_fragment(
            TBN_t,
            V,
            v_view_relative_position,
            view_position_in_world - v_position.xyz,
            T,
            B,
            N
        );
    }
#      define ERHE_SPECULAR_AA_KERNEL_FINITE_DIFFERENCE(L_arg, P2L_arg, POSITIONAL_arg) specular_aa_light_kernel(specular_aa, TBN_t, L_arg, P2L_arg, POSITIONAL_arg)
#    endif
#    if ERHE_HAS_SPECULAR_ANTI_ALIASING(ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL) && defined(ERHE_VARIANT_LIT_COLOR)
    vec2 specular_aa_kernel = vec2(0.0);
    if (ERHE_VALUE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL) {
        specular_aa_kernel = specular_aa_kernel_from_normal_derivatives(dFdx(N), dFdy(N), T, B);
    }
#    endif
#    if !defined(ERHE_SPECULAR_ANTI_ALIASING)
#      define ERHE_SPECULAR_AA_KERNEL(L_arg, P2L_arg, POSITIONAL_arg) ( \
        (ERHE_VALUE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE) ? ERHE_SPECULAR_AA_KERNEL_FINITE_DIFFERENCE(L_arg, P2L_arg, POSITIONAL_arg) : \
        (ERHE_VALUE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL)     ? specular_aa_kernel : \
        vec2(0.0))
#    elif ERHE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE
#      define ERHE_SPECULAR_AA_KERNEL(L_arg, P2L_arg, POSITIONAL_arg) ERHE_SPECULAR_AA_KERNEL_FINITE_DIFFERENCE(L_arg, P2L_arg, POSITIONAL_arg)
#    elif ERHE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL
#      define ERHE_SPECULAR_AA_KERNEL(L_arg, P2L_arg, POSITIONAL_arg) specular_aa_kernel
#    else
#      define ERHE_SPECULAR_AA_KERNEL(L_arg, P2L_arg, POSITIONAL_arg) vec2(0.0)
#    endif
#  endif
#endif // ERHE_USES_LIT_LOCALS

    // Alpha-test / screen-door discard, ahead of the ambient term and the
    // light loops: a discarded fragment pays for the material inputs only.
    // Placed after every derivative the lit path takes (the implicit-LOD
    // material texture samples above, the shadow receiver plane and the
    // specular anti-aliasing derivatives), so those stay in uniform control
    // flow; the ambient / light terms below take no derivatives: the
    // lightmap, DDGI and shadow-map reads there select level 0 explicitly.
    // One discard for both modes: Apple's Metal compiler loses the second of two (doc/erhe/shader_variants.md "Discard").
    bool cut_out = false;
#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST)
    if ((ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST) && (sampled_alpha < float(material.alpha_cutoff))) {
        cut_out = true;
    }
#endif
#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR) && !defined(ERHE_VARIANT_SHADOW_TINT)
    if (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR) {
        const float bayer4[16] = float[16](
             0.0/16.0,  8.0/16.0,  2.0/16.0, 10.0/16.0,
            12.0/16.0,  4.0/16.0, 14.0/16.0,  6.0/16.0,
             3.0/16.0, 11.0/16.0,  1.0/16.0,  9.0/16.0,
            15.0/16.0,  7.0/16.0, 13.0/16.0,  5.0/16.0
        );
        ivec2 pix       = ivec2(gl_FragCoord.xy) & ivec2(3);
        float threshold = bayer4[pix.y * 4 + pix.x];
        if (sampled_alpha < threshold) {
            cut_out = true;
        }
    }
#endif
    if (cut_out) {
        discard;
    }

    // The overdraw variants (erhe_overdraw.glsl) run the material inputs
    // and the discard above exactly as the real variant, count the
    // invocation (shaded: here, after the discard; rasterized: at the top of
    // main()) and skip the lighting: the visualization node replaces the
    // image.
#if ERHE_OVERDRAW != 0
#  if (ERHE_OVERDRAW == ERHE_OVERDRAW_SHADED) || (ERHE_OVERDRAW == ERHE_OVERDRAW_COST)
    erhe_count_overdraw();
#  endif
#  if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND)
    out_color = (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND) ? vec4(0.0) : vec4(0.0, 0.0, 0.0, 1.0);
#  else
    out_color = vec4(0.0, 0.0, 0.0, 1.0);
#  endif
    return;
#endif

#if defined(ERHE_VARIANT_ID_RENDER)
    // ERHE_VARIANT_ID_RENDER_ALPHA_TEST: the fragment survived the discard
    // the color pass applies; it carries the id, and the lit color below is
    // not compiled.
    out_color = erhe_id_color();
#elif defined(ERHE_VARIANT_PVS)
    // ERHE_VARIANT_PVS_ALPHA_TEST: the fragment survived the color pass's
    // discard; it writes the layered buffer, and the lit color below is not
    // compiled.
    erhe_pvs_write();
#elif defined(ERHE_VARIANT_DEPTH_ONLY)
    // ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST: the fragment survived the color
    // pass's discard; depth and stencil are its only outputs (the pass's
    // pipeline writes no color), and the lit color below is not compiled.
#elif defined(ERHE_VARIANT_SHADOW_TINT)
    // Shadow tint caster (doc/erhe/shadows.md "Transparent shadows"): the
    // pipeline multiplies the transmittance into the tint color map and
    // keeps the value nearest the light in the tint depth map.
    {
        vec3 covered_transmittance = vec3(0.0);
#  if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF)
        if (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF) {
            // A closed leaf (thickness above 0) is one layer: the faces turned
            // away from the light write nothing.
            if ((float(material.thickness) > 0.0) && !ERHE_FRONT_FACING) {
                discard;
            }
            covered_transmittance = vec3(material.diffuse_transmission.rgb) * float(material.diffuse_transmission.w);
        }
#  endif
        out_tint_color = vec4(erhe_shadow_tint_transmittance(vec3(base_color), sampled_alpha, covered_transmittance), 1.0);
        out_tint_depth = vec4(shadow_tint_depth);
    }
#else

    // Exposure is read here, before the light loops: the fp16 accumulation
    // path (ERHE_FP16_PATH_ACCUMULATE, doc/plans/shader_fp16.md P3) folds
    // it into every term it adds, so the sum stays in fp16 range at both
    // ends; the fp32 path multiplies the finished sum by it, as before.
    float exposure = camera.cameras[c_view_index].exposure;
#if defined(ERHE_FP16_ACCUMULATE)
#  define ERHE_ACCUMULATE_TERM(term) ((term) * exposure)
#else
#  define ERHE_ACCUMULATE_TERM(term) (term)
#endif

    acc_vec3 color = acc_vec3(0.0);
#if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_UNLIT)
    if (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_UNLIT) {
        color = acc_vec3(ERHE_ACCUMULATE_TERM(vec3(base_color)));
    }
#endif
#if defined(ERHE_HAS_LIT_BXDF)
    if (ERHE_IS_LIT_BXDF) {
        // BxDF dispatch. The Anisotropic branches need T and B; if the
        // mesh / variant did not enable the tangent/bitangent varyings,
        // fall back to the isotropic call (using roughness_x) so the
        // shader still links and renders something reasonable. A
        // specialized variant compiles the one call of its model, a
        // generic shader selects among the models it can draw.
        // BXDF_CALL(L, point_to_light, positional): positional is 1.0 for
        // spot and point lights (point_to_light changes with the fragment
        // position) and 0.0 for directional lights; the anisotropic BRDF's
        // finite difference specular anti-aliasing reads them.
        // The material path's values cross into the BRDF path here
        // (erhe_fp16_paths.glsl): the anisotropic and slope BRDFs are fp32,
        // the isotropic BRDF runs its lobe math in brdf_* precision on the
        // fp32 vectors' dot products (erhe_bxdf.glsl).
#  if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_ANISOTROPIC_SLOPE) && defined(ERHE_USE_VERTEX_VARYING_TANGENT) && defined(ERHE_USE_VERTEX_VARYING_BITANGENT)
        mat3 TBN_t_slope = transpose(mat3(T, B, N));
#    define ERHE_BXDF_CALL_SLOPE(L_arg, P2L_arg, POSITIONAL_arg) slope_brdf(vec3(base_color), float(roughness_x), float(roughness_y), float(metallic), material.reflectance, TBN_t_slope, L_arg, V)
#  endif
#  if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF)
        // The face the viewer sees selects its parameters; the material's
        // base color, roughness and reflectance are the front face's.
        float      leaf_transmission_factor = float(material.diffuse_transmission.w);
        brdf_vec3  leaf_albedo              = ERHE_FRONT_FACING ? brdf_vec3(base_color) : brdf_vec3(vec3(material.back_base_color_roughness.rgb));
        brdf_vec3  leaf_reflect_albedo      = leaf_albedo * brdf_float(1.0 - leaf_transmission_factor);
        brdf_vec3  leaf_transmission        = brdf_vec3(vec3(material.diffuse_transmission.rgb) * leaf_transmission_factor);
        brdf_float leaf_roughness           = ERHE_FRONT_FACING ? brdf_float(roughness_x) : brdf_float(max(float(material.back_base_color_roughness.w), c_roughness_floor));
        brdf_float leaf_reflectance         = brdf_float(ERHE_FRONT_FACING ? float(material.reflectance) : float(material.back_reflectance));
#    define ERHE_BXDF_CALL_LEAF(L_arg, P2L_arg, POSITIONAL_arg) leaf_bsdf(leaf_reflect_albedo, leaf_roughness, leaf_reflectance, leaf_transmission, L_arg, V, N)
#  endif
#  if defined(ERHE_HAS_USES_ANISOTROPIC_BRDF)
#    define ERHE_BXDF_CALL_ANISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg) anisotropic_brdf(vec3(base_color), float(roughness_x), float(roughness_y), float(metallic), material.reflectance, L_arg, V, T, B, N, ERHE_SPECULAR_AA_KERNEL(L_arg, P2L_arg, POSITIONAL_arg))
#  endif
        // The isotropic BRDF: its model's call, and the fallback of the others.
#  if !defined(ERHE_BXDF_MODEL) || !(defined(ERHE_BXDF_CALL_SLOPE) || defined(ERHE_BXDF_CALL_LEAF) || defined(ERHE_BXDF_CALL_ANISOTROPIC))
        brdf_vec3  brdf_base_color  = brdf_vec3(base_color);
        brdf_float brdf_roughness   = brdf_float(roughness_x);
        brdf_float brdf_metallic    = brdf_float(metallic);
        brdf_float brdf_reflectance = brdf_float(float(material.reflectance));
#    define ERHE_BXDF_CALL_ISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg) isotropic_brdf(brdf_base_color, brdf_roughness, brdf_metallic, brdf_reflectance, L_arg, V, N)
#  endif
#  if !defined(ERHE_BXDF_MODEL)
        // The models' results as vec3, exact for the fp16 BRDF result (an fp16 value is an fp32 value).
#    if !defined(ERHE_BXDF_CALL_SLOPE)
#      define ERHE_BXDF_CALL_SLOPE(L_arg, P2L_arg, POSITIONAL_arg) vec3(0.0)
#    endif
#    if !defined(ERHE_BXDF_CALL_LEAF)
#      define ERHE_BXDF_CALL_LEAF(L_arg, P2L_arg, POSITIONAL_arg) vec3(0.0)
#    endif
#    if !defined(ERHE_BXDF_CALL_ANISOTROPIC)
#      define ERHE_BXDF_CALL_ANISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg) vec3(0.0)
#    endif
#    define BXDF_CALL(L_arg, P2L_arg, POSITIONAL_arg) ( \
        (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_ANISOTROPIC_SLOPE) ? vec3(ERHE_BXDF_CALL_SLOPE(L_arg, P2L_arg, POSITIONAL_arg)) : \
        (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF)              ? vec3(ERHE_BXDF_CALL_LEAF(L_arg, P2L_arg, POSITIONAL_arg)) : \
        ERHE_IS_USES_ANISOTROPIC_BRDF                               ? vec3(ERHE_BXDF_CALL_ANISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg)) : \
        vec3(ERHE_BXDF_CALL_ISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg)))
#  elif defined(ERHE_BXDF_CALL_SLOPE)
#    define BXDF_CALL(L_arg, P2L_arg, POSITIONAL_arg) ERHE_BXDF_CALL_SLOPE(L_arg, P2L_arg, POSITIONAL_arg)
#  elif defined(ERHE_BXDF_CALL_LEAF)
#    define BXDF_CALL(L_arg, P2L_arg, POSITIONAL_arg) ERHE_BXDF_CALL_LEAF(L_arg, P2L_arg, POSITIONAL_arg)
#  elif defined(ERHE_BXDF_CALL_ANISOTROPIC)
#    define BXDF_CALL(L_arg, P2L_arg, POSITIONAL_arg) ERHE_BXDF_CALL_ANISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg)
#  else
#    define BXDF_CALL(L_arg, P2L_arg, POSITIONAL_arg) ERHE_BXDF_CALL_ISOTROPIC(L_arg, P2L_arg, POSITIONAL_arg)
#  endif

        //color += (0.5 + 0.5 * N.y) * light_block.ambient_light.rgb * base_color;
        // Baked lightmap (doc/lightmap_baking_plan.md phase 5): a primitive
        // with an atlas region (lightmap_scale_offset.xy > 0) replaces the
        // flat ambient term with its baked lighting, sampled at channel-2
        // UVs mapped into the atlas. The bake holds FULL lighting
        // (direct+indirect), so the analytic light loops below are gated
        // off for lightmapped draws - they would double the direct terms.
        vec3 ambient_term   = light_block.ambient_light.rgb;
        bool lightmap_valid = false;
#if defined(ERHE_HAS_USE_LIGHTMAP_SAMPLING)
        if (ERHE_IS_USE_LIGHTMAP_SAMPLING) {
            if (v_lightmap_scale_offset.x > 0.0) {
                vec2 lightmap_uv = v_texcoord_2 * v_lightmap_scale_offset.xy + v_lightmap_scale_offset.zw;
                // lightmap_flags bit 0: bicubic B-spline reconstruction (Lightmap
                // window checkbox); off = plain bilinear.
                ambient_term = ((light_block.lightmap_flags & 1u) != 0u)
                    ? sample_lightmap_bicubic(lightmap_uv)
                    : textureLod(s_lightmap, lightmap_uv, 0.0).rgb;
                lightmap_valid = true;
            } else if (v_lightmap_scale_offset.x < 0.0) {
                // Sentinel for a lightmapped world-space tile piece whose tile is
                // not resident: flat white fallback instead of the no-lightmap
                // gate (Lightmap_baker::Atlas_layout::display_uv_scale_offset,
                // partitioned mode). Still lightmap_valid, so analytic lights
                // stay gated off - the piece renders flat until its tile loads.
                ambient_term   = vec3(1.0);
                lightmap_valid = true;
            }
        }
#endif
#if ERHE_HAS_USE_DDGI
        // Dynamic diffuse global illumination (doc/ddgi-plan.md phase 6).
        // Mutually exclusive with the baked lightmap: a lightmapped
        // primitive keeps its bake (which already holds full lighting and
        // gates the analytic loops off), everything else replaces the flat
        // ambient term with the probe volume's indirect irradiance. The
        // analytic light loops still run here - DDGI is indirect only.
        if (ERHE_IS_USE_DDGI && !lightmap_valid) {
            ambient_term = ddgi_sample_irradiance(v_position.xyz, N, V);
        }
#endif

#if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF)
        if (ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF) {
            // Ambient light reaches both faces: the viewer's face reflects its
            // side, the far face's side is transmitted.
            vec3 ambient_back_term = ambient_term;
#  if ERHE_HAS_USE_DDGI
            if (ERHE_IS_USE_DDGI && !lightmap_valid) {
                ambient_back_term = ddgi_sample_irradiance(v_position.xyz, -N, V);
            }
#  endif
            color  = (acc_vec3(ERHE_ACCUMULATE_TERM(ambient_term)) * acc_vec3(leaf_reflect_albedo) + acc_vec3(ERHE_ACCUMULATE_TERM(ambient_back_term)) * acc_vec3(leaf_transmission)) * acc_float(occlusion);
        } else
#endif
        {
            color  = acc_vec3(ERHE_ACCUMULATE_TERM(ambient_term)) * acc_vec3(base_color) * acc_float(occlusion);
        }
        color += acc_vec3(ERHE_ACCUMULATE_TERM(emissive));

        if (!lightmap_valid) {

        // Direct light gathers apart from the ambient term when the occlusion texture also darkens it.
#  if ERHE_HAS_USE_OCCLUSION_TEXTURE
        acc_vec3 direct_light = acc_vec3(0.0);
#    define ERHE_DIRECT_LIGHT direct_light
#  else
#    define ERHE_DIRECT_LIGHT color
#  endif
        // One light's contribution per light category, shared by the loop
        // path and the clustered path (doc/plans/clustered_lights.md C5) so
        // both evaluate the same expressions in the same order.
        // The shadow-mapped categories read the light's hot record
        // (Light_shadowed: the shading fields and everything the shadow
        // lookup reads) at its shadow record index, the unshadowed ones the
        // shading record at the slot (doc/erhe/scene_renderer.md "Light
        // records").
        // Precision of the terms (erhe_fp16_paths.glsl): the attenuations
        // are att_float, the visibility factor after the shadow compare is
        // vis_float (the lookup, bias and compare themselves stay fp32,
        // doc/erhe/shadows.md), the BRDF result brdf_vec3, and the product
        // is formed in the accumulation precision acc_* with the radiance
        // (exposure folded in on the fp16 accumulation path). With every
        // path off this is the original fp32 expression in the original
        // order: ((attenuation * radiance) * visibility) * brdf.
        // The shadow-mapped light's visibility: the visibility phase
        // computed it (R1); without one the light loops look it up here.
#  if defined(ERHE_SHADOW_VISIBILITY_PHASE)
#    define ERHE_LIGHT_TRANSMISSION_ACC(LIGHT_INDEX, SHADOW_RECORD) ERHE_PHASE_TO_ACC(shadow_visibility[(SHADOW_RECORD)])
#    define ERHE_POINT_LIGHT_TRANSMISSION_ACC(SHADOW_RECORD, LIGHT) ERHE_PHASE_TO_ACC(shadow_visibility[(SHADOW_RECORD)])
#  else
#    define ERHE_LIGHT_TRANSMISSION_ACC(LIGHT_INDEX, SHADOW_RECORD) (ERHE_IS_USE_SHADOW_TINT \
        ? ERHE_TRANSMISSION_TO_ACC(ERHE_SAMPLE_LIGHT_TRANSMISSION((LIGHT_INDEX), (SHADOW_RECORD))) \
        : ERHE_VISIBILITY_TO_ACC(ERHE_SAMPLE_LIGHT_VISIBILITY((LIGHT_INDEX), (SHADOW_RECORD))))
#    define ERHE_POINT_LIGHT_TRANSMISSION_ACC(SHADOW_RECORD, LIGHT) (ERHE_IS_USE_SHADOW_TINT \
        ? ERHE_TRANSMISSION_TO_ACC(ERHE_SAMPLE_POINT_LIGHT_TRANSMISSION((SHADOW_RECORD), LIGHT)) \
        : ERHE_VISIBILITY_TO_ACC(ERHE_SAMPLE_POINT_LIGHT_VISIBILITY((SHADOW_RECORD), LIGHT)))
#  endif
        // The leaf model also shades lights behind the surface (transmission).
#  if ERHE_HAS_BXDF_MODEL(ERHE_BXDF_MODEL_LEAF)
#    define ERHE_LIGHT_REACHES(N_DOT_L) ((ERHE_VALUE_BXDF_MODEL == ERHE_BXDF_MODEL_LEAF) ? ((N_DOT_L) != 0.0) : ((N_DOT_L) > 0.0))
#  else
#    define ERHE_LIGHT_REACHES(N_DOT_L) ((N_DOT_L) > 0.0)
#  endif
#  define ERHE_SHADE_DIRECTIONAL_SHADOWMAPPED(LIGHT_INDEX, SHADOW_RECORD) { \
            uint  light_index    = (LIGHT_INDEX); \
            uint  shadow_record  = (SHADOW_RECORD); \
            Light_shadowed light = light_shadowed_array.lights[shadow_record]; \
            vec3  point_to_light = light.direction_and_outer_spot_cos.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            if (ERHE_LIGHT_REACHES(N_dot_L)) { \
                acc_vec3  intensity        = acc_vec3(ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)) * ERHE_LIGHT_TRANSMISSION_ACC(light_index, shadow_record); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 0.0)); \
            } \
        }
#  define ERHE_SHADE_DIRECTIONAL_NOT_SHADOWMAPPED(LIGHT_INDEX) { \
            uint  light_index    = (LIGHT_INDEX); \
            Light light          = light_array.lights[light_index]; \
            vec3  point_to_light = light.direction_and_outer_spot_cos.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            if (ERHE_LIGHT_REACHES(N_dot_L)) { \
                acc_vec3 intensity = acc_vec3(ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 0.0)); \
            } \
        }
#  define ERHE_SHADE_SPOT_SHADOWMAPPED(LIGHT_INDEX, SHADOW_RECORD) { \
            uint  light_index    = (LIGHT_INDEX); \
            uint  shadow_record  = (SHADOW_RECORD); \
            Light_shadowed light = light_shadowed_array.lights[shadow_record]; \
            vec3  point_to_light = light.position_and_inner_spot_cos.xyz - v_position.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            att_float range_attenuation = get_range_attenuation(light.radiance_and_range.w, length(point_to_light)); \
            if (ERHE_LIGHT_REACHES(N_dot_L) && (range_attenuation > att_float(0.0))) { \
                att_float spot_attenuation = get_spot_attenuation(-point_to_light, light.direction_and_outer_spot_cos.xyz, light.direction_and_outer_spot_cos.w, light.position_and_inner_spot_cos.w); \
                acc_vec3  intensity        = acc_vec3(float(range_attenuation * spot_attenuation) * ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)) * ERHE_LIGHT_TRANSMISSION_ACC(light_index, shadow_record); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 1.0)); \
            } \
        }
#  define ERHE_SHADE_SPOT_NOT_SHADOWMAPPED(LIGHT_INDEX) { \
            uint  light_index    = (LIGHT_INDEX); \
            Light light          = light_array.lights[light_index]; \
            vec3  point_to_light = light.position_and_inner_spot_cos.xyz - v_position.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            att_float range_attenuation = get_range_attenuation(light.radiance_and_range.w, length(point_to_light)); \
            if (ERHE_LIGHT_REACHES(N_dot_L) && (range_attenuation > att_float(0.0))) { \
                att_float spot_attenuation = get_spot_attenuation(-point_to_light, light.direction_and_outer_spot_cos.xyz, light.direction_and_outer_spot_cos.w, light.position_and_inner_spot_cos.w); \
                acc_vec3  intensity        = acc_vec3(float(range_attenuation * spot_attenuation) * ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 1.0)); \
            } \
        }
        // Point shadow-mapped: sample the omnidirectional shadow cube by the
        // fragment->light direction; the cube-array layer for this light is
        // its hot record's shadow_params.z (written by light_buffer.cpp).
#  define ERHE_SHADE_POINT_SHADOWMAPPED(LIGHT_INDEX, SHADOW_RECORD) { \
            uint  shadow_record  = (SHADOW_RECORD); \
            Light_shadowed light = light_shadowed_array.lights[shadow_record]; \
            vec3  point_to_light = light.position_and_inner_spot_cos.xyz - v_position.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            att_float range_attenuation = get_range_attenuation(light.radiance_and_range.w, length(point_to_light)); \
            if (ERHE_LIGHT_REACHES(N_dot_L) && (range_attenuation > att_float(0.0))) { \
                acc_vec3  intensity        = acc_vec3(float(range_attenuation) * ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)) * ERHE_POINT_LIGHT_TRANSMISSION_ACC(shadow_record, light); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 1.0)); \
            } \
        }
#  define ERHE_SHADE_POINT_NOT_SHADOWMAPPED(LIGHT_INDEX) { \
            uint  light_index    = (LIGHT_INDEX); \
            Light light          = light_array.lights[light_index]; \
            vec3  point_to_light = light.position_and_inner_spot_cos.xyz - v_position.xyz; \
            vec3  L              = normalize(point_to_light); \
            float N_dot_L        = dot(N, L); \
            att_float range_attenuation = get_range_attenuation(light.radiance_and_range.w, length(point_to_light)); \
            if (ERHE_LIGHT_REACHES(N_dot_L) && (range_attenuation > att_float(0.0))) { \
                acc_vec3  intensity        = acc_vec3(float(range_attenuation) * ERHE_ACCUMULATE_TERM(light.radiance_and_range.rgb)); \
                ERHE_DIRECT_LIGHT += intensity * acc_vec3(BXDF_CALL(L, point_to_light, 1.0)); \
            } \
        }

#  if ERHE_HAS_LIGHT_SHADING_CLUSTERED
        if (ERHE_IS_LIGHT_SHADING_CLUSTERED) {
            // Directional lights reach every fragment: the light block's runtime
            // counts (shadow-mapped prefix, then the rest of the type).
            for (uint i = 0u; i < light_block.directional_shadow_count; ++i) {
                ERHE_SHADE_DIRECTIONAL_SHADOWMAPPED(i, i)
            }
            for (uint i = light_block.directional_shadow_count; i < light_block.directional_light_count; ++i) {
                ERHE_SHADE_DIRECTIONAL_NOT_SHADOWMAPPED(i)
            }

            // Spot and point lights: the fragment's cluster list, ascending
            // slots in four category runs (light_cluster.hpp).
            {
                uint cluster       = erhe_light_cluster_index(v_view_relative_position);
                uint header        = erhe_light_cluster_header(cluster);
                uint list_offset   = light_cluster.data[header];
                uint counts_spot   = light_cluster.data[header + 1u];
                uint counts_point  = light_cluster.data[header + 2u];
                uint list_index    = 0u;
                uint list_end      = counts_spot & 0xffffu;
                // Shadow record index = slot less the unshadowed slots before it
                // (erhe_light_shadow_record()), per category.
                uint spot_record_base  = light_block.directional_light_count - light_block.directional_shadow_count;
                uint point_record_base = spot_record_base + (light_block.spot_light_count - light_block.spot_shadow_count);
                for (; list_index < list_end; ++list_index) {
                    uint slot = erhe_light_cluster_slot(list_offset, list_index);
                    ERHE_SHADE_SPOT_SHADOWMAPPED(slot, slot - spot_record_base)
                }
                list_end += counts_spot >> 16u;
                for (; list_index < list_end; ++list_index) {
                    ERHE_SHADE_SPOT_NOT_SHADOWMAPPED(erhe_light_cluster_slot(list_offset, list_index))
                }
                list_end += counts_point & 0xffffu;
                for (; list_index < list_end; ++list_index) {
                    uint slot = erhe_light_cluster_slot(list_offset, list_index);
                    ERHE_SHADE_POINT_SHADOWMAPPED(slot, slot - point_record_base)
                }
                list_end += counts_point >> 16u;
                for (; list_index < list_end; ++list_index) {
                    ERHE_SHADE_POINT_NOT_SHADOWMAPPED(erhe_light_cluster_slot(list_offset, list_index))
                }
            }
        }
#  endif
        // Loop path: per category loops bounded by the light count axes,
        // over consecutive slots (doc/erhe/shader_variants.md "Light array
        // layout invariant"); a clustered variant's counts are 0, so it has
        // none of them.
        if (!ERHE_IS_LIGHT_SHADING_CLUSTERED) {
            uint light_offset = 0u;
#  if ERHE_HAS_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED); ++i) {
                ERHE_SHADE_DIRECTIONAL_SHADOWMAPPED(light_offset + i, i)
            }
            light_offset += uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED);
#  endif
#  if ERHE_HAS_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED); ++i) {
                ERHE_SHADE_DIRECTIONAL_NOT_SHADOWMAPPED(light_offset + i)
            }
            light_offset += uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED);
#  endif
#  if ERHE_HAS_LIGHT_COUNT_SPOT_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED); ++i) {
                ERHE_SHADE_SPOT_SHADOWMAPPED(light_offset + i, uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED) + i)
            }
            light_offset += uint(ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED);
#  endif
#  if ERHE_HAS_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED); ++i) {
                ERHE_SHADE_SPOT_NOT_SHADOWMAPPED(light_offset + i)
            }
            light_offset += uint(ERHE_VALUE_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED);
#  endif
#  if ERHE_HAS_LIGHT_COUNT_POINT_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_POINT_SHADOWMAPPED); ++i) {
                ERHE_SHADE_POINT_SHADOWMAPPED(light_offset + i, uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED) + i)
            }
            light_offset += uint(ERHE_VALUE_LIGHT_COUNT_POINT_SHADOWMAPPED);
#  endif
#  if ERHE_HAS_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED
            for (uint i = 0u; i < uint(ERHE_VALUE_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED); ++i) {
                ERHE_SHADE_POINT_NOT_SHADOWMAPPED(light_offset + i)
            }
#  endif
        }
#  undef ERHE_SHADE_DIRECTIONAL_SHADOWMAPPED
#  undef ERHE_SHADE_DIRECTIONAL_NOT_SHADOWMAPPED
#  undef ERHE_SHADE_SPOT_SHADOWMAPPED
#  undef ERHE_SHADE_SPOT_NOT_SHADOWMAPPED
#  undef ERHE_SHADE_POINT_SHADOWMAPPED
#  undef ERHE_SHADE_POINT_NOT_SHADOWMAPPED
#  undef ERHE_LIGHT_TRANSMISSION_ACC
#  undef ERHE_POINT_LIGHT_TRANSMISSION_ACC
#  undef ERHE_SHADOW_RECORD_COUNT
#  undef ERHE_LIGHT_REACHES
#  if ERHE_HAS_USE_OCCLUSION_TEXTURE
        color += direct_light * acc_float(direct_occlusion);
#  endif
#  undef ERHE_DIRECT_LIGHT

        } // !lightmap_valid - analytic lights gated off for lightmapped draws
#  undef BXDF_CALL
#  undef ERHE_BXDF_CALL_SLOPE
#  undef ERHE_BXDF_CALL_LEAF
#  undef ERHE_BXDF_CALL_ANISOTROPIC
#  undef ERHE_BXDF_CALL_ISOTROPIC
#  if defined(ERHE_SPECULAR_AA_KERNEL)
#    undef ERHE_SPECULAR_AA_KERNEL
#  endif
    }
#endif

    // The accumulated color in fp32 with the exposure applied: the fp16
    // accumulation path folded it into every term, the fp32 path multiplies
    // the sum here.
#if defined(ERHE_FP16_ACCUMULATE)
    vec3 exposed_color = vec3(color);
#else
    vec3 exposed_color = color * exposure;
#endif
#undef ERHE_ACCUMULATE_TERM

    // Upper bound for the lit colour this shader emits.
    //
    // On the desktop path post-processing (bloom + tonemap, see compose.frag)
    // maps HDR into displayable range afterwards, so the full representable
    // fp16 range is kept and only the unrepresentable part is cut off.
    //
    // Under multiview there is no post-processing pass - Headset_view renders
    // content and overlay straight into the fp16 OpenXR swapchain the Quest
    // compositor scans out, which is an SDR display. Nothing downstream maps
    // HDR down, so radiance above white buys nothing on that path, and leaving
    // it unbounded is what made the navigation gizmo render black where it
    // overlapped a bright specular highlight: the tool / rendertarget overlay
    // is alpha-blended over this colour, and the result degraded to black as
    // the destination grew, fading back to the correct colour as the highlight
    // fell off. Merely making the value fp16-representable (clamping to
    // m_half_max) did NOT fix it, so the exact threshold is a property of the
    // Adreno blend path rather than of Inf; limiting to white does fix it, and
    // costs nothing visible because the compositor clamps above 1.0 anyway.
    // Not reproducible on desktop even with post-processing disabled.
    // Multiview is XR-only in this codebase (see doc/multiview.md,
    // erhe_camera_view.glsl), so it is exactly the no-post-processing path.
#if defined(ERHE_MULTIVIEW)
    const float c_output_max = 1.0;
#else
    const float c_output_max = m_half_max;
#endif

#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND)
    if (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND) {
        // Premultiplied alpha: blend state combines with src_factor=ONE. The
        // coverage is sampled_alpha - material.opacity times the vertex color
        // alpha and the base color texture's alpha - which is where a blended
        // material that carries its opacity in the texture (glTF BLEND with an
        // alpha channel, UsdPreviewSurface with inputs:opacity connected to a
        // texture's outputs:a) has its per-fragment coverage.
        out_color.rgb = to_render_target_range(exposed_color * sampled_alpha, c_output_max);
        out_color.a   = sampled_alpha;
    } else
#endif
    {
        // opaque / alpha_test / screen_door / multiply / add / subtract:
        // emit straight lit color. The fixed-function Color_blend_state on
        // the multiply / add / subtract pipelines combines this with the
        // framebuffer using src.rgb only; the opaque / discard modes write
        // alpha = 1 with blending disabled.
        out_color.rgb = to_render_target_range(exposed_color, c_output_max);
        out_color.a   = 1.0;
    }

    // Per-viewport debug visualization overrides. Each branch fully
    // replaces the lit color; ERHE_SHADER_DEBUG is a count axis
    // mirroring erhe::scene_renderer::Shader_debug. The variant cache
    // compiles a distinct shader per non-zero value, so all the
    // branches here are dead code under their respective compile.
#if ERHE_SHADER_DEBUG != 0
    {
        // First light is used as the L direction for V/L/H dot-product
        // visualizations and for the shadow-map texel pattern. Skipped
        // when no light is configured.
        vec3 L_dbg = vec3(0.0, 1.0, 0.0);
#  if ERHE_HAS_LIGHT_SHADING_CLUSTERED
        if (ERHE_IS_LIGHT_SHADING_CLUSTERED && ((light_block.directional_light_count + light_block.spot_light_count + light_block.point_light_count) > 0u)) {
            Light light_0 = light_array.lights[0];
            vec3  point_to_light_0 = (light_block.directional_light_count > 0u)
                ? light_0.direction_and_outer_spot_cos.xyz
                : (light_0.position_and_inner_spot_cos.xyz - v_position.xyz);
            L_dbg = normalize(point_to_light_0);
        }
#  endif
#  if ERHE_HAS_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED || ERHE_HAS_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED || \
      ERHE_HAS_LIGHT_COUNT_SPOT_SHADOWMAPPED        || ERHE_HAS_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED        || \
      ERHE_HAS_LIGHT_COUNT_POINT_SHADOWMAPPED       || ERHE_HAS_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED
        const int dbg_directional_count = ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED;
        const int dbg_light_count       = dbg_directional_count +
            ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED  + ERHE_VALUE_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED +
            ERHE_VALUE_LIGHT_COUNT_POINT_SHADOWMAPPED + ERHE_VALUE_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED;
        if (!ERHE_IS_LIGHT_SHADING_CLUSTERED && (dbg_light_count > 0)) {
            Light light_0 = light_array.lights[0];
            vec3  point_to_light_0 = (dbg_directional_count > 0)
                ? light_0.direction_and_outer_spot_cos.xyz
                : (light_0.position_and_inner_spot_cos.xyz - v_position.xyz);
            L_dbg = normalize(point_to_light_0);
        }
#  endif

        mat3 TBN   = mat3(T, B, N);
        mat3 TBN_t_dbg = transpose(TBN);
        vec3 wo    = normalize(TBN_t_dbg * V);
        vec3 wi    = normalize(TBN_t_dbg * L_dbg);
        vec3 wg    = normalize(TBN_t_dbg * N);

        const vec3 palette[24] = vec3[24](
            vec3(0.0, 0.0, 0.0),  vec3(1.0, 0.0, 0.0),  vec3(0.0, 1.0, 0.0),  vec3(0.0, 0.0, 1.0),
            vec3(1.0, 1.0, 0.0),  vec3(0.0, 1.0, 1.0),  vec3(1.0, 0.0, 1.0),  vec3(1.0, 1.0, 1.0),
            vec3(0.5, 0.0, 0.0),  vec3(0.0, 0.5, 0.0),  vec3(0.0, 0.0, 0.5),  vec3(0.5, 0.5, 0.0),
            vec3(0.0, 0.5, 0.5),  vec3(0.5, 0.0, 0.5),  vec3(0.5, 0.5, 0.5),  vec3(1.0, 0.5, 0.0),
            vec3(1.0, 0.0, 0.5),  vec3(0.5, 1.0, 0.0),  vec3(0.0, 1.0, 0.5),  vec3(0.5, 0.0, 1.0),
            vec3(0.0, 0.5, 1.0),  vec3(1.0, 1.0, 0.5),  vec3(0.5, 1.0, 1.0),  vec3(1.0, 0.5, 1.0)
        );

#  if ERHE_SHADER_DEBUG == 1   // vertex_normal
#    ifdef ERHE_USE_VERTEX_VARYING_NORMAL
        out_color.rgb = srgb_to_linear(vec3(0.5) + 0.5 * normalize(v_N));
#    else
        out_color.rgb = vec3(0.5);
#    endif
#  elif ERHE_SHADER_DEBUG == 2 // fragment_normal
        out_color.rgb = srgb_to_linear(vec3(0.5) + 0.5 * N);
#  elif ERHE_SHADER_DEBUG == 3 // normal_texture
#    if defined(ERHE_VARIANT_SDF_RAYMARCH)
        // The stored texels, fetched with the ray differentials.
        out_color.rgb = srgb_to_linear(ERHE_SAMPLE_MATERIAL_TEXTURE(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE), vec4(material.normal_rotation_scale), vec2(material.normal_offset)).rgb);
#    else
#    if ERHE_HAS_USE_NORMAL_TEXTURE
        out_color.rgb = vec3(0.5);
        if (ERHE_IS_USE_NORMAL_TEXTURE) {
#      if ERHE_NORMALMAP_IS_TWO_CHANNEL(ERHE_NORMAL_TEXTURE_ENCODING)
        // Reconstruct the conventional RGB visualization from the X+Y map.
#        if ERHE_NORMALMAP_IS_XY_IN_RG(ERHE_NORMAL_TEXTURE_ENCODING)
        vec2 dbg_nxy = sample_texture(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE)).rg * 2.0 - vec2(1.0);
#        else
        vec2 dbg_nxy = sample_texture(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE)).ga * 2.0 - vec2(1.0);
#        endif
        out_color.rgb = srgb_to_linear(vec3(0.5) + 0.5 * vec3(dbg_nxy, sqrt(max(1.0 - dot(dbg_nxy, dbg_nxy), 0.0))));
#      else
        out_color.rgb = srgb_to_linear(sample_texture(material.normal_texture, ERHE_SELECT_TEXCOORD(ERHE_NORMAL_TEXGEN_MODE)).rgb);
#      endif
        }
#    else
        out_color.rgb = vec3(0.5);
#    endif
#    endif
#  elif ERHE_SHADER_DEBUG == 4 // tangent
        out_color.rgb = srgb_to_linear(vec3(0.5) + 0.5 * T);
#  elif ERHE_SHADER_DEBUG == 5 // vertex_tangent_w
        out_color.rgb = vec3(0.5 + 0.5 * v_tangent_scale);
#  elif ERHE_SHADER_DEBUG == 6 // bitangent
        out_color.rgb = srgb_to_linear(vec3(0.5) + 0.5 * B);
#  elif ERHE_SHADER_DEBUG == 7 // texcoord_0
        out_color.rgb = srgb_to_linear(vec3(fract(v_texcoord_0), 0.0));
#  elif ERHE_SHADER_DEBUG == 8 // texcoord_1
        out_color.rgb = srgb_to_linear(vec3(fract(v_texcoord_1), 0.0));
#  elif ERHE_SHADER_DEBUG == 32 // texcoord_2 (lightmap UVs)
        out_color.rgb = srgb_to_linear(vec3(fract(v_texcoord_2), 0.0));
#  elif ERHE_SHADER_DEBUG == 33 // ddgi_irradiance
        // The DDGI term on its own, so leaks / seams / probe artifacts are
        // visible without the direct light on top. Falls back to the flat
        // ambient (i.e. a constant) when no probe volume is active.
        out_color.rgb = light_block.ambient_light.rgb;
#    if ERHE_HAS_USE_DDGI
        if (ERHE_IS_USE_DDGI) {
            out_color.rgb = ddgi_sample_irradiance(v_position.xyz, N, V);
        }
#    endif
#  elif ERHE_SHADER_DEBUG == 9 // base_color_texture
#    if ERHE_HAS_USE_BASE_COLOR_TEXTURE
        out_color.rgb = ERHE_IS_USE_BASE_COLOR_TEXTURE ? srgb_to_linear(base_color) : vec3(0.0);
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 10 // vertex_color_rgb
        out_color.rgb = srgb_to_linear(v_color.rgb);
#  elif ERHE_SHADER_DEBUG == 11 // vertex_color_alpha
        out_color.rgb = vec3(v_color.a);
#  elif ERHE_SHADER_DEBUG == 12 // aniso_strength
        out_color.rgb = vec3(v_aniso_control.x);
#  elif ERHE_SHADER_DEBUG == 13 // aniso_texcoord
        out_color.rgb = vec3(v_aniso_control.y);
#  elif ERHE_SHADER_DEBUG == 14 // vdotn
        out_color.rgb = vec3(max(dot(V, N), 0.0));
#  elif ERHE_SHADER_DEBUG == 15 // ldotn
        out_color.rgb = vec3(max(dot(L_dbg, N), 0.0));
#  elif ERHE_SHADER_DEBUG == 16 // hdotv
        {
            vec3  H_dbg = normalize(L_dbg + V);
            out_color.rgb = vec3(max(dot(H_dbg, N), 0.0));
        }
#  elif ERHE_SHADER_DEBUG == 17 // joint_indices
        out_color.rgb = vec3(1.0);
#  elif ERHE_SHADER_DEBUG == 18 // joint_weights
        out_color.rgb = srgb_to_linear(v_bone_color.rgb);
#  elif ERHE_SHADER_DEBUG == 19 // omega_o
        out_color.rgb = vec3(0.5) + 0.5 * wo;
        out_color.r = 1.0;
#  elif ERHE_SHADER_DEBUG == 20 // omega_i
        out_color.rgb = vec3(0.5) + 0.5 * wi;
        out_color.g = 1.0;
#  elif ERHE_SHADER_DEBUG == 21 // omega_g
        out_color.rgb = vec3(0.5) + 0.5 * wg;
        out_color.b = 1.0;
#  elif ERHE_SHADER_DEBUG == 22 // vertex_valency
        out_color.rgb = palette[v_valency_edge_count.x % 24u];
#  elif ERHE_SHADER_DEBUG == 23 // polygon_edge_count
        out_color.rgb = palette[v_valency_edge_count.y % 24u];
#  elif ERHE_SHADER_DEBUG == 24 // metallic
        out_color.rgb = vec3(metallic);
#  elif ERHE_SHADER_DEBUG == 25 // roughness
        out_color.rgb = vec3(roughness_x);
#  elif ERHE_SHADER_DEBUG == 26 // occlusion
        out_color.rgb = vec3(occlusion);
#  elif ERHE_SHADER_DEBUG == 27 // emissive
        out_color.rgb = emissive;
#  elif ERHE_SHADER_DEBUG == 28 // shadowmap_texels
        // Shadow record 0 is 2D shadow map layer 0 when a 2D shadow map
        // exists (a shadow-mapped directional or spot light).
        if ((light_block.directional_shadow_count + light_block.spot_shadow_count) > 0u) {
            vec4  light_pos_homog = light_shadow_world_array.transforms[0].texture_from_world * v_position;
            vec3  light_pos       = light_pos_homog.xyz / light_pos_homog.w;
            vec2  shadowmap_res   = vec2(textureSize(s_shadow_compare, 0).xy);
            vec2  uv              = fract(shadowmap_res * light_pos.xy);
            vec2  pat0            = step(vec2(0.5), uv);
            vec2  pat1            = step(vec2(0.5), vec2(1.0) - uv);
            float v_pat           = pat0.x * pat0.y + pat1.x * pat1.y;
            bool  inside =
                (light_pos.x >= 0.0) && (light_pos.y >= 0.0) &&
                (light_pos.x <= 1.0) && (light_pos.y <= 1.0);
            if (inside) {
                out_color.r += v_pat;
            } else {
                out_color.b += v_pat;
            }
        }
#  elif ERHE_SHADER_DEBUG == 29 // misc
        {
            float N_dot_T = dot(N, T);
            float N_dot_B = dot(N, B);
            float T_dot_B = dot(T, B);
            out_color.rgb = vec3(N_dot_T, N_dot_B, T_dot_B);
        }
#  elif ERHE_SHADER_DEBUG == 30 // shadow_visibility
        {
            // Shadow / light visibility factor of the light at
            // light_block.shadow_debug_light_index (an index into
            // light_array.lights, which is bucketed directional-shadowed,
            // directional-unshadowed, spot-shadowed, spot-unshadowed,
            // point-shadowed, point-unshadowed): 0.0 = fully shadowed,
            // 1.0 = fully lit. A light that is not shadow-mapped (or an index
            // past the shaded lights) reads 1.0, as does every light when no
            // shadow map is bound (sample_light_visibility() returns 1.0 then).
            // The receiver is sampled regardless of N.L, unlike the lit loops.
            uint  dbg_light_index = light_block.shadow_debug_light_index;
            // With the shadow tint maps: times the transmittance of the tint
            // casters in front of the receiver, a color.
            vec3  dbg_visibility  = vec3(1.0);
#    if ERHE_HAS_LIGHT_SHADING_CLUSTERED
            if (ERHE_IS_LIGHT_SHADING_CLUSTERED) {
                // The light block's runtime counts give the same category ranges.
                const uint dbg_spot_shadowed_begin  = light_block.directional_light_count;
                const uint dbg_point_shadowed_begin = dbg_spot_shadowed_begin + light_block.spot_light_count;
                if (dbg_light_index < light_block.directional_shadow_count) {
                    dbg_visibility = ERHE_DEBUG_LIGHT_TRANSMISSION(dbg_light_index, erhe_light_shadow_record(dbg_light_index));
                }
                if ((dbg_light_index >= dbg_spot_shadowed_begin) && (dbg_light_index < (dbg_spot_shadowed_begin + light_block.spot_shadow_count))) {
                    dbg_visibility = ERHE_DEBUG_LIGHT_TRANSMISSION(dbg_light_index, erhe_light_shadow_record(dbg_light_index));
                }
                if ((dbg_light_index >= dbg_point_shadowed_begin) && (dbg_light_index < (dbg_point_shadowed_begin + light_block.point_shadow_count))) {
                    Light_shadowed dbg_light = light_shadowed_array.lights[erhe_light_shadow_record(dbg_light_index)];
                    dbg_visibility = ERHE_DEBUG_POINT_LIGHT_TRANSMISSION(erhe_light_shadow_record(dbg_light_index), dbg_light);
                }
            }
#    endif
            if (!ERHE_IS_LIGHT_SHADING_CLUSTERED) {
                const uint dbg_spot_shadowed_begin  = uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED + ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED);
                const uint dbg_point_shadowed_begin = dbg_spot_shadowed_begin + uint(ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED + ERHE_VALUE_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED);
#    if ERHE_HAS_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED
                if (dbg_light_index < uint(ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED)) {
                    dbg_visibility = ERHE_DEBUG_LIGHT_TRANSMISSION(dbg_light_index, erhe_light_shadow_record(dbg_light_index));
                }
#    endif
#    if ERHE_HAS_LIGHT_COUNT_SPOT_SHADOWMAPPED
                if ((dbg_light_index >= dbg_spot_shadowed_begin) && (dbg_light_index < (dbg_spot_shadowed_begin + uint(ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED)))) {
                    dbg_visibility = ERHE_DEBUG_LIGHT_TRANSMISSION(dbg_light_index, erhe_light_shadow_record(dbg_light_index));
                }
#    endif
#    if ERHE_HAS_LIGHT_COUNT_POINT_SHADOWMAPPED
                if ((dbg_light_index >= dbg_point_shadowed_begin) && (dbg_light_index < (dbg_point_shadowed_begin + uint(ERHE_VALUE_LIGHT_COUNT_POINT_SHADOWMAPPED)))) {
                    Light_shadowed dbg_light = light_shadowed_array.lights[erhe_light_shadow_record(dbg_light_index)];
                    dbg_visibility = ERHE_DEBUG_POINT_LIGHT_TRANSMISSION(erhe_light_shadow_record(dbg_light_index), dbg_light);
                }
#    endif
            }
            out_color.rgb = vec3(dbg_visibility);
        }
#  elif ERHE_SHADER_DEBUG == 31 // vdotn_dim
        // Dimmed (0.3x) version of vdotn, easier on the eyes when
        // editing vertices / edges / faces in mesh-component mode.
        out_color.rgb = vec3(0.3 * max(dot(V, N), 0.0));
#  elif ERHE_SHADER_DEBUG == 35 // vdotn_tinted
        // vdotn times the material's base color: N.V shading that keeps the
        // surface's color (the solid bone style, where a bone's own display
        // color tints its shading).
        out_color.rgb = base_color * max(dot(V, N), 0.0);
#  elif ERHE_SHADER_DEBUG == 39 // terrain_checker
        {
            // Texcoord 0 in the base color texture transform (a terrain sets the scale to its cells per region side).
            vec2 checker_p = mat2(vec4(material.base_color_rotation_scale).xy, vec4(material.base_color_rotation_scale).zw) * v_texcoord_0 + vec2(material.base_color_offset);
#    if defined(ERHE_VARIANT_SDF_RAYMARCH)
            mat2 checker_m = mat2(vec4(material.base_color_rotation_scale).xy, vec4(material.base_color_rotation_scale).zw);
            erhe_sdf_checker_width = abs(checker_m * erhe_sdf_texcoord_dx) + abs(checker_m * erhe_sdf_texcoord_dy);
#    endif
            out_color.rgb = terrain_checker_color(checker_p, N, V, vec3(base_color));
        }
#  elif ERHE_SHADER_DEBUG == 40 // terrain_height_map
        // The shared height map of a layered material as the height blend reads it; black without one.
#    if defined(ERHE_USE_LAYER_HEIGHT_BLEND)
        {
            vec2 height_p = ERHE_SELECT_TEXCOORD(ERHE_BASE_COLOR_TEXGEN_MODE);
            out_color.rgb = vec3(erhe_layer_height(v_material_index, height_p, dFdx(height_p), dFdy(height_p)));
        }
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 41 // terrain_layer_weights
        // The interpolated layer weights, before the height blend; black for a material without layers.
#    if defined(ERHE_USE_LAYER_MATERIALS)
        {
            float raw_weights[8];
            for (uint i = 0u; i < 8u; ++i) {
                raw_weights[i] = (i < 4u) ? v_layer_weights_low[i] : v_layer_weights_high[i - 4u];
            }
            out_color.rgb = erhe_layer_debug_color_mix(raw_weights);
        }
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 42 // terrain_layer_blend_weights
        // The weights the layer mix sums with: height blended, or the interpolated ones without a height blend.
#    if defined(ERHE_USE_LAYER_MATERIALS)
        {
            float mix_weights[8];
#      if defined(ERHE_USE_LAYER_HEIGHT_BLEND)
            vec2 blend_p = ERHE_SELECT_TEXCOORD(ERHE_BASE_COLOR_TEXGEN_MODE);
            erhe_layer_height_blend_weights(v_material_index, blend_p, dFdx(blend_p), dFdy(blend_p), mix_weights);
#      else
            for (uint i = 0u; i < 8u; ++i) {
                mix_weights[i] = (i < 4u) ? v_layer_weights_low[i] : v_layer_weights_high[i - 4u];
            }
#      endif
            out_color.rgb = erhe_layer_debug_color_mix(mix_weights);
        }
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 43 // terrain_walkability
        // The class of the terrain's samples (walkable, steep, blocked, painted); black without the attribute.
#    if defined(ERHE_ATTRIBUTE_a_custom_11)
        {
            const vec3 walkable_color = vec3(0.05, 0.60, 0.05);
            const vec3 steep_color    = vec3(0.90, 0.35, 0.00);
            const vec3 blocked_color  = vec3(0.80, 0.02, 0.02);
            const float dim           = 0.35; // automatic samples
            vec3 class_color = (v_terrain_walkability.x * walkable_color) + (v_terrain_walkability.y * steep_color) + (v_terrain_walkability.z * blocked_color);
            out_color.rgb = class_color * mix(dim, 1.0, v_terrain_walkability.w);
        }
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 44 // normal_curvature
        // White 0, red convex, blue concave: red minus blue is the clamped value. White without vertex normals.
#    if defined(ERHE_USE_NORMAL_CURVATURE)
        {
            float t = clamp(normal_curvature / light_block.shader_debug_range, -1.0, 1.0);
            out_color.rgb = vec3(1.0 + min(t, 0.0), 1.0 - abs(t), 1.0 - max(t, 0.0));
        }
#    else
        out_color.rgb = vec3(1.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 36 // world_position
        // Receiver world position, unscaled: this override comes after the
        // exposure / output-range clamp above, so a linear readback
        // (render_scene_image output "linear") returns v_position.xyz as
        // stored by the fp16 color target.
        out_color.rgb = v_position.xyz;
#  elif ERHE_SHADER_DEBUG == 37 // base_color
        // The resolved base color the BxDF receives: the material's input
        // source selection applied, the material factor times the vertex
        // color times the base color texture sample (mode 9 shows the
        // texture-fed value alone and black without a texture). Written in
        // linear space as-is, the unlit look of the surface.
        out_color.rgb = base_color;
#  elif ERHE_SHADER_DEBUG == 38 // detail_blend_weight
        // The detail weight as linear grayscale; black for a material with detail blend off.
#    if defined(ERHE_USE_DETAIL_BLEND)
        {
            // parameters: height influence, transition width, noise amount, noise scale; channels: weight, height.
            vec4  db_parameters = vec4(material.detail_blend_parameters);
            uvec2 db_channels   = material.detail_blend_channels;
#      if defined(ERHE_USE_VERTEX_VARYING_COLOR)
            float db_weight     = texture_channel_value(v_color, db_channels.x);
#      else
            float db_weight     = 0.0;
#      endif
#      if defined(ERHE_USE_DETAIL_BLEND_TEXTURE)
            vec4  db_texel      = ERHE_SAMPLE_MATERIAL_TEXTURE(material.detail_blend_texture, ERHE_SELECT_TEXCOORD(ERHE_DETAIL_BLEND_TEXGEN_MODE), vec4(material.detail_blend_rotation_scale), vec2(material.detail_blend_offset));
            float db_height     = texture_channel_value(db_texel, db_channels.y);
#      else
            float db_height     = 0.5;
#      endif
#      if defined(ERHE_USE_DETAIL_BLEND_NOISE)
#        if ERHE_DETAIL_BLEND_NOISE_SPACE == ERHE_DETAIL_BLEND_NOISE_SPACE_NODE
            vec3  db_point      = v_node_position;
#        else
            vec3  db_point      = v_position.xyz;
#        endif
            db_height = mix(db_height, erhe_surface_noise(db_point * db_parameters.w), db_parameters.z);
#      endif
            float db_pixel_width = fwidth(db_height - 1.0 + db_weight);
            out_color.rgb = vec3(erhe_detail_blend(db_weight, db_height, db_parameters.x, db_parameters.y, db_pixel_width));
        }
#    else
        out_color.rgb = vec3(0.0);
#    endif
#  elif ERHE_SHADER_DEBUG == 34 // joint_weight_ramp
        // Blender-style single-joint weight ramp: hue sweeps 240deg (blue)
        // -> 0deg (red) with weight, brightness 0.5 -> 1.0 through a gamma
        // 1.5 correction (Blender's default viewport weight ramp,
        // overlay_instance.cc; gamma 1.0 would reproduce the classic 2.79
        // piecewise ramp). v_weight < 0 encodes alerts from standard.vert:
        // -1 = zero weight with the zero-black option on (fade in with
        // alert^2, as Blender does), -2 = no target joint selected (dim
        // magenta "missing data"). |N.V| fake shading keeps the surface
        // shape readable under the flat ramp colors. Non-skinned variants
        // deliberately keep their lit color: empty #else.
#    ifdef ERHE_USE_SKINNING
        {
            float w_dbg   = clamp(v_weight, 0.0, 1.0);
            float hue_dbg = (2.0 / 3.0) * (1.0 - w_dbg);
            float val_dbg = pow(0.5 + 0.5 * w_dbg, 1.5);
            vec3  ramp_rgb = val_dbg * clamp(abs(mod(hue_dbg * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
            ramp_rgb = pow(ramp_rgb, vec3(1.0 / 1.5));
            if (v_weight < -1.5) {
                ramp_rgb = vec3(0.35, 0.05, 0.35);
            } else if (v_weight < 0.0) {
                float alert_dbg = clamp(-v_weight, 0.0, 1.0);
                ramp_rgb = mix(ramp_rgb, vec3(0.0), alert_dbg * alert_dbg);
            }
            float shade_dbg = abs(dot(V, N)) * 0.9 + 0.1;
            out_color.rgb = srgb_to_linear(ramp_rgb * shade_dbg);
        }
#    endif
#  endif
        out_color.a = 1.0;
    }
#endif

#if defined(ERHE_HAS_SOLID_WIREFRAME_VARYINGS)
    {
        // Solid wireframe overlaid on the (lit or debug) fill color. Because
        // this fragment IS the fill fragment, the wireframe shares the fill's
        // exact depth and cannot z-fight. The distance in pixels to each triangle
        // edge comes from the barycentric coords; the line is solid with a one
        // pixel ramp at its border, and fades below a width of one pixel. Fan
        // diagonals (cleared mask bits) draw none. The derivatives are taken
        // ahead of the axis branch (design D6.2).
        vec3  bary_dx    = dFdx(v_bary);
        vec3  bary_dy    = dFdy(v_bary);
        if (ERHE_IS_SOLID_WIREFRAME) {
            vec3  gradient   = sqrt((bary_dx * bary_dx) + (bary_dy * bary_dy));
            vec3  distances  = v_bary / max(gradient, vec3(1e-9));
            vec3  coverage   = clamp(vec3((0.5 * max(v_wire_width, 1.0)) + 0.5) - distances, vec3(0.0), vec3(1.0));
            if ((v_edge_mask & 0x1u) == 0u) { coverage.x = 0.0; }
            if ((v_edge_mask & 0x2u) == 0u) { coverage.y = 0.0; }
            if ((v_edge_mask & 0x4u) == 0u) { coverage.z = 0.0; }
            float wire       = max(max(coverage.x, coverage.y), coverage.z);
            float wire_alpha = wire * clamp(v_wire_width, 0.0, 1.0) * v_wire_color.a;
            out_color.rgb    = mix(out_color.rgb, srgb_to_linear(v_wire_color.rgb), wire_alpha);
        }
    }
#endif

#endif // !ERHE_VARIANT_ID_RENDER && !ERHE_VARIANT_PVS && !ERHE_VARIANT_DEPTH_ONLY
#endif
}

#if defined(ERHE_SAMPLE_LIGHT_VISIBILITY)
#  undef ERHE_SAMPLE_LIGHT_VISIBILITY
#  undef ERHE_SAMPLE_POINT_LIGHT_VISIBILITY
#endif
