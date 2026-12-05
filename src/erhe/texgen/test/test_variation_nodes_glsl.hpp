#pragma once

// Instance and code GLSL of Material Maker's controlled_variations (one
// iteration of its #for loop, written out), iterate_variations,
// layer_variations and layer_variations_color (nodes/*.mmg, MIT license),
// verbatim.

namespace erhe::texgen::test {

inline constexpr const char* c_controlled_variations_code = R"GLSL(vec4 $(name_uv)_cv_0 = _controlled_variation_;
$(name_uv)_cv_0.$variable = $v0;)GLSL";

inline constexpr const char* c_iterate_variations_instance = R"GLSL(float iterate_variations_$(name)(vec2 uv, float v1, float v2, float step) {
    float v = 0.0;
    if (sign(step) == sign(v2-v1)) {
        float count = 1.0+floor((v2-v1)/step);
        float seedvar = _seed_variation_;
        vec4 var = _controlled_variation_;
        var.$variable = v1;
        float input_v = $in.variation(uv, _seed_variation_, var);
        v = $combine;
        for (float x = v1+step; x < v2; x += step) {
            var.$variable = x;
            input_v = $in.variation(uv, seedvar, var);
            v = $combine;
            if ($randomize) {
                seedvar = rand(vec2(seedvar,x));
            }
        }
    }
    return v;
})GLSL";

inline constexpr const char* c_layer_variations_instance = R"GLSL(float layer_variations_$(name)(vec2 uv, float v1, float v2, float step) {
    float v = 0.0;
    if (sign(step) == sign(v2-v1)) {
        float count = 1.0+floor((v2-v1)/step);
        float seedvar = _seed_variation_;
        vec4 var = _controlled_variation_;
        var.$variable = v1;
        float input_v = $in.variation(uv, seedvar, var);
        v = input_v;
        for (float x = v1+step; x < v2; x += step) {
            var.$variable = x;
            input_v = $in.variation(uv, seedvar, var);
            float mask_v = $mask.variation(uv, seedvar, var);
            v = mix(v, input_v, mask_v);
            if ($randomize) {
                seedvar = rand(vec2(seedvar,x));
            }
        }
    }
    return v;
})GLSL";

inline constexpr const char* c_layer_variations_color_instance = R"GLSL(vec4 layer_variations_$(name)(vec2 uv, float v1, float v2, float step) {
    vec4 v = vec4(0.0);
    if (sign(step) == sign(v2-v1)) {
        float count = 1.0+floor((v2-v1)/step);
        float seedvar = _seed_variation_;
        vec4 var = _controlled_variation_;
        var.$variable = v1;
        vec4 input_v = $in.variation(uv, seedvar, var);
        v = input_v;
        for (float x = v1+step; x < v2; x += step) {
            var.$variable = x;
            input_v = $in.variation(uv, seedvar, var);
            v = vec4(mix(v.rgb, input_v.rgb, input_v.a), min(1.0, input_v.a+v.a));
            if ($randomize) {
                seedvar = rand(vec2(seedvar,x));
            }
        }
    }
    return v;
})GLSL";

} // namespace erhe::texgen::test
