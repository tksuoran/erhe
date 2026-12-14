#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <string>

namespace editor {


namespace {

// ---------------------------------------------------------------------------
// Generators (no inputs)
// ---------------------------------------------------------------------------

// Uniform color - ported from Material Maker uniform.mmg (MIT).
auto build_uniform() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "uniform";
    d.label    = "Color (RGBA)";
    d.category = "Values";
    add_color(d, "color", "Color", 0.8f, 0.8f, 0.8f, 1.0f);
    add_output(d, Value_type::rgba, "$color");
    return d;
}


// Perlin / value noise - global ported verbatim from Material Maker perlin.mmg
// (MIT). Grayscale output over several octaves.
auto build_perlin() -> Node_descriptor
{
    Node_descriptor d{};
    d.name   = "perlin";
    d.label  = "Perlin";
    d.category = "Generators";
    d.global =
        "float perlin(vec2 uv, vec2 size, int iterations, float persistence, float seed) {\n"
        "    vec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "    float rv = 0.0;\n"
        "    float coef = 1.0;\n"
        "    float acc = 0.0;\n"
        "    for (int i = 0; i < iterations; ++i) {\n"
        "        vec2 step = vec2(1.0)/size;\n"
        "        vec2 xy = floor(uv*size);\n"
        "        float f0 = rand(seed2+mod(xy, size));\n"
        "        float f1 = rand(seed2+mod(xy+vec2(1.0, 0.0), size));\n"
        "        float f2 = rand(seed2+mod(xy+vec2(0.0, 1.0), size));\n"
        "        float f3 = rand(seed2+mod(xy+vec2(1.0, 1.0), size));\n"
        "        vec2 mixval = smoothstep(0.0, 1.0, fract(uv*size));\n"
        "        rv += coef * mix(mix(f0, f1, mixval.x), mix(f2, f3, mixval.x), mixval.y);\n"
        "        acc += coef;\n"
        "        size *= 2.0;\n"
        "        coef *= persistence;\n"
        "    }\n"
        "    return rv / acc;\n"
        "}\n";
    add_float(d, "scale_x",     "Scale X",     4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y",     "Scale Y",     4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "iterations",  "Octaves",     3.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f,  1.0f, 0.05f);
    add_output(d, Value_type::grayscale, "perlin($uv, vec2($scale_x, $scale_y), int($iterations), $persistence, $seed)");
    return d;
}


// Voronoi - ported from Material Maker voronoi2.mmg (MIT).
auto build_voronoi() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "voronoi";
    d.label    = "Voronoi";
    d.category = "Generators";
    add_float(d, "scale_x", "Scale X", 4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "stretch_x", "Stretch X", 1.0f, 0.01f, 1.0f, 0.01f);
    add_float(d, "stretch_y", "Stretch Y", 1.0f, 0.01f, 1.0f, 0.01f);
    add_float(d, "intensity", "Intensity", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "randomness", "Randomness", 0.85f, 0.0f, 1.0f, 0.01f);
    d.global =
        "// Based on https://www.shadertoy.com/view/ldl3W8\n"
        "// The MIT License\n"
        "// Copyright \xC2\xA9 2013 Inigo Quilez\n"
        "vec3 iq_voronoi(vec2 x, vec2 size, vec2 stretch, float randomness, vec2 seed) {\n"
        "\tvec2 n = floor(x);\n"
        "\tvec2 f = fract(x);\n"
        "\n"
        "\tvec2 mg, mr, mc;\n"
        "\tfloat md = 8.0;\n"
        "\tfor (int j=-1; j<=1; j++)\n"
        "\tfor (int i=-1; i<=1; i++) {\n"
        "\t\tvec2 g = vec2(float(i),float(j));\n"
        "\t\tvec2 o = randomness*rand2(seed + mod(n + g + size, size));\n"
        "\t\tvec2 c = g + o;\n"
        "\t\tvec2 r = c - f;\n"
        "\t\tvec2 rr = r*stretch;\n"
        "\t\tfloat d = dot(rr,rr);\n"
        "\n"
        "\t\tif (d<md) {\n"
        "\t\t\tmc = c;\n"
        "\t\t\tmd = d;\n"
        "\t\t\tmr = r;\n"
        "\t\t\tmg = g;\n"
        "\t\t}\n"
        "\t}\n"
        "\n"
        "\tmd = 8.0;\n"
        "\tfor (int j=-2; j<=2; j++)\n"
        "\tfor (int i=-2; i<=2; i++) {\n"
        "\t\tvec2 g = mg + vec2(float(i),float(j));\n"
        "\t\tvec2 o = randomness*rand2(seed + mod(n + g + size, size));\n"
        "\t\tvec2 r = g + o - f;\n"
        "\t\tvec2 rr = (mr-r)*stretch;\n"
        "\t\tif (dot(rr,rr)>0.00001)\n"
        "\t   \t\tmd = min(md, dot(0.5*(mr+r)*stretch, normalize((r-mr)*stretch)));\n"
        "\t}\n"
        "\n"
        "\treturn vec3(md, mc+n);\n"
        "}\n"
        "\n"
        "vec4 voronoi(vec2 uv, vec2 size, vec2 stretch, float intensity, float randomness, float seed) {\n"
        "\tuv *= size;\n"
        "\tvec3 v = iq_voronoi(uv, size, stretch, randomness, rand2(vec2(seed, 1.0-seed)));\n"
        "\treturn vec4(v.yz, intensity*length((uv-v.yz)*stretch), v.x);\n"
        "}\n";
    d.code =
        "vec4 $(name_uv)_xyzw = voronoi($uv, vec2($scale_x, $scale_y), vec2($stretch_y, $stretch_x), $intensity, $randomness, $seed);";
    add_output(d, Value_type::grayscale, "$(name_uv)_xyzw.z"); // Nodes
    add_output(d, Value_type::grayscale, "$(name_uv)_xyzw.w"); // Borders
    add_output(d, Value_type::fill, "round(vec4(fract(($(name_uv)_xyzw.xy-1.0)/vec2($scale_x, $scale_y)), vec2(2.0)/vec2($scale_x, $scale_y))*4096.0)/4096.0"); // Fill
    return d;
}


// Bricks - ported from Material Maker bricks3.mmg (MIT).
auto build_bricks() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bricks";
    d.label    = "Bricks";
    d.category = "Patterns";
    add_input(d, "mortar_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_input(d, "round_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "pattern", "Pattern",
        {
            Enum_value{"Running Bond", "rb"},
            Enum_value{"English Bond", "rb2"},
            Enum_value{"Flemish Bond", "rb3"},
            Enum_value{"Herringbone", "hb"},
            Enum_value{"Basket Weave", "bw"},
            Enum_value{"Spanish Bond", "sb"}
        },
        0
    );
    add_float(d, "repeat", "Repeat", 1.0f, 1.0f, 8.0f, 1.0f);
    add_float(d, "rows", "Rows", 6.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "columns", "Columns", 3.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "row_offset", "Offset", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "round", "Round", 0.0f, 0.0f, 0.5f, 0.01f);
    add_float(d, "corner", "Corner", 0.3f, 0.0f, 0.5f, 0.01f);
    d.global =
        "vec4 brick(vec2 uv, vec2 bmin, vec2 bmax, float mortar, float round_radius, float bevel, float brick_height) {\n"
        "\tfloat color;\n"
        "\tvec2 size = bmax - bmin;\n"
        "\tfloat min_size = min(size.x, size.y);\n"
        "\n"
        "\tmortar *= brick_height;\n"
        "\tbevel *= brick_height;\n"
        "\tround_radius *= brick_height;\n"
        "\n"
        "\tvec2 center = 0.5*(bmin+bmax);\n"
        "\tvec2 d = abs(uv-center)-0.5*(size)+vec2(round_radius+mortar);\n"
        "\tcolor = length(max(d,vec2(0))) + min(max(d.x,d.y),0.0)-round_radius;\n"
        "\tcolor = clamp(-color/bevel, 0.0, 1.0);\n"
        "\tvec2 tiled_brick_pos = mod(bmin, vec2(1.0, 1.0));\n"
        "\treturn vec4(color, center, tiled_brick_pos.x+7.0*tiled_brick_pos.y);\n"
        "}\n"
        "\n"
        "vec4 brick_corner_bb(vec2 uv, vec2 bmin, vec2 bmax, float mortar, float corner, float brick_height) {\n"
        "\tvec2 center = 0.5*(bmin + bmax);\n"
        "\tvec2 size = bmax - bmin;\n"
        "\tfloat max_size = max(size.x, size.y);\n"
        "\tfloat min_size = min(size.x, size.y);\n"
        "\n"
        "\tmortar *= brick_height;\n"
        "\tcorner *= brick_height;\n"
        "\t\n"
        "\tvec2 corner1 = vec2(bmin + mortar);\n"
        "\tvec2 corner2 = vec2(bmax.x - mortar - corner, bmin.y + mortar);\n"
        "\tvec2 corner3 = vec2(bmin.x + mortar, bmax.y - mortar - corner);\n"
        "\tvec2 corner4 = vec2(bmax - mortar - corner);\n"
        "\tvec2 top = uv.x < center.x ? corner1 : corner2;\n"
        "\tvec2 bottom = uv.x < center.x ? corner3 : corner4;\n"
        "\tvec2 positions = uv.y < center.y ? top : bottom;\n"
        "\treturn vec4(round(fract(positions)*4096.0)/4096.0, corner, corner);\n"
        "}\n"
        "\n"
        "vec4 bricks_rb(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tcount *= repeat;\n"
        "\tfloat x_offset = offset*step(0.5, fract(uv.y*count.y*0.5));\n"
        "\tvec2 bmin = floor(vec2(uv.x*count.x-x_offset, uv.y*count.y));\n"
        "\tbmin.x += x_offset;\n"
        "\tbmin /= count;\n"
        "\treturn vec4(bmin, bmin+vec2(1.0)/count);\n"
        "}\n"
        "\n"
        "vec4 bricks_rb2(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tcount *= repeat;\n"
        "\tfloat x_offset = offset*step(0.5, fract(uv.y*count.y*0.5));\n"
        "\tcount.x = count.x*(1.0+step(0.5, fract(uv.y*count.y*0.5)));\n"
        "\tvec2 bmin = floor(vec2(uv.x*count.x-x_offset, uv.y*count.y));\n"
        "\tbmin.x += x_offset;\n"
        "\tbmin /= count;\n"
        "\treturn vec4(bmin, bmin+vec2(1.0)/count);\n"
        "}\n"
        "\n"
        "vec4 bricks_rb3(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tvec4 bb = bricks_rb(uv, count, repeat, offset);\n"
        "\t\n"
        "\tif ( (uv.x - bb.x) / (bb.z - bb.x) < 1.0/3.0) {\n"
        "\t\tbb.z = bb.x + (bb.z - bb.x) / 3.0;\n"
        "\t} else {\n"
        "\t\tbb.x = bb.x + (bb.z - bb.x) / 3.0;\n"
        "\t}\n"
        "\treturn bb;\n"
        "}\n"
        "\n"
        "vec4 bricks_hb(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tfloat pc = count.x+count.y;\n"
        "\tfloat c = pc*repeat;\n"
        "\tvec2 corner = floor(uv*c);\n"
        "\tfloat cdiff = mod(corner.x-corner.y, pc);\n"
        "\tif (cdiff < count.x) {\n"
        "\t\treturn vec4((corner-vec2(cdiff, 0.0))/c, (corner-vec2(cdiff, 0.0)+vec2(count.x, 1.0))/c);\n"
        "\t} else {\n"
        "\t\treturn vec4((corner-vec2(0.0, pc-cdiff-1.0))/c, (corner-vec2(0.0, pc-cdiff-1.0)+vec2(1.0, count.y))/c);\n"
        "\t}\n"
        "}\n"
        "\n"
        "vec4 bricks_bw(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tvec2 c = 2.0*count*repeat;\n"
        "\tfloat mc = max(c.x, c.y);\n"
        "\tvec2 corner1 = floor(uv*c);\n"
        "\tvec2 corner2 = count*floor(repeat*2.0*uv);\n"
        "\tfloat cdiff = mod(dot(floor(repeat*2.0*uv), vec2(1.0)), 2.0);\n"
        "\tvec2 corner;\n"
        "\tvec2 size;\n"
        "\tif (cdiff == 0.0) {\n"
        "\t\tcorner = vec2(corner1.x, corner2.y);\n"
        "\t\tsize = vec2(1.0, count.y);\n"
        "\t} else {\n"
        "\t\tcorner = vec2(corner2.x, corner1.y);\n"
        "\t\tsize = vec2(count.x, 1.0);\n"
        "\t}\n"
        "\treturn vec4(corner/c, (corner+size)/c);\n"
        "}\n"
        "\n"
        "vec4 bricks_sb(vec2 uv, vec2 count, float repeat, float offset) {\n"
        "\tvec2 c = (count+vec2(1.0)) * repeat;\n"
        "\tfloat mc = max(c.x, c.y);\n"
        "\tvec2 corner1 = floor(uv*c);\n"
        "\tvec2 corner2 = (count+vec2(1.0))*floor(repeat*uv);\n"
        "\tvec2 rcorner = corner1 - corner2;\n"
        "\tvec2 corner;\n"
        "\tvec2 size;\n"
        "\tif (rcorner.x == 0.0 && rcorner.y < count.y) {\n"
        "\t\tcorner = corner2;\n"
        "\t\tsize = vec2(1.0, count.y);\n"
        "\t} else if (rcorner.y == 0.0) {\n"
        "\t\tcorner = corner2+vec2(1.0, 0.0);\n"
        "\t\tsize = vec2(count.x, 1.0);\n"
        "\t} else if (rcorner.x == count.x) {\n"
        "\t\tcorner = corner2+vec2(count.x, 1.0);\n"
        "\t\tsize = vec2(1.0, count.y);\n"
        "\t} else if (rcorner.y == count.y) {\n"
        "\t\tcorner = corner2+vec2(0.0, count.y);\n"
        "\t\tsize = vec2(count.x, 1.0);\n"
        "\t} else {\n"
        "\t\tcorner = corner2+vec2(1.0);\n"
        "\t\tsize = vec2(count.x-1.0, count.y-1.0);\n"
        "\t}\n"
        "\treturn vec4(corner/c, (corner+size)/c);\n"
        "}";
    d.code =
        "vec4 $(name_uv)_rect = bricks_$pattern($uv, vec2($columns, $rows), $repeat, $row_offset);\n"
        "vec4 $(name_uv) = brick($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $round*$round_map($uv), max(0.001, $bevel*$bevel_map($uv)), 1.0 / $rows);";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Bricks pattern
    add_output(d, Value_type::fill, "round(vec4(fract($(name_uv)_rect.xy), $(name_uv)_rect.zw - $(name_uv)_rect.xy)*4096.0)/4096.0"); // Brick Fill
    add_output(d, Value_type::fill, "brick_corner_bb($uv, $(name_uv)_rect.xy, $(name_uv)_rect.zw, $mortar*$mortar_map($uv), $corner, 1.0 / $rows)"); // Corner Fill
    return d;
}


