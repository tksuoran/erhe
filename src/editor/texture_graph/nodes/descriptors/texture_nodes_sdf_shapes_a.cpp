#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// sdCircle - ported from Material Maker sdcircle.mmg (MIT).
auto build_sdcircle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdcircle";
    d.label    = "sdCircle";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    add_output(d, Value_type::sdf2d, "length($uv-vec2($cx+0.5, $cy+0.5))-$r"); // Output
    return d;
}

// sdBox - ported from Material Maker sdbox.mmg (MIT).
auto build_sdbox() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdbox";
    d.label    = "sdBox";
    d.category = "SDF";
    add_float(d, "w", "Width", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    d.global =
        "float sd_box(vec2 uv, vec2 size) {\n"
        "\tvec2 d = abs(uv)-size;\n"
        "\treturn length(max(d, vec2(0)))+min(max(d.x, d.y), 0.0);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sd_box($uv-vec2($cx+0.5, $cy+0.5), vec2($w, $h))"); // Output
    return d;
}

// sdLine - ported from Material Maker sdline2.mmg (MIT).
auto build_sdline2() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdline2";
    d.label    = "sdLine";
    d.category = "SDF";
    add_input(d, "profile", Value_type::grayscale, "1.0");
    add_float(d, "ax", "A X", -0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "ay", "A Y", -0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "bx", "B X", 0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "by", "B Y", 0.3f, -1.0f, 1.0f, 0.01f);
    add_float(d, "r", "Width", 0.1f, 0.0f, 1.0f, 0.01f);
    d.global =
        "vec2 sdLine(vec2 p, vec2 a, vec2 b) {\n"
        "\tvec2 pa = p-a, ba = b-a;\n"
        "\tfloat h = clamp(dot(pa,ba)/dot(ba,ba), 0.0, 1.0);\n"
        "\treturn vec2(length(pa-ba*h), h);\n"
        "}\n";
    d.code =
        "vec2 $(name_uv)_sdl = sdLine($uv, vec2($ax+0.5, $ay+0.5), vec2($bx+0.5, $by+0.5));";
    add_output(d, Value_type::sdf2d, "$(name_uv)_sdl.x-$r*$profile(vec2($(name_uv)_sdl.y, 0.5))"); // Output
    return d;
}

// sdRhombus - ported from Material Maker sdrhombus.mmg (MIT).
auto build_sdrhombus() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdrhombus";
    d.label    = "sdRhombus";
    d.category = "SDF";
    add_float(d, "w", "Width", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    d.global =
        "float sdr_ndot(vec2 a, vec2 b) { return a.x*b.x - a.y*b.y; }\n"
        "float sdRhombus(in vec2 p, in vec2 b) {\n"
        "\tvec2 q = abs(p);\n"
        "\tfloat h = clamp((-2.0*sdr_ndot(q,b)+sdr_ndot(b,b))/dot(b,b),-1.0,1.0);\n"
        "\tfloat d = length( q - 0.5*b*vec2(1.0-h,1.0+h) );\n"
        "\treturn d * sign( q.x*b.y + q.y*b.x - b.x*b.y );\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdRhombus($uv-vec2($cx+0.5, $cy+0.5), vec2($w, $h))"); // Output
    return d;
}

