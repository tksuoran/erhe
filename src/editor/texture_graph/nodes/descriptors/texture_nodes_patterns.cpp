#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <string>

namespace editor {


namespace {


// ---------------------------------------------------------------------------
// Phase 4b patterns
// ---------------------------------------------------------------------------

// Sine wave - ported from Material Maker sine_wave.mmg (MIT).
auto build_sine_wave() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sine_wave";
    d.label    = "Sine Wave";
    d.category = "Patterns";
    add_float(d, "amplitude", "Amplitude", 0.5f, 0.0f,  1.0f, 0.01f);
    add_float(d, "frequency", "Frequency", 1.0f, 0.0f, 16.0f, 1.0f);
    add_float(d, "phase",     "Phase",     0.0f, 0.0f,  1.0f, 0.01f);
    add_output(
        d, Value_type::grayscale,
        "1.0-abs(2.0*($uv.y-0.5)-$amplitude*sin(($frequency*$uv.x+$phase)*6.28318530718))"
    );
    return d;
}


// Truchet - globals ported from Material Maker truchet.mmg (MIT). The "shape"
// enum picks the tile primitive (line / circle).
auto build_truchet() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "truchet";
    d.label    = "Truchet";
    d.category = "Patterns";
    d.global =
        "float truchet1(vec2 uv, vec2 seed) {\n"
        "    vec2 i = floor(uv);\n"
        "    vec2 f = fract(uv)-vec2(0.5);\n"
        "    return 1.0-abs(abs((2.0*step(rand(i+seed), 0.5)-1.0)*f.x+f.y)-0.5);\n"
        "}\n"
        "\n"
        "float truchet2(vec2 uv, vec2 seed) {\n"
        "    vec2 i = floor(uv);\n"
        "    vec2 f = fract(uv);\n"
        "    float random = step(rand(i+seed), 0.5);\n"
        "    f.x *= 2.0*random-1.0;\n"
        "    f.x += 1.0-random;\n"
        "    return 1.0-min(abs(length(f)-0.5), abs(length(1.0-f)-0.5));\n"
        "}\n";
    add_enum(
        d, "shape", "Shape",
        {
            Enum_value{"Line",   "1"},
            Enum_value{"Circle", "2"}
        },
        0
    );
    add_float(d, "size", "Size", 4.0f, 2.0f, 64.0f, 1.0f);
    add_output(d, Value_type::grayscale, "truchet$shape($uv*$size, vec2(float($seed)))");
    return d;
}


// Weave - ported from Material Maker weave2.mmg (MIT).
auto build_weave() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "weave";
    d.label    = "Weave";
    d.category = "Patterns";
    add_input(d, "width_map", Value_type::grayscale, "1.0");
    add_float(d, "columns", "Size X", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "rows", "Size Y", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "width_x", "Width X", 0.9f, 0.0f, 1.0f, 0.05f);
    add_float(d, "width_y", "Width Y", 0.9f, 0.0f, 1.0f, 0.05f);
    add_float(d, "stitch", "Stitch", 1.0f, 0.0f, 10.0f, 1.0f);
    d.global =
        "vec3 weave(vec2 uv, vec2 count, float stitch, float width_x, float width_y) {\n"
        "\tuv *= stitch;\n"
        "\tuv *= count;\n"
        "\tfloat c1 = (sin( 3.1415926 / stitch * (uv.x + floor(uv.y) - (stitch - 1.0))) * 0.25 + 0.75 ) *step(abs(fract(uv.y)-0.5), width_x*0.5);\n"
        "\tfloat c2 = (sin(3.1415926 / stitch * (1.0+uv.y+floor(uv.x) ))* 0.25 + 0.75 )*step(abs(fract(uv.x)-0.5), width_y*0.5);\n"
        "\treturn vec3(max(c1, c2), 1.0-step(c1, c2), 1.0-step(c2, c1));\n"
        "}";
    d.code =
        "vec3 $(name_uv) = weave($uv, vec2($columns, $rows), $stitch, $width_x*$width_map($uv), $width_y*$width_map($uv));";
    add_output(d, Value_type::grayscale, "$(name_uv).x"); // Output
    add_output(d, Value_type::grayscale, "$(name_uv).y"); // Horizontal mask
    add_output(d, Value_type::grayscale, "$(name_uv).z"); // Vertical mask
    return d;
}


// ---------------------------------------------------------------------------
// Deterministic patterns
//
// Ported from Material Maker pattern.mmg, beehive.mmg, cairo.mmg,
// arc_pavement.mmg, iching.mmg, runes.mmg, roman_numerals3.mmg,
// seven_segment2.mmg, scratches2.mmg, profile.mmg and japanese_glyphs2.mmg (MIT).
// Each is a self-contained procedural generator: same uv in, same value out,
// no buffers and no iteration state.
//
// Every symbol is prefixed, because erhe deduplicates globals by exact string
// match: Material Maker's bare "s", "l", "m", "fs", "box", "grid", "line",
// "pavement" and "wave_sine" would sooner or later be defined by a second
// descriptor and emitted twice, failing to link only when both nodes share a
// graph. Prefixes here: pat_, ap_, iching_, rune_, rn_, ss_, jg_.
//
// The newer ports (roman_numerals3, seven_segment2, japanese_glyphs2) name the
// chunks of texture_node_includes.cpp in `includes`; the older ones inline
// their helpers under the descriptor's prefix.
//
// Not ported:
// - splines, polycurve: both are driven by a Material Maker point-list
//   parameter widget ("splines" / "polyline") whose GLSL - the per-instance
//   $(name)_splines / bezier_uv_$name function - is generated from the edited
//   points. erhe has no such Parameter_kind, and adding one is a widget +
//   parameter-codegen feature, not a GLSL port. Their distance-to-bezier
//   globals are worth revisiting if that widget is ever added.
// - dirt: a compound graph node (26 sub-nodes, "type": "graph") with no
//   shader_model of its own.
//
// glslang fixes against the .mmg are noted at the node they apply to.
// ---------------------------------------------------------------------------

// Pattern - ported from Material Maker pattern.mmg (MIT). Combines a
// horizontal and a vertical waveform with a selectable operator; both the
// waveform and the combiner enums substitute a function name suffix.
auto build_pattern() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "pattern";
    d.label    = "Pattern";
    d.category = "Patterns";
    d.global =
        "float pat_wave_constant(float x) {\n"
        "    return 1.0;\n"
        "}\n"
        "\n"
        "float pat_wave_sine(float x) {\n"
        "    return 0.5-0.5*cos(3.14159265359*2.0*x);\n"
        "}\n"
        "\n"
        "float pat_wave_triangle(float x) {\n"
        "    x = fract(x);\n"
        "    return min(2.0*x, 2.0-2.0*x);\n"
        "}\n"
        "\n"
        "float pat_wave_sawtooth(float x) {\n"
        "    return fract(x);\n"
        "}\n"
        "\n"
        "float pat_wave_square(float x) {\n"
        "    return (fract(x) < 0.5) ? 0.0 : 1.0;\n"
        "}\n"
        "\n"
        "float pat_wave_bounce(float x) {\n"
        "    x = 2.0*(fract(x)-0.5);\n"
        "    return sqrt(1.0-x*x);\n"
        "}\n"
        "\n"
        "float pat_mix_mul(float x, float y) {\n"
        "    return x*y;\n"
        "}\n"
        "\n"
        "float pat_mix_add(float x, float y) {\n"
        "    return min(x+y, 1.0);\n"
        "}\n"
        "\n"
        "float pat_mix_max(float x, float y) {\n"
        "    return max(x, y);\n"
        "}\n"
        "\n"
        "float pat_mix_min(float x, float y) {\n"
        "    return min(x, y);\n"
        "}\n"
        "\n"
        "float pat_mix_xor(float x, float y) {\n"
        "    return min(x+y, 2.0-x-y);\n"
        "}\n"
        "\n"
        "float pat_mix_pow(float x, float y) {\n"
        "    return pow(x, y);\n"
        "}\n";
    const std::vector<Enum_value> wave_values{
        Enum_value{"Sine",     "sine"},
        Enum_value{"Triangle", "triangle"},
        Enum_value{"Square",   "square"},
        Enum_value{"Sawtooth", "sawtooth"},
        Enum_value{"Constant", "constant"},
        Enum_value{"Bounce",   "bounce"}
    };
    add_enum(
        d, "mix", "Combine",
        {
            Enum_value{"Multiply", "mul"},
            Enum_value{"Add",      "add"},
            Enum_value{"Max",      "max"},
            Enum_value{"Min",      "min"},
            Enum_value{"Xor",      "xor"},
            Enum_value{"Pow",      "pow"}
        },
        0
    );
    add_enum (d, "x_wave",  "X Pattern", wave_values, 0);
    add_float(d, "x_scale", "X Repeat",  4.0f, 0.0f, 32.0f, 1.0f);
    add_enum (d, "y_wave",  "Y Pattern", wave_values, 0);
    add_float(d, "y_scale", "Y Repeat",  4.0f, 0.0f, 32.0f, 1.0f);
    add_output(
        d, Value_type::grayscale,
        "pat_mix_$(mix)(pat_wave_$(x_wave)($x_scale*$uv.x), pat_wave_$(y_wave)($y_scale*$uv.y))"
    );
    return d;
}


// Beehive - ported from Material Maker beehive2.mmg (MIT).
auto build_beehive() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "beehive";
    d.label    = "Beehive";
    d.category = "Patterns";
    add_float(d, "sx", "Size X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "sy", "Size Y", 4.0f, 1.0f, 64.0f, 1.0f);
    d.global =
        "float beehive_dist(vec2 p){\n"
        "\tvec2 s = vec2(1.0, 1.73205080757);\n"
        "\tp = abs(p);\n"
        "\treturn max(dot(p, s*.5), p.x);\n"
        "}\n"
        "\n"
        "vec4 beehive_center(vec2 p) {\n"
        "\tvec2 s = vec2(1.0, 1.73205080757);\n"
        "\tvec4 hC = floor(vec4(p, p - vec2(.5, 1))/vec4(s,s)) + .5;\n"
        "\tvec4 h = vec4(p - hC.xy*s, p - (hC.zw + .5)*s);\n"
        "\treturn dot(h.xy, h.xy)<dot(h.zw, h.zw) ? vec4(h.xy, hC.xy) : vec4(h.zw, hC.zw + 9.73);\n"
        "}\n";
    d.code =
        "vec2 $(name_uv)_scale = vec2($sx, $sy*1.73205080757);\n"
        "vec2 $(name_uv)_uv = $uv*$(name_uv)_scale;\n"
        "vec4 $(name_uv)_center = beehive_center($(name_uv)_uv);\n"
        "vec4 $(name_uv)_fill = fract(vec4($(name_uv)_uv-$(name_uv)_center.xy-vec2(0.5, 0.57735026919), vec2(1.0, 1.15470053838))/$(name_uv)_scale.xyxy);\n"
        "$(name_uv)_fill = floor($(name_uv)_fill*16384.0)/16384.0;";
    add_output(d, Value_type::grayscale, "1.0-2.0*beehive_dist($(name_uv)_center.xy)"); // Output
    add_output(d, Value_type::fill, "$(name_uv)_fill"); // Fill
    return d;
}


