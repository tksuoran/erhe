#ifndef ERHE_STANDARD_VARIANT_GLSL
#define ERHE_STANDARD_VARIANT_GLSL

// Documentation header for the editor's standard lit shader variants.
//
// Shader_variant_cache emits the per-axis flags / counts that match the
// (material, mesh, scene) Shader_key. The shader source can rely on:
//   - ERHE_USE_VERTEX_VARYING_X => ERHE_ATTRIBUTE_a_X (the underlying
//     attribute is always declared when the varying is enabled),
//   - ERHE_USE_SKINNING => the joint attributes are present,
//   - ERHE_WORLD_SPACE_VERTICES => not ERHE_USE_SKINNING (the primitive's
//     world_from_node is the identity),
//   - ERHE_VALUE_LIGHT_COUNT_*_* being a compile-time integer literal in a
//     specialized variant so the light loops unroll or vanish,
//   - ERHE_VALUE_BXDF_MODEL being a compile-time integer literal in a
//     specialized variant, mapped from erhe::primitive::Bxdf_model.
//
// No non-variant fallback path exists; if you hit an "undefined macro"
// error in standard.frag / standard.vert, it means a code path is
// compiling them without going through Shader_variant_cache -- fix the
// call site, do not reintroduce fallback macros.

// The words a generic shader reads its run-time environment axes from
// (doc/erhe/shader_variants.md "Environment words"); a light count reads the
// light block's own counts (design D5.4).
#if defined(ERHE_GENERIC)
#  define ERHE_ENVIRONMENT_AXES_0 light_block.variant_axes_0
#  define ERHE_ENVIRONMENT_AXES_1 light_block.variant_axes_1
#  define ERHE_RUNTIME_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED     int(light_block.directional_shadow_count)
#  define ERHE_RUNTIME_LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED int(light_block.directional_light_count - light_block.directional_shadow_count)
#  define ERHE_RUNTIME_LIGHT_COUNT_SPOT_SHADOWMAPPED            int(light_block.spot_shadow_count)
#  define ERHE_RUNTIME_LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED        int(light_block.spot_light_count - light_block.spot_shadow_count)
#  define ERHE_RUNTIME_LIGHT_COUNT_POINT_SHADOWMAPPED           int(light_block.point_shadow_count)
#  define ERHE_RUNTIME_LIGHT_COUNT_POINT_NOT_SHADOWMAPPED       int(light_block.point_light_count - light_block.point_shadow_count)
// The draw's own run-time axes (doc/erhe/shader_variants.md "Primitive words"), its pass's force masks applied: the
// fragment stage reads the flat varying standard.vert passes.
#  if defined(ERHE_FRAGMENT_SHADER)
#    define ERHE_PRIMITIVE_AXES_0 v_primitive_axes.x
#    define ERHE_PRIMITIVE_AXES_1 v_primitive_axes.y
#  else
#    define ERHE_PRIMITIVE_AXES_0 primitive.primitives[ERHE_PRIMITIVE_INDEX].variant_axes_0
#    define ERHE_PRIMITIVE_AXES_1 primitive.primitives[ERHE_PRIMITIVE_INDEX].variant_axes_1
#  endif
#endif

// Material_blending_mode enum values. Keep in sync with
// erhe::primitive::Material_blending_mode. The fragment shader branches
// on ERHE_MATERIAL_BLENDING_MODE to pick the per-fragment output policy:
//   OPAQUE      -> straight color, alpha = 1.
//   ALPHA_BLEND -> premultiplied color + opacity in alpha (blend state
//                  must enable premultiplied alpha).
//   MULTIPLY    -> lit color (clamped); blend state does dst * src.
//   ADD         -> lit color; blend state adds onto framebuffer.
//   SUBTRACT    -> lit color; blend state does reverse subtract.
//   SCREEN_DOOR -> Bayer 4x4 dithered discard against sampled alpha;
//                  blend stays disabled.
//   ALPHA_TEST  -> hard discard when sampled alpha < material.alpha_cutoff;
//                  blend stays disabled.
#define ERHE_MATERIAL_BLENDING_MODE_OPAQUE       0
#define ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND  1
#define ERHE_MATERIAL_BLENDING_MODE_MULTIPLY     2
#define ERHE_MATERIAL_BLENDING_MODE_ADD          3
#define ERHE_MATERIAL_BLENDING_MODE_SUBTRACT     4
#define ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR  5
#define ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST   6

