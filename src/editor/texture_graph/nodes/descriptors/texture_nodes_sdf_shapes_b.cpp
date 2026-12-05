#include "texture_graph/nodes/texture_node_builder.hpp"

#include "texture_graph/nodes/texture_node_includes.hpp"

#include "erhe_texgen/node_descriptor.hpp"

namespace editor {

namespace {

// sdHeart - ported from Material Maker sdheart.mmg (MIT).
auto build_sdheart() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdheart";
    d.label    = "sdHeart";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.05f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdHeart( in vec2 p )\n"
        "{\n"
        "    p.x = abs(p.x);\n"
        "\tp.y = 0.5 - p.y;\n"
        "\n"
        "    if( p.y+p.x>1.0 )\n"
        "        return sqrt(dot2(p-vec2(0.25,0.75))) - sqrt(2.0)/4.0;\n"
        "    return sqrt(min(dot2(p-vec2(0.00,1.00)),\n"
        "                    dot2(p-0.5*max(p.x+p.y,0.0)))) * sign(p.x-p.y);\n"
        "}";
    d.code =
        "float radius_$(name_uv) = $r * 1.75;";
    add_output(d, Value_type::sdf2d, "sdHeart(($uv - 0.5 - vec2($cx, $cy)) / radius_$(name_uv)) * radius_$(name_uv)"); // Output
    return d;
}


// sdHexagram - ported from Material Maker sdhexagram.mmg (MIT).
auto build_sdhexagram() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdhexagram";
    d.label    = "sdHexagram";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdHexagram( in vec2 p, in float r )\n"
        "{\n"
        "    const vec4 k = vec4(-0.5,0.8660254038,0.5773502692,1.7320508076);\n"
        "    p = abs(p);\n"
        "    p -= 2.0*min(dot(k.xy,p),0.0)*k.xy;\n"
        "    p -= 2.0*min(dot(k.yx,p),0.0)*k.yx;\n"
        "    p -= vec2(clamp(p.x,r*k.z,r*k.w),r);\n"
        "    return length(p)*sign(p.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdHexagram($uv - 0.5 - vec2($cx, $cy), $r)"); // Output
    return d;
}


// sdIsoscelesTriangle - ported from Material Maker sdisoscelestriangle.mmg (MIT).
auto build_sdisoscelestriangle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdisoscelestriangle";
    d.label    = "sdIsoscelesTriangle";
    d.category = "SDF";
    add_float(d, "width", "Width", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.2f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sd_isosceles_triangle(vec2 uv, vec2 size)\n"
        "{\n"
        "\tuv.x = abs(uv.x);\n"
        "\tuv.y += size.y; size.y *= 2.0;\n"
        "\tvec2 a = uv - size*clamp(dot(uv,size)/dot(size,size), 0.0, 1.0);\n"
        "\tvec2 b = uv - size*vec2(clamp(uv.x/size.x, 0.0, 1.0), 1.0);\n"
        "\tfloat s = -sign(size.y);\n"
        "\tvec2 d = min(vec2(dot(a,a), s*(uv.x*size.y-uv.y*size.x)),\n"
        "\t\t\t\t vec2(dot(b,b), s*(uv.y-size.y)));\n"
        "\treturn -sqrt(d.x)*sign(d.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sd_isosceles_triangle($uv - 0.5 + vec2(0.0, $height) - vec2($cx, $cy), vec2($width, $height * 2.0))"); // Output
    return d;
}


// sdMoon - ported from Material Maker sdmoon.mmg (MIT).
auto build_sdmoon() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdmoon";
    d.label    = "sdMoon";
    d.category = "SDF";
    add_float(d, "ra", "Radius", 0.45f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rb", "Inner Radius", 0.35f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d", "Distance", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdMoon(vec2 p, float d, float ra, float rb )\n"
        "{\n"
        "    p.y = abs(p.y);\n"
        "    float a = (ra*ra - rb*rb + d*d)/(2.0*d);\n"
        "    float b = sqrt(max(ra*ra-a*a,0.0));\n"
        "    if( d*(p.x*b-p.y*a) > d*d*max(b-p.y,0.0) )\n"
        "          return length(p-vec2(a,b));\n"
        "    return max( (length(p          )-ra),\n"
        "               -(length(p-vec2(d,0))-rb));\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdMoon($uv - 0.5 - vec2($cx, $cy), $d, $ra, $rb)"); // Output
    return d;
}