// Cairo - ported from Material Maker cairo.mmg (MIT).
auto build_cairo() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "cairo";
    d.label    = "Cairo";
    d.category = "Patterns";
    add_float(d, "sx", "Size X", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "sy", "Size Y", 4.0f, 1.0f, 64.0f, 1.0f);
    add_float(d, "angle", "Angle", 30.0f, 0.0f, 90.0f, 0.01f);
    add_float(d, "round", "Round", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float cairo_round(vec2 uv, float angle, float k) {\n"
        "\tvec2 cell = floor(uv);\n"
        "\tfloat ca = cos(angle);\n"
        "\tfloat sa = sin(angle);\n"
        "\tvec2 corner = fract(uv)-0.5;\n"
        "\tuv = 0.5-abs(corner);\n"
        "\tuv = mix(uv, uv.yx, mod(cell.x+cell.y, 2.0));\n"
        "\tfloat side = dot(vec2(-sa, ca), uv);\n"
        "\tfloat d1 = abs(side);\n"
        "\tfloat d2 = abs(dot(vec2(-sa, ca), mix(vec2(uv.x, 1.0-uv.y), vec2(1.0-uv.x, uv.y), step(side, 0.0))));\n"
        "\tfloat d3 = abs(dot(vec2(ca, sa), uv));\n"
        "\tfloat d4 = mix(0.5-uv.x, 0.5-uv.y, step(side, 0.0));\n"
        "\treturn clamp(-log2(exp2(-k*d1)+exp2(-k*d2)+exp2(-k*d3)+exp2(-k*d4))/k, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "vec4 cairo_bbox(vec2 uv, float angle) {\n"
        "\tvec2 cell = floor(uv);\n"
        "\tfloat cell_type = mod(cell.x+cell.y, 2.0);\n"
        "\tfloat ca = cos(angle);\n"
        "\tfloat sa = sin(angle);\n"
        "\tfloat l = 0.0;\n"
        "\tfloat r = 1.0;\n"
        "\tfloat b = 0.0;\n"
        "\tfloat t = 1.0;\n"
        "\tvec2 corner = fract(uv)-0.5;\n"
        "\tuv = 0.5-abs(corner);\n"
        "\tuv = mix(uv, uv.yx, cell_type);\n"
        "\tfloat side = dot(vec2(-sa, ca), uv);\n"
        "\tfloat ta = tan(angle);\n"
        "\tfloat c = min(0.5, 0.5/ta);\n"
        "\tfloat s = min(0.5, 0.5*ta);\n"
        "\tif (cell_type > 0.5) {\n"
        "\t\tif (side > 0.0) {\n"
        "\t\t\tif (corner.y > 0.0) {\n"
        "\t\t\t\tt = 1.0+s;\n"
        "\t\t\t\tb = 1.0-c;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tt = c;\n"
        "\t\t\t\tb = -s;\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tif (corner.x > 0.0) {\n"
        "\t\t\t\tl = 1.0-s;\n"
        "\t\t\t\tr = 1.0+c;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tl = -c;\n"
        "\t\t\t\tr = s;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t} else {\n"
        "\t\tif (side > 0.0) {\n"
        "\t\t\tif (corner.x > 0.0) {\n"
        "\t\t\t\tl = 1.0-c;\n"
        "\t\t\t\tr = 1.0+s;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tl = -s;\n"
        "\t\t\t\tr = c;\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tif (corner.y > 0.0) {\n"
        "\t\t\t\tt = 1.0+c;\n"
        "\t\t\t\tb = 1.0-s;\n"
        "\t\t\t} else {\n"
        "\t\t\t\tt = s;\n"
        "\t\t\t\tb = -c;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\tfloat d1 = abs(side);\n"
        "\tfloat d3 = abs(dot(vec2(ca, sa), uv));\n"
        "\tfloat d4 = mix(0.5-uv.x, 0.5-uv.y, step(side, 0.0));\n"
        "\treturn vec4(cell.x+l, cell.y+b, r-l, t-b);\n"
        "}\n";
    add_output(d, Value_type::grayscale, "cairo_round($uv*vec2($sx, $sy), $angle*0.01745329251, 200.0-190.0*$round)"); // Output
    add_output(d, Value_type::fill, "floor(8192.0*fract(cairo_bbox($uv*vec2($sx, $sy), $angle*0.01745329251)/vec2($sx, $sy).xyxy))/8192.0"); // Fill
    return d;
}


// Arc pavement - ported from Material Maker arc_pavement.mmg (MIT). Fan-shaped
// cobblestone arcs, with a bricks pattern, a per-brick random color and a
// per-brick UV map output. Material Maker's PI constant comes from its shader
// preamble; erhe has none, so it is spelled out.
auto build_arc_pavement() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "arc_pavement";
    d.label    = "Arc Pavement";
    d.category = "Patterns";
    d.global =
        "const float ap_pi = 3.14159265359;\n"
        "\n"
        "float ap_pavement(vec2 uv, float bevel, float mortar) {\n"
        "    uv = abs(uv-vec2(0.5));\n"
        "    return clamp((0.5*(1.0-mortar)-max(uv.x, uv.y))/max(0.0001, bevel), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "vec4 arc_pavement(vec2 uv, float acount, float lcount, out vec2 seed) {\n"
        "    float radius = (0.5/sqrt(2.0));\n"
        "    float uvx = uv.x;\n"
        "    uv.x = 0.5*fract(uv.x+0.5)+0.25;\n"
        "    float center = (uv.x-0.5)/radius;\n"
        "    center *= center;\n"
        "    center = floor(acount*(uv.y-radius*sqrt(1.0-center))+0.5)/acount;\n"
        "    vec2 v = uv-vec2(0.5, center);\n"
        "    float cornerangle = 0.85/acount+0.25*ap_pi;\n"
        "    float acountangle = (ap_pi-2.0*cornerangle)/(lcount+floor(mod(center*acount, 2.0)));\n"
        "    float angle = mod(atan(v.y, v.x), 2.0*ap_pi);\n"
        "    float base_angle;\n"
        "    float local_uvy = 0.5+acount*(length(v)-radius)*(1.66-0.71*cos(1.44*(angle-ap_pi*0.5)));\n"
        "    vec2 local_uv;\n"
        "    if (angle < cornerangle) {\n"
        "        base_angle = 0.25*ap_pi;\n"
        "        local_uv = vec2((angle-0.25*ap_pi)/cornerangle*0.4*acount+0.55, 1.0-local_uvy);\n"
        "        seed = vec2(fract(center), 0.0);\n"
        "    } else if (angle > ap_pi-cornerangle) {\n"
        "        base_angle = 0.75*ap_pi;\n"
        "        local_uv = vec2(local_uvy, 0.45-(0.75*ap_pi-angle)/cornerangle*0.4*acount);\n"
        "        seed = vec2(fract(center), 0.0);\n"
        "    } else {\n"
        "        base_angle = cornerangle+(floor((angle-cornerangle)/acountangle)+0.5)*acountangle;\n"
        "        local_uv = vec2((angle-base_angle)/acountangle+0.5, 1.0-local_uvy);\n"
        "        seed = vec2(fract(center), base_angle);\n"
        "    }\n"
        "    vec2 brick_center = vec2(0.5, center)+radius*vec2(cos(base_angle), sin(base_angle));\n"
        "    return vec4(brick_center.x+uvx-uv.x, brick_center.y, local_uv);\n"
        "}\n";
    add_float(d, "repeat", "Repeat", 2.0f, 1.0f,  4.0f, 1.0f);
    add_float(d, "rows",   "Rows",   8.0f, 4.0f, 16.0f, 1.0f);
    add_float(d, "bricks", "Bricks", 8.0f, 4.0f, 16.0f, 1.0f);
    add_float(d, "mortar", "Mortar", 0.1f, 0.0f,  0.5f, 0.01f);
    add_float(d, "bevel",  "Bevel",  0.1f, 0.0f,  0.5f, 0.01f);
    d.code =
        "vec2 $(name_uv)_ap_uv = fract($uv)*vec2($repeat, -1.0);\n"
        "vec2 $(name_uv)_ap_seed;\n"
        "vec4 $(name_uv)_ap = arc_pavement($(name_uv)_ap_uv, $rows, $bricks, $(name_uv)_ap_seed);\n";
    add_output(d, Value_type::grayscale, "ap_pavement($(name_uv)_ap.zw, $bevel, 2.0*$mortar)");
    add_output(d, Value_type::rgb,       "rand3($(name_uv)_ap_seed)");
    add_output(d, Value_type::rgb,       "vec3($(name_uv)_ap.zw, 0.0)");
    return d;
}


// I Ching - ported from Material Maker iching.mmg (MIT). A grid of random
// I Ching hexagrams. Material Maker's shader_model default for the grid size
// is 0, below its own minimum of 2; the .mmg instance value (4) is used here.
auto build_iching() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "iching";
    d.label    = "I Ching";
    d.category = "Patterns";
    d.global =
        "float iching_hexagram(vec2 uv, float seed) {\n"
        "    int value = int(32.0*rand(floor(uv)+vec2(seed)));\n"
        "    float base = step(0.5, fract(fract(uv.y)*6.5))*step(0.04, fract(uv.y+0.02))*step(0.2, fract(uv.x+0.1));\n"
        "    int bit = int(fract(uv.y)*6.5);\n"
        "    return base*step(0.1*step(float(bit & value), 0.5), fract(uv.x+0.55));\n"
        "}\n";
    add_float(d, "columns", "Size X", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "rows",    "Size Y", 4.0f, 2.0f, 32.0f, 1.0f);
    add_output(d, Value_type::grayscale, "iching_hexagram(vec2($columns, $rows)*$uv, float($seed))");
    return d;
}


// Runes - ported from Material Maker runes.mmg (MIT). A grid of random
// four-stroke runes, each stroke snapped to a 2x3 grid and touching one edge
// of its cell. sdLine comes from Material Maker's sdline2 include.
auto build_runes() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "runes";
    d.label    = "Runes";
    d.category = "Patterns";
    d.global =
        "vec2 rune_sd_line(vec2 p, vec2 a, vec2 b) {\n"
        "    vec2 pa = p-a, ba = b-a;\n"
        "    float h = clamp(dot(pa, ba)/dot(ba, ba), 0.0, 1.0);\n"
        "    return vec2(length(pa-ba*h), h);\n"
        "}\n"
        "\n"
        "float rune_thick_line(vec2 uv, vec2 posA, vec2 posB) {\n"
        "    return clamp(1.1-20.0*rune_sd_line(uv, posA, posB).x, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "// Makes a rune in the 0..1 uv space; s selects which rune to draw.\n"
        "float rune_glyph(vec2 uv, float s) {\n"
        "    float finalLine = 0.0;\n"
        "    vec2 seed = floor(uv)-rand2(vec2(s));\n"
        "    uv = fract(uv);\n"
        "    for (int i = 0; i < 4; i++) { // number of strokes\n"
        "        vec2 posA = rand2(floor(seed+0.5));\n"
        "        vec2 posB = rand2(floor(seed+1.5));\n"
        "        seed += 2.0;\n"
        "        // Expand the range and mod it to get a nicely distributed random number.\n"
        "        posA = fract(posA * 128.0);\n"
        "        posB = fract(posB * 128.0);\n"
        "        // Each rune touches the edge of its box on all 4 sides.\n"
        "        if (i == 0) posA.y = 0.0;\n"
        "        if (i == 1) posA.x = 0.999;\n"
        "        if (i == 2) posA.x = 0.0;\n"
        "        if (i == 3) posA.y = 0.999;\n"
        "        // Snap the random line endpoints to a 2x3 grid (+0.5 centers in a cell).\n"
        "        vec2 snaps = vec2(2.0, 3.0);\n"
        "        posA = (floor(posA * snaps) + 0.5) / snaps;\n"
        "        posB = (floor(posB * snaps) + 0.5) / snaps;\n"
        "        // Dots (degenerate lines) are not cross-GPU safe without the 0.001 offset.\n"
        "        finalLine = max(finalLine, rune_thick_line(uv, posA, posB + 0.001));\n"
        "    }\n"
        "    return finalLine;\n"
        "}\n";
    add_float(d, "columns", "Size X", 4.0f, 2.0f, 32.0f, 1.0f);
    add_float(d, "rows",    "Size Y", 4.0f, 2.0f, 32.0f, 1.0f);
    add_output(d, Value_type::grayscale, "rune_glyph(vec2($columns, $rows)*$uv, float($seed))");
    return d;
}