// Shape - ported from Material Maker shape.mmg (MIT).
auto build_shape() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "shape";
    d.label    = "Shape";
    d.category = "Generators";
    add_input(d, "radius_map", Value_type::grayscale, "1.0");
    add_input(d, "edge_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "shape", "Shape",
        {
            Enum_value{"Circle", "circle"},
            Enum_value{"Polygon", "polygon"},
            Enum_value{"Star", "star"},
            Enum_value{"Curved Star", "curved_star"},
            Enum_value{"Rays", "rays"}
        },
        1
    );
    add_float(d, "sides", "Sides", 6.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "radius", "Radius", 0.85f, 0.0f, 1.0f, 0.01f);
    add_float(d, "edge", "Edge", 0.1f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float shape_circle(vec2 uv, float sides, float size, float edge) {\n"
        "\tuv = 2.0*uv-1.0;\n"
        "\tedge = max(edge, 1.0e-8);\n"
        "\tfloat distance = length(uv);\n"
        "\treturn clamp((1.0-distance/size)/edge, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float shape_polygon(vec2 uv, float sides, float size, float edge) {\n"
        "\tuv = 2.0*uv-1.0;\n"
        "\tedge = max(edge, 1.0e-8);\n"
        "\tfloat angle = atan(uv.x, uv.y)+3.14159265359;\n"
        "\tfloat slice = 6.28318530718/sides;\n"
        "\treturn clamp((1.0-(cos(floor(0.5+angle/slice)*slice-angle)*length(uv))/size)/edge, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float shape_star(vec2 uv, float sides, float size, float edge) {\n"
        "\tuv = 2.0*uv-1.0;\n"
        "\tedge = max(edge, 1.0e-8);\n"
        "\tfloat angle = atan(uv.x, uv.y);\n"
        "\tfloat slice = 6.28318530718/sides;\n"
        "\treturn clamp((1.0-(cos(floor(angle*sides/6.28318530718-0.5+2.0*step(fract(angle*sides/6.28318530718), 0.5))*slice-angle)*length(uv))/size)/edge, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float shape_curved_star(vec2 uv, float sides, float size, float edge) {\n"
        "\tuv = 2.0*uv-1.0;\n"
        "\tedge = max(edge, 1.0e-8);\n"
        "\tfloat angle = 2.0*(atan(uv.x, uv.y)+3.14159265359);\n"
        "\tfloat slice = 6.28318530718/sides;\n"
        "\treturn clamp((1.0-cos(floor(0.5+0.5*angle/slice)*2.0*slice-angle)*length(uv)/size)/edge, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float shape_rays(vec2 uv, float sides, float size, float edge) {\n"
        "\tuv = 2.0*uv-1.0;\n"
        "\tedge = 0.5*max(edge, 1.0e-8)*size;\n"
        "\tfloat slice = 6.28318530718/sides;\n"
        "\tfloat angle = mod(atan(uv.x, uv.y)+3.14159265359, slice)/slice;\n"
        "\treturn clamp(min((size-angle)/edge, angle/edge), 0.0, 1.0);\n"
        "}\n"
        "\n";
    add_output(d, Value_type::grayscale, "shape_$(shape)($(uv), $(sides)+1.0e-5, $(radius)*$radius_map($uv), $(edge)*$edge_map($uv))"); // Output
    return d;
}


// ---------------------------------------------------------------------------
// Phase 4b generators / noise
// ---------------------------------------------------------------------------

// FBM Noise - ported from Material Maker fbm4.mmg (MIT).
auto build_fbm() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "fbm";
    d.label    = "FBM Noise";
    d.category = "Generators";
    add_input(d, "offset_in", Value_type::grayscale, "$offset");
    add_enum(
        d, "noise", "Noise",
        {
            Enum_value{"Value", "value"},
            Enum_value{"Perlin", "perlin"},
            Enum_value{"Simplex", "simplex"},
            Enum_value{"Cellular", "cellular"},
            Enum_value{"Cellular 2", "cellular2"},
            Enum_value{"Cellular 3", "cellular3"},
            Enum_value{"Cellular 4", "cellular4"},
            Enum_value{"Cellular 5", "cellular5"},
            Enum_value{"Cellular 6", "cellular6"},
            Enum_value{"Cellular 7", "cellular7"},
            Enum_value{"Cellular 8", "cellular8"},
            Enum_value{"Voronoise", "voronoise"},
            Enum_value{"Gabor", "gabor"}
        },
        9
    );
    add_float(d, "scale_x", "Scale X", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 2.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "folds", "Folds", 0.0f, 0.0f, 5.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 5.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "lacunarity", "Lacunarity", 2.0f, 1.0f, 8.0f, 1.0f);
    add_float(d, "offset", "Offset", 0.0f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float value_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat p00 = rand(mod(o, size));\n"
        "\tfloat p01 = rand(mod(o + vec2(0.0, 1.0), size));\n"
        "\tfloat p10 = rand(mod(o + vec2(1.0, 0.0), size));\n"
        "\tfloat p11 = rand(mod(o + vec2(1.0, 1.0), size));\n"
        "\tp00 = sin(p00 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp01 = sin(p01 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp10 = sin(p10 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tp11 = sin(p11 * 6.28318530718 + offset * 6.28318530718) / 2.0 + 0.5;\n"
        "\tvec2 t =  f * f * f * (f * (f * 6.0 - 15.0) + 10.0);\n"
        "\treturn mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float fbm_2d_value(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = value_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float perlin_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat a00 = rand(mod(o, size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a01 = rand(mod(o + vec2(0.0, 1.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a10 = rand(mod(o + vec2(1.0, 0.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tfloat a11 = rand(mod(o + vec2(1.0, 1.0), size)) * 6.28318530718 + offset * 6.28318530718;\n"
        "\tvec2 v00 = vec2(cos(a00), sin(a00));\n"
        "\tvec2 v01 = vec2(cos(a01), sin(a01));\n"
        "\tvec2 v10 = vec2(cos(a10), sin(a10));\n"
        "\tvec2 v11 = vec2(cos(a11), sin(a11));\n"
        "\tfloat p00 = dot(v00, f);\n"
        "\tfloat p01 = dot(v01, f - vec2(0.0, 1.0));\n"
        "\tfloat p10 = dot(v10, f - vec2(1.0, 0.0));\n"
        "\tfloat p11 = dot(v11, f - vec2(1.0, 1.0));\n"
        "\tvec2 t =  f * f * f * (f * (f * 6.0 - 15.0) + 10.0);\n"
        "\treturn 0.5 + mix(mix(p00, p10, t.x), mix(p01, p11, t.x), t.y);\n"
        "}\n"
        "\n"
        "float fbm_2d_perlin(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = perlin_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float perlinabs_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\treturn abs(2.0*perlin_noise_2d(coord, size, offset, seed)-1.0);\n"
        "}\n"
        "\n"
        "float fbm_2d_perlinabs(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = perlinabs_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float fbm_2d_mod289(float x) {\n"
        "\treturn x - floor(x * (1.0 / 289.0)) * 289.0;\n"
        "}\n"
        "\n"
        "float fbm_2d_permute(float x) {\n"
        "\treturn fbm_2d_mod289(((x * 34.0) + 1.0) * x);\n"
        "}\n"
        "\n"
        "vec2 fbm_2d_rgrad2(vec2 p, float rot, float seed) {\n"
        "\tfloat u = fbm_2d_permute(fbm_2d_permute(p.x) + p.y) * 0.0243902439 + rot; // Rotate by shift\n"
        "\tu = fract(u+seed) * 6.28318530718; // 2*pi\n"
        "\treturn vec2(cos(u), sin(u));\n"
        "}\n"
        "\n"
        "float simplex_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tcoord *= 2.0; // needed for it to tile\n"
        "\tcoord += rand2(vec2(seed, 1.0-seed)) + size;\n"
        "\tsize *= 2.0; // needed for it to tile\n"
        "\tcoord.y += 0.001;\n"
        "\tvec2 uv = vec2(coord.x + coord.y*0.5, coord.y);\n"
        "\tvec2 i0 = floor(uv);\n"
        "\tvec2 f0 = fract(uv);\n"
        "\tvec2 i1 = (f0.x > f0.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);\n"
        "\tvec2 p0 = vec2(i0.x - i0.y * 0.5, i0.y);\n"
        "\tvec2 p1 = vec2(p0.x + i1.x - i1.y * 0.5, p0.y + i1.y);\n"
        "\tvec2 p2 = vec2(p0.x + 0.5, p0.y + 1.0);\n"
        "\ti1 = i0 + i1;\n"
        "\tvec2 i2 = i0 + vec2(1.0, 1.0);\n"
        "\tvec2 d0 = coord - p0;\n"
        "\tvec2 d1 = coord - p1;\n"
        "\tvec2 d2 = coord - p2;\n"
        "\tvec3 xw = mod(vec3(p0.x, p1.x, p2.x), size.x);\n"
        "\tvec3 yw = mod(vec3(p0.y, p1.y, p2.y), size.y);\n"
        "\tvec3 iuw = xw + 0.5 * yw;\n"
        "\tvec3 ivw = yw;\n"
        "\tvec2 g0 = fbm_2d_rgrad2(vec2(iuw.x, ivw.x), offset, seed);\n"
        "\tvec2 g1 = fbm_2d_rgrad2(vec2(iuw.y, ivw.y), offset, seed);\n"
        "\tvec2 g2 = fbm_2d_rgrad2(vec2(iuw.z, ivw.z), offset, seed);\n"
        "\tvec3 w = vec3(dot(g0, d0), dot(g1, d1), dot(g2, d2));\n"
        "\tvec3 t = 0.8 - vec3(dot(d0, d0), dot(d1, d1), dot(d2, d2));\n"
        "\tt = max(t, vec3(0.0));\n"
        "\tvec3 t2 = t * t;\n"
        "\tvec3 t4 = t2 * t2;\n"
        "\tfloat n = dot(t4, w);\n"
        "\treturn 0.5 + 5.5 * n;\n"
        "}\n"
        "\n"
        "float fbm_2d_simplex(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = simplex_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode =  0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718 * node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = length(diff);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular2_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = length(diff);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular2(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular2_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular3_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = abs((diff).x) + abs((diff).y);\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular3(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular3_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular4_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = abs((diff).x) + abs((diff).y);\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular4(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular4_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular5_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.5 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = max(abs((diff).x), abs((diff).y));\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular5(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular5_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular6_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tfloat dist = max(abs((diff).x), abs((diff).y));\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular6(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular6_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular7_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tconst float s3 = 0.866025;\n"
        "\t\t\tvec3 t = vec3(dot(diff, vec2(0,-1)), dot(diff, vec2(s3, 0.5)), dot(diff, vec2(-s3, 0.5)));\n"
        "\t\t\tfloat dist = max(t.x, max(t.y, t.z));\n"
        "\t\t\tmin_dist = min(min_dist, dist);\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular7(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular7_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "float cellular8_noise_2d(vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 o = floor(coord)+rand2(vec2(seed, 1.0-seed))+size;\n"
        "\tvec2 f = fract(coord);\n"
        "\tfloat min_dist1 = 2.0;\n"
        "\tfloat min_dist2 = 2.0;\n"
        "\tfor(float x = -1.0; x <= 1.0; x++) {\n"
        "\t\tfor(float y = -1.0; y <= 1.0; y++) {\n"
        "\t\t\tvec2 neighbor = vec2(float(x),float(y));\n"
        "\t\t\tvec2 node = rand2(mod(o + vec2(x, y), size)) + vec2(x, y);\n"
        "\t\t\tnode = 0.5 + 0.25 * sin(offset * 6.28318530718 + 6.28318530718*node);\n"
        "\t\t\tvec2 diff = neighbor + node - f;\n"
        "\t\t\tconst float s3 = 0.866025;\n"
        "\t\t\tvec3 t = vec3(dot(diff, vec2(0,-1)), dot(diff, vec2(s3, 0.5)), dot(diff, vec2(-s3, 0.5)));\n"
        "\t\t\tfloat dist = max(t.x, max(t.y, t.z));\n"
        "\t\t\tif (min_dist1 > dist) {\n"
        "\t\t\t\tmin_dist2 = min_dist1;\n"
        "\t\t\t\tmin_dist1 = dist;\n"
        "\t\t\t} else if (min_dist2 > dist) {\n"
        "\t\t\t\tmin_dist2 = dist;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\treturn min_dist2-min_dist1;\n"
        "}\n"
        "\n"
        "float fbm_2d_cellular8(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = cellular8_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "// MIT License Inigo Quilez - https://www.shadertoy.com/view/Xd23Dh\n"
        "float voronoise_noise_2d( vec2 coord, vec2 size, float offset, float seed) {\n"
        "\tvec2 i = floor(coord) + rand2(vec2(seed, 1.0-seed)) + size;\n"
        "\tvec2 f = fract(coord);\n"
        "\t\n"
        "\tvec2 a = vec2(0.0);\n"
        "\t\n"
        "\t// At offset 0 a point stays in its cell: of the outer cells one side alone is in reach.\n" // Material Maker visits all 5 x 5
        "\tbool in_cell = (offset == 0.0);\n"
        "\tint count = in_cell ? 4 : 5;\n"
        "\tvec2 first = vec2((in_cell && (f.x >= 0.5)) ? -1.0 : -2.0, (in_cell && (f.y >= 0.5)) ? -1.0 : -2.0);\n"
        "\tfor( int y=0; y<count; y++ ) {\n"
        "\t\tfor( int x=0; x<count; x++ ) {\n"
        "\t\t\tvec2  g = first + vec2( float(x), float(y) );\n"
        "\t\t\tvec3  o = rand3( mod(i + g, size) + vec2(seed) );\n"
        "\t\t\to.xy += 0.25 * sin(offset * 6.28318530718 + 6.28318530718*o.xy);\n"
        "\t\t\tvec2  d = g - f + o.xy;\n"
        "\t\t\tfloat w = 1.0-smoothstep(0.0, 1.414, length(d));\n"
        "\t\t\ta += vec2(o.z*w,w);\n"
        "\t\t}\n"
        "\t}\n"
        "\t\n"
        "\treturn a.x/a.y;\n"
        "}\n"
        "\n"
        "float fbm_2d_voronoise(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = voronoise_noise_2d(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}\n"
        "\n"
        "// MIT License Inigo Quilez - https://www.shadertoy.com/view/clGyWm\n"
        "float gabor(vec2 p, vec2 size, float offset, float seed)\n"
        "{\n"
        "\tvec2  ip = floor(p);\n"
        "\tvec2  fp = fract(p);\n"
        "\t\n"
        "\tconst float fr = 6.28318530718;\n"
        "\tconst float fa = 4.0;\n"
        "\n"
        "\tfloat av = 0.0;\n"
        "\tfloat at = 0.0;\n"
        "\tfor( float j = -2.0; j <= 2.0; j++ )\n"
        "\tfor( float i = -2.0; i <= 2.0; i++ )\n"
        "\t{\n"
        "\t\tvec2 o = vec2( i, j );\n"
        "\t\tvec2 h = rand2(seed + mod(ip + o + size, size));\n"
        "\t\tvec2 r = fp - (o+h);\n"
        "\n"
        "\t\tvec2 kd = -1.0 + 2.0 * rand2(seed+ mod(ip + o + vec2(11.0, 31.0) + size, size));\n"
        "\t\tvec2 k = normalize(length(kd) > 0.0 ? kd : vec2(1.0));\n"
        "\n"
        "\t\tfloat d = dot(r, r);\n"
        "\t\tfloat l = dot(r, k);\n"
        "\t\tfloat w = exp(-fa * d);\n"
        "\t\tvec2 cs = vec2( cos(fr*l+(offset+seed)*6.28318530718), sin(fr*l+(offset+seed)*6.28318530718) );\n"
        "\t\t\n"
        "\t\tav += w*cs.x;\n"
        "\t\tat += w;\n"
        "\t}\n"
        "\treturn av / at * 0.5 + 0.5;\n"
        "}\n"
        "\n"
        "float fbm_2d_gabor(vec2 coord, vec2 size, int folds, int octaves, float persistence, float lacunarity, float offset, float seed) {\n"
        "\tfloat normalize_factor = 0.0;\n"
        "\tfloat value = 0.0;\n"
        "\tfloat scale = 1.0;\n"
        "\tfor (int i = 0; i < octaves; i++) {\n"
        "\t\tfloat noise = gabor(coord*size, size, offset, seed+float(i));\n"
        "\t\tfor (int f = 0; f < folds; ++f) {\n"
        "\t\t\tnoise = abs(2.0*noise-1.0);\n"
        "\t\t}\n"
        "\t\tvalue += noise * scale;\n"
        "\t\tnormalize_factor += scale;\n"
        "\t\tsize *= lacunarity;\n"
        "\t\tscale *= persistence;\n"
        "\t}\n"
        "\treturn value / normalize_factor;\n"
        "}";
    add_output(d, Value_type::grayscale, "fbm_2d_$noise($(uv), vec2($(scale_x), $(scale_y)), int($(folds)), int($(iterations)), $(persistence), $(lacunarity), $offset_in($uv), $(seed))"); // Output
    return d;
}


// Noise - ported from Material Maker noise2.mmg (MIT).
auto build_noise() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "noise";
    d.label    = "Noise";
    d.category = "Generators";
    add_input(d, "density_in", Value_type::grayscale, "$density");
    add_size(d, "size", "Grid Size", 2, 12, 4);
    add_float(d, "density", "Density", 0.5f, 0.0f, 1.0f, 0.01f);
    d.code =
        "vec2 $(name_uv)_uv = floor($uv*$size);";
    add_output(d, Value_type::grayscale, "step(rand($(name_uv)_uv+vec2($seed)), $density_in($(name_uv)_uv))"); // Output
    return d;
}


// Color noise (random per-cell colors) - ported from Material Maker
// color_noise.mmg (MIT).
auto build_color_noise() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "color_noise";
    d.label    = "Color Noise";
    d.category = "Generators";
    d.global =
        "vec3 color_dots(vec2 uv, float size, float seed) {\n"
        "    vec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "    uv /= size;\n"
        "    vec2 point_pos = floor(uv)+vec2(0.5);\n"
        "    return rand3(seed2+point_pos);\n"
        "}\n";
    add_size(d, "size", "Grid Size", 2, 12, 4);
    add_output(d, Value_type::rgb, "color_dots($uv, 1.0/$size, $seed)");
    return d;
}


