#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// sdPolygon - ported from Material Maker sdpolygon.mmg (MIT).
auto build_sdpolygon() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdpolygon";
    d.label    = "sdPolygon";
    d.category = "SDF";
    add_polygon(
        d, "polygon", "Polygon",
        {
            Point_2d{.x = 0.2f, .y = 0.2f},
            Point_2d{.x = 0.4f, .y = 0.7f},
            Point_2d{.x = 0.7f, .y = 0.4f}
        }
    );
    d.instance =
        "float sdPolygon_$(name)(vec2 p) {\n"
        "\tvec2 v[] = $polygon;\n"
        "\tint l = v.length();\n"
        "\tfloat d = dot(p-v[0],p-v[0]);\n"
        "\tfloat s = 1.0;\n"
        "\tint j = l-1;\n"
        "\tfor(int i=0; i<l; i++)\n"
        "\t{\n"
        "\t\tvec2 e = v[j] - v[i];\n"
        "\t\tvec2 w =\tp - v[i];\n"
        "\t\tvec2 b = w - e*clamp( dot(w,e)/dot(e,e), 0.0, 1.0 );\n"
        "\t\td = min( d, dot(b,b) );\n"
        "\t\tbvec3 c = bvec3(p.y>=v[i].y,p.y<v[j].y,e.x*w.y>e.y*w.x);\n"
        "\t\tif( all(c) || all(not(c)) ) s*=-1.0;\n"
        "\t\tj=i;\n"
        "\t}\n"
        "\treturn s*sqrt(d);\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdPolygon_$(name)($uv)"); // Output
    return d;
}


