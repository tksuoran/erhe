#include "level/kit_blocks.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_shapes.hpp"
#include "level/kit_mesh_builder.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The first eight shapes of the build order of doc/plans/level_kit_machine_elements.md.
// A mesh's topology follows from its integer values; floats and the seed only move vertices.

namespace editor {

namespace {

// Turned surfaces of eight or more segments shade round; hexagons, teeth and steps keep their edges.
constexpr float machine_hard_edge_degrees = 50.0f;

// A ratio parameter within its own range.
[[nodiscard]] auto make_share_parameter(const char* name, const char* description, const float default_value, const float min_value, const float max_value) -> Kit_parameter
{
    Kit_parameter parameter = make_ratio_parameter(name, description, default_value);
    parameter.float_min = min_value;
    parameter.float_max = max_value;
    return parameter;
}

[[nodiscard]] auto make_base_connector() -> Kit_connector
{
    return Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}};
}

// A gear tooth from y0 up to y1: its middle on the pitch line at `center`, standing out along `out` (unit, level).
// An involute's stand-in: wide at the root, half a pitch wide on the pitch line, narrow at the tip.
void add_gear_tooth(Kit_mesh_builder& builder, const glm::vec3& center, const glm::vec3& out, const float module, const float y0, const float y1)
{
    const glm::vec3 along = glm::cross(kit_y_axis, out);
    const float     root  = -1.4f * module; // a little inside the root line
    const float     tip   = module;
    const float     pitch = 0.25f * kit_pi * module;
    const glm::vec3 top   = glm::vec3{center.x, y1, center.z};
    const std::vector<glm::vec3> outline{
        top + (root * out) - ((1.05f * module) * along), top - (pitch * along), top + (tip * out) - ((0.4f * module) * along),
        top + (tip * out) + ((0.4f * module) * along), top + (pitch * along), top + (root * out) + ((1.05f * module) * along)
    };
    add_kit_flat_prism(builder, outline, glm::vec3{0.0f, y0 - y1, 0.0f});
}

// A prism of `sides` sides around the upright through the origin from y0 to y1, its corners `outer` from the axis
// (the first toward +X), with a round bore of twice as many points, `bore` from the axis. The rim has a point at the
// middle of each side, so both annuli are quads.
void add_bored_prism(Kit_mesh_builder& builder, const int sides, const float outer, const float bore, const float y0, const float y1)
{
    const int count = 2 * sides;
    std::vector<glm::vec2> outline;
    std::vector<glm::vec2> rim;
    std::vector<glm::vec2> hole;
    for (int j = 0; j < count; ++j) {
        outline.push_back(get_kit_circle_point(j, count));
        hole   .push_back(bore * outline.back());
    }
    for (int k = 0; k < sides; ++k) {
        const glm::vec2 corner = outer * get_kit_circle_point(k, sides);
        const glm::vec2 next   = outer * get_kit_circle_point((k + 1) % sides, sides);
        rim.push_back(corner);
        rim.push_back(0.5f * (corner + next));
    }
    // Rings: the rim at y0 and y1, the bore at y1 and y0.
    std::vector<glm::vec3> points;
    for (const std::pair<const std::vector<glm::vec2>*, float>& ring : {
        std::pair<const std::vector<glm::vec2>*, float>{&rim, y0}, {&rim, y1}, {&hole, y1}, {&hole, y0}
    }) {
        for (const glm::vec2& point : *ring.first) {
            points.push_back(glm::vec3{point.x, ring.second, point.y});
        }
    }
    add_kit_bored_plate(builder, points, count, get_kit_texture_seam_point(Kit_frame{}, outline), Kit_texture_frame{});
}

//
// Gear: a spur gear lying flat: teeth around a rim on a solid, webbed or spoked body with a bored hub.
//

constexpr uint32_t gear_metal_slot = 0;
constexpr int      gear_tooth_min  = 8;
constexpr int      gear_tooth_max  = 40;
constexpr int      gear_round_max  = 48; // the most points around the body

enum class Gear_body : unsigned int { solid = 0, web, spokes };

[[nodiscard]] auto get_gear_body(const std::string_view name) -> Gear_body
{
    if (name == "web") {
        return Gear_body::web;
    }
    if (name == "spokes") {
        return Gear_body::spokes;
    }
    return Gear_body::solid;
}

class Gear_form
{
public:
    explicit Gear_form(const Kit_parameter_values& values)
        : body  {get_gear_body(values.get_enum("body"))}
        , teeth {std::clamp(values.get_int("teeth"), gear_tooth_min, gear_tooth_max)}
        , spokes{std::clamp(values.get_int("spokes"), 3, 8)}
        , module{values.get_float("module")}
        , width {values.get_float("face_width")}
    {
        pitch = 0.5f * module * static_cast<float>(teeth);
        root  = pitch - (1.25f * module);
        bore  = std::min(0.5f * values.get_float("bore"), 0.3f * root);
        hub   = std::min(std::max(1.6f * bore, bore + (0.4f * module)), 0.55f * root);
        rim   = std::max(root - (1.2f * module), 0.7f * root);
        boss  = 0.25f * width;
    }

    // The angle of tooth i's middle: a quarter pitch before the mesh connector on +X.
    [[nodiscard]] auto get_tooth_angle(const int i) const -> float
    {
        return (kit_two_pi * (static_cast<float>(i) - 0.25f)) / static_cast<float>(teeth);
    }
    [[nodiscard]] auto get_top() const -> float
    {
        return width + boss;
    }

    Gear_body body  {Gear_body::solid};
    int       teeth {16};
    int       spokes{5};
    float     module{0.0f};
    float     width {0.0f};
    float     pitch {0.0f}; // radius of the pitch circle
    float     root  {0.0f}; // radius of the root circle
    float     bore  {0.0f}; // radius of the bore
    float     hub   {0.0f}; // radius of the hub
    float     rim   {0.0f}; // inner radius of the rim
    float     boss  {0.0f}; // how far the hub stands over the face
};

void generate_gear(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Gear_form form{values};
    const float w        = form.width;
    const int   segments = std::clamp(2 * form.teeth, 16, gear_round_max);
    const Kit_lathe_cap loop = Kit_lathe_cap::loop;
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(gear_metal_slot);
    if (form.body == Gear_body::solid) {
        const std::array<Kit_lathe_ring, 6> rings{{{form.bore, 0.0f}, {form.root, 0.0f}, {form.root, w}, {form.hub, w}, {form.hub, form.get_top()}, {form.bore, form.get_top()}}};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = segments, .bottom = loop, .top = loop});
    } else if (form.body == Gear_body::web) {
        // A web a third of the face thick between the hub and the rim.
        const std::array<Kit_lathe_ring, 12> rings{{
            {form.bore, 0.0f}, {form.hub, 0.0f}, {form.hub, 0.33f * w}, {form.rim, 0.33f * w}, {form.rim, 0.0f}, {form.root, 0.0f},
            {form.root, w}, {form.rim, w}, {form.rim, 0.67f * w}, {form.hub, 0.67f * w}, {form.hub, form.get_top()}, {form.bore, form.get_top()}
        }};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = segments, .bottom = loop, .top = loop});
    } else {
        const std::array<Kit_lathe_ring, 4> outer = make_kit_ring_profile(form.rim, form.root, 0.0f, w);
        const std::array<Kit_lathe_ring, 4> inner = make_kit_ring_profile(form.bore, form.hub, 0.0f, form.get_top());
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = outer, .segments = segments, .bottom = loop, .top = loop});
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = inner, .segments = segments, .bottom = loop, .top = loop});
        const float half = std::min(0.5f * form.hub, form.module);
        for (int k = 0; k < form.spokes; ++k) {
            // A spoke is a long member along its frame's x.
            const Kit_frame place = make_kit_frame_turned(glm::vec3{0.0f}, get_kit_around_y(kit_two_pi * static_cast<float>(k) / static_cast<float>(form.spokes)));
            builder.add_box(place, glm::vec3{0.9f * form.hub, 0.25f * w, -half}, glm::vec3{form.rim + (0.3f * (form.root - form.rim)), 0.75f * w, half}, make_kit_box_map_along(Kit_axis::x));
        }
    }
    builder.set_slot(gear_metal_slot);
    for (int i = 0; i < form.teeth; ++i) {
        const glm::vec3 out = get_kit_around_y(form.get_tooth_angle(i));
        add_gear_tooth(builder, form.pitch * out, out, form.module, 0.0f, w);
    }
    builder.write(mesh);
}

