from erhe_codegen import *

# Per-scene overrides of a subset of editor-global settings (issue #239).
#
# Each field is optional. A disengaged optional (null in JSON, the default) means
# "use the editor-global default for this setting"; an engaged optional overrides
# the editor-global value for this scene only. The effective value is resolved by
# the editor helpers in scene/scene_settings_resolve.{hpp,cpp}:
#   effective = scene override if engaged, else editor_settings-><field>.
#
# The referenced config structs (Sky_config, Grid_config, ...) are defined in the
# editor config codegen unit (src/editor/config/definitions); this struct lives in
# the scene codegen unit and references them across units via the scene
# erhe_codegen_generate() EXTRA_DEFINITIONS_DIRS entry (config/generated/).
struct("Scene_settings",
    version=10,
    short_desc="Per-scene setting overrides",
    long_desc="Each field left null means: use the editor-global default.",
    fields=[
        field("scene_id", String, added_in=1, default='""', short_desc="Persistent scene identity", long_desc="Unique persistent scene id (creation timestamp + random suffix), generated lazily by Scene_root::get_scene_id for scenes that lack one and persisted with the scene. Identifies side data (e.g. the lightmap tile set manifest): side data stamped with a different scene_id is rejected. Not intended for hand editing."),
        field("sky",                Optional(StructRef("Sky_config")),                added_in=1, short_desc="Sky",                long_desc="Override the editor-global sky settings for this scene."),
        field("wind",               Optional(StructRef("Wind_config")),               added_in=5, short_desc="Wind",               long_desc="Override the editor-global wind settings for this scene."),
        field("grid",               Optional(StructRef("Grid_config")),               added_in=1, short_desc="Grid",               long_desc="Override the editor-global grid settings for this scene."),
        field("physics",            Optional(StructRef("Physics_config")),            added_in=1, short_desc="Physics",            long_desc="Override the editor-global physics settings for this scene."),
        field("shadow_frustum_fit", Optional(StructRef("Shadow_frustum_fit_config")), added_in=1, short_desc="Shadow Frustum Fit", long_desc="Override the editor-global shadow frustum fit settings for this scene."),
        field("camera_controls",    Optional(StructRef("Camera_controls_config")),    added_in=1, short_desc="Camera Controls",    long_desc="Override the editor-global camera control settings for this scene."),
        field("clear_color",        Optional(Vec4),                                   added_in=1, short_desc="Clear Color",         long_desc="Override the editor-global viewport clear color for this scene."),
        field("post_processing",    Optional(Bool),                                   added_in=1, short_desc="Post Processing",     long_desc="Override the editor-global post-processing enable for this scene."),
        field("lightmap_tile_overrides", Vector(StructRef("Lightmap_tile_override")), added_in=1, short_desc="Lightmap tile overrides", long_desc="Lightmap quadtree grid leaf overrides, each {level, ix, iz} with level != 0: subdivided (level > 0) or merged (level < 0) tiles replacing the level-0 cells they cover. Cell size at level L is lightmap.cell_size_m * 2^-L; cells are anchored at multiples of their size from the world origin. Managed by the Lightmap window / MCP subdivide/merge tools; not intended for hand editing."),
        # pvs_region_min / pvs_region_max / pvs_cell_size (v1) moved into
        # export_settings in v2; v3 made it optional. migrate_scene_settings_json
        # rewrites older objects before they deserialize.
        field("export_settings", Optional(StructRef("Scene_export_settings")), added_in=2, short_desc="Export", long_desc="The scene's export settings, present or absent (doc/editor/prepared_assets.md 'Export settings'). Null: the scene has none, and Export refuses it; adding them copies the editor's default export settings."),
        field("level", Optional(StructRef("Level_settings")), added_in=4, short_desc="Level", long_desc="The level's module and wall height (doc/editor/level_tools.md 'Level settings'). Null: the defaults, module 1 m and wall height 3 m."),
        field("graph_bake_format", EnumRef("Graph_bake_format"), added_in=6, default="Graph_bake_format::uncompressed", short_desc="Texture Graph Bakes", long_desc="The version of the texture graph bakes the editor keeps on the GPU (doc/editor/graph_texture.md 'Bake format'). A graph shown in a Texture Graph window is uncompressed."),
        field("graph_bake_block_family", EnumRef("Graph_bake_block_family"), added_in=8, default="Graph_bake_block_family::automatic", short_desc="Compressed Bake Family", long_desc="The block family of the compressed texture graph bakes (doc/editor/graph_texture.md 'Bake format'). Automatic: BC where the device samples it, else ASTC 4x4. A device that samples one family uses that one."),
        field("graph_bake_encoder", EnumRef("Graph_bake_encoder"), added_in=9, default="Graph_bake_encoder::gpu", short_desc="Compressed Bake Encoder", long_desc="The encoder of the compressed texture graph bakes (doc/editor/graph_texture.md 'Bake format'). GPU: the GPU encoder where the graphics backend has one for the format and the source, else the CPU encoder. CPU: the CPU encoder always."),
        field("graph_evaluation", EnumRef("Graph_evaluation"), added_in=10, default="Graph_evaluation::faster", short_desc="Graph Evaluation", long_desc="How texture graph nodes that read an input many times per texel evaluate it, where the node leaves the choice to the scene (doc/editor/texture_graph.md 'Faster and exact evaluation'). Faster: the input is rendered to a texture once, so detail finer than its texels changes. Exact: the input is computed at every read, as in Material Maker."),
        field("cache_limit_pc_mib", Int, added_in=7, default="2048", short_desc="Cache Limit (PC)", long_desc="The size in MiB the cache database of the prepared runs may reach on a PC (doc/editor/prepared_assets.md 'Cache database'). 0 keeps only what the open scenes use."),
        field("cache_limit_quest_mib", Int, added_in=7, default="512", short_desc="Cache Limit (Quest)", long_desc="The size in MiB the cache database of the prepared runs may reach on a Quest (doc/editor/prepared_assets.md 'Cache database'). 0 keeps only what the open scenes use."),
        field("variant_selections", Vector(StructRef("Variant_selection")), added_in=1, short_desc="Variant set selections", long_desc="Which variant each variant set of this scene has selected, one entry per set the user switched (doc/erhe/usd_compatibility_design.md X4). A set without an entry keeps the selection the file authored. Managed by Scene_root::select_variant / the Properties window / the MCP select_variant tool; not intended for hand editing."),
    ],
)