// Poly Curve - ported from Material Maker polycurve.mmg (MIT).
auto build_polycurve() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "polycurve";
    d.label    = "Poly Curve";
    d.category = "Generators";
    add_input(d, "in", Value_type::rgba, "vec4(vec3(step(abs($uv.y-0.5), 0.4999)), 1.0)");
    add_input(d, "width_map", Value_type::grayscale, "1.0", true);
    add_polyline(
        d, "curve", "curve",
        {
            Point_2d{.x = 0.826151967048645f, .y = 0.787355065345764f},
            Point_2d{.x = 0.639999985694885f, .y = 0.917500019073486f},
            Point_2d{.x = 0.407499998807907f, .y = 0.9375f},
            Point_2d{.x = 0.19081699848175f, .y = 0.869726002216339f},
            Point_2d{.x = 0.107500001788139f, .y = 0.732500016689301f},
            Point_2d{.x = 0.217896997928619f, .y = 0.63400399684906f},
            Point_2d{.x = 0.455000013113022f, .y = 0.722500026226044f},
            Point_2d{.x = 0.72035801410675f, .y = 0.69351202249527f},
            Point_2d{.x = 0.837499976158142f, .y = 0.535000026226044f},
            Point_2d{.x = 0.661969006061554f, .y = 0.406711995601654f},
            Point_2d{.x = 0.407499998807907f, .y = 0.497500002384186f},
            Point_2d{.x = 0.181207999587059f, .y = 0.355704009532928f},
            Point_2d{.x = 0.230000004172325f, .y = 0.144999995827675f},
            Point_2d{.x = 0.494720995426178f, .y = 0.130715996026993f}
        }
    );
    add_float(d, "width", "Width", 0.1f, 0.0f, 0.5f, 0.01f);
    add_float(d, "repeat", "Repeat", 10.0f, 1.0f, 16.0f, 1.0f);
    add_bool(d, "ends", "Ends", true);
    d.global =
        "vec2 curve(float t, vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\tvec2 e = c-b;\n"
        "\tvec2 f = a-d;\n"
        "\tvec2 g = a-b;\n"
        "\treturn (b+0.5*t*(e-g+t*(g+e+t*3.0*(e*3.0+f+t*5.0/3.0*(-e*3.0-f+t*0.4*(e*3.0+f))))));\n"
        "}\n"
        "\n"
        "vec2 dcurve(float t, vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\tvec2 e = c-b;\n"
        "\tvec2 f = a-d;\n"
        "\tvec2 g = a-b;\n"
        "\treturn 0.5*((((f+3.0*e)*((10.0*t-20.0)*t+9.0))*t+2.0*(g+e))*t+e-g);\n"
        "}\n"
        "vec2 solve_cubic(vec2 uv, vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\tfloat t = 0.5;\n"
        "\tvec2 pos, dv;\n"
        "\tfloat current_sign = 0.0;\n"
        "\tfloat dt = 0.25;\n"
        "\tfor (int i = 0; i < 20; ++i) {\n"
        "\t\tpos = curve(t, a, b, c, d);\n"
        "\t\tdv = dcurve(t, a, b, c, d);\n"
        "\t\tfloat new_sign = sign(dot(normalize(uv - pos), dv));\n"
        "\t\tif (new_sign != current_sign) {\n"
        "\t\t\tcurrent_sign = new_sign;\n"
        "\t\t\tdt *= 0.5;\n"
        "\t\t}\n"
        "\t\tt += dt*current_sign;\n"
        "\t}\n"
        "\tt = clamp(t, 0.0, 1.0);\n"
        "\treturn vec2(t, length(uv-curve(t, a, b, c, d)));\n"
        "}\n";
    d.instance =
        "vec2 bezier_uv_$name(vec2 uv, bool ends) {\t\n"
        "\tvec2 v[] = $curve;\n"
        "\tint l = v.length();\n"
        "\tvec2 best_bezier;\n"
        "\tif (ends) {\n"
        "\t\tbest_bezier = solve_cubic(uv, v[0], v[0], v[1], v[2]);\n"
        "\t} else {\n"
        "\t\tbest_bezier = vec2(0.0, 10000.0);\n"
        "\t}\n"
        "\tfloat offset = 0.0;\n"
        "\tfor (int i = 0; i < l-3; i++) {\n"
        "\t\tvec2 bezier = solve_cubic(uv, v[i], v[i+1], v[i+2], v[i+3]);\n"
        "\t\tif (abs(bezier.y) < abs(best_bezier).y) {\n"
        "\t\t\tbest_bezier = bezier;\n"
        "\t\t\toffset = float(i)+1.0;\n"
        "\t\t}\n"
        "\t}\n"
        "\tfloat width;\n"
        "\tfloat offset_min;\n"
        "\tfloat offset_max;\n"
        "\tif (ends) {\n"
        "\t\tvec2 bezier = solve_cubic(uv, v[l-3], v[l-2], v[l-1], v[l-1]);\n"
        "\t\tif (abs(bezier.y) < abs(best_bezier).y) {\n"
        "\t\t\tbest_bezier = bezier;\n"
        "\t\t\toffset = float(l-2);\n"
        "\t\t}\n"
        "\t\twidth = $width*$width_map(vec2((best_bezier.x+offset)/float(l-1), 0.0));\n"
        "\t\toffset_min = 0.0;\n"
        "\t\toffset_max = float(l-2);\n"
        "\t} else {\n"
        "\t\twidth = $width*$width_map(vec2((best_bezier.x+offset-1.0)/float(l-3), 0.0));\n"
        "\t\toffset_min = 1.0;\n"
        "\t\toffset_max = float(l-3);\n"
        "\t}\n"
        "\tvec2 local_uv = vec2(best_bezier.x, best_bezier.y/width+0.5);\n"
        "\tvec2 uvtest = vec2(0.0);\n"
        "\tif (offset <= offset_min && local_uv.x <= 0.0 || offset >= offset_max && local_uv.x >= 1.0) {\n"
        "\t\tuvtest = step(vec2(0.5), abs(local_uv-vec2(0.5)));\n"
        "\t}\n"
        "\treturn mix(vec2(fract($repeat*local_uv.x), local_uv.y), vec2(0.0), max(uvtest.x, uvtest.y));\n"
        "}\n";
    add_output(d, Value_type::rgba, "$in(bezier_uv_$name($uv, $ends))"); // Output
    return d;
}