//
// Rack: a bar along X, lying flat, with teeth toward +Z.
//

constexpr uint32_t rack_metal_slot = 0;
constexpr int      rack_tooth_min  = 4;
constexpr int      rack_tooth_max  = 40;

class Rack_form
{
public:
    explicit Rack_form(const Kit_parameter_values& values)
        : teeth {std::clamp(values.get_int("teeth"), rack_tooth_min, rack_tooth_max)}
        , module{values.get_float("module")}
        , width {values.get_float("face_width")}
        , height{values.get_float("height")}
    {
        pitch  = kit_pi * module;
        half_l = 0.5f * pitch * static_cast<float>(teeth);
    }

    // The middle of tooth k along X.
    [[nodiscard]] auto get_tooth_x(const int k) const -> float
    {
        return -half_l + (pitch * (static_cast<float>(k) + 0.5f));
    }
    // The mesh connector's x: a quarter pitch after the tooth nearest the middle.
    [[nodiscard]] auto get_mesh_x() const -> float
    {
        return ((teeth % 2) == 0) ? (-0.25f * pitch) : (0.25f * pitch);
    }
    // The pitch line's z: the root line lies on z = 0.
    [[nodiscard]] auto get_pitch_z() const -> float
    {
        return 1.25f * module;
    }

    int   teeth {12};
    float module{0.0f};
    float width {0.0f};
    float height{0.0f}; // of the bar behind the teeth, along Z
    float pitch {0.0f};
    float half_l{0.0f};
};

void generate_rack(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Rack_form form{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(rack_metal_slot);
    // The bar is a long member along X.
    builder.add_box(Kit_frame{}, glm::vec3{-form.half_l, 0.0f, -form.height}, glm::vec3{form.half_l, form.width, 0.0f}, make_kit_box_map_along(Kit_axis::x));
    for (int k = 0; k < form.teeth; ++k) {
        add_gear_tooth(builder, glm::vec3{form.get_tooth_x(k), 0.0f, form.get_pitch_z()}, kit_z_axis, form.module, 0.0f, form.width);
    }
    builder.write(mesh);
}

//
// Bolt: a shank standing on its tip, threaded from the tip along a helix or in rings, under a head.
//

constexpr uint32_t bolt_steel_slot = 0;
constexpr int      bolt_round      = 10; // points around the shank
constexpr int      bolt_turn_min   = 4;
constexpr int      bolt_turn_max   = 40;
// A helical shank's triangles are four for each point of a turn and each turn, and one turn more; the socket head
// adds 116, so 1880 for the shank keeps the bolt within the kit's ceiling of 2000.
constexpr int      bolt_helix_triangles = 1880;

enum class Bolt_head : unsigned int { hex = 0, socket, round, countersunk, none };

[[nodiscard]] auto get_bolt_head(const std::string_view name) -> Bolt_head
{
    if (name == "socket") {
        return Bolt_head::socket;
    }
    if (name == "round") {
        return Bolt_head::round;
    }
    if (name == "countersunk") {
        return Bolt_head::countersunk;
    }
    if (name == "none") {
        return Bolt_head::none;
    }
    return Bolt_head::hex;
}

// The head's height over the shank's end, in diameters.
[[nodiscard]] auto get_bolt_head_height(const Bolt_head head) -> float
{
    switch (head) {
        case Bolt_head::hex:         return 0.65f;
        case Bolt_head::socket:      return 1.0f;
        case Bolt_head::round:       return 0.52f;
        case Bolt_head::countersunk: return 0.04f;
        case Bolt_head::none:        return 0.0f;
    }
    return 0.0f;
}

// Points to a turn of a helical thread: 16, fewer where the turns would pass the kit's ceiling with the largest head.
[[nodiscard]] auto get_bolt_helix_points(const int turns) -> int
{
    return std::clamp(bolt_helix_triangles / (4 * (turns + 1)), 10, 16);
}

// Two triangles of a quad whose corners need not lie in a plane, the same way around.
void add_split_quad(Kit_mesh_builder& builder, const uint32_t a, const uint32_t b, const uint32_t c, const uint32_t d)
{
    builder.add_triangle(a, b, c);
    builder.add_triangle(a, c, d);
}

// The shank from its tip as a right-hand helical thread whose last turn runs out; its map continues across the turns
// (doc/editor/level_kit_shapes.md "Bolt").
void add_helical_shank(Kit_mesh_builder& builder, const float r, const float minor, const float thread, const int turns, const float length)
{
    const int         points = get_bolt_helix_points(turns);
    const std::size_t n      = static_cast<std::size_t>(points);
    const std::size_t steps  = static_cast<std::size_t>(turns - 1) * n; // the ridge's stretches
    const float       turn   = thread / static_cast<float>(turns);
    const auto point = [n, points](const std::size_t s, const float radius, const float y) -> glm::vec3 {
        const glm::vec2 p = get_kit_circle_point(static_cast<int>(s % n), points);
        return glm::vec3{radius * p.x, y, radius * p.y};
    };
    const auto rise = [points, turn](const std::size_t s) -> float {
        return (turn * static_cast<float>(s)) / static_cast<float>(points);
    };
    const auto get_run_out = [n, steps, points](const std::size_t s) -> float {
        return std::clamp((static_cast<float>(s) - static_cast<float>(steps - n)) / static_cast<float>(points), 0.0f, 1.0f);
    };
    // The ridge's radius at step s, and the profile's length from a root up to the ridge (and from the ridge up to the next root).
    const auto get_ridge_radius = [r, minor, &get_run_out](const std::size_t s) -> float {
        return r + ((minor - r) * get_run_out(s));
    };
    const auto get_flank = [turn, minor, &get_ridge_radius](const std::size_t s) -> float {
        return glm::length(glm::vec2{0.5f * turn, get_ridge_radius(s) - minor});
    };

    // Arc length from the tip: a root at step s is a whole flank pair above the root a turn below it.
    std::vector<float> root_arc(steps + n + 1);
    const float        first_root = glm::length(glm::vec2{minor - (0.7f * r), 0.15f * turn});
    for (std::size_t s = 0; s <= (steps + n); ++s) {
        root_arc[s] = (s < n)
            ? (first_root + ((2.0f * get_flank(0) * static_cast<float>(s)) / static_cast<float>(n)))
            : (root_arc[s - n] + (2.0f * get_flank(s - n)));
    }
    const float neck_arc = root_arc[steps + n] + glm::length(glm::vec2{0.35f * turn, r - minor});
    const float top_arc  = neck_arc + (length - (thread + (0.5f * turn)));
    const float circle   = get_kit_around_length(kit_two_pi * r);
    std::vector<glm::vec2> outline(n);
    for (std::size_t i = 0; i < n; ++i) {
        outline[i] = get_kit_circle_point(static_cast<int>(i), points);
    }
    const std::size_t seam = get_kit_texture_seam_point(Kit_frame{}, outline);
    const auto get_param = [&](const std::size_t s, const float arc) -> glm::vec2 {
        const std::size_t i = ((s % n) + n - seam) % n;
        return glm::vec2{(circle * static_cast<float>(i)) / static_cast<float>(n), top_arc - arc};
    };

    std::vector<uint32_t> root;  // steps + n + 1 points
    std::vector<uint32_t> ridge; // steps + 1 points
    std::vector<uint32_t> tip;
    std::vector<uint32_t> neck;  // where the plain shank starts
    std::vector<uint32_t> top;
    for (std::size_t s = 0; s <= (steps + n); ++s) {
        root.push_back(builder.add_vertex(point(s, minor, rise(s) + (0.15f * turn)), get_param(s, root_arc[s])));
    }
    for (std::size_t s = 0; s <= steps; ++s) {
        ridge.push_back(builder.add_vertex(point(s, get_ridge_radius(s), rise(s) + (0.65f * turn)), get_param(s, root_arc[s] + get_flank(s))));
    }
    for (std::size_t i = 0; i < n; ++i) {
        tip .push_back(builder.add_vertex(point(i, 0.7f * r, 0.0f), get_param(i, 0.0f)));
        neck.push_back(builder.add_vertex(point(i, r, thread + (0.5f * turn)), get_param(i, neck_arc)));
        top .push_back(builder.add_vertex(point(i, r, length), get_param(i, top_arc)));
    }
    builder.set_slot(bolt_steel_slot);
    // Facets of the surface unwrap around the shank; the flat faces map as flat faces and are added apart.
    const Kit_texture_scope texture_scope{builder, circle, Kit_texture_kind::metric};
    for (std::size_t s = 0; s < steps; ++s) {
        add_split_quad(builder, root[s], root[s + 1], ridge[s + 1], ridge[s]);
        add_split_quad(builder, ridge[s], ridge[s + 1], root[s + n + 1], root[s + n]);
    }
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        add_split_quad(builder, tip[i], tip[j], root[i + 1], root[i]);
        add_split_quad(builder, root[steps + i], root[steps + i + 1], neck[j], neck[i]);
        builder.add_quad(neck[i], neck[j], top[j], top[i]);
    }
    // The thread's start and end faces, in the plane of +X.
    const uint32_t flat_first = builder.get_facet_count();
    builder.add_quad(tip[0], root[0], ridge[0], root[n]);
    builder.add_triangle(neck[0], root[steps + n], ridge[steps]);
    builder.add_triangle(neck[0], ridge[steps], root[steps]);
    {
        const Kit_texture_scope flat_scope{builder, 0.0f, Kit_texture_kind::metric};
        const std::vector<uint32_t> tip_cap(tip.rbegin(), tip.rend());
        builder.add_polygon(tip_cap);
        builder.add_polygon(top);
    }
    builder.map_planar(flat_first, Kit_texture_frame{});

    // The thread's root and crest are sharp, and so are the outlines of its start and end faces and the tip.
    for (std::size_t s = 0; (s + 1) < root.size(); ++s) {
        builder.add_hard_edge(root[s], root[s + 1]);
    }
    for (std::size_t s = 0; (s + 1) < ridge.size(); ++s) {
        builder.add_hard_edge(ridge[s], ridge[s + 1]);
    }
    for (const std::array<uint32_t, 2>& edge : {
        std::array<uint32_t, 2>{tip[0], root[0]}, {root[0], ridge[0]}, {ridge[0], root[n]}, {root[n], tip[0]},
        {neck[0], root[steps + n]}, {root[steps + n], ridge[steps]}, {ridge[steps], root[steps]}, {root[steps], neck[0]}
    }) {
        builder.add_hard_edge(edge[0], edge[1]);
    }
    for (std::size_t i = 0; i < n; ++i) {
        builder.add_hard_edge(tip[i], tip[(i + 1) % n]);
    }
}