// Uniform Greyscale - ported from Material Maker uniform_greyscale.mmg (MIT).
// The grayscale counterpart of the existing uniform color node.
auto build_uniform_greyscale() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "uniform_greyscale";
    d.label    = "Float";
    d.category = "Values";
    add_float(d, "color", "Value", 0.5f, 0.0f, 1.0f, 0.01f);
    add_output(d, Value_type::grayscale, "$color");
    return d;
}


// ---------------------------------------------------------------------------
// Noise variants
//
// Ported from Material Maker voronoi_triangle.mmg, wavelet_noise.mmg,
// noise_anisotropic.mmg, noise_white.mmg, perlin_color.mmg and shard_fbm.mmg
// (MIT); shard_fbm's core is adapted from https://www.shadertoy.com/view/dlKyWw
// by @ENDESGA.
//
// Symbols Material Maker gives generic names are prefixed here, because erhe
// deduplicates globals by exact string match: a bare "hash", "vmax",
// "cellPoint" or "s3" would sooner or later be defined by a second descriptor
// and emitted twice, failing to link only when both nodes share a graph (see
// the Transform family note). shard_fbm's hash -> shard_hash, and
// voronoi_triangle's helpers -> tri_*.
//
// Not ported:
// - voronoi2: its global, inline code and parameters are byte identical to
//   voronoi.mmg, which the existing voronoi node already is. Its only
//   difference is a "fill" output needing the Fill family's iterate-buffer
//   machinery, so porting it would add a duplicate node and a
//   double-definition hazard for no capability.
// - clouds_noise, directional_noise, crystal: compound nodes with no
//   shader_model of their own.
// - fbm2 / fbm3 / fbm4: 13-17 KB of near-duplicate basis libraries. What is
//   worth having is their extra bases (simplex, cellular3..8, voronoise,
//   gabor), which belong as added values on the existing fbm node's enum
//   rather than as three more nodes.
// ---------------------------------------------------------------------------