// Splines - ported from Material Maker splines.mmg (MIT).
auto build_splines() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "splines";
    d.label    = "Splines";
    d.category = "Generators";
    add_input(d, "in_edge", Value_type::rgba, "vec4(1.0)", true);
    add_input(d, "in_fill", Value_type::rgba, "vec4(0.0)", true);
    add_input(d, "in_guide", Value_type::rgba, "vec4(0.0)");
    add_splines(
        d, "splines", "splines",
        {}
    );
    d.global =
        "/* https://iquilezles.org/articles/distfunctions2d/, https://www.shadertoy.com/view/4lcBWn */\n"
        "vec2 distance_to_segment(vec2 p, vec3 b, vec3 a) {\n"
        "\tp  -= a.xy;\n"
        "\tb.xy -= a.xy;\n"
        "\tfloat h = dot(b.xy, b.xy);\n"
        "\tvec2  q = vec2(dot(p,vec2(b.y,-b.x)), dot(p,b.xy))/h;\n"
        "   \n"
        "\tq.x = abs(q.x);\n"
        "\t\n"
        "\tfloat cz = a.z-b.z;\n"
        "\tvec2  c = vec2(sqrt(h-cz*cz), cz);\n"
        "\t\n"
        "\tfloat k = c.x*q.y - c.y*q.x;\n"
        "\tfloat m = dot(c, q);\n"
        "\tfloat n = dot(q, q);\n"
        "\t\n"
        "\t\t if( k < 0.0 ) return vec2(sqrt(h*(n)) - a.z, 0.0);\n"
        "\telse if( k > c.x ) return vec2(sqrt(h*(n+1.0-2.0*q.y)) - b.z, 1.0);\n"
        "\t\t\t\t\t   return vec2(m\t\t\t\t\t   - a.z, k/c.x);\n"
        "}\n"
        "\n"
        "float distance_to_cubic_bezier_2(vec2 uv, vec4 a, vec4 b, vec4 c, vec4 d, float t0, float t1, float s) {\n"
        "\tfloat rv = 100000000000.0;\n"
        "\tt0 = clamp(t0, 0.0, 1.0);\n"
        "\tt1 = clamp(t1, 0.0, 1.0);\n"
        "\tfloat bt = t0;\n"
        "\n"
        "\tvec4 lp = d+t0*(c+t0*(b+t0*a));\n"
        "\tfor (float t = t0+s; t < t1+0.5*s; t += s) {\n"
        "\t\tvec4 p = d+t*(c+t*(b+t*a));\n"
        "\t\tvec2 dts = distance_to_segment(uv, lp.xyz, p.xyz);\n"
        "\t\tif (rv > dts.x) {\n"
        "\t\t\trv = dts.x;\n"
        "\t\t\tbt = t-s*p.y;\n"
        "\t\t}\n"
        "\t\tlp = p;\n"
        "\t}\n"
        "\treturn clamp(bt, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "vec4 distance_to_cubic_bezier(vec2 uv, vec4 p0, vec4 p1, vec4 p2, vec4 p3) {\n"
        "\tfloat rv = 1000.0;\n"
        "\tvec4 a = p3-p0+3.0*(p1-p2);\n"
        "\tvec4 b = 3.0*(p0+p2-2.0*p1);\n"
        "\tvec4 c = 3.0*(p1-p0);\n"
        "\tvec4 d = p0;\n"
        "\tfloat t = distance_to_cubic_bezier_2(uv, a, b, c, d, 0.0, 1.0, 0.1);\n"
        "\tt = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.1, t+0.1, 0.01);\n"
        "\tt = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.01, t+0.01, 0.001);\n"
        "\tt = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.001, t+0.001, 0.0001);\n"
        "\tvec4 p = d+t*(c+t*(b+t*a));\n"
        "\tvec2 tangent = (3.0*a.xy*t+2.0*b.xy)*t+c.xy;\n"
        "\ttangent = vec2(tangent.y, -tangent.x);\n"
        "\treturn vec4(p.w, sign(dot(uv-p.xy, tangent))*length(p.xy-uv)/p.z, sign(dot(uv-p.xy, tangent))*length(p.xy-uv), 1.0);\n"
        "}";
    d.instance =
        "vec4 $(name)_splines(vec2 uv) {\n"
        "\tvec2 edge_uv = vec2(0.0, 10000000.0);\n"
        "\tfloat closest = 1000.0;\n"
        "\tfloat signed_distance = 10000000.0;\n"
        "\tfor (int i = 0; i < $splines.length(); i += 4) {\n"
        "\t\tvec4 d = distance_to_cubic_bezier(uv, $splines[i], $splines[i+1], $splines[i+2], $splines[i+3]);\n"
        "\t\tif (abs(edge_uv.y) > abs(d.y)) {\n"
        "\t\t\tedge_uv = d.xy;\n"
        "\t\t}\n"
        "\t\tif (abs(closest) > abs(d.z)) {\n"
        "\t\t\tclosest = d.z;\n"
        "\t\t}\n"
        "\t}\n"
        "\tif (abs(edge_uv.y) < 1.0) {\n"
        "\t\treturn $in_edge(vec2(edge_uv.x, 0.5+0.5*edge_uv.y));\n"
        "\t} else if (closest > 0.0) {\n"
        "\t\treturn $in_fill(uv);\n"
        "\t}\n"
        "\treturn vec4(0.0);\n"
        "}";
    add_output(d, Value_type::rgba, "mix($(name)_splines($uv), $in_guide($uv), 0.5*$in_guide($uv).a)"); // Output
    return d;
}