// sdParallelogram - ported from Material Maker sdparallelogram.mmg (MIT).
auto build_sdparallelogram() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdparallelogram";
    d.label    = "sdParallelogram";
    d.category = "SDF";
    add_float(d, "width", "Width", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "skew", "Skew", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdParallelogram( in vec2 p, float wi, float he, float sk )\n"
        "{\n"
        "    vec2 e = vec2(-sk,he);\n"
        "    p = (p.y<0.0)?-p:p;\n"
        "    vec2  w = p - e; w.x -= clamp(w.x,-wi,wi);\n"
        "    vec2  d = vec2(dot(w,w), -w.y);\n"
        "    float s = p.x*e.y - p.y*e.x;\n"
        "    p = (s<0.0)?-p:p;\n"
        "    vec2  v = p - vec2(wi,0); v -= e*clamp(dot(v,e)/dot(e,e),-1.0,1.0);\n"
        "    d = min( d, vec2(dot(v,v), wi*he-abs(s)));\n"
        "    return sqrt(d.x)*sign(-d.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdParallelogram($uv - 0.5 - vec2($cx, $cy), $width, $height, $skew)"); // Output
    return d;
}


// sdPie - ported from Material Maker sdpie.mmg (MIT).
auto build_sdpie() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdpie";
    d.label    = "sdPie";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.393978f, 0.0f, 1.0f, 0.01f);
    add_float(d, "a", "Aperture", -55.738875f, -90.0f, 90.0f, 1.0f);
    add_float(d, "cx", "Center X", 0.047466f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", -0.006289f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdPie( in vec2 p, in vec2 c, in float r )\n"
        "{\n"
        "    p.x = abs(p.x);\n"
        "    float l = length(p) - r;\n"
        "    float m = length(p-c*clamp(dot(p,c),0.0,r)); // c=sin/cos of aperture\n"
        "    return max(l,m*sign(c.y*p.x-c.x*p.y));\n"
        "}";
    d.code =
        "float aperture_$(name_uv) = radians(abs(mod(450.0 + $a, 360.0) - 180.0));";
    add_output(d, Value_type::sdf2d, "sdPie($uv - 0.5 - vec2($cx, $cy), vec2(sin(aperture_$(name_uv)), cos(aperture_$(name_uv))), $r)"); // Output
    return d;
}


// sdRoundedBox - ported from Material Maker sdroundedbox.mmg (MIT).
auto build_sdroundedbox() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdroundedbox";
    d.label    = "sdRoundedBox";
    d.category = "SDF";
    add_float(d, "width", "Width", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "top_left", "Top-left radius", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "top_right", "Top-right radius", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bottom_left", "Bottom-left radius", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "bottom_right", "Bottom-right radius", 0.0f, 0.0f, 1.0f, 0.01f);
    add_float(d, "center_x", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "center_y", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdRoundedBox( in vec2 p, in vec2 b, in vec4 r )\n"
        "{\n"
        "\tr.xy = (p.x>0.0)?r.xy : r.zw;\n"
        "\tr.x  = (p.y>0.0)?r.x  : r.y;\n"
        "\tvec2 q = abs(p)-b+r.x;\n"
        "\treturn min(max(q.x,q.y),0.0) + length(max(q,0.0)) - r.x;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdRoundedBox($uv-0.5-vec2($center_x, $center_y), vec2($width, $height), min(vec4($bottom_right, $top_right, $bottom_left, $top_left), min($width, $height)))"); // Output
    return d;
}


// sdRoundedCross - ported from Material Maker sdroundedcross.mmg (MIT).
auto build_sdroundedcross() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdroundedcross";
    d.label    = "sdRoundedCross";
    d.category = "SDF";
    add_float(d, "width", "Width", 0.45f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 0.25f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdRoundedCross( in vec2 p, in float h )\n"
        "{\n"
        "\tfloat k = 0.5*(h+1.0/h); // k should be const at modeling time\n"
        "\tp = abs(p);\n"
        "\treturn ( p.x<1.0 && p.y<p.x*(k-h)+h ) ? \n"
        "\t\t\t k-sqrt(dot2(p-vec2(1,k)))  :\n"
        "\t\t   sqrt(min(dot2(p-vec2(0,h)),\n"
        "\t\t\t\t\tdot2(p-vec2(1,0))));\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdRoundedCross(($uv - 0.5 - vec2($cx, $cy)) / $width, $height / $width) * $width"); // Output
    return d;
}


// sdRoundedX - ported from Material Maker sdroundedx.mmg (MIT).
auto build_sdroundedx() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdroundedx";
    d.label    = "sdRoundedX";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.1f, 0.0f, 1.0f, 0.01f);
    add_float(d, "w", "Length", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdRoundedX( in vec2 p, in float w, in float r )\n"
        "{\n"
        "    p = abs(p);\n"
        "    return length(p-min(p.x+p.y,w)*0.5) - r;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdRoundedX($uv - 0.5 - vec2($cx, $cy), $w, $r)"); // Output
    return d;
}