// Voronoi (triangle) - ported from Material Maker voronoi_triangle.mmg (MIT).
// Triangular-cell Voronoi, with distance, border, cell-color, UV and normal
// outputs.
auto build_voronoi_triangle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "voronoi_triangle";
    d.label    = "Voronoi Triangle";
    d.category = "Generators";
    d.global =
        "// Based on https://www.shadertoy.com/view/ss3fW4\n"
        "const float tri_s3 = 0.866025;\n"
        "\n"
        "vec3 tri_sd_edges(vec2 p) {\n"
        "    return vec3(\n"
        "        dot(p, vec2(0,-1)),\n"
        "        dot(p, vec2(tri_s3, 0.5)),\n"
        "        dot(p, vec2(-tri_s3, 0.5))\n"
        "    );\n"
        "}\n"
        "\n"
        "float tri_sd(vec2 p) {\n"
        "    vec3 t = tri_sd_edges(p);\n"
        "    return max(t.x, max(t.y, t.z));\n"
        "}\n"
        "\n"
        "vec3 tri_primary_axis(vec3 p) {\n"
        "    vec3 a = abs(p);\n"
        "    return (1.0-step(a.xyz, a.yzx))*step(a.zxy, a.xyz)*sign(p);\n"
        "}\n"
        "\n"
        "vec3 tri_sdg_border(vec2 pt1, vec2 pt2) {\n"
        "    vec3 tbRel = tri_sd_edges(pt2 - pt1);\n"
        "    vec3 axis = tri_primary_axis(tbRel);\n"
        "\n"
        "    vec2 gA = vec2(0,-1);\n"
        "    vec2 gB = vec2(tri_s3, 0.5);\n"
        "    vec2 gC = vec2(-tri_s3, 0.5);\n"
        "\n"
        "    vec2 norA = gC * axis.x + gA * axis.y + gB * axis.z;\n"
        "    vec2 norB = gB * -axis.x + gC * -axis.y + gA * -axis.z;\n"
        "\n"
        "    vec2 dir = gA * axis.x + gB * axis.y + gC * axis.z;\n"
        "    vec2 corner = dir * dot(dir, pt1 - pt2) * 2.0/3.0;\n"
        "\n"
        "    mat2 r90 = mat2(vec2(0.0,-1.0),vec2(1.0,0.0));\n"
        "\n"
        "    bool isEdge = axis.x + axis.y + axis.z < 0.0;\n"
        "\n"
        "    if (isEdge) {\n"
        "        corner = pt2 + corner;\n"
        "        vec2 ca = corner + min(0.0, dot(corner, -norA)) * norA;\n"
        "        vec2 cb = corner + max(0.0, dot(corner, -norB)) * norB;\n"
        "        float side = step(dot(corner, dir * r90), 0.0);\n"
        "        corner = mix(cb, ca, side);\n"
        "    } else {\n"
        "        corner = pt1 - corner;\n"
        "        vec2 ca = corner + max(0.0, dot(corner, -norA)) * norA;\n"
        "        vec2 cb = corner + min(0.0, dot(corner, -norB)) * norB;\n"
        "        float side = step(dot(corner, dir * r90), 0.0);\n"
        "        corner = mix(ca, cb, side);\n"
        "    }\n"
        "\n"
        "    vec2 nor = normalize(corner);\n"
        "    float d = length(corner);\n"
        "    return vec3(abs(d), nor);\n"
        "}\n"
        "\n"
        "float tri_vmax(vec3 v) { return max(v.x, max(v.y, v.z)); }\n"
        "\n"
        "vec4 tri_cell_point(vec2 n, vec2 f, vec2 cell, float r, float seed, vec2 s, vec2 st) {\n"
        "    vec2 coord = n + cell;\n"
        "    vec2 o = r*rand2(seed + mod(n + cell + s, s));\n"
        "    vec2 point = cell + o - f;\n"
        "    point *= st;\n"
        "    return vec4(point, coord);\n"
        "}\n"
        "\n"
        "vec2 tri_coord(vec2 x, vec2 s, vec2 st, float r, float seed) {\n"
        "    vec2 n = floor(x);\n"
        "    vec2 f = fract(x);\n"
        "\n"
        "    vec2 closestCoord;\n"
        "\n"
        "    const int reach = 2;\n"
        "    float closestDist = 8.0;\n"
        "    for( int j = -reach; j <= reach; j++ )\n"
        "    for( int i = -reach; i <= reach; i++ )\n"
        "    {\n"
        "        vec2 cell = vec2(float(i), float(j));\n"
        "        vec4 point = tri_cell_point(n,f,cell,r,seed,s,st);\n"
        "\n"
        "        float dist = tri_vmax(tri_sd_edges(point.xy));\n"
        "\n"
        "        if( tri_vmax(tri_sd_edges(point.xy)) < closestDist )\n"
        "        {\n"
        "            closestDist = dist;\n"
        "            closestCoord = point.zw;\n"
        "        }\n"
        "    }\n"
        "    return closestCoord;\n"
        "}\n"
        "\n"
        "mat3 tri_voronoi( vec2 x, vec2 s, vec2 st, float r, float seed) {\n"
        "    x *= s;\n"
        "    vec2 n = floor(x);\n"
        "    vec2 f = fract(x);\n"
        "\n"
        "    vec2 closestCell, closestPoint, nor;\n"
        "\n"
        "    const int reach = 3;\n"
        "    float closestDist = 8.0;\n"
        "\n"
        "    for( int j = -reach; j <= reach; j++ )\n"
        "    for( int i = -reach; i <= reach; i++ )\n"
        "    {\n"
        "        vec2 cell = vec2(float(i), float(j));\n"
        "        vec2 point = tri_cell_point(n,f,cell,r,seed,s,st).xy;\n"
        "\n"
        "        float dist = tri_sd(point);\n"
        "\n"
        "        if( dist < closestDist )\n"
        "        {\n"
        "            closestDist = dist;\n"
        "            closestPoint = point;\n"
        "            closestCell = cell;\n"
        "        }\n"
        "    }\n"
        "\n"
        "    closestDist = 8.0;\n"
        "    for( int j = -reach-1; j <= reach+1; j++ )\n"
        "    for( int i = -reach-1; i <= reach+1; i++ )\n"
        "    {\n"
        "        vec2 cell = closestCell + vec2(float(i), float(j));\n"
        "        vec2 coord = n + cell;\n"
        "            vec2 o = r*rand2(seed + mod(n + cell + s, s));\n"
        "            vec2 point = cell + o - f;\n"
        "        point *= st;\n"
        "\n"
        "        float dist = tri_sd(closestPoint - point);\n"
        "\n"
        "        if( dist > 0.00001 ) {\n"
        "            vec3 sdg = tri_sdg_border(closestPoint, point);\n"
        "            if (sdg.x < closestDist) {\n"
        "                closestDist = sdg.x;\n"
        "                nor = sdg.zy;\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "\n"
        "    return mat3(\n"
        "        vec3(closestDist,closestPoint),\n"
        "        vec3(nor,0),\n"
        "        vec3(tri_coord(x,s,st,r,seed),0));\n"
        "}\n";
    add_float(d, "scale_x",    "Scale X",    4.0f,  1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y",    "Scale Y",    4.0f,  1.0f, 32.0f, 1.0f);
    add_float(d, "stretch_x",  "Stretch X",  1.0f,  0.0f,  1.0f, 0.01f);
    add_float(d, "stretch_y",  "Stretch Y",  1.0f,  0.0f,  1.0f, 0.01f);
    add_float(d, "randomness", "Randomness", 0.85f, 0.0f,  1.0f, 0.01f);
    d.code =
        "mat3 $(name_uv)_m3 = tri_voronoi($uv, vec2($scale_x, $scale_y), vec2($stretch_y,$stretch_x), $randomness, $seed);\n";
    add_output(d, Value_type::grayscale, "length($(name_uv)_m3[0].yz)");
    add_output(d, Value_type::grayscale, "$(name_uv)_m3[0].x");
    add_output(d, Value_type::rgb,       "rand3(floor(fract($(name_uv)_m3[2].xy/vec2($scale_x,$scale_y))*vec2($scale_x,$scale_y)))");
    add_output(d, Value_type::rgb,       "vec3(-$(name_uv)_m3[0].yz*0.5+0.5,rand(fract($(name_uv)_m3[2].xy/vec2($scale_x,$scale_y))))");
    add_output(d, Value_type::rgb,       "vec3(0.5)+0.5*normalize(vec3(vec2(-$(name_uv)_m3[1].y,-$(name_uv)_m3[1].x), -1.0))");
    return d;
}


