#pragma once

// GLSL of Material Maker's sdpolygon, polycurve, splines and distort nodes
// (nodes/*.mmg, MIT license), verbatim: the "global" and "instance" texts
// the point-list parameter arrays must satisfy.

namespace erhe::texgen::test {

inline constexpr const char* c_sdpolygon_global = R"GLSL()GLSL";

inline constexpr const char* c_sdpolygon_instance = R"GLSL(float sdPolygon_$(name)(vec2 p) {
    vec2 v[] = $polygon;
    int l = v.length();
    float d = dot(p-v[0],p-v[0]);
    float s = 1.0;
    int j = l-1;
    for(int i=0; i<l; i++)
    {
        vec2 e = v[j] - v[i];
        vec2 w =    p - v[i];
        vec2 b = w - e*clamp( dot(w,e)/dot(e,e), 0.0, 1.0 );
        d = min( d, dot(b,b) );
        bvec3 c = bvec3(p.y>=v[i].y,p.y<v[j].y,e.x*w.y>e.y*w.x);
        if( all(c) || all(not(c)) ) s*=-1.0;
        j=i;
    }
    return s*sqrt(d);
})GLSL";

inline constexpr const char* c_polycurve_global = R"GLSL(vec2 curve(float t, vec2 a, vec2 b, vec2 c, vec2 d) {
    vec2 e = c-b;
    vec2 f = a-d;
    vec2 g = a-b;
    return (b+0.5*t*(e-g+t*(g+e+t*3.0*(e*3.0+f+t*5.0/3.0*(-e*3.0-f+t*0.4*(e*3.0+f))))));
}

vec2 dcurve(float t, vec2 a, vec2 b, vec2 c, vec2 d) {
    vec2 e = c-b;
    vec2 f = a-d;
    vec2 g = a-b;
    return 0.5*((((f+3.0*e)*((10.0*t-20.0)*t+9.0))*t+2.0*(g+e))*t+e-g);
}
vec2 solve_cubic(vec2 uv, vec2 a, vec2 b, vec2 c, vec2 d) {
    float t = 0.5;
    vec2 pos, dv;
    float current_sign = 0.0;
    float dt = 0.25;
    for (int i = 0; i < 20; ++i) {
        pos = curve(t, a, b, c, d);
        dv = dcurve(t, a, b, c, d);
        float new_sign = sign(dot(normalize(uv - pos), dv));
        if (new_sign != current_sign) {
            current_sign = new_sign;
            dt *= 0.5;
        }
        t += dt*current_sign;
    }
    t = clamp(t, 0.0, 1.0);
    return vec2(t, length(uv-curve(t, a, b, c, d)));
})GLSL";

inline constexpr const char* c_polycurve_instance = R"GLSL(vec2 bezier_uv_$name(vec2 uv, bool ends) {    
    vec2 v[] = $curve;
    int l = v.length();
    vec2 best_bezier;
    if (ends) {
        best_bezier = solve_cubic(uv, v[0], v[0], v[1], v[2]);
    } else {
        best_bezier = vec2(0.0, 10000.0);
    }
    float offset = 0.0;
    for (int i = 0; i < l-3; i++) {
        vec2 bezier = solve_cubic(uv, v[i], v[i+1], v[i+2], v[i+3]);
        if (abs(bezier.y) < abs(best_bezier).y) {
            best_bezier = bezier;
            offset = float(i)+1.0;
        }
    }
    float width;
    float offset_min;
    float offset_max;
    if (ends) {
        vec2 bezier = solve_cubic(uv, v[l-3], v[l-2], v[l-1], v[l-1]);
        if (abs(bezier.y) < abs(best_bezier).y) {
            best_bezier = bezier;
            offset = float(l-2);
        }
        width = $width*$width_map(vec2((best_bezier.x+offset)/float(l-1), 0.0));
        offset_min = 0.0;
        offset_max = float(l-2);
    } else {
        width = $width*$width_map(vec2((best_bezier.x+offset-1.0)/float(l-3), 0.0));
        offset_min = 1.0;
        offset_max = float(l-3);
    }
    vec2 local_uv = vec2(best_bezier.x, best_bezier.y/width+0.5);
    vec2 uvtest = vec2(0.0);
    if (offset <= offset_min && local_uv.x <= 0.0 || offset >= offset_max && local_uv.x >= 1.0) {
        uvtest = step(vec2(0.5), abs(local_uv-vec2(0.5)));
    }
    return mix(vec2(fract($repeat*local_uv.x), local_uv.y), vec2(0.0), max(uvtest.x, uvtest.y));
})GLSL";

inline constexpr const char* c_splines_global = R"GLSL(/* https://iquilezles.org/articles/distfunctions2d/, https://www.shadertoy.com/view/4lcBWn */
vec2 distance_to_segment(vec2 p, vec3 b, vec3 a) {
    p  -= a.xy;
    b.xy -= a.xy;
    float h = dot(b.xy, b.xy);
    vec2  q = vec2(dot(p,vec2(b.y,-b.x)), dot(p,b.xy))/h;
   
    q.x = abs(q.x);
    
    float cz = a.z-b.z;
    vec2  c = vec2(sqrt(h-cz*cz), cz);
    
    float k = c.x*q.y - c.y*q.x;
    float m = dot(c, q);
    float n = dot(q, q);
    
         if( k < 0.0 ) return vec2(sqrt(h*(n)) - a.z, 0.0);
    else if( k > c.x ) return vec2(sqrt(h*(n+1.0-2.0*q.y)) - b.z, 1.0);
                       return vec2(m                       - a.z, k/c.x);
}