// sdArc - ported from Material Maker sdarc.mmg (MIT).
auto build_sdarc() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdarc";
    d.label    = "sdArc";
    d.category = "SDF";
    add_float(d, "a1", "Angle 1", 30.0f, -180.0f, 180.0f, 1.0f);
    add_float(d, "a2", "Angle 2", 150.0f, -180.0f, 180.0f, 1.0f);
    add_float(d, "r1", "Radius", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r2", "Width", 0.1f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float sdArc(vec2 p, float a1, float a2, float ra, float rb) {\n"
        "\tfloat amid = 0.5*(a1+a2)+1.6+3.14*step(a1, a2);\n"
        "\tfloat alength = 0.5*(a1-a2)-1.6+3.14*step(a1, a2);\n"
        "\tvec2 sca = vec2(cos(amid), sin(amid));\n"
        "\tvec2 scb = vec2(cos(alength), sin(alength));\n"
        "\tp *= mat2(vec2(sca.x,sca.y),vec2(-sca.y,sca.x));\n"
        "\tp.x = abs(p.x);\n"
        "\tfloat k = (scb.y*p.x>scb.x*p.y) ? dot(p.xy,scb) : length(p.xy);\n"
        "\treturn sqrt( max(0.0, dot(p,p) + ra*ra - 2.0*ra*k) ) - rb;\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdArc($uv-vec2(0.5), mod($a1, 360.0)*0.01745329251, mod($a2, 360.0)*0.01745329251, $r1, $r2)"); // Output
    return d;
}

// sdNgon - ported from Material Maker sdngon.mmg (MIT).
auto build_sdngon() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdngon";
    d.label    = "sdNgon";
    d.category = "SDF";
    d.includes = {&mm_include_sdrotate(), &mm_include_sdcirclerepeat()};
    add_float(d, "n", "N", 5.0f, 3.0f, 12.0f, 1.0f);
    add_float(d, "r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rot", "Rotation", 0.0f, -180.0f, 180.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdNgon(vec2 p, float r, float n) {\n"
        "\tp = circle_repeat_transform_2d(p, n);\n"
        "\tvec2 d = abs(p)-vec2(r*tan(3.14159265359/n), r);\n"
        "\treturn p.y < r ? p.y-r : length(max(d,vec2(0)))+min(max(d.x,d.y),0.0);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdNgon(sdf2d_rotate($uv-vec2($cx, $cy), $rot*0.01745329251-1.57079632679)-vec2(0.5), $r, $n)"); // Output
    return d;
}

// sdArrow - ported from Material Maker sdarrow.mmg (MIT).
auto build_sdarrow() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdarrow";
    d.label    = "sdArrow";
    d.category = "SDF";
    add_float(d, "ax", "A X", -0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "ay", "A Y", -0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bx", "B X", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "by", "B Y", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "k", "Ratio", 0.55f, 0.0f, 1.0f, 0.01f);
    add_float(d, "wh", "Head", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "wt", "Tail", 0.1f, 0.0f, 1.0f, 0.01f);
    d.global =
        "// The MIT License, Copyright \xC2\xA9 2021 Inigo Quilez\n"
        "// https://www.shadertoy.com/view/slj3Dd\n"
        "\n"
        "float sdArrow( in vec2 p, vec2 a, vec2 b, float w1, float w2, float k)\n"
        "{\n"
        "\t// constant setup\n"
        "\tvec2  ba = b - a;\n"
        "\tfloat l2 = dot(ba,ba);\n"
        "\tfloat l = sqrt(l2);\n"
        "\t\n"
        "\n"
        "\t// pixel setup\n"
        "\tp = p-a;\n"
        "\tp = mat2(vec2(ba.x,-ba.y),vec2(ba.y,ba.x))*p/l;\n"
        "\tp.y = abs(p.y);\n"
        "\tvec2 pz = p-vec2(l-w2*k,w2);\n"
        "\t\n"
        "\n"
        "\t// === distance (four segments) === \n"
        "\n"
        "\tvec2 q = p;\n"
        "\tq.x -= clamp( q.x, 0.0, l-w2*k );\n"
        "\tq.y -= w1;\n"
        "\tfloat di = dot(q,q);\n"
        "\t\n"
        "\t//----\n"
        "\tq = pz;\n"
        "\tq.y -= clamp( q.y, w1-w2, 0.0 );\n"
        "\tdi = min( di, dot(q,q) );\n"
        "\t//----\n"
        "\tif( p.x<w1 ) // conditional is optional\n"
        "\t{\n"
        "\tq = p;\n"
        "\tq.y -= clamp( q.y, 0.0, w1 );\n"
        "\tdi = min( di, dot(q,q) );\n"
        "\t}\n"
        "\t//----\n"
        "\tif( pz.x>0.0 ) // conditional is optional\n"
        "\t{\n"
        "\tq = pz;\n"
        "\tq -= vec2(k,-1.0)*clamp( (q.x*k-q.y)/(k*k+1.0), 0.0, w2 );\n"
        "\tdi = min( di, dot(q,q) );\n"
        "\t}\n"
        "\t\n"
        "\t// === sign === \n"
        "\t\n"
        "\tfloat si = 1.0;\n"
        "\tfloat z = l - p.x;\n"
        "\tif( min(p.x,z)>0.0 ) //if( p.x>0.0 && z>0.0 )\n"
        "\t{\n"
        "\t  float h = (pz.x<0.0) ? w1 : z/k;\n"
        "\t  if( p.y<h ) si = -1.0;\n"
        "\t}\n"
        "\treturn si*sqrt(di);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdArrow($uv-0.5,vec2($ax,$ay),vec2($bx,$by),$wt,$wh,$k/$wh*distance(vec2($ax,$ay),vec2($bx,$by)))"); // Output
    return d;
}