// Wavelet Noise - ported from Material Maker wavelet_noise2.mmg (MIT).
auto build_wavelet_noise() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "wavelet_noise";
    d.label    = "Wavelet Noise";
    d.category = "Generators";
    add_enum(
        d, "type", "Type",
        {
            Enum_value{"Add 1", "1"},
            Enum_value{"Add 2", "2"},
            Enum_value{"Add 3", "3"},
            Enum_value{"Mult 2", "-2"},
            Enum_value{"Mult 3", "-3"}
        },
        0
    );
    add_float(d, "scale_x", "Scale X", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y", "Scale Y", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "iterations", "Iterations", 3.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "frequency", "Frequency", 2.0f, 0.0f, 2.0f, 0.01f);
    add_float(d, "offset", "Offset", 0.0f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float wavelet(vec2 uv, vec2 size, float s, float frequency, float offset) {\n"
        "\tuv = mod(uv, size);\n"
        "\tvec2 seed = fract(floor(uv)*0.1236754+vec2(s));\n"
        "\tuv = fract(uv);\n"
        "\tvec2 ruv = uv-0.5;\n"
        "\tfloat a = rand(seed)*6.28;\n"
        "\tfloat ca = cos(a);\n"
        "\tfloat sa = sin(a);\n"
        "\truv = vec2(ca*ruv.x + sa*ruv.y, -sa*ruv.x + ca*ruv.y);\n"
        "\treturn (0.5*sin(ruv.x*6.28*frequency+offset)+0.5)*max(0.0, 1.0-2.0*length(uv-vec2(0.5)));\n"
        "}\n"
        "\n"
        "float wavelet_noise(vec2 uv, vec2 size, int iterations, float persistence, float seed, float frequency, float offset, float type) {\n"
        "\tfloat rv = 0.0;\n"
        "\tfloat acc = 0.0;\n"
        "\tvec2 seed2 = rand2(vec2(seed));\n"
        "\tvec2 local_uv = uv * size;\n"
        "\tfloat q = 1.0;\n"
        "\tfor (int i = 0; i < iterations; ++i) {\n"
        "\t\trv += q*wavelet(local_uv, size, seed, frequency, offset * 6.28318530718);\n"
        "\t\trv += q*wavelet(local_uv+vec2(0.5), size, seed+0.1, frequency, offset * 6.28318530718);\n"
        "\t\tacc += q;\n"
        "\t\tif (type > 0.0) {\n"
        "\t\t\tlocal_uv += type*uv;\n"
        "\t\t\tsize += vec2(type);\n"
        "\t\t} else {\n"
        "\t\t\tlocal_uv *= -type;\n"
        "\t\t\tsize *= -type;\n"
        "\t\t}\n"
        "\t\tlocal_uv += seed2; \n"
        "\t\tseed2 = rand2(seed2);\n"
        "\t\tq *= persistence;\n"
        "\t\tseed += 0.1;\n"
        "\t}\n"
        "\treturn rv / acc;\n"
        "}";
    add_output(d, Value_type::grayscale, "wavelet_noise($(uv), vec2($(scale_x), $(scale_y)), int($(iterations)), $(persistence), $(seed), $frequency, $offset, $type)"); // Output
    return d;
}


// Anisotropic noise - ported from Material Maker noise_anisotropic.mmg (MIT).
// Rows of value noise stretched along x, for brushed-metal style looks.
auto build_noise_anisotropic() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "noise_anisotropic";
    d.label    = "Anisotropic Noise";
    d.category = "Generators";
    d.global =
        "float anisotropic(vec2 uv, vec2 size, float seed, float smoothness, float interpolation) {\n"
        "    vec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "\n"
        "    vec2 xy = floor(uv*size);\n"
        "    vec2 offset = vec2(rand(seed2 + xy.y), 0.0);\n"
        "    vec2 xy_offset = floor(uv * size + offset );\n"
        "    float f0 = rand(seed2+mod(xy_offset, size));\n"
        "    float f1 = rand(seed2+mod(xy_offset+vec2(1.0, 0.0), size));\n"
        "    float mixer = clamp( (fract(uv.x*size.x+offset.x) -.5) / smoothness + 0.5, 0.0, 1.0 );\n"
        "    float smooth_mix = smoothstep(0.0, 1.0, mixer);\n"
        "    float linear = mix(f0, f1, mixer);\n"
        "    float smoothed = mix(f0, f1, smooth_mix);\n"
        "\n"
        "    return mix(linear, smoothed, interpolation);\n"
        "}\n";
    add_float(d, "scale_x",       "Scale X",         4.0f, 1.0f,   32.0f, 1.0f);
    add_float(d, "scale_y",       "Scale Y",       256.0f, 1.0f, 1024.0f, 1.0f);
    add_float(d, "smoothness",    "Smoothness",      1.0f, 0.0f,    1.0f, 0.01f);
    add_float(d, "interpolation", "Interpolation",   1.0f, 0.0f,    1.0f, 0.01f);
    add_output(
        d, Value_type::grayscale,
        "anisotropic($uv, vec2($scale_x, $scale_y), $seed, $smoothness, $interpolation)"
    );
    return d;
}


// White noise - ported from Material Maker noise_white.mmg (MIT). Material
// Maker wraps the call in a per-node instance helper; with one call site the
// wrapper carries no benefit, so the call is written directly.
auto build_noise_white() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "noise_white";
    d.label    = "White Noise";
    d.category = "Generators";
    d.global =
        "float white_noise(vec2 uv, float size, float seed) {\n"
        "    vec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "    uv /= size;\n"
        "    vec2 point_pos = floor(uv)+vec2(0.5);\n"
        "    float color = rand(seed2+point_pos);\n"
        "    return color;\n"
        "}\n";
    add_size(d, "size", "Grid Size", 2, 12, 11);
    add_output(d, Value_type::grayscale, "white_noise($uv, 1.0/$size, $seed)");
    return d;
}