void generate_bolt(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Bolt_head head   = get_bolt_head(values.get_enum("head"));
    const float     d      = values.get_float("diameter");
    const float     length = values.get_float("length");
    const int       turns  = std::clamp(values.get_int("turns"), bolt_turn_min, bolt_turn_max);
    const float     r      = 0.5f * d;
    const float     minor  = 0.84f * r;
    const float     thread = 0.88f * values.get_float("thread") * length;
    const float     turn   = thread / static_cast<float>(turns);
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(bolt_steel_slot);
    if (values.get_enum("thread_style") == "helix") {
        add_helical_shank(builder, r, minor, thread, turns, length);
    } else {
        // The shank from its tip: a ridge to a turn, then plain up to the head.
        std::vector<Kit_lathe_ring> rings;
        rings.push_back(Kit_lathe_ring{0.7f * r, 0.0f});
        for (int k = 0; k < turns; ++k) {
            const float y = turn * static_cast<float>(k);
            rings.push_back(Kit_lathe_ring{minor, y + (0.15f * turn)});
            rings.push_back(Kit_lathe_ring{r, y + (0.65f * turn)});
        }
        rings.push_back(Kit_lathe_ring{minor, thread + (0.15f * turn)});
        rings.push_back(Kit_lathe_ring{r, thread + (0.5f * turn)});
        rings.push_back(Kit_lathe_ring{r, length});
        // The roots, the crests and the neck where the plain shank starts are sharp.
        std::vector<uint32_t> hard_rings;
        for (uint32_t ring = 1; ring <= static_cast<uint32_t>((2 * turns) + 2); ++ring) {
            hard_rings.push_back(ring);
        }
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = bolt_round, .hard_rings = hard_rings});
    }
    if (head == Bolt_head::hex) {
        const std::array<Kit_lathe_ring, 3> rings{{{0.9f * d, length}, {0.9f * d, length + (0.55f * d)}, {0.76f * d, length + (0.65f * d)}}};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 6});
    } else if (head == Bolt_head::socket) {
        // A round head with a socket in its top.
        const std::array<Kit_lathe_ring, 5> rings{{{0.75f * d, length}, {0.75f * d, length + (0.94f * d)}, {0.7f * d, length + d}, {0.42f * d, length + d}, {0.42f * d, length + (0.45f * d)}}};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 12});
    } else if (head == Bolt_head::round) {
        const std::array<Kit_lathe_ring, 3> rings{{{0.88f * d, length}, {0.82f * d, length + (0.25f * d)}, {0.5f * d, length + (0.45f * d)}}};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 12, .top = Kit_lathe_cap::point, .top_y = length + (0.52f * d)});
    } else if (head == Bolt_head::countersunk) {
        // A cone that widens up to a flat top; it stays over the tip of a short bolt.
        const float depth = std::min(0.45f * d, 0.4f * length);
        const std::array<Kit_lathe_ring, 3> rings{{{0.52f * d, length - depth}, {0.92f * d, length}, {0.92f * d, length + (0.04f * d)}}};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 12});
    }
    builder.write(mesh);
}

//
// Nut: a bored hexagon or square, a round nut with two wings, or a hexagon under a dome.
//

constexpr uint32_t nut_steel_slot = 0;

enum class Nut_form : unsigned int { hex = 0, square, wing, cap };

[[nodiscard]] auto get_nut_form(const std::string_view name) -> Nut_form
{
    if (name == "square") {
        return Nut_form::square;
    }
    if (name == "wing") {
        return Nut_form::wing;
    }
    if (name == "cap") {
        return Nut_form::cap;
    }
    return Nut_form::hex;
}

