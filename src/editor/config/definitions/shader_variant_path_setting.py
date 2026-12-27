from erhe_codegen import *

# How the standard shader's keys resolve (doc/erhe/shader_variants.md
# "Resolution paths"). The first three mirror erhe::scene_renderer::Shader_variant_path;
# backend_default resolves through resolve_shader_variant_path().
enum("Shader_variant_path_setting",
    value("specialized_only",         0, short_desc="Specialized Only"),
    value("generic_then_specialized", 1, short_desc="Generic, Then Specialized"),
    value("generic_only",             2, short_desc="Generic Only"),
    value("backend_default",          3, short_desc="Backend Default"),
    underlying_type=UInt,
)