// Perlin color - ported from Material Maker perlin_color.mmg (MIT). The rgb
// sibling of the existing perlin node (it interpolates rand3 instead of rand),
// filling the gap noted against `perlin` in the node comparison table.
auto build_perlin_color() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "perlin_color";
    d.label    = "Perlin Color";
    d.category = "Generators";
    d.global =
        "vec3 perlin_color(vec2 uv, vec2 size, int iterations, float persistence, float seed) {\n"
        "    vec2 seed2 = rand2(vec2(seed, 1.0-seed));\n"
        "    vec3 rv = vec3(0.0);\n"
        "    float coef = 1.0;\n"
        "    float acc = 0.0;\n"
        "    for (int i = 0; i < iterations; ++i) {\n"
        "        vec2 step = vec2(1.0)/size;\n"
        "        vec2 xy = floor(uv*size);\n"
        "        vec3 f0 = rand3(seed2+mod(xy, size));\n"
        "        vec3 f1 = rand3(seed2+mod(xy+vec2(1.0, 0.0), size));\n"
        "        vec3 f2 = rand3(seed2+mod(xy+vec2(0.0, 1.0), size));\n"
        "        vec3 f3 = rand3(seed2+mod(xy+vec2(1.0, 1.0), size));\n"
        "        vec2 mixval = smoothstep(0.0, 1.0, fract(uv*size));\n"
        "        rv += coef * mix(mix(f0, f1, mixval.x), mix(f2, f3, mixval.x), mixval.y);\n"
        "        acc += coef;\n"
        "        size *= 2.0;\n"
        "        coef *= persistence;\n"
        "    }\n"
        "\n"
        "    return rv / acc;\n"
        "}\n";
    add_float(d, "scale_x",     "Scale X",     4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "scale_y",     "Scale Y",     4.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "iterations",  "Octaves",     3.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "persistence", "Persistence", 0.5f, 0.0f,  1.0f, 0.05f);
    add_output(
        d, Value_type::rgb,
        "perlin_color($uv, vec2($scale_x, $scale_y), int($iterations), $persistence, $seed)"
    );
    return d;
}