float distance_to_cubic_bezier_2(vec2 uv, vec4 a, vec4 b, vec4 c, vec4 d, float t0, float t1, float s) {
    float rv = 100000000000.0;
    t0 = clamp(t0, 0.0, 1.0);
    t1 = clamp(t1, 0.0, 1.0);
    float bt = t0;

    vec4 lp = d+t0*(c+t0*(b+t0*a));
    for (float t = t0+s; t < t1+0.5*s; t += s) {
        vec4 p = d+t*(c+t*(b+t*a));
        vec2 dts = distance_to_segment(uv, lp.xyz, p.xyz);
        if (rv > dts.x) {
            rv = dts.x;
            bt = t-s*p.y;
        }
        lp = p;
    }
    return clamp(bt, 0.0, 1.0);
}

vec4 distance_to_cubic_bezier(vec2 uv, vec4 p0, vec4 p1, vec4 p2, vec4 p3) {
    float rv = 1000.0;
    vec4 a = p3-p0+3.0*(p1-p2);
    vec4 b = 3.0*(p0+p2-2.0*p1);
    vec4 c = 3.0*(p1-p0);
    vec4 d = p0;
    float t = distance_to_cubic_bezier_2(uv, a, b, c, d, 0.0, 1.0, 0.1);
    t = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.1, t+0.1, 0.01);
    t = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.01, t+0.01, 0.001);
    t = distance_to_cubic_bezier_2(uv, a, b, c, d, t-0.001, t+0.001, 0.0001);
    vec4 p = d+t*(c+t*(b+t*a));
    vec2 tangent = (3.0*a.xy*t+2.0*b.xy)*t+c.xy;
    tangent = vec2(tangent.y, -tangent.x);
    return vec4(p.w, sign(dot(uv-p.xy, tangent))*length(p.xy-uv)/p.z, sign(dot(uv-p.xy, tangent))*length(p.xy-uv), 1.0);
})GLSL";

inline constexpr const char* c_splines_instance = R"GLSL(vec4 $(name)_splines(vec2 uv) {
    vec2 edge_uv = vec2(0.0, 10000000.0);
    float closest = 1000.0;
    float signed_distance = 10000000.0;
    for (int i = 0; i < $splines.length(); i += 4) {
        vec4 d = distance_to_cubic_bezier(uv, $splines[i], $splines[i+1], $splines[i+2], $splines[i+3]);
        if (abs(edge_uv.y) > abs(d.y)) {
            edge_uv = d.xy;
        }
        if (abs(closest) > abs(d.z)) {
            closest = d.z;
        }
    }
    if (abs(edge_uv.y) < 1.0) {
        return $in_edge(vec2(edge_uv.x, 0.5+0.5*edge_uv.y));
    } else if (closest > 0.0) {
        return $in_fill(uv);
    }
    return vec4(0.0);
})GLSL";

inline constexpr const char* c_distort_global = R"GLSL(float perspective_transform_coord(vec2 p, vec2 a, vec2 b, vec2 c, vec2 d) {
    vec2 ab = b-a;
    vec2 ac = c-a;
    // vec2 axb = a+x*ab;
    vec2 cd = d-c;
    vec2 abcd = cd-ab;
    vec2 pa = a-p;
    // vec2 cxd = c+x*cd;
    // vec2 v1 = ac+x*abcd;
    // vec2 v2 = pa+x*ab;
    // (ac.x+x*abcd.x)*(pa.y+x*ab.y)-(ac.y+x*abcd.y)*(pa.x+x*ab.x) = 0;
    // (ac.x*pa.y-ac.y*pa.x)+x*(abcd.x*pa.y+ac.x*ab.y-abcd.y*pa.x-ac.y*ab.x)+x*x*(abcd.x*ab.y-abcd.y*ab.x) = 0
    float aa = abcd.x*ab.y-abcd.y*ab.x;
    float bb = abcd.x*pa.y+ac.x*ab.y-abcd.y*pa.x-ac.y*ab.x;
    float cc = ac.x*pa.y-ac.y*pa.x;
    float delta = bb*bb-4.0*aa*cc;
    if (abs(aa) < 0.00001) {
        return -cc/bb;
    } else if (delta >= 0.0) {
        float s1 = (-bb-sqrt(delta))/(2.0*aa);
        float s2 = (-bb+sqrt(delta))/(2.0*aa);
        return (abs(s1-0.5) < abs(s2-0.5)) ? s1 : s2;
    }
    return 0.0;
}

vec2 perspective_transform(vec2 p, vec2 a, vec2 b, vec2 c, vec2 d) {
    return vec2(perspective_transform_coord(p, a, b, d, c), perspective_transform_coord(p, a, d, b, c));
})GLSL";

inline constexpr const char* c_distort_instance = R"GLSL(vec4 distort_$(name)(vec2 uv) {
    vec2 p[] = $lattice;
    ivec2 lsize = $lattice_size;
    vec2 luv;
    bool inside = false;
    for (int y = 0; y < lsize.y; ++y) {
        int yi0 = y*(lsize.x+1);
        int yi1 = yi0+lsize.x+1;
        for (int x = 0; x < lsize.x; ++x) {
            luv = perspective_transform(uv, p[yi0+x], p[yi0+x+1], p[yi1+x+1], p[yi1+x]);
            vec2 luv_m05 = luv-vec2(0.5);
            inside = abs(luv_m05.x) < 0.5 && abs(luv_m05.y) < 0.5;
            if (inside) {
                luv += vec2(float(x), float(y));
                luv /= vec2(float(lsize.x), float(lsize.y));
                return $in(luv);
            }
        }
    }
    /*
        P0 = p0+x*(p1-p0)
        P1 = p3+x*(p2-p3)
        P = a+x*(b-a)+y*(d-a)+xy*(c-b)+xy*(a-d)
    */
    return inside ? $in(luv) : vec4(0.0);
})GLSL";

} // namespace erhe::texgen::test