// sdStar - ported from Material Maker sdstar.mmg (MIT).
auto build_sdstar() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdstar";
    d.label    = "sdStar";
    d.category = "SDF";
    d.includes = {&mm_include_sdrotate(), &mm_include_sdcirclerepeat()};
    add_float(d, "n", "Points", 6.0f, 3.0f, 12.0f, 1.0f);
    add_float(d, "r", "Radius", 0.45f, 0.0f, 1.0f, 0.01f);
    add_float(d, "ir", "Pointiness", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rot", "Rotation", 0.0f, -180.0f, 180.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "// The MIT License, Copyright \xC2\xA9 2019 Inigo Quilez\n"
        "// https://www.shadertoy.com/view/3tSGDy\n"
        "\n"
        "float sdStar(vec2 p, float r, int n, float m) {\n"
        "\tfloat an = 3.141593/float(n);\n"
        "\tfloat en = 3.141593/m;\n"
        "\tvec2  acs = vec2(cos(an),sin(an));\n"
        "\tvec2  ecs = vec2(cos(en),sin(en));\n"
        "\tfloat bn = mod(atan(p.x,p.y),2.0*an) - an;\n"
        "\tp = length(p)*vec2(cos(bn),abs(sin(bn)));\n"
        "\tp -= r*acs;\n"
        "\tp += ecs*clamp( -dot(p,ecs), 0.0, r*acs.y/ecs.y);\n"
        "\treturn length(p)*sign(p.x);\n"
        "}\n";
    add_output(d, Value_type::sdf2d, "sdStar(sdf2d_rotate($uv-vec2($cx, $cy), $rot*0.01745329251-1.57079632679)-vec2(0.5), $r, int($n), $n+(1.0-$n)*$ir)"); // Output
    return d;
}


// sdStar5 - ported from Material Maker sdstar5.mmg (MIT).
auto build_sdstar5() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdstar5";
    d.label    = "sdStar5";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "rf", "Inner Radius", 0.45f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdStar5(in vec2 p, in float r, in float rf)\n"
        "{\n"
        "    p.y = -p.y;\n"
        "    const vec2 k1 = vec2(0.809016994375, -0.587785252292);\n"
        "    const vec2 k2 = vec2(-k1.x,k1.y);\n"
        "    p.x = abs(p.x);\n"
        "    p -= 2.0*max(dot(k1,p),0.0)*k1;\n"
        "    p -= 2.0*max(dot(k2,p),0.0)*k2;\n"
        "    p.x = abs(p.x);\n"
        "    p.y -= r;\n"
        "    vec2 ba = rf*vec2(-k1.y,k1.x) - vec2(0,1);\n"
        "    float h = clamp( dot(p,ba)/dot(ba,ba), 0.0, r );\n"
        "    return length(p-ba*h) * sign(p.y*ba.x-p.x*ba.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdStar5($uv - 0.5 - vec2($cx, $cy), $r, $rf)"); // Output
    return d;
}


// sdTrapezoid - ported from Material Maker sdtrapezoid.mmg (MIT).
auto build_sdtrapezoid() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdtrapezoid";
    d.label    = "sdTrapezoid";
    d.category = "SDF";
    add_float(d, "r1", "Top Width", 0.152504f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r2", "Bottom Width", 0.39f, 0.0f, 1.0f, 0.01f);
    add_float(d, "height", "Height", 0.433489f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdTrapezoid( in vec2 p, in float r1, float r2, float he )\n"
        "{\n"
        "    vec2 k1 = vec2(r2,he);\n"
        "    vec2 k2 = vec2(r2-r1,2.0*he);\n"
        "    p.x = abs(p.x);\n"
        "    vec2 ca = vec2(p.x-min(p.x,(p.y<0.0)?r1:r2), abs(p.y)-he);\n"
        "    vec2 cb = p - k1 + k2*clamp( dot(k1-p,k2)/dot2(k2), 0.0, 1.0 );\n"
        "    float s = (cb.x<0.0 && ca.y<0.0) ? -1.0 : 1.0;\n"
        "    return s*sqrt( min(dot2(ca),dot2(cb)) );\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdTrapezoid($uv - 0.5 - vec2($cx, $cy), $r1, $r2, $height)"); // Output
    return d;
}


