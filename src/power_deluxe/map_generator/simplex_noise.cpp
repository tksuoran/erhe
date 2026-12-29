#ifdef _MSC_VER
#   pragma warning(push, 0)
#   pragma warning( disable : 4701 ) // glm
#endif

#include "map_generator/simplex_noise.hpp"

#include <glm/gtc/noise.hpp>

namespace power_deluxe {

namespace {

// glm::dot() adds the four products in another order with MSVC than with the other compilers
[[nodiscard]] auto dot4(const glm::vec4 a, const glm::vec4 b) -> float
{
    const glm::vec4 products = a * b;
    return (products.x + products.y) + (products.z + products.w);
}

} // anonymous namespace

// glm::simplex(vec4) of GLM 1.0 (gtc/noise.inl, MIT, Copyright (c) 2005 - G-Truc Creation) but for dot4()
auto get_simplex_noise(const glm::vec4 v) -> float
{
    glm::vec4 const C(
        0.138196601125011f,  // (5 - sqrt(5))/20  G4
        0.276393202250021f,  // 2 * G4
        0.414589803375032f,  // 3 * G4
        -0.447213595499958f); // -1 + 4 * G4

    // (sqrt(5) - 1)/4 = F4, used once below
    float const F4 = 0.309016994374947451f;

    // First corner
    glm::vec4 i  = glm::floor(v + dot4(v, glm::vec4(F4)));
    glm::vec4 x0 = v -   i + dot4(i, glm::vec4(C.x));

    // Other corners

    // Rank sorting originally contributed by Bill Licea-Kane, AMD (formerly ATI)
    glm::vec4 i0;
    glm::vec3 isX = glm::step(glm::vec3(x0.y, x0.z, x0.w), glm::vec3(x0.x));
    glm::vec3 isYZ = glm::step(glm::vec3(x0.z, x0.w, x0.w), glm::vec3(x0.y, x0.y, x0.z));
    i0 = glm::vec4(isX.x + isX.y + isX.z, 1.0f - isX);
    i0.y += isYZ.x + isYZ.y;
    i0.z += 1.0f - isYZ.x;
    i0.w += 1.0f - isYZ.y;
    i0.z += isYZ.z;
    i0.w += 1.0f - isYZ.z;

    // i0 now contains the unique values 0,1,2,3 in each channel
    glm::vec4 i3 = glm::clamp(i0, 0.0f, 1.0f);
    glm::vec4 i2 = glm::clamp(i0 - 1.0f, 0.0f, 1.0f);
    glm::vec4 i1 = glm::clamp(i0 - 2.0f, 0.0f, 1.0f);

    //  x0 = x0 - 0.0 + 0.0 * C.xxxx
    //  x1 = x0 - i1  + 0.0 * C.xxxx
    //  x2 = x0 - i2  + 0.0 * C.xxxx
    //  x3 = x0 - i3  + 0.0 * C.xxxx
    //  x4 = x0 - 1.0 + 4.0 * C.xxxx
    glm::vec4 x1 = x0 - i1 + C.x;
    glm::vec4 x2 = x0 - i2 + C.y;
    glm::vec4 x3 = x0 - i3 + C.z;
    glm::vec4 x4 = x0 + C.w;

    // Permutations
    i = glm::mod(i, glm::vec4(289));
    float j0 = glm::detail::permute(glm::detail::permute(glm::detail::permute(glm::detail::permute(i.w) + i.z) + i.y) + i.x);
    glm::vec4 j1 = glm::detail::permute(glm::detail::permute(glm::detail::permute(glm::detail::permute(
        i.w + glm::vec4(i1.w, i2.w, i3.w, 1.0f)) +
        i.z + glm::vec4(i1.z, i2.z, i3.z, 1.0f)) +
        i.y + glm::vec4(i1.y, i2.y, i3.y, 1.0f)) +
        i.x + glm::vec4(i1.x, i2.x, i3.x, 1.0f));

    // Gradients: 7x7x6 points over a cube, mapped onto a 4-cross polytope
    // 7*7*6 = 294, which is close to the ring size 17*17 = 289.
    glm::vec4 ip = glm::vec4(1.0f / 294.0f, 1.0f / 49.0f, 1.0f / 7.0f, 0.0f);

    glm::vec4 p0 = glm::detail::grad4(j0,   ip);
    glm::vec4 p1 = glm::detail::grad4(j1.x, ip);
    glm::vec4 p2 = glm::detail::grad4(j1.y, ip);
    glm::vec4 p3 = glm::detail::grad4(j1.z, ip);
    glm::vec4 p4 = glm::detail::grad4(j1.w, ip);

    // Normalise gradients
    glm::vec4 norm = glm::detail::taylorInvSqrt(glm::vec4(dot4(p0, p0), dot4(p1, p1), dot4(p2, p2), dot4(p3, p3)));
    p0 *= norm.x;
    p1 *= norm.y;
    p2 *= norm.z;
    p3 *= norm.w;
    p4 *= glm::detail::taylorInvSqrt(dot4(p4, p4));

    // Mix contributions from the five corners
    glm::vec3 m0 = glm::max(0.6f - glm::vec3(dot4(x0, x0), dot4(x1, x1), dot4(x2, x2)), glm::vec3(0));
    glm::vec2 m1 = glm::max(0.6f - glm::vec2(dot4(x3, x3), dot4(x4, x4)             ), glm::vec2(0));
    m0 = m0 * m0;
    m1 = m1 * m1;
    return 49.0f *
        (glm::dot(m0 * m0, glm::vec3(dot4(p0, x0), dot4(p1, x1), dot4(p2, x2))) +
        glm::dot(m1 * m1, glm::vec2(dot4(p3, x3), dot4(p4, x4))));
}

} // namespace power_deluxe

#ifdef _MSC_VER
#   pragma warning(pop)
#endif