// A cap nut's dome over the hexagon: the bore goes on as a blind hole past the tip of a bolt of its diameter whose nut
// connector the cap's bolt connector joins (the tip is a diameter beyond it).
class Cap_nut_dome
{
public:
    Cap_nut_dome(const float d, const float h)
        : ceiling{std::max(1.15f * d, h + (0.15f * d))}
    {
        base = std::max(ceiling - (0.45f * d), h);
        top  = base + (0.76f * d);
    }

    float ceiling{0.0f}; // of the blind hole
    float base   {0.0f}; // where the dome starts over the sleeve
    float top    {0.0f};
};

// The nut's top over its base.
[[nodiscard]] auto get_nut_top(const Kit_parameter_values& values) -> float
{
    const Nut_form form   = get_nut_form(values.get_enum("form"));
    const float    height = values.get_float("height");
    if (form == Nut_form::wing) {
        return 1.9f * height;
    }
    return (form == Nut_form::cap) ? Cap_nut_dome{values.get_float("diameter"), height}.top : height;
}

void generate_nut(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Nut_form form = get_nut_form(values.get_enum("form"));
    const float    d    = values.get_float("diameter");
    const float    h    = values.get_float("height");
    const float    bore = 0.42f * d;
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(nut_steel_slot);
    if (form == Nut_form::square) {
        add_bored_prism(builder, 4, 1.05f * d, bore, 0.0f, h);
    } else if (form == Nut_form::wing) {
        const std::array<Kit_lathe_ring, 4> rings = make_kit_ring_profile(bore, 0.8f * d, 0.0f, h);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = 12, .bottom = Kit_lathe_cap::loop, .top = Kit_lathe_cap::loop});
        // A wing leans out of each side.
        for (const float side : {-1.0f, 1.0f}) {
            const Kit_frame place = make_kit_frame_leaning(glm::vec3{side * 0.72f * d, 0.15f * h, 0.0f}, glm::vec2{side * 0.55f, 0.0f});
            const float     inner = (side > 0.0f) ? -0.3f : -0.4f; // each wing reaches further outward
            builder.add_box(place, glm::vec3{inner * d, 0.0f, -0.08f * d}, glm::vec3{(inner + 0.7f) * d, 1.75f * h, 0.08f * d});
        }
    } else {
        add_bored_prism(builder, 6, 0.92f * d, bore, 0.0f, h);
        if (form == Nut_form::cap) {
            // A sleeve and a dome around the blind hole, traced from the hole's ceiling down its wall, out and over;
            // the hole is a little narrower than the bore, so that no point of the two parts meets.
            const Cap_nut_dome dome{d, h};
            const float        hole = 0.98f * bore;
            const std::array<Kit_lathe_ring, 6> rings{{
                {hole, dome.ceiling}, {hole, h}, {0.76f * d, 0.96f * h}, {0.76f * d, dome.base}, {0.66f * d, dome.base + (0.38f * d)},
                {0.38f * d, dome.base + (0.66f * d)}
            }};
            add_lathe(builder, Kit_frame{}, Kit_lathe{
                .rings = rings, .segments = 12, .bottom = Kit_lathe_cap::point, .top = Kit_lathe_cap::point, .bottom_y = dome.ceiling, .top_y = dome.top
            });
        }
    }
    builder.write(mesh);
}

//
// Spring: a wire along a helix. Compression: standing, its two end coils closed and flat. Extension: lying along
// X, tightly wound, with a hook at each end. Torsion: standing, tightly wound, with a leg from each end.
//

constexpr uint32_t spring_steel_slot = 0;
constexpr int      spring_stretches  = 12;    // of the wire to a coil
constexpr int      spring_hook       = 8;     // stretches of a hook
constexpr int      spring_coil_min   = 3;
constexpr int      spring_coil_max   = 16;
constexpr float    spring_closed     = 1.08f; // a closed coil's pitch in wires
constexpr float    spring_leg        = 1.5f;  // a torsion spring's leg in coil diameters

enum class Spring_form : unsigned int { compression = 0, extension, torsion };

[[nodiscard]] auto get_spring_form(const std::string_view name) -> Spring_form
{
    if (name == "extension") {
        return Spring_form::extension;
    }
    if (name == "torsion") {
        return Spring_form::torsion;
    }
    return Spring_form::compression;
}

class Spring_values
{
public:
    explicit Spring_values(const Kit_parameter_values& values)
        : form  {get_spring_form(values.get_enum("form"))}
        , coils {std::clamp(values.get_int("coils"), spring_coil_min, spring_coil_max)}
        , radius{0.5f * values.get_float("diameter")}
        , wire  {values.get_float("wire")}
    {
        const float least = spring_closed * wire * static_cast<float>(coils + 1);
        const float tight = spring_closed * wire * static_cast<float>(coils);
        // A compression spring is its length high, at least its closed height; the others are wound tight.
        length = (form == Spring_form::compression) ? std::max(values.get_float("length"), least) : (tight + wire);
        // A lying spring's axis is over the ground by its coils' lowest sides.
        axis_y = (radius + (0.5f * wire)) * std::cos(kit_pi / static_cast<float>(spring_stretches));
    }

    Spring_form form  {Spring_form::compression};
    int         coils {8};
    float       radius{0.0f}; // of the coil's middle
    float       wire  {0.0f}; // the wire's thickness
    float       length{0.0f}; // along the axis
    float       axis_y{0.0f};
};

