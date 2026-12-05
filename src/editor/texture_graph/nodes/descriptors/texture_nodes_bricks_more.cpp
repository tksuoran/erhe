#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// Uneven Bricks - ported from Material Maker bricks_uneven2_2.mmg (MIT).
auto build_bricks_uneven2_2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks_uneven2_2";
    d.label    = "Uneven Bricks";
    d.category = "Patterns";
    d.includes = {&mm_include_bricks2()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "iterations", "Iterations", 8.0f, 1.0f, 16.0f, 1.0f);
    add_float(d, "min_size", "Min size", 0.3f, 0.0f, 0.5f, 0.01f);
    add_float(d, "randomness", "Randomness", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 0.5f, 0.001f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 0.5f, 0.001f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 0.5f, 0.01f);
    d.global =
        "vec4 bricks_uneven(vec2 uv, int iterations, float min_size, float randomness, float seed) {\n"
        "\tvec2 a = vec2(0.0);\n"
        "\tvec2 b = vec2(1.0);\n"
        "\t\n"
        "\t// Ensures pattern tiles\n"
        "\tvec2 offset = floor(uv);\n"
        "\tuv = fract(uv);\n"
        "\t\n"
        "\tfor (int i = 0; i < iterations; ++i) {\n"
        "\t\tvec2 size = b-a;\n"
        "\t\tif (max(size.x, size.y) < min_size) {\n"
        "\t\tbreak;\n"
        "\t\t}\n"
        "\t\tfloat x = rand(rand2(vec2(rand(a+b), seed)))*randomness+(1.0-randomness)*0.5;\n"
        "\t\tif (size.x > size.y) {\n"
        "\t\t\tx *= size.x;\n"
        "\t\t\tif (uv.x > a.x+x) {\n"
        "\t\t\t\ta.x += x;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tb.x = a.x + x;\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tx *= size.y;\n"
        "\t\t\tif (uv.y > a.y+x) {\n"
        "\t\t\t\ta.y += x;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tb.y = a.y + x;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\t\n"
        "\t// Ensures pattern tiles\n"
        "\ta += offset;\n"
        "\tb += offset;\n"
        "\t\n"
        "\treturn vec4(a, b);\n"
        "}\n";
    d.code =
        "vec4 $(name_uv)_rect = bricks_uneven($uv, int($iterations), $min_size, $randomness, float($seed));\n"
        "vec4 $(name_uv) = brick($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.00001, $bevel*$bevel_map($uv)), min(1.0 / 6.0, $min_size) );\n";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Bricks pattern
    add_output(d, Value_type::fill, "vec4($(name_uv)_rect.xy, $(name_uv)_rect.zw - $(name_uv)_rect.xy)"); // Brick Fill
    add_output(d, Value_type::fill, "brick_corner_bb($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, min(1.0 / 6.0, $min_size))"); // Corner Fill
    return d;
}


// Uneven Bricks 2 - ported from Material Maker bricks_uneven3_2.mmg (MIT).
auto build_bricks_uneven3_2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks_uneven3_2";
    d.label    = "Uneven Bricks 2";
    d.category = "Patterns";
    d.includes = {&mm_include_bricks2()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "rows", "Rows", 6.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 8.0f, 0.0f, 16.0f, 1.0f);
    add_float(d, "min_size", "Min size", 0.3f, 0.0f, 0.5f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 0.5f, 0.001f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 0.5f, 0.001f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 0.5f, 0.01f);
    d.global =
        "vec4 bricks_uneven2(vec2 uv, float rows, int iterations, float min_size, float seed) {\n"
        "\tvec4 bb;\n"
        "\tfloat random_offset = rand( vec2( seed - floor( fract(uv.y) * rows ) ) );\n"
        "\tuv.x += random_offset;\n"
        "\tbb.xy = floor(uv * vec2(1.0, rows)) / vec2(1.0, rows);\n"
        "\tbb.zw = floor(uv * vec2(1.0, rows)) / vec2(1.0, rows) + vec2(1.0, 1.0 / rows);\n"
        "\t\n"
        "\tfor (int i = 0; i < iterations; ++i) {\n"
        "\t\tfloat cut = rand(vec2(seed + float(i * 100) + floor( fract(uv.y) * rows ) ));\n"
        "\t\tcut += floor(uv.x);\n"
        "\t\tif ( bb.z - cut < min_size || cut - bb.x < min_size)\n"
        "\t\t\tcontinue;\n"
        "\t\tif ( uv.x < cut) {\n"
        "\t\t\tbb.z = cut;\n"
        "\t\t} else {\n"
        "\t\t\tbb.x = cut;\n"
        "\t\t}\n"
        "\t}\n"
        "\t\n"
        "\tbb.xz -= random_offset;\n"
        "\t\n"
        "\treturn bb;\n"
        "}";
    d.code =
        "vec4 $(name_uv)_rect = bricks_uneven2($uv, $rows, int($iterations), $min_size, float($seed));\n"
        "vec4 $(name_uv) = brick($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.001, $bevel*$bevel_map($uv)), 1.0 / $rows);";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Bricks pattern
    add_output(d, Value_type::fill, "vec4( fract(round($(name_uv)_rect.xy*4096.0)/4096.0), $(name_uv)_rect.zw - $(name_uv)_rect.xy )"); // Brick Fill
    add_output(d, Value_type::fill, "brick_corner_bb($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, 1.0 / $rows)"); // Corner Fill
    return d;
}