// Roman Numerals - ported from Material Maker roman_numerals3.mmg (MIT).
auto build_roman_numerals() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "roman_numerals";
    d.label    = "Roman Numerals";
    d.category = "Generators";
    d.includes = {&mm_include_sdline2(), &mm_include_sdroundedbox()};
    add_input(d, "number_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_float(d, "w", "Width", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.75f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r", "Thickness", 0.05f, 0.0f, 1.0f, 0.01f);
    add_float(d, "n", "Number", 5.0f, 1.0f, 399.0f, 1.0f);
    add_float(d, "bevel", "Bevel", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "s", "Spacing", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "a", "Align", 0.5f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float roman2_num(vec2 p, float w, float h, float s, int n) {\n"
        "\tif (n == 0) { // I\n"
        "\t\tfloat d = sdLine(abs(p), vec2(w*1.7,h), vec2(0,h)).x;\n"
        "\t\treturn min(d,sdLine(vec2(p.x,abs(p.y)), vec2(0,h), vec2(0,0)).x);\n"
        "\t} else if (n == 1) { // V\n"
        "\t\tp.x = abs(p.x);\n"
        "\t\tfloat d = sdLine(p, vec2(0,h), vec2(w,-h)).x;\n"
        "\t\treturn min(d, sdLine(vec2(abs(p.x-w),p.y+h), vec2(w*0.8,0), vec2(0,0)).x);\n"
        "\t} else if (n == 2) { // X\n"
        "\t\tp = abs(p);\n"
        "\t\tfloat d = sdLine(p, vec2(w,h), vec2(0,0)).x;\n"
        "\t\treturn min(d, sdLine(abs(p-vec2(w,h)), vec2(w*0.8,0), vec2(0,0)).x);\n"
        "\t} else if (n == 3) { // L\n"
        "\t\tfloat w2 = w*1.5;\n"
        "\t\tfloat d = sdLine(p, vec2(-w2,h), vec2(-w2,-h)).x;\n"
        "\t\treturn min(d, sdLine(p, vec2(-w2,h), vec2(w2,h)).x);\n"
        "\t} else if (n == 4) { // C\n"
        "\t\tvec2 b = vec2(w*1.5, h);\n"
        "\t\tvec4 r = 1.6*min(w, h)*vec4(1.0, 1.0, 1.0, 1.0);\n"
        "\t\tfloat d = sdRoundedBox(p, b, r);\n"
        "\t\treturn length(vec2(d, mix(clamp((p.x-abs(2.0*p.y)+h-w)/2.0, 0.0, 1.0), 0.0, step(p.x, 0.0))));\n"
        "\t} else if (n == 5) { // D\n"
        "\t\tvec2 b = vec2(w*1.5, h);\n"
        "\t\tvec4 r = 1.5*min(w, h)*vec4(1.0, 1.0, 0.0, 0.0);\n"
        "\t\treturn abs(sdRoundedBox(p, b, r));\n"
        "\t} else if (n == 6) { // M\n"
        "\t\tfloat w2 = w*1.5;\n"
        "\t\tfloat d = sdLine(p, vec2(-w2,h), vec2(-w2,-h)).x;\n"
        "\t\td = min(d, sdLine(p, vec2(w2,h), vec2(w2,-h)).x);\n"
        "\t\td = min(d, sdLine(p, vec2(w2,-h), vec2(0.0, 0.0)).x);\n"
        "\t\td = min(d, sdLine(p, vec2(-w2,-h), vec2(0.0, 0.0)).x);\n"
        "\t\treturn d;\n"
        "\t} else {\n"
        "\t\treturn 1.0;\n"
        "\t}\n"
        "}\n"
        "\n"
        "float roman2(vec2 p, float w, float h, int n, float bevel, float r, float s, float a)\n"
        "{\n"
        "\tp -= 0.5;\n"
        "\th *= 0.5;\n"
        "\tw *= 0.25;\n"
        "\tconst int val[] = { 1000, 900, 500, 400, 100, 90, 50, 40, 10,  9,  5,  4,  1};\n"
        "\tconst int c1[]  = {\t6,   4,   5,   4,   4,  2,  3,  2,  2,  0,  1,  0,  0};\n"
        "\tconst int c2[]  = {   -1,   6,  -1,   5,  -1,  4, -1,  3, -1,  2, -1,  1, -1};\n"
        "\tfloat res = 1.0;\n"
        "\tint n_clamped = clamp(n, 0, 3999);\n"
        "\tn = n_clamped;\n"
        "\tfloat total_width = 0.0;\n"
        "\tfor (int i = 0; i < 13; ++i) {\n"
        "\t\twhile (n - val[i] >= 0) {\n"
        "\t\t\ttotal_width += s;\n"
        "\t\t\tif (c2[i] != -1) {\n"
        "\t\t\t\ttotal_width += s;\n"
        "\t\t\t}\n"
        "\t\t\tn -= val[i]; \n"
        "\t\t}\n"
        "\t}\n"
        "\tn = n_clamped;\n"
        "\tp.x += total_width*a;\n"
        "\tp.x -= 0.5*s;\n"
        "\tfor (int i = 0; i < 13; ++i) {\n"
        "\t\twhile (n - val[i] >= 0) {\n"
        "\t\t\tres = min(res, roman2_num(p,w,h,s,c1[i]));\n"
        "\t\t\tp -= vec2(s,0);\n"
        "\t\t\tif (c2[i] != -1) {\n"
        "\t\t\t\tres = min(res, roman2_num(p,w,h,s,c2[i]));\n"
        "\t\t\t\tp -= vec2(s,0);\n"
        "\t\t\t}\n"
        "\t\t\tn -= val[i]; \n"
        "\t\t}\n"
        "\t}\n"
        "\treturn clamp(0.0-(res-0.5*r)/max(bevel*r, 1e-4), 0, 1);\n"
        "}";
    add_output(d, Value_type::grayscale, "roman2($uv, $w, $h, int($n*$number_map($uv)), $bevel*$bevel_map($uv), $r*min($w, $h), (1.0+$s)*$w, $a)"); // Output
    return d;
}


// Seven Segment Display - ported from Material Maker seven_segment2.mmg (MIT).
// m and fs are prefixed ss_: sixteen_segment defines them differently (D19).
auto build_seven_segment() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "seven_segment";
    d.label    = "Seven Segment Display";
    d.category = "Generators";
    add_input(d, "number_map", Value_type::grayscale, "1.0");
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_float(d, "st", "Thickness", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "sl", "Length", 0.9f, 0.0f, 1.0f, 0.01f);
    add_float(d, "n", "Number", 8.0f, 0.0f, 100.0f, 1.0f);
    add_float(d, "digits", "Digits", 1.0f, 1.0f, 9.0f, 1.0f);
    add_float(d, "s", "Scale", 1.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bevel", "Bevel", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "spacing", "Spacing", 0.1f, 0.0f, 0.5f, 0.01f);
    d.global =
        "float ss_m(vec4 a, vec4 b)\n"
        "{\n"
        "\treturn max(max(max(a.x,a.y),max(a.z,a.w)),max(max(b.x,b.y),max(b.z,b.w)));\n"
        "}\n"
        "\n"
        "vec4 ss_fs(vec2 p,float s, float st, float sl, bool is_top)\n"
        "{\n"
        "\tsl = (1.0 - sl)/2.0; st /= 2.0;\n"
        "\tsl = clamp(sl, 0.0,1.0);\n"
        "\n"
        "\tp = 2.5*(1.0/s)*(p - 0.5)-vec2(0.0, is_top ? -0.5 : 0.5);\n"
        "\tvec2 p1 = p; vec2 p2 = p;\n"
        "\t\n"
        "\tp = abs(p)-0.5;\n"
        "\tvec4 d = vec4(min(st - abs(max(p.x, p.y) * -1.0),\n"
        "\t\tmin(-dot(p, normalize(vec2(1.0, 1.0))),\n"
        "\t\tabs(dot(p, normalize(vec2(1.0, -1.0))))) - sl));\n"
        "\n"
        "\tp1.x = abs(p1.x);\n"
        "\tp2.y = abs(p2.y);\n"
        "\n"
        "\tfloat q1 = -dot(p1,vec2(1.0,1.0));\n"
        "\tfloat q2 = -dot(p2,vec2(-1.0,1.0));\n"
        "\tfloat q3 = dot(p1,vec2(-1.0,1.0));\n"
        "\tfloat q4 = -dot(p2,vec2(1.0,1.0));\n"
        "\t\n"
        "\treturn min(d,vec4(q1,q2,q3,q4));\n"
        "}\n"
        "\n"
        "float ssd(vec2 p, float s, float st, float sl, float bevel, int num)\n"
        "{\n"
        "\tvec4 a = ss_fs(p,s,st,sl,true);\n"
        "\tvec4 b = ss_fs(p,s,st,sl,false);\n"
        "\t\n"
        "\tfloat d;\n"
        "\t\n"
        "\tvec4 x = vec4(0.0);\n"
        "\t\n"
        "\tif (num == 0) d = ss_m(vec4(a.xyw,b.y),vec4(b.zw,x.xx));\n"
        "\tif (num == 1) d = ss_m(vec4(a.y,b.y,x.xx),x);\n"
        "\tif (num == 2) d = ss_m(vec4(a.xyz,b.w),vec4(b.z,x.xxx));\n"
        "\tif (num == 3) d = ss_m(vec4(a.xyz,b.y),vec4(b.z,x.xxx));\n"
        "\tif (num == 4) d = ss_m(vec4(a.yzw,b.y),x);\n"
        "\tif (num == 5) d = ss_m(vec4(a.xwz,b.y),vec4(b.z,x.xxx));\n"
        "\tif (num == 6) d = ss_m(vec4(a.xwz,b.y),vec4(b.zw,x.xx));\n"
        "\tif (num == 7) d = ss_m(vec4(a.xy,b.y,x.x),x);\n"
        "\tif (num == 8) d = ss_m(a,b);\n"
        "\tif (num == 9) d = ss_m(a,vec4(b.yz,x.xx));\n"
        "\t\n"
        "\treturn clamp(d/max(bevel, 0.00001), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float ssd_multi(vec2 p, float s, float st, float sl, float bevel, int num, int digits, float spacing)\n"
        "{\n"
        "\tfloat v = 0.0;\n"
        "\twhile (num > 0 || digits > 0) {\n"
        "\t\tv = max(v, ssd(p, s, st, sl, bevel, num % 10));\n"
        "\t\tnum /= 10;\n"
        "\t\tp.x += (spacing+0.5)*s;\n"
        "\t\tdigits -= 1;\n"
        "\t}\n"
        "\treturn v;\n"
        "}\n";
    add_output(d, Value_type::grayscale, "ssd_multi($uv, $s, $st, $sl, $bevel*$bevel_map($uv), int($n*$number_map($uv)), int($digits), $spacing)"); // Output
    return d;
}


// Scratches - ported from Material Maker scratches2.mmg (MIT).
auto build_scratches() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "scratches";
    d.label    = "Scratches";
    d.category = "Patterns";
    add_float(d, "length", "Length", 0.25f, 0.1f, 1.0f, 0.01f);
    add_float(d, "width", "Width", 0.4f, 0.1f, 1.0f, 0.01f);
    add_float(d, "layers", "Layers", 5.0f, 1.0f, 10.0f, 1.0f);
    add_float(d, "waviness", "Waviness", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "angle", "Angle", 0.0f, -180.0f, 180.0f, 1.0f);
    add_float(d, "randomness", "Randomness", 0.3f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float scratch(vec2 uv, vec2 size, float waviness, float angle, float randomness, vec2 seed) {\n"
        "\tfloat subdivide = floor(1.0/size.x);\n"
        "\tfloat cut = size.x*subdivide;\n"
        "\tuv *= subdivide;\n"
        "\tvec2 r1 = rand2(floor(uv)+seed);\n"
        "\tvec2 r2 = rand2(r1);\n"
        "\tuv = fract(uv);\n"
        "\tvec2 border = min(fract(uv), 1.0-fract(uv));\n"
        "\tuv = 2.0*uv-vec2(1.0);\n"
        "\tfloat a = 6.28318530718*(angle+(r1.x-0.5)*randomness);\n"
        "\tfloat c = cos(a);\n"
        "\tfloat s = sin(a);\n"
        "\tuv = vec2(c*uv.x+s*uv.y, s*uv.x-c*uv.y);\n"
        "\tuv.y += 2.0*r1.y-1.0;\n"
        "\tuv.y += 0.5*waviness*cos(2.0*uv.x+6.28318530718*r2.y);\n"
        "\tuv.x /= cut;\n"
        "\tuv.y /= subdivide*size.y;\n"
        "\treturn min(border.x, border.y)*(1.0-uv.x*uv.x)*max(0.0, 1.0-1000.0*uv.y*uv.y);\n"
        "}\n"
        "\n"
        "float scratches(vec2 uv, int layers, vec2 size, float waviness, float angle, float randomness, vec2 seed) {\n"
        "\tfloat v = 0.0;\n"
        "\tfor (int i = 0; i < layers; ++i) {\n"
        "\t\tseed = rand2(seed);\n"
        "\t\tv = max(v, scratch(fract(uv+seed), size, waviness, angle/360.0, randomness, seed));\n"
        "\t}\n"
        "\treturn v * 2.0;\n"
        "}\n";
    add_output(d, Value_type::grayscale, "scratches($uv, int($layers), vec2($length, $width), $waviness, $angle, $randomness, vec2(float($seed), 0.0))"); // Output
    return d;
}


// Profile - ported from Material Maker profile.mmg (MIT). Renders a gradient
// as a height profile, either as a filled area under the curve or as a curve
// of the given width. The "in" input defaults to the gradient's own luminance,
// so an unconnected node shows the edited gradient's profile.
auto build_profile() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "profile";
    d.label    = "Profile";
    d.category = "Patterns";
    d.global =
        "float draw_profile_fill(vec2 uv, float y, float dy, float w) {\n"
        "    return 1.0-clamp(sin(1.57079632679-atan(dy))*(1.0-uv.y-y)/w, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float draw_profile_curve(vec2 uv, float y, float dy, float w) {\n"
        "    return 1.0-clamp(sin(1.57079632679-atan(dy))*abs(1.0-uv.y-y)/w, 0.0, 1.0);\n"
        "}\n";
    add_input(d, "in", Value_type::grayscale, "dot($gradient($uv.x).xyz, vec3(1.0/3.0))");
    add_enum(
        d, "style", "Style",
        {
            Enum_value{"Curve", "curve"},
            Enum_value{"Fill",  "fill"}
        },
        0
    );
    add_gradient(
        d, "gradient", "Gradient",
        {
            Gradient_stop{.position = 0.0f, .color = {0.0f, 0.0f, 0.0f, 1.0f}},
            Gradient_stop{.position = 1.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}}
        },
        Gradient_interpolation::linear
    );
    add_float(d, "width", "Width", 0.05f, 0.0f, 1.0f, 0.01f);
    add_output(
        d, Value_type::grayscale,
        "draw_profile_$(style)($uv, $in($uv), "
        "(dot($gradient($uv.x+0.001).xyz, vec3(1.0/3.0))-dot($gradient($uv.x-0.001).xyz, vec3(1.0/3.0)))/0.002, "
        "max(0.0001, $width))"
    );
    return d;
}