void generate_spring(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Spring_values spring{values};
    const float half  = 0.5f * spring.wire;
    const float r     = spring.radius;
    const int   total = spring.coils * spring_stretches;
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(spring_steel_slot);
    std::vector<Kit_sweep_station> points;
    std::vector<float>          station_s;
    if (spring.form == Spring_form::extension) {
        // Along X; no point of a coil lies straight under the axis, so the spring rests on two lines.
        const float pitch = spring_closed * spring.wire;
        const float start = -0.5f * pitch * static_cast<float>(spring.coils);
        for (int k = 0; k <= total; ++k) {
            const float     turn  = static_cast<float>(k) / static_cast<float>(spring_stretches);
            const float     angle = kit_two_pi * (turn + (0.5f / static_cast<float>(spring_stretches)));
            const glm::vec3 out{0.0f, -std::cos(angle), -std::sin(angle)};
            points.push_back(Kit_sweep_station{.center = glm::vec3{start + (pitch * turn), spring.axis_y, 0.0f} + (r * out), .side = out, .up = kit_x_axis});
        }
        // A hook at each end: half a ring of the coil's radius from the coil's end point, in the plane through the
        // axis and that point, so it rises from the coil's lowest side.
        const float     end_angle = kit_pi / static_cast<float>(spring_stretches);
        const glm::vec3 rise{0.0f, std::cos(end_angle), std::sin(end_angle)};
        const glm::vec3 normal = glm::cross(kit_x_axis, rise);
        // One wire: the hooks continue the coil, the joints mitred between the coil's frame and the hook's.
        const auto hook_point = [&](const float side, const int k) -> Kit_sweep_station {
            const float     angle = kit_pi * ((static_cast<float>(k) / static_cast<float>(spring_hook)) - 0.5f);
            const glm::vec3 out   = ((side * std::cos(angle)) * kit_x_axis) + (std::sin(angle) * rise);
            const glm::vec3 center{side * (-start), spring.axis_y, 0.0f};
            // Toward the coil at the start, away from it at the end: `up` keeps the travel crossed with it `out`.
            return Kit_sweep_station{.center = center + (r * out), .side = out, .up = normal};
        };
        std::vector<Kit_sweep_station> wire;
        for (int k = spring_hook; k > 0; --k) {
            wire.push_back(hook_point(-1.0f, k));
        }
        wire.insert(wire.end(), points.begin(), points.end());
        for (int k = 1; k <= spring_hook; ++k) {
            wire.push_back(hook_point(1.0f, k));
        }
        wire[spring_hook].up                        = kit_x_axis + normal;
        wire[wire.size() - 1 - spring_hook].up      = kit_x_axis + normal;
        get_kit_wire_station_s(wire, half, half, station_s);
        add_kit_wire(builder, wire, half, half, station_s);
    } else {
        // About Y from +X toward -Z: a flat coil on the ground, then the coils up to the top.
        const bool  compression = (spring.form == Spring_form::compression);
        const float second      = half + (spring_closed * spring.wire);
        const float top         = spring.length - half;
        for (int k = 0; k <= total; ++k) {
            const float     angle = kit_two_pi * static_cast<float>(k) / static_cast<float>(spring_stretches);
            const glm::vec3 out   = get_kit_around_y(angle);
            float y = half;
            if (k >= spring_stretches) {
                if (compression) {
                    // The last coil lies flat at the top.
                    const int   rising = total - (2 * spring_stretches);
                    const float share  = std::min(static_cast<float>(k - spring_stretches) / static_cast<float>(rising), 1.0f);
                    y = (k > (total - spring_stretches)) ? top : (second + ((top - (spring_closed * spring.wire) - second) * share));
                } else {
                    y = second + ((top - second) * static_cast<float>(k - spring_stretches) / static_cast<float>(total - spring_stretches));
                }
            }
            points.push_back(Kit_sweep_station{.center = (r * out) + (y * kit_y_axis), .side = out, .up = kit_y_axis});
        }
        const float leg = spring_leg * 2.0f * r;
        if (!compression) {
            // A leg from each end along the wire's tangent, the wire's own first and last stretch: toward +Z on the
            // ground, toward -Z at the top.
            points.insert(points.begin(), Kit_sweep_station{.center = glm::vec3{r, half, leg}, .side = kit_x_axis, .up = kit_y_axis});
            points.push_back(Kit_sweep_station{.center = glm::vec3{r, top, -leg}, .side = kit_x_axis, .up = kit_y_axis});
        }
        get_kit_wire_station_s(points, half, half, station_s);
        add_kit_wire(builder, points, half, half, station_s);
    }
    builder.write(mesh);
}

//
// Bearing: an outer and an inner race around balls, rollers or needles in a cage, lying flat.
//

constexpr uint32_t bearing_steel_slot  = 0;
constexpr uint32_t bearing_metal_slot  = 1;
constexpr int      bearing_round       = 16; // points around the races
constexpr int      bearing_element     = 8;  // points around a rolling element
constexpr int      bearing_element_min = 6;
constexpr int      bearing_element_max = 20;

void generate_bearing(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const std::string_view form     = values.get_enum("form");
    const float            outer    = 0.5f * values.get_float("diameter");
    const float            inner    = std::min(0.5f * values.get_float("bore"), 0.8f * outer);
    const float            width    = values.get_float("width");
    const int              elements = std::clamp(values.get_int("elements"), bearing_element_min, bearing_element_max);
    const float            space    = outer - inner;
    const float            middle   = 0.5f * (outer + inner);
    const Kit_lathe_cap        loop     = Kit_lathe_cap::loop;
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(bearing_steel_slot);
    {
        const std::array<Kit_lathe_ring, 4> rings = make_kit_ring_profile(inner, inner + (0.22f * space), 0.0f, width);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = bearing_round, .bottom = loop, .top = loop});
    }
    {
        const std::array<Kit_lathe_ring, 4> rings = make_kit_ring_profile(outer - (0.22f * space), outer, 0.0f, width);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = bearing_round, .bottom = loop, .top = loop});
    }
    {
        // The cage: a thin ring between the races.
        const std::array<Kit_lathe_ring, 4> rings = make_kit_ring_profile(middle - (0.07f * space), middle + (0.07f * space), 0.3f * width, 0.7f * width);
        builder.set_slot(bearing_metal_slot);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = bearing_round, .bottom = loop, .top = loop});
    }
    builder.set_slot(bearing_steel_slot);
    // The rolling elements stand between the races, no wider than their neighbours leave room for.
    const float room = 0.92f * middle * std::sin(kit_pi / static_cast<float>(elements));
    for (int k = 0; k < elements; ++k) {
        const glm::vec2 point = middle * get_kit_circle_point(k, elements);
        const Kit_frame place{.origin = glm::vec3{point.x, 0.5f * width, point.y}};
        if (form == "ball") {
            const float r = std::min({0.3f * space, 0.46f * width, room});
            const std::array<Kit_lathe_ring, 3> rings{{{0.71f * r, -0.71f * r}, {r, 0.0f}, {0.71f * r, 0.71f * r}}};
            add_lathe(builder, place, Kit_lathe{
                .rings = rings, .segments = bearing_element, .bottom = Kit_lathe_cap::point, .top = Kit_lathe_cap::point, .bottom_y = -r, .top_y = r
            });
        } else {
            const float r = std::min(((form == "needle") ? 0.14f : 0.29f) * space, room);
            const std::array<Kit_lathe_ring, 2> rings{{{r, -0.4f * width}, {r, 0.4f * width}}};
            add_lathe(builder, place, Kit_lathe{.rings = rings, .segments = bearing_element});
        }
    }
    builder.write(mesh);
}

//
// Piston: a crown over ring grooves and a skirt, hollow from below, with a wrist pin along Z.
//

constexpr uint32_t piston_metal_slot = 0;
constexpr uint32_t piston_steel_slot = 1;
constexpr int      piston_round      = 16;    // points around the piston
constexpr int      piston_ring_max   = 4;
constexpr float    piston_pin        = 0.42f; // the pin's height in heights
constexpr float    piston_ring_reach = 1.008f; // inside the flats of a cylinder of the diameter: 1.0102 radii

void generate_piston(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float r      = 0.5f * values.get_float("diameter");
    const float height = values.get_float("height");
    const int   rings  = std::clamp(values.get_int("rings"), 1, piston_ring_max);
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    {
        // From the hollow's ceiling down its wall, around the skirt's foot, up the outside over the rings to the crown.
        std::vector<Kit_lathe_ring> profile;
        std::vector<uint32_t>   slots;
        const auto add_ring = [&](const float radius, const float y, const uint32_t slot) {
            if (!profile.empty()) {
                slots.push_back(slot);
            }
            profile.push_back(Kit_lathe_ring{radius, y});
        };
        add_ring(0.8f * r, 0.62f * height, piston_metal_slot);
        add_ring(0.8f * r, 0.0f, piston_metal_slot);
        add_ring(r, 0.0f, piston_metal_slot);
        // The rings stand a little out of their grooves, between 0.66 and 0.93 of the height.
        const float zone = 0.27f * height;
        const float band = 0.45f * zone / static_cast<float>(piston_ring_max);
        for (int k = 0; k < rings; ++k) {
            const float y = (0.66f * height) + (zone * (static_cast<float>(k) + 0.5f) / static_cast<float>(rings));
            add_ring(r, y - band, piston_metal_slot);
            add_ring(piston_ring_reach * r, y - band, piston_steel_slot);
            add_ring(piston_ring_reach * r, y + band, piston_steel_slot);
            add_ring(r, y + band, piston_steel_slot);
        }
        add_ring(r, 0.96f * height, piston_metal_slot);
        add_ring(0.94f * r, height, piston_metal_slot);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = profile, .segments = piston_round, .phase = Kit_lathe_phase::side, .band_slots = slots});
    }
    {
        // The wrist pin: its ends show on the skirt's flats at +Z and -Z; it fits a rod's bore of a sixth of the diameter.
        const Kit_frame place = make_kit_frame_along(glm::vec3{0.0f, piston_pin * height, 0.0f}, kit_z_axis);
        const float pin = std::min(0.16f * r, 0.12f * height);
        const std::array<Kit_lathe_ring, 2> pins{{{pin, -0.992f * r}, {pin, 0.992f * r}}};
        builder.set_slot(piston_steel_slot);
        add_lathe(builder, place, Kit_lathe{.rings = pins, .segments = 8});
    }
    builder.write(mesh);
}