// Uneven Bricks 3 - ported from Material Maker bricks_uneven4.mmg (MIT).
auto build_bricks_uneven4() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks_uneven4";
    d.label    = "Uneven Bricks 3";
    d.category = "Patterns";
    d.includes = {&mm_include_bricks2()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "x", "Rows", 6.0f, 2.0f, 32.0f, 2.0f);
    add_float(d, "y", "Columns", 6.0f, 2.0f, 32.0f, 2.0f);
    add_float(d, "randomness", "Randomness", 0.51f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float brick_cut(vec2 id, vec2 size, float random, float seed) {\n"
        "\treturn 0.5 + (rand(mod(id, size)+seed) - 0.5) * random;\n"
        "}\n"
        "\n"
        "vec4 bricks_uneven3(vec2 uv, vec2 size, float random, float seed) {\n"
        "\tvec2 fl = floor(uv);\n"
        "\tuv = fract(uv);\n"
        "\tuv *= size;\n"
        "\t\n"
        "\tvec2 cell_id = floor(uv);\n"
        "\tvec2 cell_uv = fract(uv);\n"
        "\t\n"
        "\t// We generate a random value for each cell. \n"
        "\t// These values are used to decide where to cut each cell in half.\n"
        "\t// We cut them every other horizontally and verticall in a checkerlike pattern.\n"
        "\t// We go through each cell and check all the cells around it (that's why we need to generate 9 values.\n"
        "\t// We can then calculate the brick rects based on where we find the cuts in the surrounding cells.\n"
        "\t\n"
        "\tfloat current = brick_cut(cell_id, size, random, seed);\n"
        "\tfloat top = brick_cut(cell_id + vec2(0.0, -1.0), size, random, seed);\n"
        "\tfloat top_right = brick_cut(cell_id + vec2(1.0, -1.0), size, random, seed);\n"
        "\tfloat right = brick_cut(cell_id + vec2(1.0, 0.0), size, random, seed);\n"
        "\tfloat bottom_right = brick_cut(cell_id + vec2(1.0, 1.0), size, random, seed);\n"
        "\tfloat bottom = brick_cut(cell_id + vec2(0.0, 1.0), size, random, seed);\n"
        "\tfloat bottom_left = brick_cut(cell_id + vec2(-1.0, 1.0), size, random, seed);\n"
        "\tfloat left = brick_cut(cell_id + vec2(-1.0, 0.0), size, random, seed);\n"
        "\tfloat top_left = brick_cut(cell_id + vec2(-1.0, -1.0), size, random, seed);\n"
        "\t\n"
        "\tvec4 bricks = vec4(cell_id, cell_id);\n"
        "\t\n"
        "\t// Horizontal\n"
        "\tif (mod(cell_id.x + cell_id.y, 2.0) > 0.5) {\n"
        "\t\tif ( current > cell_uv.y ) {\n"
        "\t\t\tif ( top > cell_uv.x) {\n"
        "\t\t\t\tbricks.x -= 1.0 - left;\n"
        "\t\t\t\tbricks.y -= 1.0 - top_left;\n"
        "\t\t\t\tbricks.z += top;\n"
        "\t\t\t\tbricks.w += current;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tbricks.x += top;\n"
        "\t\t\t\tbricks.y -= 1.0 - top_right;\n"
        "\t\t\t\tbricks.z += 1.0 + right;\n"
        "\t\t\t\tbricks.w += current;\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tif ( bottom > cell_uv.x) {\n"
        "\t\t\t\tbricks.x -= 1.0 - left;\n"
        "\t\t\t\tbricks.y += current;\n"
        "\t\t\t\tbricks.z += bottom;\n"
        "\t\t\t\tbricks.w += 1.0 + bottom_left;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tbricks.x += bottom;\n"
        "\t\t\t\tbricks.y += current;\n"
        "\t\t\t\tbricks.z += 1.0 + right;\n"
        "\t\t\t\tbricks.w += 1.0 + bottom_right;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t// Vertical\n"
        "\t} else { \n"
        "\t\tif ( current > cell_uv.x ) {\n"
        "\t\t\tif (left > cell_uv.y) {\n"
        "\t\t\t\tbricks.x -= 1.0 - top_left;\n"
        "\t\t\t\tbricks.y -= 1.0 - top;\n"
        "\t\t\t\tbricks.z += current;\n"
        "\t\t\t\tbricks.w += left;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tbricks.x -= 1.0 - bottom_left;\n"
        "\t\t\t\tbricks.y += left;\n"
        "\t\t\t\tbricks.z += current;\n"
        "\t\t\t\tbricks.w += 1.0 + bottom;\t\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tif (right > cell_uv.y) {\n"
        "\t\t\t\tbricks.x += current;\n"
        "\t\t\t\tbricks.y -= 1.0 - top;\n"
        "\t\t\t\tbricks.z += 1.0 + top_right;\n"
        "\t\t\t\tbricks.w += right;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tbricks.x += current;\n"
        "\t\t\t\tbricks.y += right;\n"
        "\t\t\t\tbricks.z += 1.0 + bottom_right;\n"
        "\t\t\t\tbricks.w += 1.0 + bottom;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\n"
        "\tbricks.xy /= size;\n"
        "\tbricks.xy += fl;\n"
        "\tbricks.zw /= size;\n"
        "\tbricks.zw += fl;\n"
        "\t\n"
        "\treturn bricks;\n"
        "}";
    d.code =
        "vec4 $(name_uv)_rect = bricks_uneven3($uv, vec2($x, $y), $randomness, $seed);\n"
        "vec4 $(name_uv) = brick($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.00001, $bevel*$bevel_map($uv)), 0.5 / max($x, $y) );";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Brick pattern
    add_output(d, Value_type::fill, "round(vec4(fract($(name_uv)_rect.xy), $(name_uv)_rect.zw - $(name_uv)_rect.xy)*4096.0)/4096.0"); // Brick Fill
    add_output(d, Value_type::fill, "brick_corner_bb($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, 0.5 / max($x, $y))"); // Corner Fill
    return d;
}


// Skewed Bricks - ported from Material Maker skewed_bricks.mmg (MIT).
auto build_skewed_bricks() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "skewed_bricks";
    d.label    = "Skewed Bricks";
    d.category = "Patterns";
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "rows", "Rows", 6.0f, 0.0f, 64.0f, 1.0f);
    add_float(d, "columns", "Columns", 3.0f, 0.0f, 64.0f, 1.0f);
    add_float(d, "offset", "Offset", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "randomness", "Randomness", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 1.0f, 0.01f);
    d.includes = {&mm_include_skewed_bricks()}; // the node's own global is that chunk
    d.code =
        "vec3 $(name_uv)_brick_uv;\n"
        "vec3 $(name_uv)_corner_uv;\n"
        "vec4 $(name_uv)_brick_fill;\n"
        "vec4 $(name_uv)_corner_fill;\n"
        "float $(name_uv)_bricks = skewed_bricks($uv, vec2($columns, $rows), $offset, $randomness, $mortar * $mortar_map($uv), $bevel * $bevel_map($uv), $round * $round_map($uv), $corner, $seed, $(name_uv)_brick_uv, $(name_uv)_corner_uv, $(name_uv)_brick_fill, $(name_uv)_corner_fill);";
    add_output(d, Value_type::grayscale, "$(name_uv)_bricks"); // Bricks Pattern
    add_output(d, Value_type::rgb, "$(name_uv)_brick_uv"); // Skewed Bricks UV
    add_output(d, Value_type::rgb, "$(name_uv)_corner_uv"); // Skewed Corner UV
    add_output(d, Value_type::fill, "$(name_uv)_brick_fill"); // Brick Fill
    add_output(d, Value_type::fill, "$(name_uv)_corner_fill"); // Corner Fill
    return d;
}