// ERHE_MATERIAL_ALPHA_TESTED: the key's blending mode discards in the color
// pass (alpha_test, screen_door). A generic shader with a run-time blending
// mode has it from ERHE_MATERIAL_ALPHA_TESTED_CLASS, which its key carries
// where the pass gates below read it (doc/erhe/shader_variants.md "Generic
// key").
#if defined(ERHE_MATERIAL_BLENDING_MODE)
#  if (ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST) || \
      (ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR)
#    define ERHE_MATERIAL_ALPHA_TESTED 1
#  endif
#elif defined(ERHE_MATERIAL_ALPHA_TESTED_CLASS)
#  if ERHE_MATERIAL_ALPHA_TESTED_CLASS
#    define ERHE_MATERIAL_ALPHA_TESTED 1
#  endif
#endif

// ERHE_VARIANT_ID_RENDER_ALPHA_TEST is a derived gate: the ID-render variant
// of a material whose fragments the color pass discards (alpha_test,
// screen_door). The id pass then discards exactly where the color pass does:
// this variant is not a position pass, so it carries the lit varyings and the
// material inputs up to the discard in standard.frag, and writes the packed id
// there instead of the lit color. Every other ID-render variant draws the
// primitive's whole surface (opaque and translucent materials alike).
#if defined(ERHE_VARIANT_ID_RENDER) && defined(ERHE_MATERIAL_ALPHA_TESTED)
#  define ERHE_VARIANT_ID_RENDER_ALPHA_TEST 1
#endif

// ERHE_VARIANT_PVS is a derived gate: either raster pass of the potentially
// visible set bake's layered buffer (doc/plans/pvs.md "Bake" 4),
// ERHE_VARIANT_PVS_DEPTH (the closest linear depth per pixel and depth layer)
// or ERHE_VARIANT_PVS_ID (the entries at that depth). Neither has a color or
// depth attachment: the fragment writes the pvs_layered storage block with
// atomics (erhe_pvs_write() in standard.frag). ERHE_VARIANT_PVS_ALPHA_TEST is
// the PVS variant of a material whose fragments the color pass discards
// (alpha_test, screen_door), built like ERHE_VARIANT_ID_RENDER_ALPHA_TEST:
// not a position pass, it runs the material inputs up to the color pass's
// discard and writes the layered buffer where a fragment survives. Every
// other PVS variant is a position pass over the primitive's whole surface.
#if defined(ERHE_VARIANT_PVS_DEPTH) || defined(ERHE_VARIANT_PVS_ID)
#  define ERHE_VARIANT_PVS 1
#  if defined(ERHE_MATERIAL_ALPHA_TESTED)
#    define ERHE_VARIANT_PVS_ALPHA_TEST 1
#  endif
#endif

// ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST is a derived gate: the depth-only
// color variant (no SHADER_DISTANCE: a shadow caster is never one) of a
// material whose fragments the color pass discards (alpha_test,
// screen_door) - the selection stencil masks over alpha-tested meshes
// (Color_sub_variant::depth_only in erhe::scene_renderer). Built like
// ERHE_VARIANT_ID_RENDER_ALPHA_TEST: not a position pass, it runs the
// material inputs up to the color pass's discard and then writes nothing,
// so depth and stencil follow the cutout instead of the whole surface.
// Every other depth-only variant is a position pass. The plain depth-only
// shadow sub-variant would also take this gate for an alpha_test /
// screen_door material; it does not today because the shadow passes draw
// opaque primitives only (shadow_renderer.cpp opaque_primitives_only) and
// the draw-list shadow key carries no material blending bits. Revisit this
// gate when alpha-tested casters cast shadows.
#if defined(ERHE_VARIANT_DEPTH_ONLY) && !defined(ERHE_VARIANT_SHADOW_DISTANCE) && defined(ERHE_MATERIAL_ALPHA_TESTED)
#  define ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST 1
#endif