//
// Cam: a plate cam lying flat: a profile around a bore, under a collar.
//

constexpr uint32_t cam_metal_slot = 0;
constexpr uint32_t cam_steel_slot = 1;
constexpr int      cam_points     = 32; // around the profile
constexpr int      cam_round      = 16; // around the collar

class Cam_form
{
public:
    explicit Cam_form(const Kit_parameter_values& values)
        : profile  {values.get_enum("profile")}
        , radius   {values.get_float("radius")}
        , lift     {values.get_float("lift")}
        , thickness{values.get_float("thickness")}
        , bore     {std::min(0.5f * values.get_float("bore"), 0.5f * radius)}
    {
    }

    // The profile's distance from the axis at point j: the most at point 0, on +X.
    [[nodiscard]] auto get_reach(const int j) const -> float
    {
        const float angle = kit_two_pi * static_cast<float>(j) / static_cast<float>(cam_points);
        if (profile == "eccentric") {
            // A circle whose middle stands half the lift off the axis.
            const float off = 0.5f * lift;
            const float s   = off * std::sin(angle);
            return (off * std::cos(angle)) + std::sqrt(((radius + off) * (radius + off)) - (s * s));
        }
        if (profile == "pear") {
            return get_kit_cam_pear_reach(radius, lift, angle);
        }
        if (profile == "heart") {
            // The reach falls evenly to the far side and rises evenly back.
            const int away = std::min(j, cam_points - j);
            return radius + (lift * (1.0f - (static_cast<float>(2 * away) / static_cast<float>(cam_points))));
        }
        // A snail: the reach falls evenly around the turn and steps back up before point 0.
        return radius + (lift * (1.0f - (static_cast<float>(j) / static_cast<float>(cam_points - 1))));
    }
    [[nodiscard]] auto get_top() const -> float
    {
        return 1.6f * thickness;
    }

    std::string_view profile  {};
    float            radius   {0.0f}; // of the base circle
    float            lift     {0.0f};
    float            thickness{0.0f};
    float            bore     {0.0f}; // radius of the bore
};

void generate_cam(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Cam_form cam{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    // The plate's four rings: the rim at the base and at the top, the bore at the top and at the base.
    std::vector<glm::vec2> outline;
    std::array<glm::vec3, 4 * cam_points> points{};
    for (int j = 0; j < cam_points; ++j) {
        const glm::vec2 point = get_kit_circle_point(j, cam_points);
        const float     reach = cam.get_reach(j);
        const std::size_t k   = static_cast<std::size_t>(j);
        outline.push_back(point);
        points[k]                     = glm::vec3{reach * point.x, 0.0f, reach * point.y};
        points[cam_points + k]        = glm::vec3{reach * point.x, cam.thickness, reach * point.y};
        points[(2 * cam_points) + k]  = glm::vec3{cam.bore * point.x, cam.thickness, cam.bore * point.y};
        points[(3 * cam_points) + k]  = glm::vec3{cam.bore * point.x, 0.0f, cam.bore * point.y};
    }
    builder.set_slot(cam_metal_slot);
    add_kit_bored_plate(builder, points, cam_points, get_kit_texture_seam_point(Kit_frame{}, outline), Kit_texture_frame{});
    {
        // The collar: a sleeve in the bore that stands over the plate.
        const std::array<Kit_lathe_ring, 4> rings = make_kit_ring_profile(0.82f * cam.bore, 1.7f * cam.bore, 0.9f * cam.thickness, cam.get_top());
        builder.set_slot(cam_steel_slot);
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .segments = cam_round, .bottom = Kit_lathe_cap::loop, .top = Kit_lathe_cap::loop});
    }
    builder.write(mesh);
}

} // anonymous namespace

auto get_kit_gear_boundary_direction(const int quarter, const int teeth) -> glm::vec2
{
    return get_kit_circle_point((quarter * teeth) / 4, teeth);
}