// Skewed Uneven Bricks - ported from Material Maker skewed_uneven_bricks.mmg (MIT).
auto build_skewed_uneven_bricks() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "skewed_uneven_bricks";
    d.label    = "Skewed Uneven Bricks";
    d.category = "Patterns";
    d.includes = {&mm_include_skewed_bricks()};
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_float(d, "rows", "Rows", 6.0f, 0.0f, 64.0f, 2.0f);
    add_float(d, "columns", "Columns", 6.0f, 0.0f, 64.0f, 2.0f);
    add_float(d, "randomness", "Randomness", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 1.0f, 0.01f);
    d.global =
        "vec4 generate_rect(vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\tvec2 start = min(min(a, b), min(c, d));\n"
        "\tvec2 end = max(max(a, b), max(c, d));\n"
        "\treturn vec4(start, end);\n"
        "}\n"
        "\n"
        "float cross2d( in vec2 a, in vec2 b ) { return a.x*b.y - a.y*b.x; }\n"
        "\n"
        "vec2 invBilinear( in vec2 p, in vec2 a, in vec2 b, in vec2 c, in vec2 d )\n"
        "{\n"
        "\tvec2 res = vec2(-1.0);\n"
        "\n"
        "\tvec2 e = b-a;\n"
        "\tvec2 f = d-a;\n"
        "\tvec2 g = a-b+c-d;\n"
        "\tvec2 h = p-a;\n"
        "\t\t\n"
        "\tfloat k2 = cross2d( g, f );\n"
        "\tfloat k1 = cross2d( e, f ) + cross2d( h, g );\n"
        "\tfloat k0 = cross2d( h, e );\n"
        "\tk2 /= k0; k1 /= k0; k0 = 1.0;\n"
        "\t\n"
        "\t// if edges are parallel, this is a linear equation\n"
        "\tif( abs(k2)<0.001 )\n"
        "\t{\n"
        "\t\tres = vec2( (h.x*k1+f.x*k0)/(e.x*k1-g.x*k0), -k0/k1 );\n"
        "\t}\n"
        "\t// otherwise, it's a quadratic\n"
        "\telse\n"
        "\t{\n"
        "\t\tfloat w = k1*k1 - 4.0*k0*k2;\n"
        "\t\tif( w<0.0 ) return vec2(-1.0);\n"
        "\t\tw = sqrt( w );\n"
        "\n"
        "\t\tfloat ik2 = 0.5/k2;\n"
        "\t\tfloat v = (-k1 - w)*ik2;\n"
        "\t\tfloat u = (h.x - f.x*v)/(e.x + g.x*v);\n"
        "\t\t\n"
        "\t\tif( u<0.0 || u>1.0 || v<0.0 || v>1.0 )\n"
        "\t\t{\n"
        "\t\t   v = (-k1 + w)*ik2;\n"
        "\t\t   u = (h.x - f.x*v)/(e.x + g.x*v);\n"
        "\t\t}\n"
        "\t\tres = vec2( u, v );\n"
        "\t}\n"
        "\t\n"
        "\treturn res;\n"
        "}\n"
        "\n"
        "bool point_left_of_line(vec4 line, vec2 c) {\n"
        "\tvec2 a = line.xy;\n"
        "\tvec2 b = line.zw;\n"
        "\treturn ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) > 0.0;\n"
        "}\n"
        "\n"
        "vec2 skewed_uneven_cut(vec2 x, vec2 size, float randomness) {\n"
        "\tconst float grid_size = 4096.0;\n"
        "\treturn 0.5 + (rand2(round(mod(x, size)*grid_size)/grid_size) - 0.5) * randomness;\n"
        "}\n"
        "\n"
        "float skewed_uneven_bricks(vec2 uv, vec2 size, float randomness, float mortar, float bevel, float round_radius, float corner, float seed, out vec3 brick_uv, out vec3 corner_uv, out vec4 brick_fill, out vec4 corner_fill) {\n"
        "\tconst float grid_size = 4096.0;\n"
        "\t\n"
        "\t// Algorithm messes up at randomness 0.0\n"
        "\trandomness = abs(randomness) < 0.001 ? 0.001 : randomness;\n"
        "\t\n"
        "\tuv = fract(uv);\n"
        "\tvec2 scaled_uv = uv * size;\n"
        "\t\n"
        "\tvec2 cell_id = floor(scaled_uv);\n"
        "\tvec2 cell_uv = fract(scaled_uv);\n"
        "\t\n"
        "\t// Instead of creaing one value for each tile, we create two that we can use for a line\n"
        "\t// to cut with.\n"
        "\t// Two random values for each cell\n"
        "\tvec2 current = skewed_uneven_cut(cell_id + seed, size, randomness);\n"
        "\tvec2 top = skewed_uneven_cut( cell_id + vec2(0.0, -1.0) + seed, size, randomness);\n"
        "\tvec2 top_right = skewed_uneven_cut( cell_id + vec2(1.0, -1.0) + seed, size, randomness);\n"
        "\tvec2 right = skewed_uneven_cut( cell_id + vec2(1.0, 0.0) + seed, size, randomness);\n"
        "\tvec2 bottom_right = skewed_uneven_cut( cell_id + vec2(1.0, 1.0) + seed, size, randomness);\n"
        "\tvec2 bottom = skewed_uneven_cut( cell_id + vec2(0.0, 1.0) + seed, size, randomness);\n"
        "\tvec2 bottom_left = skewed_uneven_cut( cell_id + vec2(-1.0, 1.0) + seed, size, randomness);\n"
        "\tvec2 left = skewed_uneven_cut( cell_id + vec2(-1.0, 0.0) + seed, size, randomness);\n"
        "\tvec2 top_left = skewed_uneven_cut( cell_id + vec2(-1.0, -1.0) + seed, size, randomness);\n"
        "\n"
        "\tvec3 color = vec3(0.0);\n"
        "\t\n"
        "\t//vec2 point = vec2(-0.5);\n"
        "\tvec2 a, b, c, d;\n"
        "\tvec4 rect;\n"
        "\t\n"
        "\t\t// Horizontal\n"
        "\tif (mod(cell_id.x + cell_id.y, 2.0) > 0.5) {\t\t\n"
        "\t\t// The nine lines for horizontal cuts\n"
        "\t\tvec4 current_line = (cell_id.xyxy + vec4(vec2(-1.0, current.x), vec2(2.0, current.y))) / size.xyxy;\n"
        "\t\tvec4 top_line = (cell_id.xyxy + vec4(vec2(top.x, -2.0), vec2(top.y, 1.0))) / size.xyxy;\n"
        "\t\tvec4 top_right_line = (cell_id.xyxy + vec4(vec2(0.0, -1.0 + top_right.x), vec2(3.0, -1.0 + top_right.y))) / size.xyxy;\n"
        "\t\tvec4 right_line = (cell_id.xyxy + vec4(vec2(1.0 + right.x, -1.0), vec2(1.0 + right.y, 2.0))) / size.xyxy;\n"
        "\t\tvec4 bottom_right_line = (cell_id.xyxy + vec4(vec2(0.0, 1.0 + bottom_right.x), vec2(3.0, 1.0 + bottom_right.y))) / size.xyxy;\n"
        "\t\tvec4 bottom_line = (cell_id.xyxy + vec4(vec2(bottom.x, 0.0), vec2(bottom.y, 3.0))) / size.xyxy;\n"
        "\t\tvec4 bottom_left_line = (cell_id.xyxy + vec4(vec2(-2.0, 1.0 + bottom_left.x), vec2(1.0, 1.0 + bottom_left.y))) / size.xyxy;\n"
        "\t\tvec4 left_line = (cell_id.xyxy + vec4( vec2(-1.0 + left.x, -1.0), vec2(-1.0 + left.y, 2.0))) / size.xyxy;\n"
        "\t\tvec4 top_left_line = (cell_id.xyxy + vec4(vec2(-2.0, -1.0 + top_left.x), vec2(1.0, -1.0 + top_left.y))) / size.xyxy;\n"
        "\t\t\n"
        "\t\t// if above h cut\n"
        "\t\t\n"
        "\t\tif (!point_left_of_line(current_line, uv)) {\n"
        "\t\t\t// if left of v cut\n"
        "\t\t\tif (point_left_of_line(top_line, uv)) {\n"
        "\t\t\t\ta = get_line_intersection(top_left_line, left_line);\n"
        "\t\t\t\tb = get_line_intersection(top_line, top_left_line);\n"
        "\t\t\t\tc = get_line_intersection(current_line, top_line);\n"
        "\t\t\t\td = get_line_intersection(current_line, left_line);\n"
        "\t\t\t\tcolor = vec3(1.0, 0.0, 0.0);\n"
        "\t\t\t} else {\n"
        "\t\t\t\ta = get_line_intersection(top_right_line, top_line);\n"
        "\t\t\t\tb = get_line_intersection(right_line, top_right_line);\n"
        "\t\t\t\tc = get_line_intersection(current_line, right_line);\n"
        "\t\t\t\td = get_line_intersection(current_line, top_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(0.0, 1.0, 0.0);\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\t// if right of v cut\n"
        "\t\t\tif (!point_left_of_line(bottom_line, uv)) {\n"
        "\t\t\t\ta = get_line_intersection(current_line, bottom_line);\n"
        "\t\t\t\tb = get_line_intersection(current_line, right_line);\n"
        "\t\t\t\tc = get_line_intersection(bottom_right_line, right_line);\n"
        "\t\t\t\td = get_line_intersection(bottom_right_line, bottom_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(0.0, 0.0, 1.0);\n"
        "\t\t\t} else {\n"
        "\t\t\t\ta = get_line_intersection(left_line, current_line);\n"
        "\t\t\t\tb = get_line_intersection(bottom_line, current_line);\n"
        "\t\t\t\tc = get_line_intersection(bottom_line, bottom_left_line);\n"
        "\t\t\t\td = get_line_intersection(left_line, bottom_left_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(1.0, 1.0, 0.0);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t\tbrick_uv.xy = (invBilinear(uv, a, b, c, d));\n"
        "\t\trect = generate_rect(a, b, c, d);\n"
        "\t// Vertical\n"
        "\t} else { \n"
        "\t\t// The nine lines for horizontal cuts\n"
        "\t\tvec4 current_line = (cell_id.xyxy + vec4(vec2(current.x, -1.0), vec2(current.y, 2.0))) / size.xyxy;\n"
        "\t\tvec4 top_line = (cell_id.xyxy + vec4(vec2(-1.0, -1.0 + top.x), vec2(2.0, -1.0 + top.y))) / size.xyxy;\n"
        "\t\tvec4 top_right_line = (cell_id.xyxy + vec4(vec2(1.0 + top_right.x, -2.0), vec2(1.0 + top_right.y, 1.0))) / size.xyxy;\n"
        "\t\tvec4 right_line = (cell_id.xyxy + vec4(vec2(0.0, right.x), vec2(3.0, right.y))) / size.xyxy;\n"
        "\t\tvec4 bottom_right_line = (cell_id.xyxy + vec4(vec2(1.0 + bottom_right.x, 0.0), vec2(1.0 + bottom_right.y, 3.0))) / size.xyxy;\n"
        "\t\tvec4 bottom_line = (cell_id.xyxy + vec4(vec2(-1.0, 1.0 + bottom.x), vec2(2.0, 1.0 + bottom.y))) / size.xyxy;\n"
        "\t\tvec4 bottom_left_line = (cell_id.xyxy + vec4(vec2(-1.0 + bottom_left.x, 0.0), vec2(-1.0 + bottom_left.y, 3.0))) / size.xyxy;\n"
        "\t\tvec4 left_line = (cell_id.xyxy + vec4( vec2(-2.0, left.x), vec2(1.0, left.y))) / size.xyxy;\n"
        "\t\tvec4 top_left_line = (cell_id.xyxy + vec4(vec2(-1.0 + top_left.x, -2.0), vec2(-1.0 + top_left.y, 1.0))) / size.xyxy;\n"
        "\t\t\n"
        "\t\t// if left of v cut\n"
        "\t\tif (point_left_of_line(current_line, uv)) {\n"
        "\t\t\t// if above h cut\n"
        "\t\t\tif (!point_left_of_line(left_line, uv)) {\n"
        "\t\t\t\ta = get_line_intersection(top_left_line, top_line);\n"
        "\t\t\t\tb = get_line_intersection(current_line, top_line);\n"
        "\t\t\t\tc = get_line_intersection(current_line, left_line);\n"
        "\t\t\t\td = get_line_intersection(top_left_line, left_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(1.0, 0.0, 1.0);\n"
        "\t\t\t} else {\n"
        "\t\t\t\ta = get_line_intersection(bottom_left_line, left_line);\n"
        "\t\t\t\tb = get_line_intersection(current_line, left_line);\n"
        "\t\t\t\tc = get_line_intersection(current_line, bottom_line);\n"
        "\t\t\t\td = get_line_intersection(bottom_left_line, bottom_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(1.0, 0.5, 0.0);\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\t// if above h cut\n"
        "\t\t\tif (!point_left_of_line(right_line, uv)) {\n"
        "\t\t\t\ta = get_line_intersection(current_line, top_line);\n"
        "\t\t\t\tb = get_line_intersection(top_right_line, top_line);\n"
        "\t\t\t\tc = get_line_intersection(top_right_line, right_line);\n"
        "\t\t\t\td = get_line_intersection(current_line, right_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(0.0, 1.0, 1.0);\n"
        "\t\t\t} else {\n"
        "\t\t\t\ta = get_line_intersection(current_line, right_line);\n"
        "\t\t\t\tb = get_line_intersection(bottom_right_line, right_line);\n"
        "\t\t\t\tc = get_line_intersection(bottom_right_line, bottom_line);\n"
        "\t\t\t\td = get_line_intersection(current_line, bottom_line);\n"
        "\t\t\t\t\n"
        "\t\t\t\tcolor = vec3(0.5, 1.0, 0.0);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t\tbrick_uv.xy = (invBilinear(uv, a, b, c, d));\n"
        "\t\trect = generate_rect(a, b, c, d);\n"
        "\t}\n"
        "\t\n"
        "\tbrick_fill = vec4(fract(rect.xy), rect.zw - rect.xy);\n"
        "\n"
        "\tbrick_fill *= 4096.0;\n"
        "\tbrick_fill = round(brick_fill);\n"
        "\tbrick_fill /= 4096.0;\n"
        "\t\n"
        "\tbrick_uv.z = rand(brick_fill.xy);\n"
        "\t\n"
        "\tcorner_uv.xy = brick_fill.zw * 2.0 / corner * (1.0 - (2.0 * abs(brick_uv.xy - 0.5)));\n"
        "\tcorner_uv.x = brick_uv.x < 0.5 ? corner_uv.x : 1.0 - corner_uv.x;\n"
        "\tcorner_uv.y = brick_uv.y < 0.5 ? corner_uv.y : 1.0 - corner_uv.y;\n"
        "\tcorner_uv.z = rand( floor(brick_uv.xy * 2.0) + brick_fill.xy );\n"
        "\t// Calculate corner bb\n"
        "\tfloat half_corner_size = 1.0 / max(size.x, size.y) * corner * 0.5;\n"
        "\tvec2 top_centers = brick_uv.x < 0.5 ? a + (normalize(d - a) + normalize(b - a)) * half_corner_size : b + (normalize(c - b) + normalize(a - b)) * half_corner_size; \n"
        "\tvec2 bottom_centers = brick_uv.x < 0.5 ? d + (normalize(a - d) + normalize(c - d)) * half_corner_size : c + (normalize(b - c) + normalize(d - c)) * half_corner_size; \n"
        "\tcorner_fill.xy = brick_uv.y < 0.5 ? top_centers : bottom_centers;\n"
        "\tcorner_fill.xy -= half_corner_size;\n"
        "\tcorner_fill.zw = vec2(half_corner_size * 2.0);\n"
        "\tcorner_fill = fract(round(corner_fill*grid_size)/grid_size);\n"
        "\n"
        "\t// Render the bricks\n"
        "\tbevel /= max(size.x, size.y) / 2.0;\n"
        "\tmortar /= max(size.x, size.y) / 2.0;\n"
        "\tfloat brick;\n"
        "\tvec2 dist = (min(brick_uv.xy, 1.0 - brick_uv.xy) * -2.0);\n"
        "\tdist *=  brick_fill.zw;\n"
        "\tdist += vec2(round_radius+mortar);\n"
        "\tbrick = length(max(dist, vec2(0))) + min(max(dist.x, dist.y), 0.0) - round_radius;\n"
        "\tbrick = clamp(-brick/bevel, 0.0, 1.0);\n"
        "\t\n"
        "\treturn brick;\n"
        "}";
    d.code =
        "vec3 $(name_uv)_brick_uv;\n"
        "vec3 $(name_uv)_corner_uv;\n"
        "vec4 $(name_uv)_brick_fill;\n"
        "vec4 $(name_uv)_corner_fill;\n"
        "float $(name_uv)_bricks = skewed_uneven_bricks($uv, vec2($columns, $rows), $randomness, $mortar * $mortar_map($uv), $bevel * $bevel_map($uv), $round * $round_map($uv), $corner, $seed, $(name_uv)_brick_uv, $(name_uv)_corner_uv, $(name_uv)_brick_fill, $(name_uv)_corner_fill);";
    add_output(d, Value_type::grayscale, "$(name_uv)_bricks"); // Bricks Pattern
    add_output(d, Value_type::rgb, "$(name_uv)_brick_uv"); // Skewed Bricks UV
    add_output(d, Value_type::rgb, "$(name_uv)_corner_uv"); // Skewed Corner UV
    add_output(d, Value_type::fill, "$(name_uv)_brick_fill"); // Brick Fill
    add_output(d, Value_type::fill, "$(name_uv)_corner_fill"); // Corner Fill
    return d;
}