// ERHE_VARIANT_SHADOW_TINT is the caster of the shadow tint maps
// (doc/erhe/shadows.md "Transparent shadows"): not a position pass, it runs
// the material inputs up to the color pass's discard and writes the
// fragment's transmittance and depth-like value. With
// ERHE_VARIANT_SHADOW_DISTANCE / ERHE_VARIANT_SHADOW_CUBE it writes that
// technique's distance as the depth-like value.

// ERHE_VARIANT_FLAT_DRAW_COLOR is a derived gate: the FLAT_DRAW_COLOR
// environment axis on a color variant (none of the pass variants below).
// The fragment shader writes a palette color picked by the draw's record
// index and consumes nothing else, so it is a position pass.
#if defined(ERHE_FLAT_DRAW_COLOR) && !defined(ERHE_VARIANT_DEPTH_ONLY) && !defined(ERHE_VARIANT_ID_RENDER) && !defined(ERHE_VARIANT_PVS) && !defined(ERHE_VARIANT_SHADOW_DISTANCE) && !defined(ERHE_VARIANT_SHADOW_CUBE) && !defined(ERHE_VARIANT_POINTS)
#  define ERHE_VARIANT_FLAT_DRAW_COLOR 1
#endif

// ERHE_VARIANT_POSITION_PASS is a derived gate. ERHE_VARIANT_DEPTH_ONLY (but
// for ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST above),
// ERHE_VARIANT_ID_RENDER (but for ERHE_VARIANT_ID_RENDER_ALPHA_TEST above),
// ERHE_VARIANT_PVS (but for ERHE_VARIANT_PVS_ALPHA_TEST above),
// ERHE_VARIANT_FLAT_DRAW_COLOR and ERHE_VARIANT_POINTS all skip the lit /
// debug varyings -- the vertex shader only needs gl_Position plus, per
// variant, a couple of tiny outputs (ID render: two flat ints; flat draw
// color: one flat uint; points: gl_PointSize + a flat color); the fragment
// shader either has no body (depth-only) or emits a packed ID color / flat
// color directly. Use this gate at every "skip lit machinery" #if so the
// variants stay in lock-step.
#if (defined(ERHE_VARIANT_DEPTH_ONLY) && !defined(ERHE_VARIANT_DEPTH_ONLY_ALPHA_TEST)) || defined(ERHE_VARIANT_FLAT_DRAW_COLOR) || (defined(ERHE_VARIANT_ID_RENDER) && !defined(ERHE_VARIANT_ID_RENDER_ALPHA_TEST)) || (defined(ERHE_VARIANT_PVS) && !defined(ERHE_VARIANT_PVS_ALPHA_TEST)) || ((defined(ERHE_VARIANT_SHADOW_DISTANCE) || defined(ERHE_VARIANT_SHADOW_CUBE)) && !defined(ERHE_VARIANT_SHADOW_TINT)) || defined(ERHE_VARIANT_POINTS)
#  define ERHE_VARIANT_POSITION_PASS 1
#endif

// ERHE_VARIANT_LIT_COLOR is a derived gate: the variant writes the lit color.
// The alpha-tested id, PVS and depth-only forms and the shadow tint caster
// stop after the discard; code that only the lit color reads (and the light
// block, which only the color passes bind) is gated on this.
#if !defined(ERHE_VARIANT_POSITION_PASS) && !defined(ERHE_VARIANT_ID_RENDER) && !defined(ERHE_VARIANT_PVS) && !defined(ERHE_VARIANT_DEPTH_ONLY) && !defined(ERHE_VARIANT_SHADOW_TINT)
#  define ERHE_VARIANT_LIT_COLOR 1
#endif

// ERHE_VARIANT_SHADOW_CUBE and ERHE_VARIANT_SHADOW_DISTANCE are position
// passes (no lit / debug varyings), but unlike the other position-pass
// variants their fragment shaders need the world position to compute the
// caster plane's distance from the light, so v_position is kept (see
// standard.vert / standard.frag). Use this gate to re-enable the v_position
// varying without pulling in the rest of the lit machinery.
#if !defined(ERHE_VARIANT_POSITION_PASS) || defined(ERHE_VARIANT_SHADOW_CUBE) || defined(ERHE_VARIANT_SHADOW_DISTANCE)
#  define ERHE_USE_VARYING_POSITION 1
#endif

// The fp16 paths (ERHE_FP16_PATHS axis) and their type macros; after the
// position-pass gate above, which they read.
#include "erhe_fp16_paths.glsl"

