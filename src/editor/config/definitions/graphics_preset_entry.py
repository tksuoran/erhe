from erhe_codegen import *

struct("Graphics_preset_entry",
    version=11,
    short_desc="Graphics quality preset",
    long_desc="",
    developer=False,
    fields=[
        field("name",                       String,                      added_in=1, default='""'),
        field("msaa_sample_count",          Int,                         added_in=1, default="4"),
        field("bindless_textures",          Bool,                        added_in=1, default="false"),
        field("shadow_enable",              Bool,                        added_in=1, default="true"),
        field("shadow_resolution",          Int,                         added_in=1, default="1024"),
        field("shadow_depth_bits",          Int,                         added_in=1, default="16"),
        field("shadow_filter",              EnumRef("Shadow_filter_mode"), added_in=1, default="Shadow_filter_mode::pcf_2x2",     short_desc="Shadow Filtering"),
        field("shadow_bias",                EnumRef("Shadow_bias_mode"),   added_in=1, default="Shadow_bias_mode::receiver_plane", short_desc="Shadow Bias"),
        field("shadow_depth_bias_constant", Float,                       added_in=1, default="0.0f", short_desc="Shadow Depth Bias (constant)"),
        field("shadow_depth_bias_slope",    Float,                       added_in=1, default="0.0f", short_desc="Shadow Depth Bias (slope)"),
        # Scales of the receiver's minimum shadow bias (v3; doc/erhe/shadows.md
        # "Minimum bias"), dimensionless, 1 = the derived bound, applied to the
        # hard, 2x2 and wide filters alike. texel scales the receiver normal
        # error x filter tap reach term, origin the fp32 projection, position
        # and rasterizer interpolation terms.
        field("shadow_bias_texel_scale",    Float,                       added_in=3, default="1.0f", short_desc="Shadow Bias Texel Scale"),
        field("shadow_bias_origin_scale",   Float,                       added_in=3, default="1.0f", short_desc="Shadow Bias Origin Scale"),
        # The normal_offset bias mode's offsets (v10; doc/erhe/shadows.md
        # "Normal offset bias"), in shadow texels at the receiver: along the
        # geometric normal (times the sine of the light angle) and toward the
        # light. Older presets read the defaults.
        field("shadow_normal_offset_texels", Float,                      added_in=10, default="1.0f", short_desc="Shadow Normal Offset (texels)"),
        field("shadow_constant_bias_texels", Float,                      added_in=10, default="1.0f", short_desc="Shadow Constant Bias (texels)"),
        field("shadow_cull_mode",           EnumRef("Shadow_cull_mode"), added_in=1, default="Shadow_cull_mode::cull_back",       short_desc="Shadow Cull Mode"),
        field("shadow_technique",           EnumRef("Shadow_technique_mode"), added_in=1, default="Shadow_technique_mode::depth", short_desc="Shadow Technique"),
        # Transparent shadows (v11; doc/erhe/shadows.md "Transparent shadows"):
        # tint color and tint depth maps beside every shadow map, through which
        # leaf materials, cutouts and light-filtering translucent materials
        # color the light behind them. Roughly doubles shadow map memory.
        # Older presets read the default.
        field("shadow_tint",                Bool,                        added_in=11, default="false", short_desc="Transparent Shadows"),
        # Point lights cast omnidirectional shadows into an R32F cube-map array
        # (one cube / 6 faces per shadow-casting point light). These bound that
        # array independently of the 2D directional/spot shadow map because R32F
        # cube arrays are memory-heavy (a 512^2 cube is ~6 MB).
        field("point_shadow_resolution",    Int,                         added_in=1, default="512", short_desc="Point Shadow Resolution"),
        # Per light type light count limits (v2): how many lights of each type
        # are shadow-mapped, and how many more are shaded without a shadow map.
        # Directional + spot shadow lights share the 2D shadow map array (its
        # layer count is their sum); point shadow lights each get a cube in the
        # R32F cube-map array. Lights beyond a limit are not shaded at all;
        # shadow casters beyond the shadow limit are shaded unshadowed while the
        # unshadowed limit has room. With shadow_enable off every light is
        # shaded unshadowed (the shadow limits count as 0).
        field("directional_shadow_light_count",     Int, added_in=2, default="2", short_desc="Directional Shadow Lights"),
        field("directional_unshadowed_light_count", Int, added_in=2, default="4", short_desc="Directional Lights (no shadow)"),
        field("spot_shadow_light_count",            Int, added_in=2, default="2", short_desc="Spot Shadow Lights"),
        field("spot_unshadowed_light_count",        Int, added_in=2, default="4", short_desc="Spot Lights (no shadow)"),
        field("point_shadow_light_count",           Int, added_in=1, default="2", short_desc="Point Shadow Lights"),
        field("point_unshadowed_light_count",       Int, added_in=2, default="4", short_desc="Point Lights (no shadow)"),
        # Light shading (v4; doc/plans/clustered_lights.md C1): with
        # clustered (also automatic above 16 active lights), every active
        # light is shaded and the unshadowed counts above are not used; the
        # shadow counts apply in all modes.
        field("light_shading", EnumRef("Light_shading_mode"), added_in=4, default="Light_shading_mode::automatic", short_desc="Light Shading"),
        # Specular anti-aliasing of the anisotropic BRDF (v5;
        # doc/erhe/scene_renderer.md "Specular anti-aliasing"). Older presets
        # read the default.
        field("specular_anti_aliasing", EnumRef("Specular_anti_aliasing_mode"), added_in=5, default="Specular_anti_aliasing_mode::normal_kernel", short_desc="Specular Anti-aliasing"),
        # Flat draw color (v6): every color draw writes an unlit palette color
        # picked by its draw (primitive record index), with no texture, light
        # or shadow map reads: a fragment cost measurement mode. Lights and
        # shadow maps are still prepared unless their counts are 0.
        field("flat_draw_color", Bool, added_in=6, default="false", short_desc="Flat Draw Color"),
        # fp16 paths of the standard shader (v6; doc/plans/shader_fp16.md): a
        # bit mask of erhe::scene_renderer::Fp16_path, the ERHE_FP16_PATHS
        # variant axis of the lit color variants. 0 = the fp32 chain
        # everywhere. Older presets read the default.
        field("shader_fp16_paths", Int, added_in=6, default="0", short_desc="Shader fp16 Paths"),
        # Automatic level of detail selection (v7; doc/plans/lod_gpu_selection.md,
        # doc/editor/lod.md "Graphics preset settings"): the switch (off: every
        # draw reads the forced level, or level 0), the pixel error threshold
        # a level must stay within and the global bias added to every
        # selected level. Older presets read the defaults.
        field("lod_enabled",          Bool,  added_in=7, default="true",  short_desc="LOD Selection"),
        field("lod_threshold_pixels", Float, added_in=7, default="64.0f", short_desc="LOD Threshold (pixels)"),
        field("lod_bias",             Int,   added_in=7, default="0",     short_desc="LOD Bias"),
        # The hysteresis band (v8; doc/plans/lod_gpu_selection.md section 6):
        # in [0, 1), a view moves an entry to a coarser level only once that
        # level's error stays within lod_threshold_pixels * (1 - band); 0 =
        # no hysteresis. Older presets read the default.
        field("lod_hysteresis_band",  Float, added_in=8, default="0.25f", short_desc="LOD Hysteresis Band"),
        # Where the CPU consumers of the selected levels read them (v9;
        # doc/plans/lod_gpu_selection.md section 9, decisions 5 and 6):
        # every_frame runs the CPU selection lanes every frame; on_demand,
        # under the GPU culling classification only, runs them for a
        # classification check only, and the edge lines, the selection
        # outline, the drawn-level results and the shadow map cache read the
        # newest completed frame's GPU levels. Older presets read the default.
        field("lod_cpu_selection", EnumRef("Lod_cpu_selection"), added_in=9, default="Lod_cpu_selection::every_frame", short_desc="LOD CPU Selection"),
    ],
)