// Distort - ported from Material Maker distort.mmg (MIT).
auto build_distort() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "distort";
    d.label    = "Distort";
    d.category = "Transform";
    add_input(d, "in", Value_type::rgba, "vec4(0.0)", true);
    add_lattice(
        d, "lattice", "Lattice", 1, 1,
        {
            Point_2d{.x = 0.0f, .y = 0.0f},
            Point_2d{.x = 1.0f, .y = 0.0f},
            Point_2d{.x = 0.0f, .y = 1.0f},
            Point_2d{.x = 1.0f, .y = 1.0f}
        }
    );
    d.global =
        "float perspective_transform_coord(vec2 p, vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\tvec2 ab = b-a;\n"
        "\tvec2 ac = c-a;\n"
        "\t// vec2 axb = a+x*ab;\n"
        "\tvec2 cd = d-c;\n"
        "\tvec2 abcd = cd-ab;\n"
        "\tvec2 pa = a-p;\n"
        "\t// vec2 cxd = c+x*cd;\n"
        "\t// vec2 v1 = ac+x*abcd;\n"
        "\t// vec2 v2 = pa+x*ab;\n"
        "\t// (ac.x+x*abcd.x)*(pa.y+x*ab.y)-(ac.y+x*abcd.y)*(pa.x+x*ab.x) = 0;\n"
        "\t// (ac.x*pa.y-ac.y*pa.x)+x*(abcd.x*pa.y+ac.x*ab.y-abcd.y*pa.x-ac.y*ab.x)+x*x*(abcd.x*ab.y-abcd.y*ab.x) = 0\n"
        "\tfloat aa = abcd.x*ab.y-abcd.y*ab.x;\n"
        "\tfloat bb = abcd.x*pa.y+ac.x*ab.y-abcd.y*pa.x-ac.y*ab.x;\n"
        "\tfloat cc = ac.x*pa.y-ac.y*pa.x;\n"
        "\tfloat delta = bb*bb-4.0*aa*cc;\n"
        "\tif (abs(aa) < 0.00001) {\n"
        "\t\treturn -cc/bb;\n"
        "\t} else if (delta >= 0.0) {\n"
        "\t\tfloat s1 = (-bb-sqrt(delta))/(2.0*aa);\n"
        "\t\tfloat s2 = (-bb+sqrt(delta))/(2.0*aa);\n"
        "\t\treturn (abs(s1-0.5) < abs(s2-0.5)) ? s1 : s2;\n"
        "\t}\n"
        "\treturn 0.0;\n"
        "}\n"
        "\n"
        "vec2 perspective_transform(vec2 p, vec2 a, vec2 b, vec2 c, vec2 d) {\n"
        "\treturn vec2(perspective_transform_coord(p, a, b, d, c), perspective_transform_coord(p, a, d, b, c));\n"
        "}\n";
    d.instance =
        "vec4 distort_$(name)(vec2 uv) {\n"
        "\tvec2 p[] = $lattice;\n"
        "\tivec2 lsize = $lattice_size;\n"
        "\tvec2 luv;\n"
        "\tbool inside = false;\n"
        "\tfor (int y = 0; y < lsize.y; ++y) {\n"
        "\t\tint yi0 = y*(lsize.x+1);\n"
        "\t\tint yi1 = yi0+lsize.x+1;\n"
        "\t\tfor (int x = 0; x < lsize.x; ++x) {\n"
        "\t\t\tluv = perspective_transform(uv, p[yi0+x], p[yi0+x+1], p[yi1+x+1], p[yi1+x]);\n"
        "\t\t\tvec2 luv_m05 = luv-vec2(0.5);\n"
        "\t\t\tinside = abs(luv_m05.x) < 0.5 && abs(luv_m05.y) < 0.5;\n"
        "\t\t\tif (inside) {\n"
        "\t\t\t\tluv += vec2(float(x), float(y));\n"
        "\t\t\t\tluv /= vec2(float(lsize.x), float(lsize.y));\n"
        "\t\t\t\treturn $in(luv);\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\t/*\n"
        "\t\tP0 = p0+x*(p1-p0)\n"
        "\t\tP1 = p3+x*(p2-p3)\n"
        "\t\tP = a+x*(b-a)+y*(d-a)+xy*(c-b)+xy*(a-d)\n"
        "\t*/\n"
        "\treturn inside ? $in(luv) : vec4(0.0);\n"
        "}\n";
    add_output(d, Value_type::rgba, "distort_$(name)($uv)"); // Output
    return d;
}

} // anonymous namespace

void register_texture_nodes_point_lists(Texture_node_registry& registry)
{
    registry.add(build_sdpolygon(), Palette_visibility::visible, "point_lists");
    registry.add(build_polycurve(), Palette_visibility::visible, "point_lists");
    registry.add(build_splines(), Palette_visibility::visible, "point_lists");
    registry.add(build_distort(), Palette_visibility::visible, "point_lists");
}

} // namespace editor