// ERHE_HAS_SHADOW_NORMAL_OFFSET / ERHE_IS_SHADOW_NORMAL_OFFSET are the two
// forms of a derived gate: the ERHE_SHADOW_BIAS axis at its normal_offset
// value 2 (ERHE_SHADOW_BIAS_NORMAL_OFFSET of erhe_light.glsl), whose lookup is
// sample_light_visibility_normal_offset() on the geometric normal.
// ERHE_USE_VARYING_POSITION_ROUNDING: a draw may take a derived-bound lookup,
// which reads the position rounding varying and the receiver plane; absent
// only where the bias is the literal normal_offset.
#if ERHE_HAS_SHADOW_BIAS(2)
#  define ERHE_HAS_SHADOW_NORMAL_OFFSET 1
#endif
#define ERHE_IS_SHADOW_NORMAL_OFFSET (ERHE_VALUE_SHADOW_BIAS == 2)
#if !defined(ERHE_SHADOW_BIAS) || (ERHE_SHADOW_BIAS != 2)
#  define ERHE_USE_VARYING_POSITION_ROUNDING 1
#endif

// ERHE_HAS_USE_LIGHTMAP_SAMPLING / ERHE_IS_USE_LIGHTMAP_SAMPLING are the two
// forms of a derived gate: the scene-level USE_LIGHTMAP axis (a lightmap
// atlas is bound) on a lit variant whose vertex format carries the lightmap
// UVs (channel 2). The lightmap varyings and the atlas sampling are compiled
// in where the first holds; per-primitive lightmap_scale_offset still decides
// which draws sample.
// ERHE_USE_VARYING_TEXCOORD2 is set when v_texcoord_2 exists: for the
// lightmap, or for the material / debug uses keyed by
// ERHE_USE_VERTEX_VARYING_TEXCOORD2.
#if ERHE_HAS_USE_LIGHTMAP && defined(ERHE_ATTRIBUTE_a_texcoord_2) && !defined(ERHE_VARIANT_POSITION_PASS)
#  define ERHE_HAS_USE_LIGHTMAP_SAMPLING 1
#endif
#define ERHE_IS_USE_LIGHTMAP_SAMPLING ERHE_IS_USE_LIGHTMAP
#if (defined(ERHE_USE_VERTEX_VARYING_TEXCOORD2) || defined(ERHE_HAS_USE_LIGHTMAP_SAMPLING)) && !defined(ERHE_VARIANT_POSITION_PASS)
#  define ERHE_USE_VARYING_TEXCOORD2 1
#endif

// ERHE_HAS_SOLID_WIREFRAME_VARYINGS: the solid wireframe varyings exist (the
// SOLID_WIREFRAME axis may be on and the vertex format carries a_custom_4).
#if ERHE_HAS_SOLID_WIREFRAME && defined(ERHE_ATTRIBUTE_a_custom_4) && !defined(ERHE_VARIANT_POSITION_PASS)
#  define ERHE_HAS_SOLID_WIREFRAME_VARYINGS 1
#endif

// Texgen_mode enum values. Keep in sync with erhe::primitive::Texgen_mode
// (ERHE_TEXGEN_MODE_* in enums.hpp). Each ERHE_*_TEXGEN_MODE variant axis
// carries one of these; ERHE_SELECT_TEXCOORD in standard.frag maps the
// value to a texcoord source (uv sets, world / node position planes, or a
// tangent-frame projection).
#define ERHE_TEXGEN_MODE_UV0      0
#define ERHE_TEXGEN_MODE_UV1      1
#define ERHE_TEXGEN_MODE_UV2      2
#define ERHE_TEXGEN_MODE_WORLD_XY 3
#define ERHE_TEXGEN_MODE_WORLD_XZ 4
#define ERHE_TEXGEN_MODE_WORLD_YZ 5
#define ERHE_TEXGEN_MODE_NODE_XY  6
#define ERHE_TEXGEN_MODE_NODE_XZ  7
#define ERHE_TEXGEN_MODE_NODE_YZ  8
#define ERHE_TEXGEN_MODE_TANGENT  9
#define ERHE_TEXGEN_MODE_TERRAIN_UV 10