// sdEllipse - ported from Material Maker sdellipse.mmg (MIT).
auto build_sdellipse() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdellipse";
    d.label    = "sdEllipse";
    d.category = "SDF";
    add_float(d, "w", "Width", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    d.global =
        "// The MIT License, Copyright \xC2\xA9 2015 Inigo Quilez\n"
        "float sd_ellipse( vec2 p, vec2 ab )\n"
        "{\n"
        "\t// symmetry\n"
        "\tp = abs( p );\n"
        "\n"
        "\t// find root with Newton solver\n"
        "\tvec2 q = ab*(p-ab);\n"
        "\tfloat w = (q.x<q.y)? 1.570796327 : 0.0;\n"
        "\tfor( int i=0; i<5; i++ )\n"
        "\t{\n"
        "\t\tvec2 cs = vec2(cos(w),sin(w));\n"
        "\t\tvec2 u = ab*vec2( cs.x,cs.y);\n"
        "\t\tvec2 v = ab*vec2(-cs.y,cs.x);\n"
        "\t\tw = w + dot(p-u,v)/(dot(p-u,u)+dot(v,v));\n"
        "\t}\n"
        "\t\n"
        "\t// compute final point and distance\n"
        "\tfloat d = length(p-ab*vec2(cos(w),sin(w)));\n"
        "\t\n"
        "\t// return signed distance\n"
        "\treturn (dot(p/ab,p/ab)>1.0) ? d : -d;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sd_ellipse($uv-vec2($cx+0.5, $cy+0.5), vec2($w, $h))"); // Output
    return d;
}

// sdTunnel - ported from Material Maker sdtunnel.mmg (MIT).
auto build_sdtunnel() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdtunnel";
    d.label    = "sdTunnel";
    d.category = "SDF";
    add_float(d, "w", "Width", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    d.global =
        "// The MIT License, Copyright \xC2\xA9 2021 Inigo Quilez, https://www.shadertoy.com/view/flSSDy\n"
        "float sdTunnel(vec2 p, vec2 wh) {\n"
        "\tp.x = abs(p.x);\n"
        "\tvec2 q = p - wh;\n"
        "\tvec2 v1 = vec2(max(q.x,0.0),q.y);\n"
        "\tfloat d1 = dot(v1, v1);\n"
        "\tq.x = (p.y>0.0) ? q.x : length(p)-wh.x;\n"
        "\tvec2 v2 = vec2(q.x,max(q.y,0.0));\n"
        "\tfloat d2 = dot(v2, v2);\n"
        "\tfloat d = sqrt( min(d1,d2) );\n"
        "\t\n"
        "\treturn (max(q.x,q.y)<0.0) ? -d : d;\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdTunnel($uv-vec2($cx+0.5, $cy+0.5), vec2($w, $h))"); // Output
    return d;
}