void add_machine_01_08_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "machine.gear";
        shape.kit             = "machine";
        shape.display_name    = "Gear";
        shape.description     =
            "Spur gear lying flat, its axis along Y: teeth around a rim on a solid body, a web or spokes, with a bored "
            "hub that stands over the face. Its pitch diameter is its teeth times the module. Two gears, or a gear and "
            "a rack, of one module engage when joined by their mesh connectors: mesh on +X and mesh_2 - mesh_4 at the "
            "teeth nearest the other quarter turns.";
        shape.tags            = {"decoration", "obstacle", "machine", "gear", "size:0.5x0.1"};
        shape.parameters      = {
            derive_int  (make_count_parameter ("teeth",      "Teeth", 16, gear_tooth_min, gear_tooth_max), 10, 24),
            derive_float(make_length_parameter("module",     "Pitch diameter for each tooth", 0.03f, Kit_default_scale::meters, 0.005f, 0.2f), 0.02f, 0.04f, 0.01f),
            derive_float(make_length_parameter("face_width", "Thickness of the teeth along Y", 0.08f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.12f, 0.02f),
            derive_float(make_length_parameter("bore",       "Diameter of the bore; at most 0.3 of the root circle", 0.08f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.1f, 0.02f),
            derive_enum (make_enum_parameter  ("body",       "A solid body, a web, or spokes", {"solid", "web", "spokes"}, 1)),
            derive_int  (make_count_parameter ("spokes",     "Spokes of a spoked body", 5, 3, 8), 4, 6),
            make_seed_parameter()
        };
        shape.material_slots  = {"metal"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 1100;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.generator       = generate_gear;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Gear_form form{values};
            out_connectors.push_back(make_base_connector());
            out_connectors.push_back(Kit_connector{.name = "axis", .position = glm::vec3{0.0f, form.get_top(), 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
            add_side_connector(out_connectors, "mesh", glm::vec3{form.pitch, 0.5f * form.width, 0.0f}, kit_x_axis);
            for (int quarter = 1; quarter <= 3; ++quarter) {
                const glm::vec2 p = get_kit_gear_boundary_direction(quarter, form.teeth);
                const glm::vec3 out{p.x, 0.0f, p.y};
                add_side_connector(out_connectors, c_kit_gear_boundary_names[static_cast<std::size_t>(quarter - 1)], (form.pitch * out) + glm::vec3{0.0f, 0.5f * form.width, 0.0f}, out);
            }
        };
        add_from_base_handle(shape, "face_width", Kit_side::y_pos, Kit_handle_place{0.84f, 0.5f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.rack";
        shape.kit             = "machine";
        shape.display_name    = "Gear rack";
        shape.description     =
            "Gear rack lying flat: a bar along X, its teeth times the pitch long (the pitch is kit_pi times the module), "
            "with teeth toward +Z from the root line on z = 0. Racks chain end to start with their teeth in step, and "
            "a gear of the same module engages at the mesh connector, a quarter pitch beside the middle.";
        shape.tags            = {"decoration", "obstacle", "machine", "gear", "rack", "size:1.1x0.1"};
        shape.parameters      = {
            derive_int  (make_count_parameter ("teeth",      "Teeth", 12, rack_tooth_min, rack_tooth_max), 8, 20),
            derive_float(make_length_parameter("module",     "Pitch over kit_pi: a meshing gear's module", 0.03f, Kit_default_scale::meters, 0.005f, 0.2f), 0.02f, 0.04f, 0.01f),
            derive_float(make_length_parameter("face_width", "Thickness along Y", 0.08f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.12f, 0.02f),
            derive_float(make_length_parameter("height",     "Size of the bar behind the teeth, along Z", 0.08f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.12f, 0.02f),
            make_seed_parameter()
        };
        shape.material_slots  = {"metal"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 260;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.origin_rule     = Kit_origin_rule::base_contains_origin; // the bar lies behind the root line
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x};
        shape.generator       = generate_rack;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Rack_form form{values};
            add_side_connector(out_connectors, "start", glm::vec3{-form.half_l, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ form.half_l, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            out_connectors.push_back(make_base_connector());
            add_side_connector(out_connectors, "mesh", glm::vec3{form.get_mesh_x(), 0.5f * form.width, form.get_pitch_z()}, kit_z_axis);
        };
        add_top_face_handle(shape, "face_width");
        add_from_base_handle(shape, "height", Kit_side::z_neg, Kit_handle_place{0.25f, 0.5f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.bolt";
        shape.kit             = "machine";
        shape.display_name    = "Bolt";
        shape.description     =
            "Bolt standing on its tip at the origin, its head up: a shank threaded from the tip along a helix or in "
            "rings, a ridge to a turn, under a hexagon head, a socket head, a round head or a countersunk head; without a head it is a "
            "stud. The seat connector is under the head, and a nut's bolt connector joins the nut connector, a "
            "diameter over the tip.";
        shape.tags            = {"decoration", "machine", "fastener", "bolt", "size:0.1x0.3"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("head",     "Hexagon, socket, round, countersunk, or none", {"hex", "socket", "round", "countersunk", "none"}, 0)),
            derive_float(make_length_parameter("diameter", "Diameter of the shank", 0.06f, Kit_default_scale::meters, 0.01f, 0.5f), 0.04f, 0.08f, 0.01f),
            derive_float(make_length_parameter("length",   "From the tip to under the head", 0.3f, Kit_default_scale::meters, 0.05f, 4.0f), 0.2f, 0.5f, 0.05f),
            derive_float(make_share_parameter ("thread",   "Share of the length that is threaded", 0.6f, 0.2f, 1.0f), 0.4f, 1.0f, 0.1f),
            derive_int  (make_count_parameter ("turns",    "Ridges of the thread", 10, bolt_turn_min, bolt_turn_max), 8, 16),
            derive_enum (make_enum_parameter  ("thread_style", "A helical thread, or rings", {"helix", "rings"}, 0)),
            make_seed_parameter()
        };
        shape.material_slots  = {"steel"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 760;
        shape.collision       = Kit_collision::convex_hull;
        shape.generator       = generate_bolt;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float length = values.get_float("length");
            // A diameter over the tip: a nut of the bolt's diameter and its default height joined there clears the tip.
            const float nut_y  = std::min(values.get_float("diameter"), length);
            out_connectors.push_back(make_base_connector());
            out_connectors.push_back(Kit_connector{.name = "seat", .position = glm::vec3{0.0f, length, 0.0f}, .outward = -kit_y_axis, .up = kit_z_axis});
            out_connectors.push_back(Kit_connector{.name = "nut",  .position = glm::vec3{0.0f, nut_y, 0.0f},  .outward = -kit_y_axis, .up = kit_z_axis});
        };
        add_from_base_handle(shape, "length", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.5f});
        add_line_handles(shape, "diameter", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.3f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.nut";
        shape.kit             = "machine";
        shape.display_name    = "Nut";
        shape.description     =
            "Nut lying flat at its origin, bored along Y for a bolt of its diameter: a hexagon, a square, a round nut "
            "with two wings toward +X and -X, or a hexagon under a dome over a blind hole. Its bolt connector joins a "
            "bolt's nut connector: on the top of its bored body, or on a cap nut's base, so that the dome covers the "
            "bolt's tip; its top connector is on the whole nut's top.";
        shape.tags            = {"decoration", "machine", "fastener", "nut", "size:0.1x0.05"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("form",     "Hexagon, square, wing or cap nut", {"hex", "square", "wing", "cap"}, 0)),
            derive_float(make_length_parameter("diameter", "Diameter of the bolt it fits", 0.06f, Kit_default_scale::meters, 0.01f, 0.5f), 0.04f, 0.08f, 0.01f),
            derive_float(make_length_parameter("height",   "Thickness along Y", 0.05f, Kit_default_scale::meters, 0.005f, 0.5f), 0.04f, 0.06f, 0.01f),
            make_seed_parameter()
        };
        shape.material_slots  = {"steel"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 100;
        shape.collision       = Kit_collision::convex_hull;
        shape.generator       = generate_nut;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            add_base_and_top_connectors(out_connectors, get_nut_top(values));
            // A cap nut joins upside down, its dome over the bolt's tip; the others with the body's top at the connector.
            if (get_nut_form(values.get_enum("form")) == Nut_form::cap) {
                out_connectors.push_back(Kit_connector{.name = "bolt", .position = glm::vec3{0.0f}, .outward = -kit_y_axis, .up = kit_z_axis});
            } else {
                out_connectors.push_back(Kit_connector{.name = "bolt", .position = glm::vec3{0.0f, values.get_float("height"), 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
            }
        };
        add_line_handles(shape, "diameter", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.5f, 0.5f});
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 1.0f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.spring";
        shape.kit             = "machine";
        shape.display_name    = "Spring";
        shape.description     =
            "Coil spring, its wire along a helix of twelve stretches to a coil. Compression: standing on the origin, "
            "its length high, its two end coils closed and flat. Extension: lying along X, wound tight, with a hook at "
            "each end. Torsion: standing, wound tight, with a leg from each end, toward +Z on the ground and toward "
            "-Z at the top. Start and end are its two ends.";
        shape.tags            = {"decoration", "machine", "spring", "size:0.2x0.4"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("form",     "Compression, extension or torsion", {"compression", "extension", "torsion"}, 0)),
            derive_float(make_length_parameter("diameter", "Diameter of the coil at the wire's middle", 0.2f, Kit_default_scale::meters, 0.04f, 2.0f), 0.15f, 0.3f, 0.05f),
            derive_float(make_length_parameter("wire",     "Thickness of the wire", 0.02f, Kit_default_scale::meters, 0.004f, 0.1f), 0.015f, 0.03f, 0.005f),
            derive_int  (make_count_parameter ("coils",    "Coils, a compression spring's two end coils among them", 8, spring_coil_min, spring_coil_max), 5, 10),
            derive_float(make_length_parameter("length",   "Height of a compression spring; at least its closed height", 0.4f, Kit_default_scale::meters, 0.05f, 4.0f), 0.3f, 0.6f, 0.05f),
            make_seed_parameter()
        };
        shape.material_slots  = {"steel"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 780;
        shape.collision       = Kit_collision::convex_hull;
        shape.origin_rule     = Kit_origin_rule::base_contains_origin; // a lying spring rests on two lines, a torsion spring's leg on the ground
        shape.generator       = generate_spring;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Spring_values spring{values};
            if (spring.form == Spring_form::compression) {
                out_connectors.push_back(Kit_connector{.name = "start", .position = glm::vec3{0.0f}, .outward = -kit_y_axis, .up = kit_z_axis});
                out_connectors.push_back(Kit_connector{.name = "end", .position = glm::vec3{0.0f, spring.length, 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
            } else if (spring.form == Spring_form::extension) {
                // The hooks' far points.
                const float reach = (0.5f * spring_closed * spring.wire * static_cast<float>(spring.coils)) + spring.radius;
                add_side_connector(out_connectors, "start", glm::vec3{-reach, spring.axis_y, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
                add_side_connector(out_connectors, "end",   glm::vec3{ reach, spring.axis_y, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            } else {
                // The legs' ends.
                const float leg = spring_leg * 2.0f * spring.radius;
                add_side_connector(out_connectors, "start", glm::vec3{spring.radius, 0.5f * spring.wire, leg}, kit_z_axis);
                add_side_connector(out_connectors, "end",   glm::vec3{spring.radius, spring.length - (0.5f * spring.wire), -leg}, -kit_z_axis);
            }
        };
        add_top_face_handle(shape, "length", Kit_handle_condition{"form", {"compression"}}, Kit_handle_place{0.95f, 0.5f, 0.5f});
        add_proportional_handles(shape, "diameter", {Kit_side::x_pos, Kit_side::x_neg}, Kit_handle_condition{"form", {"compression", "torsion"}}, Kit_handle_place{0.5f, 0.04f, 0.5f}); // on the end coil
        add_proportional_handles(shape, "diameter", {Kit_side::z_pos, Kit_side::z_neg}, Kit_handle_condition{"form", {"extension"}});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.bearing";
        shape.kit             = "machine";
        shape.display_name    = "Bearing";
        shape.description     =
            "Rolling bearing lying flat, its axis along Y: an inner race around the bore and an outer race, with balls, "
            "rollers or needles between them in a cage (slot metal). The rolling elements take 0.6 of the space "
            "between the bore and the outside, and the races share the rest.";
        shape.tags            = {"decoration", "machine", "bearing", "size:0.3x0.08"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("form",     "Balls, rollers or needles", {"ball", "roller", "needle"}, 0)),
            derive_float(make_length_parameter("bore",     "Diameter of the bore; at most 0.8 of the diameter", 0.1f, Kit_default_scale::meters, 0.01f, 2.0f), 0.08f, 0.12f, 0.02f),
            derive_float(make_length_parameter("diameter", "Outside diameter", 0.3f, Kit_default_scale::meters, 0.05f, 4.0f), 0.25f, 0.4f, 0.05f),
            derive_float(make_length_parameter("width",    "Thickness along Y", 0.08f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.1f, 0.02f),
            derive_int  (make_count_parameter ("elements", "Rolling elements", 10, bearing_element_min, bearing_element_max), 8, 14),
            make_seed_parameter()
        };
        shape.material_slots  = {"steel", "metal"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 880;
        shape.collision       = Kit_collision::convex_hull;
        shape.generator       = generate_bearing;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::z};
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(make_base_connector());
            out_connectors.push_back(Kit_connector{.name = "axis", .position = glm::vec3{0.0f, values.get_float("width"), 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
        };
        add_face_handles(shape, "diameter", Kit_axis::x);
        add_top_face_handle(shape, "width", {}, Kit_handle_place{0.95f, 0.5f, 0.5f}); // on the outer race
        add_line_handles(shape, "bore", Kit_axis::x, Kit_handle_span::inside, Kit_handle_place{0.5f, 0.5f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.piston";
        shape.kit             = "machine";
        shape.display_name    = "Piston";
        shape.description     =
            "Piston standing on its skirt at the origin: a crown over piston rings (slot steel) in their grooves and a "
            "skirt, hollow from below, with a wrist pin (slot steel) along Z whose ends show on the skirt. The pin "
            "connector is at the pin's middle, facing down: a connecting rod's small end joins it.";
        shape.tags            = {"decoration", "obstacle", "machine", "piston", "size:0.3x0.3"};
        shape.parameters      = {
            derive_float(make_length_parameter("diameter", "Diameter of the piston", 0.3f, Kit_default_scale::meters, 0.05f, 2.0f), 0.2f, 0.4f, 0.05f),
            derive_float(make_length_parameter("height",   "Size along Y", 0.3f, Kit_default_scale::meters, 0.05f, 2.0f), 0.25f, 0.4f, 0.05f),
            derive_int  (make_count_parameter ("rings",    "Piston rings", 3, 1, piston_ring_max), 2, 4),
            make_seed_parameter()
        };
        shape.material_slots  = {"metal", "steel"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 600;
        shape.collision       = Kit_collision::convex_hull;
        shape.generator       = generate_piston;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float height = values.get_float("height");
            out_connectors.push_back(make_base_connector());
            out_connectors.push_back(Kit_connector{.name = "crown", .position = glm::vec3{0.0f, height, 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
            out_connectors.push_back(Kit_connector{.name = "pin", .position = glm::vec3{0.0f, piston_pin * height, 0.0f}, .outward = -kit_y_axis, .up = kit_z_axis});
        };
        add_line_handles(shape, "diameter", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.5f, 0.5f});
        add_top_face_handle(shape, "height");
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "machine.cam";
        shape.kit             = "machine";
        shape.display_name    = "Cam";
        shape.description     =
            "Plate cam lying flat, its axis along Y through the origin: a profile of 32 points around a bore, under a "
            "collar (slot steel). Its reach is the radius of the base circle plus the lift toward +X. Eccentric: a "
            "circle off its middle. Pear: a nose circle joined to the base circle by straight flanks. Heart: an even fall and rise. Snail: an even fall "
            "around the turn and a step. A follower's contact joins the follower connector on +X.";
        shape.tags            = {"decoration", "machine", "cam", "size:0.4x0.1"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("profile",   "Eccentric, pear, heart or snail", {"eccentric", "pear", "heart", "snail"}, 1)),
            derive_float(make_length_parameter("radius",    "Radius of the base circle", 0.15f, Kit_default_scale::meters, 0.03f, 2.0f), 0.1f, 0.2f, 0.05f),
            derive_float(make_length_parameter("lift",      "How far the profile reaches beyond the base circle", 0.1f, Kit_default_scale::meters, 0.01f, 1.0f), 0.06f, 0.12f, 0.02f),
            derive_float(make_length_parameter("thickness", "Thickness of the plate", 0.06f, Kit_default_scale::meters, 0.01f, 1.0f), 0.04f, 0.08f, 0.02f),
            derive_float(make_length_parameter("bore",      "Diameter of the bore; at most the radius", 0.06f, Kit_default_scale::meters, 0.01f, 1.0f), 0.04f, 0.08f, 0.02f),
            make_seed_parameter()
        };
        shape.material_slots  = {"metal", "steel"};
        shape.normal_style            = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = machine_hard_edge_degrees;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 400;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.origin_rule     = Kit_origin_rule::base_contains_origin; // the profile reaches further toward +X
        shape.generator       = generate_cam;
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Cam_form cam{values};
            out_connectors.push_back(make_base_connector());
            out_connectors.push_back(Kit_connector{.name = "axis", .position = glm::vec3{0.0f, cam.get_top(), 0.0f}, .outward = kit_y_axis, .up = kit_z_axis});
            add_side_connector(out_connectors, "follower", glm::vec3{cam.get_reach(0), 0.5f * cam.thickness, 0.0f}, kit_x_axis);
        };
        add_from_base_handle(shape, "lift", Kit_side::x_pos, Kit_handle_place{0.5f, 0.5f, 0.5f}, "radius");
        add_from_base_handle(shape, "thickness", Kit_side::y_pos, Kit_handle_place{0.375f, 0.5f, 0.9f});
        add_proportional_handles(shape, "radius", {Kit_side::x_neg});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