// ERHE_USE_TANGENT_TEXGEN is a derived gate: set when any of the per-slot
// texgen axes selects ERHE_TEXGEN_MODE_TANGENT. That mode must not follow the
// node's rotation or translation, nor the authored tangent direction, so
// standard.vert emits a dedicated set of varyings for it: v_T_scale_only /
// v_B_scale_only, a frame built from the normal transformed by the scale-only
// part of world_from_node, plus v_position_scale_only, the node-space position
// with that same scale applied. ERHE_SELECT_TEXCOORD projects the latter onto
// the former, in place of the world v_position and the shading frame's
// v_T / v_B. Every compile-time ERHE_*_TEXGEN_MODE axis is defined by
// Shader_key::get_defines(), so the test folds at compile time.
// The circular brushed metal term reads its axes' ERHE_HAS_ forms: where they
// are run-time the varyings exist wherever the block that reads them compiles
// (the tangent frame varyings, standard.frag).
#if ERHE_HAS_USE_CIRCULAR_BRUSHED_METAL && ERHE_HAS_CIRCULAR_BRUSHED_METAL_TEXGEN_MODE(ERHE_TEXGEN_MODE_TANGENT) && \
    defined(ERHE_USE_VERTEX_VARYING_TANGENT) && defined(ERHE_USE_VERTEX_VARYING_BITANGENT) && defined(ERHE_USE_VERTEX_VARYING_NORMAL)
#  define ERHE_CIRCULAR_BRUSHED_METAL_TANGENT_TEXGEN 1
#endif
#if (ERHE_BASE_COLOR_TEXGEN_MODE             == ERHE_TEXGEN_MODE_TANGENT) || \
    (ERHE_METALLIC_ROUGHNESS_TEXGEN_MODE     == ERHE_TEXGEN_MODE_TANGENT) || \
    (ERHE_NORMAL_TEXGEN_MODE                 == ERHE_TEXGEN_MODE_TANGENT) || \
    (ERHE_OCCLUSION_TEXGEN_MODE              == ERHE_TEXGEN_MODE_TANGENT) || \
    (ERHE_EMISSIVE_TEXGEN_MODE               == ERHE_TEXGEN_MODE_TANGENT) || \
    (ERHE_DETAIL_BLEND_TEXGEN_MODE           == ERHE_TEXGEN_MODE_TANGENT) || \
    defined(ERHE_CIRCULAR_BRUSHED_METAL_TANGENT_TEXGEN)
#  define ERHE_USE_TANGENT_TEXGEN 1
#endif

// ERHE_USE_TERRAIN_UV_TEXGEN: some texgen axis selects ERHE_TEXGEN_MODE_TERRAIN_UV, which scales v_texcoord_0 by the
// material record's terrain_uv_scale (standard.frag reads it once, doc/erhe/shader_variants.md "Texgen modes").
#if (ERHE_BASE_COLOR_TEXGEN_MODE             == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_METALLIC_ROUGHNESS_TEXGEN_MODE     == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_NORMAL_TEXGEN_MODE                 == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_OCCLUSION_TEXGEN_MODE              == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_EMISSIVE_TEXGEN_MODE               == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_DETAIL_BLEND_TEXGEN_MODE           == ERHE_TEXGEN_MODE_TERRAIN_UV) || \
    (ERHE_HAS_USE_CIRCULAR_BRUSHED_METAL && ERHE_HAS_CIRCULAR_BRUSHED_METAL_TEXGEN_MODE(ERHE_TEXGEN_MODE_TERRAIN_UV))
#  define ERHE_USE_TERRAIN_UV_TEXGEN 1
#endif

// Normalmap_encoding enum values. Keep in sync with
// erhe::primitive::Normalmap_encoding (ERHE_NORMALMAP_ENCODING_* in
// enums.hpp). RGB encodings store unit normals as RGB = XYZ; X+Y (two
// channel) encodings store X+Y only and the shader reconstructs Z, with
// the channel layout part of the value: GA = X in RGB / Y in A (KTX2
// normal-mode; RGBA8, ASTC L+A blocks), RG = X in R / Y in G (BC5).
// Left-handed (Direct3D-authored) encodings flip Y.
#define ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_THREE_CHANNEL  0
#define ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_GA 1
#define ERHE_NORMALMAP_ENCODING_LEFT_HANDED_THREE_CHANNEL   2
#define ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_GA  3
#define ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_RG 4
#define ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG  5

