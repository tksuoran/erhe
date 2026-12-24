from erhe_codegen import *

# Whose normals, tangents and bitangents the component modes draw (doc/editor/mesh_component_selection.md "Frame vectors").
enum("Mesh_vector_elements",
    value("selected", 0, short_desc="Selected"),
    value("all",      1, short_desc="All"),
    underlying_type=UInt,
)
