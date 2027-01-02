from erhe_codegen import *

struct("Mesh_component_style",
    reflect=True,
    version=6,
    short_desc="Mesh Component Style",
    long_desc="Visual style for mesh component (point / corner / edge / face) selection",
    developer=False,
    fields=[
        field("vertex_color",    Vec4,  added_in=1, default="0.95f, 0.65f, 0.10f, 1.00f", short_desc="Vertex Color"),
        field("edge_color",      Vec4,  added_in=1, default="1.00f, 0.55f, 0.05f, 1.00f", short_desc="Edge Color"),
        field("face_color",      Vec4,  added_in=1, default="1.00f, 0.55f, 0.05f, 0.35f", short_desc="Face Color"),
        field("corner_color",    Vec4,  added_in=6, default="0.00f, 0.50f, 0.50f, 1.00f", short_desc="Corner Color", long_desc="Marks of the unselected corners in Corner mode"),
        field("hover_color",     Vec4,  added_in=1, default="1.00f, 1.00f, 1.00f, 0.80f", short_desc="Hover Color"),
        field("hard_edge_color", Vec4,  added_in=2, default="0.00f, 0.80f, 1.00f, 1.00f", short_desc="Hard Edge Color"),
        # Negative = constant screen-space pixel width (see Primitive_renderer::get_line_width).
        field("edge_thickness",  Float, added_in=1, default="-3.0f",   short_desc="Edge Thickness"),
        # Replaces vertex_size, half the side of the square marks of versions 1 to 3 (deleted
        # rather than marked removed_in, as in load_config.py). Versions 4 and 5 had it with the
        # default 0.006: added_in 6 ignores the value they saved.
        field("mark_size",       Float, added_in=6, default="0.003f",  short_desc="Point Size", long_desc="Radius of the point and corner marks, as a fraction of the distance to the camera"),
        # Surface-line depth-bias headroom in depth-buffer resolvable units (ULPs);
        # pushed into Debug_renderer::set_line_bias_margin at render time.
        field("edge_depth_bias", Float, added_in=1, default="1024.0f", short_desc="Edge Depth Bias"),
        # The frame vectors (doc/editor/mesh_component_selection.md "Frame vectors").
        field("show_normals",    Bool,  added_in=3, default="true",    short_desc="Show Normals",    long_desc="Draw the normals of the corners with Rotate Normals and Rotate Frames"),
        field("show_tangents",   Bool,  added_in=3, default="false",   short_desc="Show Tangents",   long_desc="Draw the tangents of the corners with Rotate Normals and Rotate Frames"),
        field("show_bitangents", Bool,  added_in=3, default="false",   short_desc="Show Bitangents", long_desc="Draw the bitangents of the corners with Rotate Normals and Rotate Frames"),
        # Replaces vector_elements of versions 3 and 4, whose default was selected (deleted as vertex_size was).
        field("vectors_of", EnumRef("Mesh_vector_elements"), added_in=5, default="Mesh_vector_elements::all", short_desc="Vectors Of", long_desc="Whose vectors are drawn: the selected elements and the one under the pointer, or also, dimmed, all others of those meshes"),
        field("vector_length",   Float, added_in=3, default="0.5f",    short_desc="Vector Length",   long_desc="Length of the vectors, as a multiple of the mean edge length of the mesh", ui_min="0.05f", ui_max="4.0f"),
        # Negative = constant screen-space pixel width, as edge_thickness.
        field("vector_thickness", Float, added_in=3, default="-6.0f",  short_desc="Vector Thickness", long_desc="Width of the vectors of selected elements at the point; they narrow to nothing at the tip: negative for pixels, positive for a size in the world"),
        field("normal_color",    Vec4,  added_in=3, default="0.02f, 0.12f, 1.00f, 1.00f", short_desc="Normal Color"),
        field("tangent_color",   Vec4,  added_in=3, default="0.90f, 0.02f, 0.02f, 1.00f", short_desc="Tangent Color"),
        field("bitangent_color", Vec4,  added_in=3, default="0.02f, 0.55f, 0.02f, 1.00f", short_desc="Bitangent Color"),
        field("mirrored_bitangent_color",   Vec4,  added_in=3, default="0.90f, 0.02f, 0.70f, 1.00f", short_desc="Mirrored Bitangent Color", long_desc="Bitangents of corners whose handedness is -1"),
        field("unselected_vector_strength", Float, added_in=3, default="0.5f", short_desc="Unselected Vector Strength", long_desc="Opacity of the vectors of unselected elements", ui_min="0.0f", ui_max="1.0f"),
    ],
)