// Convenience predicates for the encoding axis.
#define ERHE_NORMALMAP_IS_TWO_CHANNEL(e) ( \
    ((e) == ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_GA) || \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_GA)  || \
    ((e) == ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_RG) || \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG))
#define ERHE_NORMALMAP_IS_XY_IN_RG(e) ( \
    ((e) == ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_RG) || \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG))
#define ERHE_NORMALMAP_IS_LEFT_HANDED(e) ( \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_THREE_CHANNEL) || \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_GA) || \
    ((e) == ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG))

// Bxdf_model enum values. Keep in sync with erhe::primitive::Bxdf_model.
#define ERHE_BXDF_MODEL_UNLIT                    0
#define ERHE_BXDF_MODEL_ISOTROPIC_BRDF           1
#define ERHE_BXDF_MODEL_ANISOTROPIC_BRDF         2
#define ERHE_BXDF_MODEL_ANISOTROPIC_SLOPE        3
#define ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY 4
#define ERHE_BXDF_MODEL_LEAF                     5

// ERHE_HAS_LIT_BXDF / ERHE_IS_LIT_BXDF are the two forms of a derived gate:
// the draw's BxDF model is not unlit.
#if !defined(ERHE_BXDF_MODEL) || (ERHE_BXDF_MODEL != ERHE_BXDF_MODEL_UNLIT)
#  define ERHE_HAS_LIT_BXDF 1
#endif
#define ERHE_IS_LIT_BXDF (ERHE_VALUE_BXDF_MODEL != ERHE_BXDF_MODEL_UNLIT)

// Material_blending_mode enum values. Keep in sync with
// erhe::primitive::Material_blending_mode. The fragment shader branches
// on ERHE_MATERIAL_BLENDING_MODE to pick the per-fragment output policy:
//   OPAQUE      -> straight color, alpha = 1.
//   ALPHA_BLEND -> premultiplied color + opacity in alpha (blend state
//                  must enable premultiplied alpha).
//   MULTIPLY    -> lit color (clamped); blend state does dst * src.
//   ADD         -> lit color; blend state adds onto framebuffer.
//   SUBTRACT    -> lit color; blend state does reverse subtract.
//   SCREEN_DOOR -> Bayer 4x4 dithered discard against sampled alpha;
//                  blend stays disabled.
//   ALPHA_TEST  -> hard discard when sampled alpha < material.alpha_cutoff;
//                  blend stays disabled.
#define ERHE_MATERIAL_BLENDING_MODE_OPAQUE       0
#define ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND  1
#define ERHE_MATERIAL_BLENDING_MODE_MULTIPLY     2
#define ERHE_MATERIAL_BLENDING_MODE_ADD          3
#define ERHE_MATERIAL_BLENDING_MODE_SUBTRACT     4
#define ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR  5
#define ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST   6

// Overdraw_count enum values. Keep in sync with
// erhe::scene_renderer::Overdraw_count. The ERHE_OVERDRAW axis selects the
// counting of erhe_overdraw.glsl (0: none).
#define ERHE_OVERDRAW_SHADED     1
#define ERHE_OVERDRAW_RASTERIZED 2
#define ERHE_OVERDRAW_COST       3

// ERHE_FRAGMENT_MAY_DISCARD is a derived gate: standard.frag of this key can
// discard (the alpha-test / screen-door discard of the lit path). The
// overdraw variants key their early fragment tests on it
// (erhe_overdraw.glsl).
// A generic shader's key carries the alpha-tested class on the overdraw keys.
#if !defined(ERHE_VARIANT_POSITION_PASS)
#  if defined(ERHE_MATERIAL_BLENDING_MODE)
#    if (ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST) || \
        ((ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR) && !defined(ERHE_VARIANT_SHADOW_TINT))
#      define ERHE_FRAGMENT_MAY_DISCARD 1
#    endif
#  elif defined(ERHE_MATERIAL_ALPHA_TESTED)
#    define ERHE_FRAGMENT_MAY_DISCARD 1
#  endif
#endif

#endif // ERHE_STANDARD_VARIANT_GLSL