// Custom Tiles - ported from Material Maker custom_tiles.mmg (MIT).
auto build_custom_tiles() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "custom_tiles";
    d.label    = "Custom Tiles";
    d.category = "Patterns";
    add_input(d, "shape", Value_type::sdf2d, "0.0", true);
    add_input(d, "mortar_map", Value_type::grayscale, "1.0", true);
    add_input(d, "bevel_map", Value_type::grayscale, "1.0", true);
    add_float(d, "rows", "Rows", 10.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "columns", "Columns", 7.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "row_offset", "Offset", 0.125f, 0.0f, 1.0f, 0.01f);
    add_bool(d, "mirror", "Mirror", true);
    add_float(d, "mortar", "Mortar", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.05f, 0.0f, 0.5f, 0.01f);
    d.instance =
        "vec3 tile_$(name)(vec2 p, vec2 size, float offset) {\n"
        "\tfloat best_d = -10.0;\n"
        "\tvec2 best_corner;\n"
        "\tfor (float x = -1.0; x <= 1.0; x += 1.0) {\n"
        "\t\tfor (float y = -1.0; y <= 1.0; y += 1.0) {\n"
        "\t\t\tvec2 corner = floor(p*size+vec2(x, y));\n"
        "\t\t\tcorner.x -= fract(offset*corner.y);\n"
        "\t\t\tvec2 uv = p*size-corner;\n"
        "\t\t\tif ($mirror && (int(corner.y) & 1) == 1) {\n"
        "\t\t\t\tuv.x = 1.0-uv.x;\n"
        "\t\t\t\tuv.y = 1.0-uv.y;\n"
        "\t\t\t}\n"
        "\t\t\tfloat d = -$shape(uv);\n"
        "\t\t\tif (d > best_d) {\n"
        "\t\t\t\tbest_d = d;\n"
        "\t\t\t\tbest_corner = fract(round(corner/size*4096.0)/4096.0);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\tfloat mortar = $mortar*$mortar_map(p);\n"
        "\tfloat bevel = $bevel*$bevel_map(p);\n"
        "\treturn vec3(clamp((best_d-mortar)/bevel, 0.0, 1.0), best_corner);\n"
        "}";
    d.code =
        "vec3 $(name_uv)_tile = tile_$(name)($uv, vec2($columns, $rows), $row_offset);";
    add_output(d, Value_type::grayscale, "$(name_uv)_tile.x"); // Tiles pattern
    add_output(d, Value_type::fill, "vec4($(name_uv)_tile.yz, 1.0/$columns, 1.0/$rows)"); // Tiles Fill
    return d;
}

} // namespace

void register_texture_nodes_bricks_more(Texture_node_registry& registry)
{
    registry.add(build_bricks_uneven2_2(), Palette_visibility::visible, "bricks_more");
    registry.add(build_bricks_uneven3_2(), Palette_visibility::visible, "bricks_more");
    registry.add(build_bricks_uneven4(), Palette_visibility::visible, "bricks_more");
    registry.add(build_skewed_bricks(), Palette_visibility::visible, "bricks_more");
    registry.add(build_skewed_uneven_bricks(), Palette_visibility::visible, "bricks_more");
    registry.add(build_custom_tiles(), Palette_visibility::visible, "bricks_more");
}

} // namespace editor