// Shard FBM - ported from Material Maker shard_fbm.mmg (MIT), whose core is
// adapted from https://www.shadertoy.com/view/dlKyWw by @ENDESGA. Both map
// inputs default to their matching parameter, as in Material Maker.
//
// Two fixes against the .mmg: its output calls pow(2, ...) with an int literal.
// Godot's compiler accepts that; glslang is stricter about pow's genType
// arguments, so it is written pow(2.0, ...).
auto build_shard_fbm() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "shard_fbm";
    d.label    = "Shard FBM";
    d.category = "Generators";
    d.global =
        "// Adapted from https://www.shadertoy.com/view/dlKyWw by @ENDESGA\n"
        "\n"
        "vec3 shard_hash(vec3 p)\n"
        "{\n"
        "    p = vec3(dot(p, vec3(127.1, 311.7, 74.7)), dot(p, vec3(269.5,183.3,246.1)), dot(p, vec3(113.5, 271.9, 124.6)));\n"
        "    p = fract(sin(p) * 43758.5453123);\n"
        "    return p;\n"
        "}\n"
        "\n"
        "float shard_noise(vec3 p, vec3 size, float sharpness, float seed) {\n"
        "    vec3 ip = floor(p);\n"
        "    vec3 fp = fract(p);\n"
        "\n"
        "    float v = 0.0, t = 0.0;\n"
        "\n"
        "    for (int z = -1; z <= 1; z++) {\n"
        "        for (int y = -2; y <= 2; y++) {\n"
        "            for (int x = -2; x <= 2; x++) {\n"
        "\n"
        "                vec3 o = vec3(float(x), float(y), float(z));\n"
        "                vec3 io = mod(ip + o, size);\n"
        "                vec3 h = shard_hash(io + seed);\n"
        "                vec3 r = fp - (o + h);\n"
        "\n"
        "                float w = exp2(-6.283185*dot(r, r));\n"
        "                // tanh deconstruction and optimization by @Xor\n"
        "                float s = sharpness * dot(r, shard_hash(io + vec3(11, 31, 47)) - 0.5);\n"
        "                v += w * s*inversesqrt(1.0+s*s);\n"
        "                t += w;\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    return ((v / t) * 0.5) + 0.5;\n"
        "}\n"
        "\n"
        "float fbm_shard(vec3 coord, vec3 size, int folds, int octaves, float persistence, float sharpness, float seed) {\n"
        "    float normalize_factor = 0.0;\n"
        "    float value = 0.0;\n"
        "    float scale = 1.0;\n"
        "    for (int i = 0; i < octaves; i++) {\n"
        "        float noise = shard_noise(coord*size, size, sharpness, seed);\n"
        "        for (int f = 0; f < folds; ++f) {\n"
        "            noise = abs(2.0*noise-1.0);\n"
        "        }\n"
        "        value += noise * scale;\n"
        "        normalize_factor += scale;\n"
        "        size *= 2.0;\n"
        "        scale *= persistence;\n"
        "    }\n"
        "    return value / normalize_factor;\n"
        "}\n";
    add_input(d, "sharp_in",  Value_type::grayscale, "$sharp");
    add_input(d, "offset_in", Value_type::grayscale, "$off");
    add_float(d, "sharp",  "Sharpness",   0.7f, 0.0f,  1.0f, 0.01f);
    add_float(d, "sx",     "Scale X",     7.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "sy",     "Scale Y",     7.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "folds",  "Folds",       0.0f, 0.0f,  5.0f, 1.0f);
    add_float(d, "iter",   "Octaves",     4.0f, 1.0f,  8.0f, 1.0f);
    add_float(d, "per",    "Persistence", 0.5f, 0.0f,  1.0f, 0.01f);
    add_float(d, "off",    "Offset",      0.0f, 0.0f,  1.0f, 0.01f);
    add_output(
        d, Value_type::grayscale,
        "fbm_shard(vec3($uv, $offset_in($uv)), vec3($sx, $sy, 1.0), int($folds), int($iter), $per, "
        "pow(2.0, $sharp_in($uv)*$sharp*8.0), $seed)"
    );
    return d;
}