// Japanese Glyphs - ported from Material Maker japanese_glyphs2.mmg (MIT).
auto build_japanese_glyphs() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "japanese_glyphs";
    d.label    = "Japanese Glyphs";
    d.category = "Generators";
    d.includes = {&mm_include_curve(), &mm_include_sdline2(), &mm_include_sdbox()};
    add_input(d, "bevel_map", Value_type::grayscale, "1.0");
    add_enum(
        d, "sys", "System",
        {
            Enum_value{"Hiragana", "h"},
            Enum_value{"Katakana", "k"}
        },
        0
    );
    add_float(d, "char", "Character", 1.0f, 1.0f, 46.0f, 1.0f);
    add_float(d, "scale", "Scale", 1.0f, 0.0f, 1.0f, 0.001f);
    add_float(d, "rad", "Radius", 0.025f, 0.0f, 1.0f, 0.001f);
    add_float(d, "gs", "Grid Size", 1.0f, 1.0f, 32.0f, 1.0f);
    add_float(d, "bevel", "Bevel", 0.01f, 0.0f, 1.0f, 0.001f);
    d.global =
        "float s(vec2 uv, vec2 A, vec2 B, vec2 C) { return abs(sdBezier(uv, A, B, C).y); }\n"
        "float l(vec2 uv, vec2 A, vec2 B) { return sdLine(uv, A, B).x; }\n"
        "float box(vec2 p, float r) { p = abs(p) - r; return step(max(p.x,p.y),0.0); }\n"
        "\n"
        "vec3 grid(vec2 p, int gs) {\n"
        "\tfloat g = float(gs);\n"
        "\tp += 0.5;\n"
        "\tvec2 a = floor(p*g)/vec2(g);\n"
        "\tp = fract(p*g) - 0.5;\n"
        "\tfloat c = g*(a.x+floor(1.0/g)) + a.y*g*g;\n"
        "\treturn vec3(p,c);\n"
        "}\n"
        "\n"
        "// Katakana\n"
        "\n"
        "float k1(vec2 uv) { // a\n"
        "\tfloat d = s(uv, vec2(0.084, -0.004), vec2(0.399, -0.195),vec2(0.26, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.278, 0.318), vec2(-0.009, 0.227),vec2(-0.021, -0.133)));\n"
        "\treturn min(d, l(uv, vec2(-0.31, -0.28), vec2(0.26, -0.28)));\n"
        "}\n"
        "\n"
        "float k2(vec2 uv) { // i\n"
        "\tfloat d = s(uv, vec2(0.264, -0.319), vec2(0, -0.051),vec2(-0.309, 0.045));\n"
        "\treturn min(d, l(uv, vec2(0.0385, 0.3155), vec2(0.0385, -0.126)));\n"
        "}\n"
        "\n"
        "float k3(vec2 uv) { // u\n"
        "\tfloat d = s(uv, vec2(0.289, -0.21), vec2(0.297, 0.234),vec2(-0.117, 0.324));\n"
        "\td = min(d, l(uv, vec2(0, -0.21), vec2(0, -0.3281)));\n"
        "\td = min(d, l(uv, vec2(-0.28, -0.21), vec2(0.289, -0.21)));\n"
        "\treturn min(d, l(uv, vec2(-0.28, 0), vec2(-0.28, -0.21)));\n"
        "}\n"
        "\n"
        "float k4(vec2 uv) { // e\n"
        "\tfloat d = l(uv, vec2(0.28, -0.25), vec2(-0.28, -0.25));\n"
        "\td = min(d, l(uv, vec2(0, -0.25), vec2(0, 0.25)));\n"
        "\treturn min(d, l(uv, vec2(0.34, 0.25), vec2(-0.34, 0.25)));\n"
        "}\n"
        "\n"
        "float k5(vec2 uv) { // o\n"
        "\tfloat d = s(uv, vec2(0.09, -0.19), vec2(-0.013, 0.065),vec2(-0.325, 0.228));\n"
        "\td = min(d, l(uv, vec2(0.12, -0.33), vec2(0.12, 0.33)));\n"
        "\treturn min(d, l(uv, vec2(-0.31, -0.19), vec2(0.31, -0.19)));\n"
        "}\n"
        "\n"
        "float k6(vec2 uv) { // ka\n"
        "\tfloat d = s(uv, vec2(-0.039, -0.334136), vec2(0.006, 0.105),vec2(-0.319, 0.302));\n"
        "\td = min(d, l(uv, vec2(-0.29, -0.19), vec2(0.28, -0.19)));\n"
        "\td = min(d, s(uv, vec2(0.246, 0.217), vec2(0.231, 0.325),vec2(0.054, 0.28)));\n"
        "\treturn min(d, l(uv, vec2(0.2469, 0.2153), vec2(0.28, -0.19)));\n"
        "}\n"
        "\n"
        "float k7(vec2 uv) { // ki\n"
        "\tfloat d = l(uv, vec2(0.07, 0.33), vec2(-0.07, -0.33));\n"
        "\td = min(d, l(uv, vec2(0.25, -0.23), vec2(-0.31, -0.14)));\n"
        "\treturn min(d, l(uv, vec2(0.31, 0), vec2(-0.33, 0.1)));\n"
        "}\n"
        "\n"
        "float k8(vec2 uv) { // ku\n"
        "\tfloat d = s(uv, vec2(-0.212, 0.319), vec2(0.281, 0.158),vec2(0.259, -0.22));\n"
        "\td = min(d, s(uv, vec2(-0.053, -0.328), vec2(-0.141, -0.11),vec2(-0.295, -0.023)));\n"
        "\treturn min(d, l(uv, vec2(0.2566, -0.22), vec2(-0.105, -0.2193)));\n"
        "}\n"
        "\n"
        "float k9(vec2 uv) { // ke\n"
        "\tfloat d = s(uv, vec2(-0.192, 0.319), vec2(0.136, 0.167),vec2(0.128, -0.189));\n"
        "\td = min(d, s(uv, vec2(-0.124, -0.332), vec2(-0.198, -0.131),vec2(-0.336, -0.01)));\n"
        "\treturn min(d, l(uv, vec2(0.3279, -0.19), vec2(-0.19, -0.19)));\n"
        "}\n"
        "\n"
        "float k10(vec2 uv) { // ko\n"
        "\tfloat d = l(uv, vec2(0.25, -0.24), vec2(-0.27, -0.24));\n"
        "\td = min(d, l(uv, vec2(0.25, -0.24), vec2(0.25, 0.25)));\n"
        "\treturn min(d, l(uv, vec2(-0.28, 0.25), vec2(0.25, 0.25)));\n"
        "}\n"
        "\n"
        "float k11(vec2 uv) { // sa\n"
        "\tfloat d = l(uv, vec2(-0.342, -0.1604), vec2(0.34, -0.16));\n"
        "\td = min(d, l(uv, vec2(-0.17, -0.33), vec2(-0.17, 0.0844)));\n"
        "\td = min(d, s(uv, vec2(0.17, -0.068), vec2(0.176, 0.287),vec2(-0.11, 0.315)));\n"
        "\treturn min(d, l(uv, vec2(0.17, -0.33), vec2(0.17, -0.03)));\n"
        "}\n"
        "\n"
        "float k12(vec2 uv) { // shi\n"
        "\tfloat d = s(uv, vec2(-0.22, -0.306), vec2(-0.117, -0.267),vec2(-0.03, -0.204));\n"
        "\td = min(d, s(uv, vec2(0.313, -0.153), vec2(0.177, 0.267),vec2(-0.273, 0.299)));\n"
        "\treturn min(d, s(uv, vec2(-0.289, -0.098), vec2(-0.154, -0.05),vec2(-0.087, 0.013)));\n"
        "}\n"
        "\n"
        "float k13(vec2 uv) { // su\n"
        "\tfloat d = s(uv, vec2(0.057, 0.044), vec2(0.195, 0.126),vec2(0.314, 0.286));\n"
        "\td = min(d, s(uv, vec2(0.221, -0.269), vec2(0.1, 0.14),vec2(-0.316, 0.288)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.27), vec2(0.22, -0.27)));\n"
        "}\n"
        "\n"
        "float k14(vec2 uv) { // se\n"
        "\tfloat d = s(uv, vec2(0.252, -0.182), vec2(0.41, -0.176),vec2(0.119, 0.078));\n"
        "\td = min(d, s(uv, vec2(-0.137, 0.15), vec2(-0.142, 0.352),vec2(0.278, 0.269)));\n"
        "\td = min(d, l(uv, vec2(-0.1353, -0.3247), vec2(-0.1373, 0.1509)));\n"
        "\treturn min(d, l(uv, vec2(-0.3301, -0.0978), vec2(0.2521, -0.1818)));\n"
        "}\n"
        "\n"
        "float k15(vec2 uv) { // so\n"
        "\tfloat d = s(uv, vec2(0.265, -0.28), vec2(0.257, 0.135),vec2(-0.194, 0.309));\n"
        "\treturn min(d, s(uv, vec2(-0.276, -0.285), vec2(-0.199, -0.188),vec2(-0.148, -0.033)));\n"
        "}\n"
        "\n"
        "float k16(vec2 uv) { // ta\n"
        "\tfloat d = s(uv, vec2(-0.212, 0.319), vec2(0.281, 0.158),vec2(0.259, -0.22));\n"
        "\td = min(d, s(uv, vec2(-0.053, -0.328), vec2(-0.141, -0.11),vec2(-0.295, -0.023)));\n"
        "\td = min(d, l(uv, vec2(0.2575, -0.22), vec2(-0.1038, -0.2193)));\n"
        "\treturn min(d, s(uv, vec2(-0.102, -0.058), vec2(0.028, 0.025),vec2(0.126, 0.132)));\n"
        "}\n"
        "\n"
        "float k17(vec2 uv) { // chi\n"
        "\tfloat d = s(uv, vec2(-0.269, -0.23), vec2(0.044, -0.237),vec2(0.265, -0.316));\n"
        "\td = min(d, l(uv, vec2(0.338, -0.04), vec2(-0.3238, -0.04)));\n"
        "\td = min(d, s(uv, vec2(-0.213, 0.324), vec2(0.044, 0.229),vec2(0.04, -0.038)));\n"
        "\treturn min(d, l(uv, vec2(0.04, -0.258), vec2(0.04, -0.0363)));\n"
        "}\n"
        "\n"
        "float k18(vec2 uv) { // tsu\n"
        "\tfloat d = s(uv, vec2(-0.175, 0.296), vec2(0.228, 0.222),vec2(0.292, -0.271));\t\n"
        "\td = min(d, s(uv, vec2(-0.071, -0.297), vec2(0, -0.144),vec2(0.013, -0.068)));\n"
        "\treturn min(d, s(uv, vec2(-0.29, -0.253), vec2(-0.222, -0.11),vec2(-0.204, -0.032)));\n"
        "}\n"
        "\n"
        "float k19(vec2 uv) { // te\n"
        "\tfloat d = l(uv, vec2(-0.25, -0.29), vec2(0.25, -0.29));\n"
        "\td = min(d, l(uv, vec2(-0.33, -0.0704), vec2(0.33, -0.07)));\n"
        "\treturn min(d, s(uv, vec2(-0.225, 0.32), vec2(0.029, 0.261),vec2(0.03, -0.068)));\n"
        "}\n"
        "\n"
        "float k20(vec2 uv) { // to\n"
        "\tfloat d = s (uv, vec2(-0.159, -0.093), vec2(0.104, -0.02),vec2(0.294, 0.08));\n"
        "\treturn min(d, l(uv, vec2(-0.16, -0.3254), vec2(-0.16, 0.32)));\n"
        "}\n"
        "\n"
        "float k21(vec2 uv) { // na\n"
        "\tfloat d = s(uv, vec2(-0.252, 0.32), vec2(0.045, 0.253),vec2(0.039, -0.118));\n"
        "\td = min(d, l(uv, vec2(0.039, -0.1141), vec2(0.0393, -0.33)));\n"
        "\td = min(d, l(uv, vec2(-0.32, -0.12), vec2(0.33, -0.12)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float k22(vec2 uv) { // ni\n"
        "\tfloat d = l(uv, vec2(-0.24, -0.23), vec2(0.25, -0.23));\n"
        "\td = min(d, l(uv, vec2(-0.33, 0.24), vec2(0.33, 0.24)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float k23(vec2 uv) { // nu\n"
        "\tfloat d = s(uv, vec2(-0.268, 0.311), vec2(0.178, 0.145),vec2(0.266, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.143, -0.092), vec2(0.125, 0.079),vec2(0.253, 0.23)));\n"
        "\treturn min(d, l(uv, vec2(-0.2553, -0.28), vec2(0.2661, -0.28)));\n"
        "}\n"
        "\n"
        "float k24(vec2 uv) { // ne\n"
        "\tfloat d = l(uv, vec2(0, -0.2201), vec2(0, -0.35));\n"
        "\td = min(d, l(uv, vec2(0, 0.0031), vec2(0, 0.34)));\n"
        "\td = min(d, s(uv, vec2(-0.327, 0.144), vec2(0.134, -0.013),vec2(0.25, -0.219)));\n"
        "\td = min(d, s(uv, vec2(0.333, 0.161), vec2(0.125, 0.041),vec2(0, 0.005)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.22), vec2(0.25, -0.22)));\n"
        "}\n"
        "\n"
        "float k25(vec2 uv) { // no\n"
        "\treturn s(uv, vec2(-0.284, 0.284), vec2(0.19, 0.094),vec2(0.24, -0.294));\n"
        "}\n"
        "\n"
        "float k26(vec2 uv) { // ha\n"
        "\tuv.x = -abs(uv.x);\n"
        "\treturn s(uv, vec2(-0.329, 0.271), vec2(-0.178, 0.12946),vec2(-0.148, -0.283));\n"
        "}\n"
        "\n"
        "float k27(vec2 uv) { // hi\n"
        "\tfloat d = s(uv, vec2(0.269, 0.262), vec2(-0.208, 0.326),vec2(-0.21, 0.18));\n"
        "\td = min(d, s(uv, vec2(-0.212, -0.049), vec2(0.057, -0.09),vec2(0.235, -0.186)));\n"
        "\treturn min(d, l(uv, vec2(-0.2159, -0.3062), vec2(-0.21, 0.18)));\n"
        "}\n"
        "\n"
        "float k28(vec2 uv) { // fu\n"
        "\tfloat d = s(uv, vec2(-0.193, 0.302), vec2(0.298, 0.141),vec2(0.28, -0.27));\n"
        "\treturn min(d, l(uv, vec2(-0.28, -0.27), vec2(0.28, -0.27)));\n"
        "}\n"
        "\n"
        "float k29(vec2 uv) { // he\n"
        "\tfloat d = l(uv, vec2(-0.0793, -0.222), vec2(0.3384, 0.2195));\n"
        "\treturn min(d, l(uv, vec2(-0.0793, -0.222), vec2(-0.3366, 0.0766)));\n"
        "}\n"
        "\n"
        "float k30(vec2 uv) { // ho\n"
        "\tfloat d = l(uv, vec2(0, -0.33), vec2(0, 0.32));\n"
        "\td = min(d, l(uv, vec2(-0.33, -0.21), vec2(0.33, -0.21)));\n"
        "\tuv.x = -abs(uv.x);\n"
        "\treturn min(d, s(uv, vec2(-0.328, 0.249), vec2(-0.215, 0.059),vec2(-0.208, -0.047)));\n"
        "}\n"
        "\n"
        "float k31(vec2 uv) { // ma\n"
        "\tfloat d = s(uv, vec2(0.31, -0.25), vec2(0.311, -0.135),vec2(-0.024, 0.136));\n"
        "\td = min(d, s(uv, vec2(0.115, 0.314), vec2(-0.009, 0.136),vec2(-0.208, -0.047)));\n"
        "\treturn min(d, l(uv, vec2(-0.32, -0.25), vec2(0.31, -0.25)));\n"
        "}\n"
        "\n"
        "float k32(vec2 uv) { // mi\n"
        "\tfloat d = s(uv, vec2(-0.211, -0.303), vec2(0.055, -0.276),vec2(0.249, -0.215));\n"
        "\td = min(d, s(uv, vec2(0.219, 0.019), vec2(-0.017, -0.05),vec2(-0.228, -0.072)));\n"
        "\treturn min(d, s(uv, vec2(0.27, 0.309), vec2(-0.017, 0.211),vec2(-0.288, 0.174)));\n"
        "}\n"
        "\n"
        "float k33(vec2 uv) { // mu\n"
        "\tfloat d = s(uv, vec2(-0.335, 0.265), vec2(0.068, 0.262),vec2(0.287, 0.198));\n"
        "\td = min(d, s(uv, vec2(-0.244, 0.264), vec2(-0.139, 0.064),vec2(-0.021, -0.331)));\n"
        "\treturn min(d, s(uv, vec2(0.33, 0.304), vec2(0.253, 0.09),vec2(0.128, -0.094)));\n"
        "}\n"
        "\n"
        "float k34(vec2 uv) { // me\n"
        "\tfloat d = s(uv, vec2(-0.283, 0.293), vec2(0.069, 0.165),vec2(0.219, -0.315));\n"
        "\treturn min(d, s(uv, vec2(-0.19, -0.191), vec2(0.076, -0.021),vec2(0.258, 0.211)));\n"
        "}\n"
        "\n"
        "float k35(vec2 uv) { // mo\n"
        "\tfloat d = l(uv, vec2(-0.28, -0.28), vec2(0.28, -0.28));\n"
        "\td = min(d, s(uv, vec2(-0.07, 0.171), vec2(-0.077, 0.351),vec2(0.32, 0.267)));\n"
        "\td = min(d, l(uv, vec2(-0.07, -0.28), vec2(-0.07, 0.17)));\n"
        "\treturn min(d, l(uv, vec2(-0.32, -0.04), vec2(0.33, -0.04)));\n"
        "}\n"
        "\n"
        "float k36(vec2 uv) { // ya\n"
        "\tfloat d = l(uv, vec2(-0.1546, -0.3368), vec2(-0.0156, 0.3389));\n"
        "\td = min(d, s(uv, vec2(0.107, 0.07), vec2(0.41, -0.144),vec2(0.265, -0.222)));\n"
        "\treturn min(d,l(uv, vec2(-0.325, -0.1285), vec2(0.2631, -0.2219)));\n"
        "}\n"
        "\n"
        "float k37(vec2 uv) { // yu\n"
        "\tfloat d = s(uv, vec2(0.103, 0.239), vec2(0.216, -0.251),vec2(0.143, -0.248));\n"
        "\td = min(d, l(uv, vec2(-0.26, -0.25), vec2(0.1425, -0.248)));\n"
        "\treturn min(d, l(uv, vec2(-0.33, 0.24), vec2(0.34, 0.24)));\n"
        "}\n"
        "\n"
        "float k38(vec2 p) { // yo\n"
        "\tconst vec2 a = vec2(0);\n"
        "\tconst float b = 0.25;\n"
        "\tfloat c = abs(p.y)-0.25;\n"
        "\n"
        "\tfloat d = length(max(vec2(abs(c),p.x-b),a));\n"
        "\tfloat d1 = min(d, length(max(vec2(abs(p.y),p.x-b),a)));\n"
        "\td = min(d, length(max(vec2(abs(p.x-b),c),a)));\n"
        "\td = length(max(vec2(d,-p.x-0.25),a));\n"
        "\treturn min(d,length(max(vec2(d1,-p.x-0.22),a)));\n"
        "}\n"
        "\n"
        "float k39(vec2 uv) { // ra\n"
        "\tfloat d = s(uv, vec2(0.27, -0.1), vec2(0.264, 0.221),vec2(-0.159, 0.319));\n"
        "\td = min(d, l(uv, vec2(-0.3, -0.1), vec2(0.27, -0.1)));\n"
        "\treturn min(d, l(uv, vec2(-0.23, -0.3), vec2(0.23, -0.3)));\n"
        "}\n"
        "\n"
        "float k40(vec2 uv) { // ri\n"
        "\tfloat d = l(uv, vec2(-0.21, -0.31), vec2(-0.21, 0.06));\n"
        "\td = min(d, s(uv, vec2(0.21, -0.07), vec2(0.218, 0.254),vec2(-0.148, 0.317)));\n"
        "\treturn min(d, l(uv, vec2(0.21, -0.31), vec2(0.21, -0.07)));\n"
        "}\n"
        "\n"
        "float k41(vec2 uv) { // ru\n"
        "\tfloat d = s(uv, vec2(0.05, 0.237), vec2(0.109, 0.416),vec2(0.354, 0.052));\n"
        "\td = min(d, s(uv, vec2(-0.169, -0.301), vec2(-0.144, 0.2),vec2(-0.322, 0.317)));\n"
        "\treturn min(d, l(uv, vec2(0.05, -0.31), vec2(0.05, 0.2371)));\n"
        "}\n"
        "\n"
        "float k42(vec2 uv) { // re\n"
        "\tfloat d = s(uv, vec2(-0.21, 0.237), vec2(-0.216, 0.348),vec2(0.003, 0.26));\n"
        "\td = min(d, s(uv, vec2(0, 0.261), vec2(0.171, 0.192),vec2(0.322, -0.021)));\n"
        "\treturn min(d, l(uv, vec2(-0.21, -0.31), vec2(-0.21, 0.2371)));\n"
        "}\n"
        "\n"
        "float k43(vec2 uv) { // ro\n"
        "\treturn abs(sd_box(uv ,vec2(0.25,0.25)));\n"
        "}\n"
        "\n"
        "float k44(vec2 uv) { // wa\n"
        "\tfloat d = l(uv, vec2(-0.271, -0.28), vec2(-0.271, -0.04));\n"
        "\td = min(d, s(uv, vec2(0.28, -0.28), vec2(0.303, 0.193),vec2(-0.115, 0.313)));\n"
        "\treturn min(d, l(uv, vec2(-0.271, -0.28), vec2(0.28, -0.28)));\n"
        "}\n"
        "\n"
        "float k45(vec2 uv) { // wo\n"
        "\treturn min(l(uv, vec2(-0.255, -0.058), vec2(0.25, -0.058)),k28(uv));\n"
        "}\n"
        "\n"
        "float k46(vec2 uv) { // n\n"
        "\tfloat d = s(uv, vec2(0.313, -0.196), vec2(0.221, 0.217),vec2(-0.267, 0.279));\n"
        "\treturn min(d, s(uv, vec2(-0.078, -0.099), vec2(-0.14, -0.181),vec2(-0.273, -0.268)));\n"
        "}\n"
        "\n"
        "// Hiragana\n"
        "\n"
        "float h1(vec2 uv) { // a\n"
        "\tfloat d = s(uv, vec2(-0.175, 0.287), vec2(-0.318, 0.318),vec2(-0.306, 0.19));\n"
        "\td = min(d, s(uv, vec2(-0.306, 0.189), vec2(-0.266, -0.062),vec2(0.044, -0.082)));\n"
        "\td = min(d, s(uv, vec2(0.044, -0.082), vec2(0.264, -0.083),vec2(0.297, 0.071)));\n"
        "\td = min(d, s(uv, vec2(-0.175, 0.287), vec2(0.013, 0.225),vec2(0.105, -0.135)));\n"
        "\td = min(d, s(uv, vec2(-0.292, -0.237), vec2(0.022, -0.228),vec2(0.243, -0.266)));\n"
        "\td = min(d, s(uv, vec2(-0.097, -0.348), vec2(-0.131, 0.113),vec2(-0.035, 0.28)));\n"
        "\treturn min(d, s(uv, vec2(0.033, 0.333), vec2(0.333, 0.299),vec2(0.297, 0.071)));\n"
        "}\n"
        "\n"
        "float h2(vec2 uv) { // i\n"
        "\tfloat d = s(uv, vec2(-0.121, 0.271), vec2(-0.309, 0.317),vec2(-0.292, -0.274));\n"
        "\td = min(d, s(uv, vec2(0.319, 0.198), vec2(0.304, -0.062),vec2(0.175, -0.231)));\n"
        "\treturn min(d, s(uv, vec2(-0.121, 0.271), vec2(-0.037, 0.246),vec2(-0.028, 0.084)));\n"
        "}\n"
        "\n"
        "float h3(vec2 uv) { // u\n"
        "\tfloat d = s(uv, vec2(0.217, 0.143), vec2(0.12, 0.291),vec2(-0.129, 0.314));\n"
        "\td = min(d, s(uv, vec2(0.198, -0.084), vec2(0.306, -0.01),vec2(0.218, 0.141)));\n"
        "\td = min(d, s(uv, vec2(-0.195, -0.327), vec2(-0.037, -0.298),vec2(0.175, -0.283)));\n"
        "\treturn min(d, s(uv, vec2(0.197, -0.085), vec2(0.072, -0.162),vec2(-0.274, -0.065)));\n"
        "}\n"
        "\n"
        "float h4(vec2 uv) { // e\n"
        "\tfloat d = s(uv, vec2(0.093, 0.171), vec2(0.101, 0.386),vec2(0.345, 0.277));\n"
        "\td = min(d, s(uv, vec2(0.093, 0.17), vec2(0.081, -0.032),vec2(-0.311, 0.298)));\n"
        "\td = min(d, s(uv, vec2(-0.173, -0.337), vec2(-0.037, -0.298),vec2(0.175, -0.283)));\n"
        "\td = min(d, s(uv, vec2(0.165, -0.151), vec2(0.065, -0.14),vec2(-0.253, -0.119)));\n"
        "\treturn min(d, l(uv, vec2(0.1651, -0.1503), vec2(-0.3101, 0.2973)));\n"
        "}\n"
        "\n"
        "float h5(vec2 uv) { // o\n"
        "\tfloat d = s(uv, vec2(-0.103, 0.022), vec2(0.111, -0.047),vec2(0.23, 0.027));\n"
        "\td = min(d, s(uv, vec2(0.23, 0.027), vec2(0.357, 0.119),vec2(0.263, 0.249)));\n"
        "\td = min(d, s(uv, vec2(-0.286, 0.265), vec2(-0.414, 0.155),vec2(-0.104, 0.022)));\n"
        "\td = min(d, s(uv, vec2(-0.12, 0.192), vec2(-0.121, 0.383),vec2(-0.286, 0.265)));\n"
        "\td = min(d, s(uv, vec2(0.262, 0.25), vec2(0.158, 0.376),vec2(0.033, 0.244)));\n"
        "\td = min(d,s(uv, vec2(-0.305, -0.181), vec2(-0.074, -0.182),vec2(0.073, -0.214)));\n"
        "\td = min(d, s(uv, vec2(0.337, -0.131), vec2(0.27, -0.219),vec2(0.169, -0.277)));\n"
        "\treturn min(d, l(uv, vec2(-0.12, -0.3504), vec2(-0.12, 0.19)));\n"
        "}\n"
        "\n"
        "float h6(vec2 uv) { // ka\n"
        "\tfloat d = s(uv, vec2(-0.342, -0.13), vec2(-0.206, -0.147),vec2(-0.112, -0.156));\n"
        "\td = min(d, s(uv, vec2(0.094, -0.046), vec2(0.082, -0.181),vec2(-0.11, -0.156)));\n"
        "\td = min(d, s(uv, vec2(0.06, 0.239), vec2(0.107, 0.114),vec2(0.094, -0.045)));\n"
        "\td = min(d, s(uv, vec2(0.06, 0.239), vec2(0.02, 0.345),vec2(-0.145, 0.271)));\n"
        "\td = min(d, s(uv, vec2(0.34, 0.083), vec2(0.274, -0.103),vec2(0.176, -0.235)));\n"
        "\treturn min(d, s(uv, vec2(-0.104, -0.341), vec2(-0.184, 0.092),vec2(-0.326, 0.304)));\n"
        "}\n"
        "\n"
        "float h7(vec2 uv) { // ki\n"
        "\tfloat d = s(uv, vec2(-0.048, -0.349), vec2(0.091, -0.023),vec2(0.239, 0.124));\n"
        "\td = min(d, s(uv, vec2(-0.149, 0.087), vec2(0.033, 0.036),vec2(0.239, 0.124)));\n"
        "\td = min(d, s(uv, vec2(-0.241, 0.176), vec2(-0.237, 0.116),vec2(-0.149, 0.087)));\n"
        "\td = min(d, s(uv, vec2(-0.291, -0.051), vec2(-0.031, -0.05),vec2(0.294, -0.127)));\n"
        "\td = min(d, s(uv, vec2(-0.29, -0.209), vec2(0.027, -0.217),vec2(0.239, -0.278)));\n"
        "\treturn min(d, s(uv, vec2(0.201, 0.288), vec2(-0.252, 0.38),vec2(-0.241, 0.176)));\n"
        "}\n"
        "\n"
        "float h8(vec2 uv) { // ku\n"
        "\tfloat d = s(uv, vec2(0.147, -0.329), vec2(0.018, -0.207),vec2(-0.186, -0.07));\n"
        "\td = min(d, s(uv, vec2(-0.186, -0.07), vec2(-0.254, -0.02),vec2(-0.191, 0.025)));\n"
        "\treturn min(d, s(uv, vec2(-0.19, 0.026), vec2(0.028947, 0.168335),vec2(0.183612, 0.325139)));\n"
        "}\n"
        "\n"
        "float h9(vec2 uv) { // ke\n"
        "\tfloat d = s(uv, vec2(0.183, -0.332), vec2(0.265, 0.268),vec2(-0.009, 0.328));\n"
        "\td = min(d, s(uv, vec2(-0.099, -0.136), vec2(0.076, -0.12),vec2(0.332, -0.158)));\n"
        "\treturn min(d, s(uv, vec2(-0.229, -0.323), vec2(-0.309, 0.089),vec2(-0.235, 0.298)));\n"
        "}\n"
        "\n"
        "float h10(vec2 uv) { // ko\n"
        "\tfloat d = s(uv, vec2(-0.225, -0.272), vec2(0.00429, -0.252796),vec2(0.208268, -0.268477));\n"
        "\td = min(d, s(uv, vec2(-0.002435, -0.145273), vec2(0.093951, -0.205755),vec2(0.208268, -0.266237)));\n"
        "\treturn min(d, s(uv, vec2(0.266548, 0.255698), vec2(-0.452981, 0.36098),vec2(-0.195206, 0.009291)));\n"
        "}\n"
        "\n"
        "float h11(vec2 uv) { // sa\n"
        "\tfloat d = s(uv, vec2(-0.048, -0.349), vec2(0.091, -0.023),vec2(0.239, 0.124));\n"
        "\td = min(d, s(uv, vec2(-0.149, 0.087), vec2(0.033, 0.036),vec2(0.239, 0.124)));\n"
        "\td = min(d, s(uv, vec2(-0.241, 0.176), vec2(-0.237, 0.116),vec2(-0.149, 0.087)));\n"
        "\td = min(d,s(uv, vec2(-0.300558, -0.165434), vec2(-0.011401, -0.149753),vec2(0.275514, -0.234876)));\n"
        "\treturn min(d, s(uv, vec2(0.201, 0.288), vec2(-0.252, 0.38),vec2(-0.241, 0.176)));\n"
        "}\n"
        "\n"
        "float h12(vec2 uv) { // shi\n"
        "\tfloat d = s(uv, vec2(-0.068, 0.306), vec2(-0.201, 0.289),vec2(-0.2, 0.072));\n"
        "\td = min(d, s(uv, vec2(-0.065, 0.306), vec2(0.201, 0.343),vec2(0.306895, 0.038412)));\n"
        "\treturn min(d, l(uv, vec2(-0.2, 0.07), vec2(-0.19, -0.33)));\n"
        "}\n"
        "\n"
        "float h13(vec2 uv) { // su\n"
        "\tfloat d = s(uv, vec2(0.08, -0.056), vec2(0.076019, 0.125774),vec2(-0.051748, 0.136974));\n"
        "\td = min(d, s(uv, vec2(-0.053, 0.137), vec2(-0.191, 0.142),vec2(-0.18, 0.004)));\n"
        "\td = min(d, s(uv, vec2(-0.18, 0.004), vec2(-0.172, -0.057),vec2(-0.126, -0.082)));\n"
        "\td = min(d, s(uv, vec2(0.044, -0.048), vec2(-0.038, -0.126),vec2(-0.124, -0.083)));\n"
        "\td = min(d, s(uv, vec2(0.04, -0.052), vec2(0.124, 0.039),vec2(0.088, 0.146)));\n"
        "\td = min(d, s(uv, vec2(0.087226, 0.148175), vec2(0.046, 0.276),vec2(-0.149, 0.316)));\n"
        "\td = min(d,s(uv, vec2(0.336035, -0.230396), vec2(-0.002435, -0.234876),vec2(-0.340905, -0.214715)));\n"
        "\treturn min(d, l(uv, vec2(0.08, -0.0559), vec2(0.08, -0.35)));\n"
        "}\n"
        "\n"
        "float h14(vec2 uv) { // se\n"
        "\tfloat d = s(uv, vec2(0.353967, -0.147513), vec2(0.015497, -0.136313),vec2(-0.352113, -0.113912));\n"
        "\td = min(d, s(uv, vec2(-0.18, 0.163), vec2(-0.179515, 0.3565),vec2(0.282239, 0.264658)));\n"
        "\td = min(d, s(uv, vec2(0.146, 0.08), vec2(0.188095, 0.027211),vec2(0.179129, -0.328958)));\n"
        "\td = min(d, s(uv, vec2(0.146, 0.08), vec2(0.097, 0.135),vec2(-0.018126, 0.072013)));\n"
        "\treturn min(d, l(uv, vec2(-0.18, -0.31), vec2(-0.18, 0.16)));\n"
        "}\n"
        "\n"
        "float h15(vec2 uv) { // so\n"
        "\tfloat d = s(uv, vec2(0.174646, -0.31), vec2(-0.015884, -0.291),vec2(-0.215, -0.299));\n"
        "\td = min(d, s(uv, vec2(0.174646, -0.31), vec2(-0.097, -0.062),vec2(-0.332, -0.006)));\n"
        "\td = min(d, s(uv, vec2(0.33, -0.062), vec2(0.042, -0.057),vec2(-0.332, -0.006)));\n"
        "\td = min(d, s(uv, vec2(0.209, 0.309459), vec2(-0.077, 0.313),vec2(-0.068, 0.163)));\n"
        "\treturn min(d, s(uv, vec2(-0.068, 0.162), vec2(-0.056231, 0.013771),vec2(0.33, -0.062)));\n"
        "}\n"
        "\n"
        "float h16(vec2 uv) { // ta\n"
        "\tfloat d = s(uv, vec2(0.067052, -0.223675), vec2(-0.139168, -0.190074),vec2(-0.331939, -0.194555));\n"
        "\td = min(d, s(uv, vec2(-0.309524, 0.296019), vec2(-0.192964, 0.058572),vec2(-0.114511, -0.353599)));\n"
        "\td = min(d, s(uv, vec2(0.291205, -0.104952), vec2(0.129815, -0.111672),vec2(0.008773, -0.087032)));\n"
        "\treturn min(d, s(uv, vec2(-0.015884, 0.103373), vec2(-0.177274, 0.36098),vec2(0.322586, 0.289298)));\n"
        "}\n"
        "\n"
        "float h17(vec2 uv) { // chi\n"
        "\tfloat d = s(uv, vec2(-0.237155, 0.111585), vec2(-0.124465, -0.108956),vec2(-0.054034, -0.343574));\n"
        "\td = min(d, s(uv, vec2(-0.305239, -0.205149), vec2(-0.082206, -0.193419),vec2(0.255865, -0.226265)));\n"
        "\td = min(d, s(uv, vec2(0.241779, 0.048238), vec2(0.061, -0.086),vec2(-0.236, 0.111)));\n"
        "\td = min(d,s(uv, vec2(0.243, 0.23), vec2(0.139, 0.362),vec2(-0.194, 0.278164)));\n"
        "\treturn min(d, s(uv, vec2(0.243, 0.23), vec2(0.323, 0.113),vec2(0.243, 0.049)));\n"
        "}\n"
        "\n"
        "float h18(vec2 uv) { // tsu\n"
        "\tfloat d = s(uv, vec2(0.3, -0.072), vec2(0.237, -0.307),vec2(-0.324021, -0.165264));\n"
        "\td = min(d, s(uv, vec2(0.188, 0.182), vec2(0.324, 0.099),vec2(0.300471, -0.066725)));\n"
        "\treturn min(d, s(uv, vec2(-0.145594, 0.251), vec2(0.047, 0.253),vec2(0.186, 0.183)));\n"
        "}\n"
        "\n"
        "float h19(vec2 uv) { // te\n"
        "\tfloat d = s(uv, vec2(0.326296, -0.275535), vec2(0.190129, -0.280227),vec2(-0.316978, -0.233304));\n"
        "\td = min(d, s(uv, vec2(0.324, -0.274), vec2(-0.063424, -0.179),vec2(-0.071, 0.045)));\n"
        "\treturn min(d, s(uv, vec2(-0.071, 0.048), vec2(-0.077, 0.259),vec2(0.227692, 0.292241)));\n"
        "}\n"
        "\n"
        "float h20(vec2 uv) { // to\n"
        "\tfloat d = s(uv, vec2(-0.256, 0.164), vec2(-0.26298, -0.045609),vec2(0.234735, -0.160572));\n"
        "\td = min(d, s(uv, vec2(0.255, 0.274), vec2(-0.235, 0.353242),vec2(-0.256, 0.166)));\n"
        "\treturn min(d, s(uv, vec2(-0.132, -0.336536), vec2(-0.099, -0.158226),vec2(-0.062, -0.066)));\n"
        "}\n"
        "\n"
        "float h21(vec2 uv) { // na\n"
        "\tfloat d = s(uv, vec2(-0.333, -0.191072), vec2(-0.183158, -0.193419),vec2(0.011702, -0.212188));\n"
        "\td = min(d, s(uv, vec2(-0.325, 0.195), vec2(-0.205, 0.013),vec2(-0.118, -0.355)));\n"
        "\td = min(d, s(uv, vec2(0.131436, -0.233304), vec2(0.248822, -0.188726),vec2(0.323949, -0.132418)));\n"
        "\td = min(d, s(uv, vec2(-0.028209, 0.315703), vec2(0.161956, 0.357934),vec2(0.161956, 0.20074)));\n"
        "\td = min(d,s(uv, vec2(-0.032, 0.315), vec2(-0.162, 0.274),vec2(-0.098, 0.164)));\n"
        "\td = min(d, s(uv, vec2(0.333, 0.259395), vec2(0.251, 0.171),vec2(0.128, 0.129)));\n"
        "\td = min(d, s(uv, vec2(-0.096292, 0.160855), vec2(-0.041, 0.079),vec2(0.128, 0.129)));\n"
        "\treturn min(d, l(uv, vec2(0.161956, 0.198394), vec2(0.143175, -0.083148)));\n"
        "}\n"
        "\n"
        "float h22(vec2 uv) { // ni\n"
        "\tfloat d = s(uv, vec2(-0.251242, 0.322742), vec2(-0.312282, 0.02243),vec2(-0.23246, -0.327151));\n"
        "\td = min(d, s(uv, vec2(0.288733, -0.230957), vec2(0.086829, -0.207496),vec2(-0.063424, -0.219227)));\n"
        "\treturn min(d, s(uv, vec2(0.324, 0.24), vec2(-0.25, 0.329),vec2(-0.032, 0.024)));\n"
        "}\n"
        "\n"
        "float h23(vec2 uv) { // nu\n"
        "\tfloat d = s(uv, vec2(-0.071, 0.214817), vec2(-0.214, -0.052648),vec2(-0.230112, -0.294304));\n"
        "\td = min(d, s(uv, vec2(0.070395, -0.33419), vec2(0.025789, 0.010699),vec2(-0.151, 0.224)));\n"
        "\td = min(d, s(uv, vec2(-0.284, 0.239), vec2(-0.212, 0.285),vec2(-0.152, 0.225)));\n"
        "\td = min(d,s(uv, vec2(-0.04, -0.194), vec2(-0.171, -0.165264),vec2(-0.241, -0.081)));\n"
        "\td = min(d, s(uv, vec2(0.284037, -0.073763), vec2(0.187781, -0.233304),vec2(-0.04, -0.194)));\n"
        "\td = min(d, s(uv, vec2(0.268, 0.214), vec2(0.354, 0.082),vec2(0.285, -0.072)));\n"
        "\td = min(d, s(uv, vec2(0.268, 0.214), vec2(0.163, 0.35),vec2(0.058, 0.261)));\n"
        "\td = min(d, s(uv, vec2(0.056, 0.144), vec2(0.004, 0.199),vec2(0.058, 0.261)));\n"
        "\td = min(d, s(uv, vec2(0.057, 0.143), vec2(0.173, 0.043),vec2(0.367, 0.271)));\n"
        "\treturn min(d, s(uv, vec2(-0.284, 0.239), vec2(-0.415, 0.138),vec2(-0.242, -0.08)));\n"
        "}\n"
        "\n"
        "float h24(vec2 uv) { // ne\n"
        "\tfloat d = s(uv, vec2(-0.183158, -0.34592), vec2(-0.20194, 0.076392),vec2(-0.194896, 0.334473));\n"
        "\td = min(d, s(uv, vec2(0.183, -0.196), vec2(0.011, -0.27),vec2(-0.354, 0.189)));\n"
        "\td = min(d, s(uv, vec2(0.028137, 0.287549), vec2(0.24, 0.369),vec2(0.283, 0.132)));\n"
        "\td = min(d,s(uv, vec2(-0.006, 0.173), vec2(-0.043, 0.25),vec2(0.027, 0.287)));\n"
        "\td = min(d, s(uv, vec2(0.153, 0.123), vec2(0.032, 0.099),vec2(-0.006, 0.173)));\n"
        "\td = min(d, s(uv, vec2(0.183, -0.196), vec2(0.32, -0.135),vec2(0.283, 0.132)));\n"
        "\td = min(d, s(uv, vec2(0.376, 0.28), vec2(0.301, 0.16),vec2(0.153, 0.123)));\n"
        "\td = min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.1908, -0.1535)));\n"
        "\treturn min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.340455, -0.174649)));\n"
        "}\n"
        "\n"
        "float h25(vec2 uv) { // no\n"
        "\tfloat d = s(uv, vec2(0.008, -0.284), vec2(-0.042536, 0.308529),vec2(-0.225215, 0.238869));\n"
        "\td = min(d, s(uv, vec2(-0.31, -0.036), vec2(-0.361, 0.174012),vec2(-0.225215, 0.238869)));\n"
        "\td = min(d, s(uv, vec2(0.008, -0.284), vec2(-0.226, -0.28),vec2(-0.31, -0.036)));\n"
        "\td = min(d, s(uv, vec2(0.313, -0.032), vec2(0.338, 0.241),vec2(0.021, 0.298)));\n"
        "\treturn min(d, s(uv, vec2(0.008, -0.284), vec2(0.289169, -0.275179),vec2(0.313, -0.032)));\n"
        "}\n"
        "\n"
        "float h26(vec2 uv) { // ha\n"
        "\tfloat d = s(uv, vec2(-0.256402, 0.326023), vec2(-0.338065, 0.035291),vec2(-0.239389, -0.335351));\n"
        "\td = min(d, s(uv, vec2(-0.113493, -0.165332), vec2(0.196145, -0.167032),vec2(0.328846, -0.184034)));\n"
        "\td = min(d, s(uv, vec2(-0.042, 0.125), vec2(0.105975, 0.042091),vec2(0.350963, 0.247815)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(-0.128, 0.18),vec2(-0.042, 0.125)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(0, 0.336),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.179132, 0.174706), vec2(0.180833, 0.264817),vec2(0.097, 0.298)));\n"
        "\treturn min(d, l(uv, vec2(0.16, -0.338752), vec2(0.179132, 0.174706)));\n"
        "}\n"
        "\n"
        "float h27(vec2 uv) { // hi\n"
        "\tfloat d = s(uv, vec2(-0.322753, -0.262243), vec2(-0.20196, -0.255442),vec2(-0.050544, -0.297947));\n"
        "\td = min(d, s(uv, vec2(-0.050544, -0.297947), vec2(-0.397, 0.085),vec2(-0.215571, 0.261416)));\n"
        "\td = min(d, s(uv, vec2(-0.215571, 0.261416), vec2(-0.142, 0.334),vec2(0.002, 0.299)));\n"
        "\td = min(d, s(uv, vec2(0.128, -0.295), vec2(0.253989, -0.031017),vec2(0.354366, 0.013188)));\n"
        "\treturn min(d, s(uv, vec2(0.002, 0.299), vec2(0.274404, 0.222),vec2(0.128, -0.295)));\n"
        "}\n"
        "\n"
        "float h28(vec2 uv) { // fu\n"
        "\tfloat d = s(uv, vec2(-0.336363, 0.275018), vec2(-0.252999, 0.076095),vec2(-0.244493, -0.010615));\n"
        "\td = min(d, s(uv, vec2(0.167222, -0.255442), vec2(-0.026726, -0.255442),vec2(-0.198558, -0.314949)));\n"
        "\td = min(d, s(uv, vec2(0.167222, -0.255442), vec2(-0.166233, -0.14323),vec2(-0.009713, 0.009788)));\n"
        "\td = min(d, s(uv, vec2(-0.009713, 0.009788), vec2(0.235274, 0.241014),vec2(0, 0.310722)));\n"
        "\td = min(d, s(uv, vec2(0, 0.310722), vec2(-0.125402, 0.334524),vec2(-0.181545, 0.237613)));\n"
        "\treturn min(d, s(uv, vec2(0.342457, 0.261416), vec2(0.311833, 0.106699),vec2(0.219963, -0.017415)));\n"
        "}\n"
        "\n"
        "float h29(vec2 uv) { // he\n"
        "\tfloat d = s(uv, vec2(-0.030129, -0.173833), vec2(-0.101583, -0.267344),vec2(-0.171337, -0.163632));\n"
        "\td = min(d, s(uv, vec2(-0.030129, -0.173833), vec2(0.175729, 0.084596),vec2(0.35947, 0.225712)));\n"
        "\treturn min(d, l(uv, vec2(-0.351675, 0.081196), vec2(-0.171337, -0.163632)));\n"
        "}\n"
        "\n"
        "float h30(vec2 uv) { // ho\n"
        "\tfloat d = s(uv, vec2(-0.256402, 0.326023), vec2(-0.338065, 0.035291),vec2(-0.239389, -0.335351));\n"
        "\td = min(d, s(uv, vec2(-0.042, 0.125), vec2(0.105975, 0.042091),vec2(0.350963, 0.247815)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(-0.128, 0.18),vec2(-0.042, 0.125)));\n"
        "\td = min(d, s(uv, vec2(-0.066, 0.27), vec2(0, 0.336),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.179132, 0.174706), vec2(0.180833, 0.264817),vec2(0.097, 0.298)));\n"
        "\td = min(d, s(uv, vec2(0.310132, -0.301347), vec2(0.078755, -0.272444),vec2(-0.087973, -0.284346)));\n"
        "\td = min(d, s(uv, vec2(-0.093077, -0.085423), vec2(0.100872, -0.073522),vec2(0.318638, -0.102425)));\n"
        "\treturn min(d, l(uv, vec2(0.16, -0.285), vec2(0.179132, 0.174706)));\n"
        "}\n"
        "\n"
        "float h31(vec2 uv) { // ma\n"
        "\tfloat d = s(uv, vec2(-0.289987, -0.236059), vec2(0.088339, -0.219379),vec2(0.290021, -0.254129));\n"
        "\td = min(d, s(uv, vec2(-0.281642, -0.066479), vec2(0.022967, -0.055359),vec2(0.291412, -0.088719)));\n"
        "\td = min(d, s(uv, vec2(0.301148, 0.27685), vec2(0.032703, 0.053061),vec2(-0.200969, 0.121171)));\n"
        "\td = min(d, s(uv, vec2(-0.200969, 0.121171), vec2(-0.288596, 0.15592),vec2(-0.26356, 0.23237)));\n"
        "\td = min(d, s(uv, vec2(-0.26356, 0.23237), vec2(-0.214757, 0.327384),vec2(-0.076284, 0.311293)));\n"
        "\td = min(d, s(uv, vec2(-0.076284, 0.311293), vec2(0.039647, 0.283938),vec2(0.027139, 0.16426)));\n"
        "\treturn min(d, l(uv, vec2(0.01184, -0.348649), vec2(0.027139, 0.16426)));\n"
        "}\n"
        "\n"
        "float h32(vec2 uv) { // mi\n"
        "\tfloat d = s(uv, vec2(-0.05, -0.31), vec2(0.010664, -0.313037),vec2(-0.008658, -0.232582));\n"
        "\td = min(d, s(uv, vec2(-0.008658, -0.232582), vec2(-0.079504, 0.081192),vec2(-0.16, 0.19061)));\n"
        "\td = min(d, s(uv, vec2(-0.16, 0.19061), vec2(-0.27, 0.309),vec2(-0.321026, 0.176129)));\n"
        "\td = min(d, s(uv, vec2(-0.321026, 0.176129), vec2(-0.36, 0.07),vec2(-0.25179, -0.005699)));\n"
        "\td = min(d, s(uv, vec2(-0.25179, -0.005699), vec2(-0.005438, -0.1473),vec2(0.353625, 0.143947)));\n"
        "\td = min(d, s(uv, vec2(0.239305, -0.190745), vec2(0.242525, 0.235665),vec2(0.012274, 0.322556)));\n"
        "\treturn min(d, l(uv, vec2(-0.27, -0.3), vec2(-0.05, -0.31)));\n"
        "}\n"
        "\n"
        "float h33(vec2 uv) { // mu\n"
        "\tfloat d = s(uv, vec2(-0.303541, -0.22891), vec2(-0.141159, -0.225933),vec2(0.062935, -0.243798));\n"
        "\td = min(d, s(uv, vec2(0.189563, -0.267618), vec2(0.261071, -0.212534),vec2(0.334068, -0.10832)));\n"
        "\td = min(d, s(uv, vec2(0.140402, 0.302581), vec2(0.337048, 0.251962),vec2(0.222338, 0.048001)));\n"
        "\td = min(d, s(uv, vec2(0.140402, 0.302581), vec2(0.003346, 0.32789),vec2(-0.13818, 0.305558)));\n"
        "\td = min(d, s(uv, vec2(-0.13818, 0.305558), vec2(-0.240972, 0.26685),vec2(-0.157547, 0.131372)));\n"
        "\td = min(d, s(uv, vec2(-0.157547, 0.131372), vec2(-0.036, -0.081522),vec2(-0.211177, -0.0845)));\n"
        "\td = min(d, s(uv, vec2(-0.211177, -0.0845), vec2(-0.332589, -0.069282),vec2(-0.316597, 0.06841)));\n"
        "\td = min(d, s(uv, vec2(-0.316597, 0.06841), vec2(-0.301834, 0.175368),vec2(-0.209569, 0.147092)));\n"
        "\td = min(d, s(uv, vec2(-0.209569, 0.147092), vec2(-0.154, 0.129),vec2(-0.126, 0.06841)));\n"
        "\treturn min(d, l(uv, vec2(-0.133711, -0.066), vec2(-0.130731, -0.343545)));\n"
        "}\n"
        "\n"
        "float h34(vec2 uv) { // me\n"
        "\tfloat d = s(uv, vec2(-0.031688, 0.203557), vec2(-0.129642, 0.119877),vec2(-0.205478, -0.312734));\n"
        "\td = min(d, s(uv, vec2(0.101024, -0.341154), vec2(0.00465, 0.197241),vec2(-0.197578, 0.247765)));\n"
        "\td = min(d, s(uv, vec2(-0.197578, 0.247765), vec2(-0.32397, 0.261975),vec2(-0.319231, 0.108824)));\n"
        "\td = min(d, s(uv, vec2(-0.319231, 0.108824), vec2(-0.317651, -0.056957),vec2(-0.15966, -0.15169)));\n"
        "\td = min(d, s(uv, vec2(-0.15966, -0.15169), vec2(0.097864, -0.27642),vec2(0.262174, -0.121691)));\n"
        "\td = min(d, s(uv, vec2(0.262174, -0.121691), vec2(0.377507, 0.006198),vec2(0.279553, 0.160927)));\n"
        "\treturn min(d, s(uv, vec2(0.279553, 0.160927), vec2(0.198978, 0.280922),vec2(0.00623, 0.307762)));\n"
        "}\n"
        "\n"
        "float h35(vec2 uv) { // mo\n"
        "\tfloat d = s(uv, vec2(-0.284473, -0.214844), vec2(-0.071186, -0.183267),vec2(0.131042, -0.202213));\n"
        "\td = min(d, s(uv, vec2(-0.311331, -0.008012), vec2(-0.112263, 0.026723),vec2(0.115243, 0.012513)));\n"
        "\td = min(d, l(uv, vec2(-0.072766, -0.341154), vec2(-0.143861, 0.081984)));\n"
        "\td = min(d, s(uv, vec2(-0.143861, 0.081984), vec2(-0.1723, 0.329867),vec2(0.037828, 0.320393)));\n"
        "\treturn min(d, s(uv, vec2(0.037828, 0.320393), vec2(0.402785, 0.315657),vec2(0.230576, -0.017485)));\n"
        "\n"
        "}\n"
        "\n"
        "float h36(vec2 uv) { // ya\n"
        "\tfloat d = s(uv, vec2(-0.230756, -0.317471), vec2(-0.082245, 0.113561),vec2(-0.044327, 0.340919));\n"
        "\td = min(d, s(uv, vec2(-0.33187, -0.069588), vec2(-0.012729, -0.227475),vec2(0.184, -0.211687)));\n"
        "\td = min(d, s(uv, vec2(0.32063, -0.058536), vec2(0.344329, -0.188004),vec2(0.184, -0.211687)));\n"
        "\td = min(d, s(uv, vec2(0.32063, -0.058536), vec2(0.279553, 0.148296),vec2(0.028348, 0.066195)));\n"
        "\treturn min(d, l(uv, vec2(0.061526, -0.352206), vec2(0.069426, -0.210108)));\n"
        "}\n"
        "\n"
        "float h37(vec2 uv) { // yu\n"
        "\tfloat d = s(uv, vec2(-0.287633, 0.19882), vec2(-0.320811, 0.020408),vec2(-0.270254, -0.295367));\n"
        "\td = min(d, s(uv, vec2(-0.287633, 0.19882), vec2(-0.200738, -0.257474),vec2(0.131, -0.229)));\n"
        "\td = min(d, s(uv, vec2(0.131, -0.229), vec2(0.344329, -0.199056),vec2(0.319051, 0.00304)));\n"
        "\td = min(d, s(uv, vec2(0.319051, 0.00304), vec2(0.300092, 0.151454),vec2(0.132, 0.203)));\n"
        "\td = min(d, s(uv, vec2(0.132, 0.203), vec2(-0.044327, 0.24145),vec2(-0.134382, 0.067774)));\n"
        "\td = min(d, s(uv, vec2(-0.104364, 0.342498), vec2(0.151581, 0.238292),vec2(0.052047, -0.353785)));\n"
        "\treturn d;\n"
        "}\n"
        "\n"
        "float h38(vec2 uv) { // yo\n"
        "\tfloat d = s(uv, vec2(0.035258, 0.165025), vec2(0.004476, -0.077452),vec2(0.000854, -0.343454));\n"
        "\td = min(d, s(uv, vec2(0.035258, 0.165025), vec2(0.046122, 0.284454),vec2(-0.037171, 0.298931)));\n"
        "\td = min(d, s(uv, vec2(-0.037171, 0.298931), vec2(-0.22, 0.34),vec2(-0.274375, 0.253692)));\n"
        "\td = min(d, s(uv, vec2(-0.274375, 0.253692), vec2(-0.344, 0.121),vec2(-0.13676, 0.090834)));\n"
        "\td = min(d, s(uv, vec2(-0.13676, 0.090834), vec2(0.125, 0.06),vec2(0.286947, 0.273597)));\n"
        "\treturn min(d, s(uv, vec2(0.288758, -0.187834), vec2(0.142, -0.155),vec2(0.00666, -0.163)));\n"
        "}\n"
        "\n"
        "float h39(vec2 uv) { // ra\n"
        "\tfloat d = s(uv, vec2(-0.154067, -0.319705), vec2(0.029707, -0.278893),vec2(0.181924, -0.256632));\n"
        "\td = min(d, s(uv, vec2(-0.256163, 0.099545), vec2(-0.241313, -0.063703),vec2(-0.209756, -0.165733)));\n"
        "\td = min(d, s(uv, vec2(-0.256163, 0.099545), vec2(-0.085383, -0.048862),vec2(0.096534, -0.028456)));\n"
        "\td = min(d, s(uv, vec2(0.096534, -0.028456), vec2(0.328, -0.001),vec2(0.263601, 0.181169)));\n"
        "\treturn min(d, s(uv, vec2(0.263601, 0.181169), vec2(0.196, 0.344837),vec2(-0.196054, 0.288222)));\n"
        "}\n"
        "\n"
        "float h40(vec2 uv) { // ri\n"
        "\tfloat d = s(uv, vec2(-0.208931, 0.109127), vec2(-0.260077, -0.097026),vec2(-0.171424, -0.345772));\n"
        "\td = min(d, s(uv, vec2(-0.208931, 0.109127), vec2(-0.127098, -0.28103),vec2(0.041683, -0.279326)));\n"
        "\td = min(d, s(uv, vec2(0.041683, -0.279326), vec2(0.166137, -0.279326),vec2(0.207054, -0.153249)));\n"
        "\td = min(d, s(uv, vec2(0.207054, -0.153249), vec2(0.259904, 0.046088),vec2(0.174661, 0.175573)));\n"
        "\treturn min(d, s(uv, vec2(0.174661, 0.175573), vec2(0.099648, 0.303353),vec2(-0.120278, 0.330613)));\n"
        "}\n"
        "\n"
        "float h41(vec2 uv) { // ru\n"
        "\tfloat d = s(uv, vec2(0.179776, -0.309994), vec2(-0.014578, -0.291252),vec2(-0.21916, -0.298067));\n"
        "\td = min(d, s(uv, vec2(0.179776, -0.309994), vec2(0.033158, -0.141323),vec2(-0.309517, 0.081867)));\n"
        "\td = min(d, s(uv, vec2(-0.309517, 0.081867), vec2(0.123516, -0.132804),vec2(0.25479, 0.022236)));\n"
        "\td = min(d, s(uv, vec2(0.25479, 0.022236), vec2(0.331508, 0.109127),vec2(0.249675, 0.221574)));\n"
        "\td= min(d, s(uv, vec2(0.249675, 0.221574), vec2(0.150793, 0.330613),vec2(-0.038445, 0.31528)));\n"
        "\td = min(d, s(uv, vec2(-0.038445, 0.31528), vec2(-0.209385, 0.293077),vec2(-0.168507, 0.176974)));\n"
        "\td = min(d, s(uv, vec2(-0.168507, 0.176974), vec2(-0.134084, 0.121072),vec2(-0.041571, 0.136123)));\n"
        "\td = min(d, s(uv, vec2(0.25479, 0.022236), vec2(0.331508, 0.109127),vec2(0.249675, 0.221574)));\n"
        "\treturn min(d, s(uv, vec2(-0.041571, 0.136123), vec2(0.088, 0.169),vec2(0.074607, 0.312)));\n"
        "}\n"
        "\n"
        "float h42(vec2 uv) { // re\n"
        "\tfloat d = s(uv, vec2(-0.183158, -0.34592), vec2(-0.20194, 0.076392),vec2(-0.194896, 0.334473));\n"
        "\td = min(d,  s(uv, vec2(0.152, -0.219), vec2(0.011, -0.27),vec2(-0.354, 0.189)));\n"
        "\td = min(d, s(uv, vec2(0.152, -0.219), vec2(0.247138, -0.197006),vec2(0.203037, -0.049533)));\n"
        "\td = min(d, s(uv, vec2(0.203037, -0.049533), vec2(0.158936, 0.121671),vec2(0.177594, 0.243718)));\n"
        "\td = min(d, s(uv, vec2(0.177594, 0.243718), vec2(0.201, 0.318),vec2(0.267493, 0.279315)));\n"
        "\td = min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.1908, -0.1535)));\n"
        "\treturn min(d, l(uv, vec2(-0.157333, -0.193419), vec2(-0.340455, -0.174649)));\n"
        "}\n"
        "\n"
        "float h43(vec2 uv) { // ro\n"
        "\tfloat d = s(uv, vec2(0.17433, -0.296286), vec2(-0.09899, -0.280485),vec2(-0.214191, -0.287257));\n"
        "\td = min(d, s(uv, vec2(0.17433, -0.296286), vec2(-0.026707, -0.086351),vec2(-0.306803, 0.098753)));\n"
        "\td = min(d, s(uv, vec2(-0.306803, 0.098753), vec2(-0.159979, 0.008458),vec2(0.036541, -0.027659)));\n"
        "\td = min(d, s(uv, vec2(0.036541, -0.027659), vec2(0.251131, -0.057005),vec2(0.29179, 0.085209)));\n"
        "\treturn min(d, s(uv, vec2(0.29179, 0.085209), vec2(0.321155, 0.36738),vec2(-0.184826, 0.286115)));\n"
        "}\n"
        "\n"
        "float h44(vec2 uv) { // wa\n"
        "\tfloat d = s(uv, vec2(0.041058, -0.163101), vec2(-0.159979, -0.097638),vec2(-0.345204, 0.180018));\n"
        "\td = min(d, s(uv, vec2(0.041058, -0.163101), vec2(0.287272, -0.228565),vec2(0.318896, 0.012973)));\n"
        "\td = min(d, s(uv, vec2(0.318896, 0.012973), vec2(0.343743, 0.23871),vec2(0.034282, 0.279343)));\n"
        "\td = min(d, l(uv, vec2(-0.19, 0.34), vec2(-0.18, -0.35)));\n"
        "\td = min(d, l(uv, vec2(-0.342945, -0.176646), vec2(-0.144167, -0.196962)));\n"
        "\treturn min(d, l(uv, vec2(-0.1833, -0.12), vec2(-0.144167, -0.196962)));\n"
        "}\n"
        "\n"
        "float h45(vec2 uv) { // wo\n"
        "\tfloat d = s(uv, vec2(0.236574, -0.261088), vec2(-0.012916, -0.21905),vec2(-0.305921, -0.234996));\n"
        "\td = min(d, s(uv, vec2(-0.034674, -0.348063), vec2(-0.095596, -0.169765),vec2(-0.317526, 0.073764)));\n"
        "\td = min(d, s(uv, vec2(-0.317526, 0.073764), vec2(0.136488, -0.303126),vec2(0.075566, 0.175234)));\n"
        "\td = min(d, s(uv, vec2(-0.098497, 0.296999), vec2(-0.326229, 0.127398),vec2(0.330858, -0.059597)));\n"
        "\treturn min(d, s(uv, vec2(-0.098497, 0.296999), vec2(0.009, 0.362),vec2(0.288793, 0.305696)));\n"
        "}\n"
        "\n"
        "float h46(vec2 uv) { // n\n"
        "\tfloat d = s(uv, vec2(-0.32093, 0.31), vec2(-0.171901, -0.1093),vec2(-0.083194, -0.33));\n"
        "\td = min(d, s(uv, vec2(-0.32093, 0.31), vec2(-0.145289, -0.068),vec2(-0.002, -0.027)));\n"
        "\td = min(d, s(uv, vec2(-0.002, -0.027), vec2(0.066, -0.011),vec2(0.060512, 0.18679)));\n"
        "\td = min(d, s(uv, vec2(0.146704, 0.305019), vec2(0.300997, 0.314903),vec2(0.332647, 0.081638)));\n"
        "\treturn min(d, s(uv, vec2(0.060512, 0.18679), vec2(0.0605, 0.303042),vec2(0.146704, 0.305019)));\n"
        "}\n"
        "\n"
        "float hiragana(vec2 p, int c, float scale, int gs, float bevel, float rad)\n"
        "{\n"
        "\tc = int(fract(float(gs > 1 ? c: c - 1)/46.0)*47.0)+1;\n"
        "\t\t\n"
        "\tfloat s = 1.0/scale;\n"
        "\tp *= s;\n"
        "\t\n"
        "\tfloat d = 1.0;\n"
        "\t\n"
        "\tif (c == 1) d = h1(p);\n"
        "\tif (c == 2) d = h2(p);\n"
        "\tif (c == 3) d = h3(p);\n"
        "\tif (c == 4) d = h4(p);\n"
        "\tif (c == 5) d = h5(p);\n"
        "\tif (c == 6) d = h6(p);\n"
        "\tif (c == 7) d = h7(p);\n"
        "\tif (c == 8) d = h8(p);\n"
        "\tif (c == 9) d = h9(p);\n"
        "\tif (c == 10) d = h10(p);\n"
        "\tif (c == 11) d = h11(p);\n"
        "\tif (c == 12) d = h12(p);\n"
        "\tif (c == 13) d = h13(p);\n"
        "\tif (c == 14) d = h14(p);\n"
        "\tif (c == 15) d = h15(p);\n"
        "\tif (c == 16) d = h16(p);\n"
        "\tif (c == 17) d = h17(p);\n"
        "\tif (c == 18) d = h18(p);\n"
        "\tif (c == 19) d = h19(p);\n"
        "\tif (c == 20) d = h20(p);\n"
        "\tif (c == 21) d = h21(p);\n"
        "\tif (c == 22) d = h22(p);\n"
        "\tif (c == 23) d = h23(p);\n"
        "\tif (c == 24) d = h24(p);\n"
        "\tif (c == 25) d = h25(p);\n"
        "\tif (c == 26) d = h26(p);\n"
        "\tif (c == 27) d = h27(p);\n"
        "\tif (c == 28) d = h28(p);\n"
        "\tif (c == 29) d = h29(p);\n"
        "\tif (c == 30) d = h30(p);\n"
        "\tif (c == 31) d = h31(p);\n"
        "\tif (c == 32) d = h32(p);\n"
        "\tif (c == 33) d = h33(p);\n"
        "\tif (c == 34) d = h34(p);\n"
        "\tif (c == 35) d = h35(p);\n"
        "\tif (c == 36) d = h36(p);\n"
        "\tif (c == 37) d = h37(p);\n"
        "\tif (c == 38) d = h38(p);\n"
        "\tif (c == 39) d = h39(p);\n"
        "\tif (c == 40) d = h40(p);\n"
        "\tif (c == 41) d = h41(p);\n"
        "\tif (c == 42) d = h42(p);\n"
        "\tif (c == 43) d = h43(p);\n"
        "\tif (c == 44) d = h44(p);\n"
        "\tif (c == 45) d = h45(p);\n"
        "\tif (c == 46) d = h46(p);\n"
        "\n"
        "\treturn 1.0-clamp(0.0-(d-rad)/max(bevel, 0.00001), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float c_h(vec2 p, int c, float scale, int gs, float bevel, float rad) {\n"
        "\tif(gs > 1) {\n"
        "\t\tif(box(p,0.5) > 0.0) {\n"
        "\t\t\tvec3 gr = grid(p,gs);\n"
        "\t\t\treturn hiragana(gr.xy,int(gr.z),scale,gs,bevel,rad);\n"
        "\t\t}\n"
        "\t\treturn 1.0;\n"
        "\t}\n"
        "\tif (box(p,0.5*scale) > 0.0)\n"
        "\t\treturn hiragana(p,c,scale,gs,bevel,rad);\n"
        "\treturn 1.0;\n"
        "}\n"
        "\n"
        "float katakana(vec2 p, int c, float scale, int gs, float bevel, float rad)\n"
        "{\n"
        "\tc = int(fract(float(gs > 1 ? c: c - 1)/46.0)*47.0)+1;\n"
        "\t\t\n"
        "\tfloat s = 1.0/scale;\n"
        "\tp *= s;\n"
        "\t\n"
        "\tfloat d = 1.0;\n"
        "\t\n"
        "\tif (c == 1) d = k1(p);\n"
        "\tif (c == 2) d = k2(p);\n"
        "\tif (c == 3) d = k3(p);\n"
        "\tif (c == 4) d = k4(p);\n"
        "\tif (c == 5) d = k5(p);\n"
        "\tif (c == 6) d = k6(p);\n"
        "\tif (c == 7) d = k7(p);\n"
        "\tif (c == 8) d = k8(p);\n"
        "\tif (c == 9) d = k9(p);\n"
        "\tif (c == 10) d = k10(p);\n"
        "\tif (c == 11) d = k11(p);\n"
        "\tif (c == 12) d = k12(p);\n"
        "\tif (c == 13) d = k13(p);\n"
        "\tif (c == 14) d = k14(p);\n"
        "\tif (c == 15) d = k15(p);\n"
        "\tif (c == 16) d = k16(p);\n"
        "\tif (c == 17) d = k17(p);\n"
        "\tif (c == 18) d = k18(p);\n"
        "\tif (c == 19) d = k19(p);\n"
        "\tif (c == 20) d = k20(p);\n"
        "\tif (c == 21) d = k21(p);\n"
        "\tif (c == 22) d = k22(p);\n"
        "\tif (c == 23) d = k23(p);\n"
        "\tif (c == 24) d = k24(p);\n"
        "\tif (c == 25) d = k25(p);\n"
        "\tif (c == 26) d = k26(p);\n"
        "\tif (c == 27) d = k27(p);\n"
        "\tif (c == 28) d = k28(p);\n"
        "\tif (c == 29) d = k29(p);\n"
        "\tif (c == 30) d = k30(p);\n"
        "\tif (c == 31) d = k31(p);\n"
        "\tif (c == 32) d = k32(p);\n"
        "\tif (c == 33) d = k33(p);\n"
        "\tif (c == 34) d = k34(p);\n"
        "\tif (c == 35) d = k35(p);\n"
        "\tif (c == 36) d = k36(p);\n"
        "\tif (c == 37) d = k37(p);\n"
        "\tif (c == 38) d = k38(p);\n"
        "\tif (c == 39) d = k39(p);\n"
        "\tif (c == 40) d = k40(p);\n"
        "\tif (c == 41) d = k41(p);\n"
        "\tif (c == 42) d = k42(p);\n"
        "\tif (c == 43) d = k43(p);\n"
        "\tif (c == 44) d = k44(p);\n"
        "\tif (c == 45) d = k45(p);\n"
        "\tif (c == 46) d = k46(p);\n"
        "\n"
        "\treturn 1.0-clamp(0.0-(d-rad)/max(bevel, 0.00001), 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float c_k(vec2 p, int c, float scale, int gs, float bevel, float rad) {\n"
        "\tif(gs > 1) {\n"
        "\t\tif(box(p,0.5) > 0.0) {\n"
        "\t\t\tvec3 gr = grid(p,gs);\n"
        "\t\t\treturn katakana(gr.xy,int(gr.z),scale,gs,bevel,rad);\n"
        "\t\t}\n"
        "\t\treturn 1.0;\n"
        "\t}\n"
        "\tif (box(p,0.5*scale) > 0.0)\n"
        "\t\treturn katakana(p,c,scale,gs,bevel,rad);\n"
        "\treturn 1.0;\n"
        "}";
    add_output(d, Value_type::grayscale, "1.0 - c_$sys($uv-0.5, int($char), $scale, int($gs), $rad*$bevel*$bevel_map($uv), $rad)"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_patterns(Texture_node_registry& registry)
{
    registry.add(build_sine_wave(), Palette_visibility::visible, "patterns");
    registry.add(build_truchet(), Palette_visibility::visible, "patterns");
    registry.add(build_weave(), Palette_visibility::visible, "patterns");
    registry.add(build_pattern(), Palette_visibility::visible, "patterns");
    registry.add(build_beehive(), Palette_visibility::visible, "patterns");
    registry.add(build_cairo(), Palette_visibility::visible, "patterns");
    registry.add(build_arc_pavement(), Palette_visibility::visible, "patterns");
    registry.add(build_iching(), Palette_visibility::visible, "patterns");
    registry.add(build_runes(), Palette_visibility::visible, "patterns");
    registry.add(build_roman_numerals(), Palette_visibility::visible, "patterns");
    registry.add(build_seven_segment(), Palette_visibility::visible, "patterns");
    registry.add(build_scratches(), Palette_visibility::visible, "patterns");
    registry.add(build_profile(), Palette_visibility::visible, "patterns");
    registry.add(build_japanese_glyphs(), Palette_visibility::visible, "patterns");
}

} // namespace editor