// sdTriangle - ported from Material Maker sdtriangle.mmg (MIT).
auto build_sdtriangle() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdtriangle";
    d.label    = "sdTriangle";
    d.category = "SDF";
    add_float(d, "p1x", "Point 1 X", 0.18415f, -0.5f, 0.5f, 0.01f);
    add_float(d, "p1y", "Point 1 Y", -0.245523f, -0.5f, 0.5f, 0.01f);
    add_float(d, "p2x", "Point 2 X", 0.287197f, -0.5f, 0.5f, 0.01f);
    add_float(d, "p2y", "Point 2 Y", 0.316552f, -0.5f, 0.5f, 0.01f);
    add_float(d, "p3x", "Point 3 X", -0.387293f, -0.5f, 0.5f, 0.01f);
    add_float(d, "p3y", "Point 3 Y", 0.218189f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdTriangle( in vec2 p, in vec2 p0, in vec2 p1, in vec2 p2 )\n"
        "{\n"
        "    vec2 e0 = p1-p0, e1 = p2-p1, e2 = p0-p2;\n"
        "    vec2 v0 = p -p0, v1 = p -p1, v2 = p -p2;\n"
        "    vec2 pq0 = v0 - e0*clamp( dot(v0,e0)/dot(e0,e0), 0.0, 1.0 );\n"
        "    vec2 pq1 = v1 - e1*clamp( dot(v1,e1)/dot(e1,e1), 0.0, 1.0 );\n"
        "    vec2 pq2 = v2 - e2*clamp( dot(v2,e2)/dot(e2,e2), 0.0, 1.0 );\n"
        "    float s = sign( e0.x*e2.y - e0.y*e2.x );\n"
        "    vec2 d = min(min(vec2(dot(pq0,pq0), s*(v0.x*e0.y-v0.y*e0.x)),\n"
        "                     vec2(dot(pq1,pq1), s*(v1.x*e1.y-v1.y*e1.x))),\n"
        "                     vec2(dot(pq2,pq2), s*(v2.x*e2.y-v2.y*e2.x)));\n"
        "    return -sqrt(d.x)*sign(d.y);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdTriangle($uv - 0.5, vec2($p1x, $p1y), vec2($p2x, $p2y), vec2($p3x, $p3y))"); // Output
    return d;
}


// sdUnevenCapsule - ported from Material Maker sdunevencapsule.mmg (MIT).
auto build_sdunevencapsule() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdunevencapsule";
    d.label    = "sdUnevenCapsule";
    d.category = "SDF";
    add_float(d, "h", "Height", 0.4f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r2", "Top Radius", 0.3f, 0.0f, 1.0f, 0.01f);
    add_float(d, "r1", "Bottom Radius", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", -0.25f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdUnevenCapsule( vec2 p, float r1, float r2, float h )\n"
        "{\n"
        "    p.x = abs(p.x);\n"
        "    float b = (r1-r2)/h;\n"
        "    float a = sqrt(1.0-b*b);\n"
        "    float k = dot(p,vec2(-b,a));\n"
        "    if( k < 0.0 ) return length(p) - r1;\n"
        "    if( k > a*h ) return length(p-vec2(0.0,h)) - r2;\n"
        "    return dot(p, vec2(a,b) ) - r1;\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdUnevenCapsule($uv - 0.5 - vec2($cx, $cy), $r1, $r2, $h)"); // Output
    return d;
}


// sdVesica - ported from Material Maker sdvesica.mmg (MIT).
auto build_sdvesica() -> Node_descriptor
{
    Node_descriptor d{};
    d.name     = "sdvesica";
    d.label    = "sdVesica";
    d.category = "SDF";
    add_float(d, "r", "Radius", 0.5f, 0.0f, 1.0f, 0.01f);
    add_float(d, "d", "X Offset", 0.2f, 0.0f, 1.0f, 0.01f);
    add_float(d, "cx", "Center X", 0.0f, -0.5f, 0.5f, 0.01f);
    add_float(d, "cy", "Center Y", 0.0f, -0.5f, 0.5f, 0.01f);
    d.global =
        "float sdVesica(vec2 p, float r, float d)\n"
        "{\n"
        "    p = abs(p);\n"
        "    float b = sqrt(r*r-d*d);\n"
        "    return ((p.y-b)*d>p.x*b) ? length(p-vec2(0.0,b))*sign(d) : (length(p-vec2(-d,0.0))-r);\n"
        "}";
    add_output(d, Value_type::sdf2d, "sdVesica($uv - 0.5 - vec2($cx, $cy), $r, $r - $d)"); // Output
    return d;
}

} // namespace

void register_texture_nodes_sdf_shapes_b(Texture_node_registry& registry)
{
    registry.add(build_sdheart(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdhexagram(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdisoscelestriangle(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdmoon(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdparallelogram(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdpie(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdroundedbox(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdroundedcross(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdroundedx(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdstar(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdstar5(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdtrapezoid(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdtriangle(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdunevencapsule(), Palette_visibility::visible, "sdf_shapes_b");
    registry.add(build_sdvesica(), Palette_visibility::visible, "sdf_shapes_b");
}

} // namespace editor