// Curve - ported from Material Maker curve.mmg as bezier_curve (MIT).
auto build_bezier_curve() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "bezier_curve";
    d.label    = "Bezier Curve";
    d.category = "Generators";
    add_input(d, "in", Value_type::rgba, "vec4(vec3(step(abs($uv.y-0.5), 0.4999)), 1.0)");
    add_float(d, "ax", "AX", -0.4f, -0.5f, 0.5f, 0.01f);
    add_float(d, "ay", "AY", -0.3f, -0.5f, 0.5f, 0.01f);
    add_float(d, "bx", "BX", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "by", "BY", 0.5f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cx", "CX", 0.4f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "CY", -0.3f, -0.5f, 0.5f, 0.01f);
    add_float(d, "width", "Width", 0.05f, 0.0f, 0.5f, 0.01f);
    add_float(d, "repeat", "Repeat", 1.0f, 1.0f, 16.0f, 1.0f);
    d.includes = {&mm_include_curve()};
    d.code =
        "vec2 $(name_uv)_bezier = sdBezier($uv, vec2($ax+0.5, $ay+0.5), vec2($bx+0.5, $by+0.5), vec2($cx+0.5, $cy+0.5));\n"
        "vec2 $(name_uv)_uv = vec2($(name_uv)_bezier.x, $(name_uv)_bezier.y/$width+0.5);\n"
        "vec2 $(name_uv)_uvtest = step(vec2(0.5), abs($(name_uv)_uv-vec2(0.5)));\n"
        "$(name_uv)_uv = mix(vec2(fract($repeat*$(name_uv)_uv.x), $(name_uv)_uv.y), vec2(0.0), max($(name_uv)_uvtest.x, $(name_uv)_uvtest.y));\n";
    add_output(d, Value_type::rgba, "$in($(name_uv)_uv)"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_generators(Texture_node_registry& registry)
{
    registry.add(build_uniform(), Palette_visibility::visible, "generators");
    registry.add(build_perlin(), Palette_visibility::visible, "generators");
    registry.add(build_voronoi(), Palette_visibility::visible, "generators");
    registry.add(build_bricks(), Palette_visibility::visible, "generators");
    registry.add(build_shape(), Palette_visibility::visible, "generators");
    registry.add(build_fbm(), Palette_visibility::visible, "generators");
    registry.add(build_noise(), Palette_visibility::visible, "generators");
    registry.add(build_color_noise(), Palette_visibility::visible, "generators");
    registry.add(build_voronoi_triangle(), Palette_visibility::visible, "generators");
    registry.add(build_wavelet_noise(), Palette_visibility::visible, "generators");
    registry.add(build_noise_anisotropic(), Palette_visibility::visible, "generators");
    registry.add(build_noise_white(), Palette_visibility::visible, "generators");
    registry.add(build_perlin_color(), Palette_visibility::visible, "generators");
    registry.add(build_shard_fbm(), Palette_visibility::visible, "generators");
    registry.add(build_uniform_greyscale(), Palette_visibility::visible, "generators");
    registry.add(build_bezier_curve(), Palette_visibility::visible, "generators");
}

} // namespace editor