// sdStairs - ported from Material Maker sdstairs.mmg (MIT).
auto build_sdstairs() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdstairs";
    d.label    = "sdStairs";
    d.category = "SDF";
    add_float(d, "w", "Width", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Height", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -1.0f, 1.0f, 0.01f);
    add_float(d, "steps", "Steps", 3.0f, 1.0f, 16.0f, 1.0f);
    d.global =
        "// The MIT License, Copyright \xC2\xA9 2022 Inigo Quilez\n"
        "//https://www.shadertoy.com/view/7tKSWt\n"
        "float sdStairs(in vec2 p, in vec2 wh, float n) {\n"
        "\tvec2 ba = wh*n;\n"
        "\tfloat d = min(dot2(p-vec2(clamp(p.x,0.0,ba.x),0.0)), \n"
        "\t\t\t\t  dot2(p-vec2(ba.x,clamp(p.y,0.0,ba.y))));\n"
        "\tfloat s = sign(max(-p.y,p.x-ba.x) );\n"
        "\n"
        "\tfloat dia = length(wh);\n"
        "\tp = mat2(vec2(wh.x,-wh.y), vec2(wh.y,wh.x))*p/dia;\n"
        "\tfloat id = clamp(round(p.x/dia),0.0,n-1.0);\n"
        "\tp.x = p.x - id*dia;\n"
        "\tp = mat2(vec2(wh.x, wh.y),vec2(-wh.y,wh.x))*p/dia;\n"
        "\t\n"
        "\tfloat hh = wh.y/2.0;\n"
        "\tp.y -= hh;\n"
        "\t\n"
        "\tif( p.y>hh*sign(p.x) ) s=1.0;\n"
        "\tp = (id<0.5 || p.x>0.0) ? p : -p;\n"
        "\n"
        "\td = min( d, dot2(p-vec2(0.0,clamp(p.y,-hh,hh))) );\n"
        "\td = min( d, dot2(p-vec2(clamp(p.x,0.0,wh.x),hh)) );\n"
        "\t\n"
        "\treturn sqrt(d)*s;\n"
        "}\n"
        "\n";
    add_output(d, Value_type::sdf2d, "sdStairs(vec2(1.0, -1.0)*($uv-vec2($cx+0.5, $cy+0.5))+vec2($w, $h), 2.0*vec2($w, $h)/$steps, $steps)"); // Output
    return d;
}

// sdKite - ported from Material Maker sdkite.mmg (MIT).
auto build_sdkite() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdkite";
    d.label    = "sdKite";
    d.category = "SDF";
    add_float(d, "apex", "Apex", -0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "base", "Base", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "width", "Width", 0.225f, 0.0f, 1.0f, 0.01f);
    d.global =
        "float sdKite(vec2 p, float w, float hb, float ht) {\n"
        "\tvec2 v[] = { vec2(-w, 0.0), vec2(0.0, ht), vec2(w, 0.0), vec2(0.0, hb) };\n"
        "\tint l = 4;\n"
        "\tfloat d = dot(p-v[0],p-v[0]);\n"
        "\tfloat s = 1.0;\n"
        "\tint j = l-1;\n"
        "\tfor(int i=0; i<l; i++)\n"
        "\t{\n"
        "\t\tvec2 e = v[j] - v[i];\n"
        "\t\tvec2 w = p - v[i];\n"
        "\t\tvec2 b = w - e*clamp( dot(w,e)/dot(e,e), 0.0, 1.0 );\n"
        "\t\td = min( d, dot(b,b) );\n"
        "\t\tbvec3 c = bvec3(p.y>=v[i].y,p.y<v[j].y,e.x*w.y>e.y*w.x);\n"
        "\t\tif( all(c) || all(not(c)) ) s*=-1.0;\n"
        "\t\tj=i;\n"
        "\t}\n"
        "\treturn s*sqrt(d);\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdKite($uv-0.5, $width, min($apex,0.0), max($base,0.0))"); // Output
    return d;
}

// sdCross - ported from Material Maker sdcross.mmg (MIT).
auto build_sdcross() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdcross";
    d.label    = "sdCross";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.15f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bx", "Width", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "by", "Height", 0.15f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdCross( in vec2 p, in vec2 b, float r ) \n"
        "{\n"
        "    p = abs(p); p = (p.y>p.x) ? p.yx : p.xy;\n"
        "    vec2  q = p - b;\n"
        "    float k = max(q.y,q.x);\n"
        "    vec2  w = (k>0.0) ? q : vec2(b.y-p.x,-k);\n"
        "    return sign(k)*length(max(w,0.0)) + r;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdCross($uv - 0.5 - vec2($cx, $cy), vec2($bx, $by) + $r, $r)"); // Output
    return d;
}

// sdCutDisk - ported from Material Maker sdcutdisk.mmg (MIT).
auto build_sdcutdisk() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdcutdisk";
    d.label    = "sdCutDisk";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "h", "Cut Height", -1.1f, -1.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdCutDisk( in vec2 p, in float r, in float h )\n"
        "{\n"
        "    float w = sqrt(r*r-h*h); // constant for any given shape\n"
        "    p.x = abs(p.x);\n"
        "    float s = max( (h-r)*p.x*p.x+w*w*(h+r-2.0*p.y), h*p.x-w*p.y );\n"
        "    return (s<0.0) ? length(p)-r : ((p.x<w) ? h - p.y : length(p-vec2(w,h)));\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdCutDisk($uv - 0.5 - vec2($cx, $cy), $r, clamp($h / 4.0, -$r, $r))"); // Output
    return d;
}

// sdEgg - ported from Material Maker sdegg.mmg (MIT).
auto build_sdegg() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdegg";
    d.label    = "sdEgg";
    d.category = "SDF";
    add_float(d, "radius", "Radius", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "pointiness", "Pointiness", 0.9f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.1f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdEgg( in vec2 p, in float ra, in float rb )\n"
        "{\n"
        "\tp = vec2(p.x,-p.y);\n"
        "\tfloat k = sqrt(3.0);\n"
        "\tp.x = abs(p.x);\n"
        "\tfloat r = ra - rb;\n"
        "\treturn ((p.y<0.0)\t   ? length(vec2(p.x,  p.y\t)) - r :\n"
        "\t\t\t((k*(p.x+r)<p.y) ? length(vec2(p.x,  p.y-k*r)) :\n"
        "\t\t\t\t\t\t\t  length(vec2(p.x+r,p.y\t)) - 2.0*r)) - rb;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdEgg($uv - 0.5 - vec2($cx, $cy), $radius, (1.0-max($pointiness,0.0))*$radius)"); // Output
    return d;
}

// sdEquilateralTriangle - ported from Material Maker sdequilateraltriangle.mmg (MIT).
auto build_sdequilateraltriangle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdequilateraltriangle";
    d.label    = "sdEquilateralTriangle";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdEquilateralTriangle( in vec2 p )\n"
        "{\n"
        "    float k = sqrt(3.0);\n"
        "    p.x = abs(p.x) - 1.0;\n"
        "    p.y = -p.y + 1.0/k;\n"
        "    if( p.x+k*p.y>0.0 ) p = vec2(p.x-k*p.y,-k*p.x-p.y)/2.0;\n"
        "    p.x -= clamp( p.x, -2.0, 0.0 );\n"
        "    return -length(p)*sign(p.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdEquilateralTriangle(($uv - 0.5 - vec2($cx, $cy)) / $r) * $r"); // Output
    return d;
}

} // namespace

void register_texture_nodes_sdf_shapes_a(Texture_node_registry& registry)
{
    registry.add(build_sdcircle(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdbox(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdline2(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdrhombus(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdarc(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdngon(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdarrow(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdellipse(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdtunnel(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdstairs(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdkite(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdcross(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdcutdisk(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdegg(), Palette_visibility::visible, "sdf_shapes_a");
    registry.add(build_sdequilateraltriangle(), Palette_visibility::visible, "sdf_shapes_a");
}

} // namespace editor
