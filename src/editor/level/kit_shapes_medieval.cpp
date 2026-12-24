#include "level/kit_shapes.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_ring_wall.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr uint32_t medieval_wall_slot  = 0;
constexpr uint32_t medieval_trim_slot  = 1;
constexpr uint32_t medieval_floor_slot = 2;

// Stations of a profile, each counter-clockwise seen along the path, as the rings of a loft: ring after ring from
// the last station, so the loft winds the stations' faces as they state them.
[[nodiscard]] auto make_station_rings(const std::vector<std::vector<glm::vec3>>& stations) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> points;
    for (std::vector<std::vector<glm::vec3>>::const_reverse_iterator it = stations.rbegin(); it != stations.rend(); ++it) {
        points.insert(points.end(), it->begin(), it->end());
    }
    return points;
}

// A convex profile carried along an open path of stations, between two polygon ends: a loft mapped along.
void add_station_loft(Kit_mesh_builder& builder, const std::vector<std::vector<glm::vec3>>& stations)
{
    const std::vector<glm::vec3> points      = make_station_rings(stations);
    const int                    point_count = static_cast<int>(stations.front().size());
    std::vector<float>           point_s;
    std::vector<float>           ring_t;
    const float around_length = get_kit_widest_cell_s(points, point_count, Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(points, point_count, ring_t);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = point_count,
        .map           = Kit_loft_map::along,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, point_count)
    });
}

constexpr int battlement_max_bays = 22; // keeps a run within the kit's ceiling at every length

enum class Merlon_top : unsigned int { square = 0, swallowtail, pointed };

// The sizes of a battlement run; its detail follows the merlon's size where the stated sizes leave little room.
class Battlement_form
{
public:
    explicit Battlement_form(const Kit_parameter_values& values);

    float         half_length   {0.0f};
    float         half_thickness{0.0f};
    float         sill          {0.0f}; // the crenels' sill, the top of the sill band
    float         top           {0.0f}; // the copings' highest line
    int           bays          {1};
    float         pitch         {0.0f};
    float         merlon        {0.0f}; // width
    Merlon_top style         {Merlon_top::square};
    float         band          {0.0f}; // height of the sill band
    float         overhang      {0.0f}; // of the band and the copings beyond the faces
    float         cap           {0.0f}; // height of a coping
    float         drop          {0.0f}; // a swallowtail's notch and a pointed merlon's shoulders below its top
    float         chamfer       {0.0f}; // of a merlon's upright edges
    float         loop_half     {0.0f}; // half the arrow loop's width
    float         loop_bottom   {0.0f};
    float         loop_top      {0.0f};
    float         splay         {0.0f}; // the loop's reveal on a face
    float         splay_depth   {0.0f};
};

Battlement_form::Battlement_form(const Kit_parameter_values& values)
    : half_length   {0.5f * values.get_float("length")}
    , half_thickness{0.5f * values.get_float("thickness")}
    , sill          {values.get_float("height")}
    , top           {values.get_float("height") + values.get_float("merlon_height")}
{
    const float            merlon_height = values.get_float("merlon_height");
    const float            merlon_width  = values.get_float("merlon_width");
    const float            crenel_width  = values.get_float("crenel_width");
    const std::string_view merlon_top    = values.get_enum("merlon");
    bays   = std::clamp(static_cast<int>(std::lround((2.0f * half_length) / (merlon_width + crenel_width))), 1, battlement_max_bays);
    pitch  = (2.0f * half_length) / static_cast<float>(bays);
    merlon = pitch * merlon_width / (merlon_width + crenel_width);
    style  = (merlon_top == "swallowtail") ? Merlon_top::swallowtail : ((merlon_top == "pointed") ? Merlon_top::pointed : Merlon_top::square);
    band     = std::min(0.07f, 0.25f * sill);
    overhang = std::min(0.035f, 0.4f * half_thickness);
    cap      = std::min(0.12f, 0.25f * merlon_height);
    drop     = (style == Merlon_top::square) ? 0.0f : (0.3f * merlon_height);
    const float body = merlon_height - cap - drop; // the merlon's height under its lowest top line
    chamfer     = std::min(std::min(0.04f, 0.08f * merlon), 0.35f * half_thickness);
    loop_half   = std::min(0.05f, 0.1f * merlon);
    splay       = std::min(std::min(0.06f, 0.12f * merlon), 0.12f * body);
    splay_depth = std::min(splay, 0.5f * half_thickness);
    loop_bottom = sill + (0.2f * body);
    loop_top    = loop_bottom + (0.55f * body);
}

// A vertex of a merlon's face and its mirror image on the other face.
class Face_pair
{
public:
    uint32_t front{0};
    uint32_t back {0};
};

// A facet of the front face (counter-clockwise seen from +Z) and its mirror image on the back.
void add_face_pair(Kit_mesh_builder& builder, const std::vector<Face_pair>& corners)
{
    std::vector<uint32_t> front;
    std::vector<uint32_t> back;
    for (const Face_pair& corner : corners) {
        front.push_back(corner.front);
    }
    for (std::vector<Face_pair>::const_reverse_iterator it = corners.rbegin(); it != corners.rend(); ++it) {
        back.push_back(it->back);
    }
    builder.add_polygon(front);
    builder.add_polygon(back);
}

// One merlon on the sill band, centered at center_x: chamfered upright edges and an arrow loop splayed on both faces.
void add_merlon(Kit_mesh_builder& builder, const Battlement_form& form, const float center_x)
{
    const uint32_t first_facet = builder.get_facet_count();
    const float half    = 0.5f * form.merlon;
    const float x0      = center_x - half;
    const float x1      = center_x + half;
    const float z_face  = form.half_thickness;
    const float z_side  = form.half_thickness - form.chamfer;
    // The body's top line under the coping: its height at the merlon's sides and at its center.
    const float y_edge  = (form.style == Merlon_top::pointed) ? (form.top - form.cap - form.drop) : (form.top - form.cap);
    const float y_mid   = (form.style == Merlon_top::swallowtail) ? (form.top - form.cap - form.drop) : (form.top - form.cap);
    const float y_inset = y_edge + ((y_mid - y_edge) * (form.chamfer / half)); // at the chamfer's inner line

    // The plan's corners counter-clockwise seen from above, from the front face's left end.
    const std::array<glm::vec2, 8> plan{
        glm::vec2{x0 + form.chamfer,  z_face}, glm::vec2{x1 - form.chamfer,  z_face}, glm::vec2{x1,  z_side}, glm::vec2{x1, -z_side},
        glm::vec2{x1 - form.chamfer, -z_face}, glm::vec2{x0 + form.chamfer, -z_face}, glm::vec2{x0, -z_side}, glm::vec2{x0,  z_side}
    };
    std::array<uint32_t, 8> bottom{};
    std::array<uint32_t, 8> upper{};
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const bool inset = (i == 0) || (i == 1) || (i == 4) || (i == 5);
        bottom[i] = builder.add_vertex(glm::vec3{plan[i].x, form.sill, plan[i].y});
        upper[i]  = builder.add_vertex(glm::vec3{plan[i].x, inset ? y_inset : y_edge, plan[i].y});
    }
    const auto pair_at = [&builder](const float x, const float y, const float z) -> Face_pair {
        return Face_pair{.front = builder.add_vertex(glm::vec3{x, y, z}), .back = builder.add_vertex(glm::vec3{x, y, -z})};
    };
    const float hole_x0 = center_x - form.loop_half;
    const float hole_x1 = center_x + form.loop_half;
    const float z_loop  = z_face - form.splay_depth;
    const std::array<Face_pair, 4> reveal{
        pair_at(hole_x0 - form.splay, form.loop_bottom - form.splay, z_face), pair_at(hole_x1 + form.splay, form.loop_bottom - form.splay, z_face),
        pair_at(hole_x1 + form.splay, form.loop_top + form.splay,    z_face), pair_at(hole_x0 - form.splay, form.loop_top + form.splay,    z_face)
    };
    const std::array<Face_pair, 4> loop{
        pair_at(hole_x0, form.loop_bottom, z_loop), pair_at(hole_x1, form.loop_bottom, z_loop),
        pair_at(hole_x1, form.loop_top,    z_loop), pair_at(hole_x0, form.loop_top,    z_loop)
    };
    const Face_pair low_left  {.front = bottom[0], .back = bottom[5]};
    const Face_pair low_right {.front = bottom[1], .back = bottom[4]};
    const Face_pair high_left {.front = upper[0],  .back = upper[5]};
    const Face_pair high_right{.front = upper[1],  .back = upper[4]};

    // A face: the frame between its outline and the reveal's rectangle, then the reveal down to the loop.
    add_face_pair(builder, {low_left,  low_right,  reveal[1], reveal[0]});
    add_face_pair(builder, {low_right, high_right, reveal[2], reveal[1]});
    add_face_pair(builder, {high_left, low_left,   reveal[0], reveal[3]});
    if (form.style == Merlon_top::square) {
        add_face_pair(builder, {high_right, high_left, reveal[3], reveal[2]});
        builder.add_polygon(upper);
    } else {
        const Face_pair middle = pair_at(center_x, y_mid, z_face);
        if (form.style == Merlon_top::pointed) {
            add_face_pair(builder, {high_right, middle, high_left, reveal[3], reveal[2]});
        } else {
            add_face_pair(builder, {high_right, middle, reveal[2]});
            add_face_pair(builder, {middle, reveal[3], reveal[2]});
            add_face_pair(builder, {middle, high_left, reveal[3]});
        }
        builder.add_polygon(std::array<uint32_t, 6>{middle.front, upper[1], upper[2], upper[3], upper[4], middle.back});
        builder.add_polygon(std::array<uint32_t, 6>{middle.back, upper[5], upper[6], upper[7], upper[0], middle.front});
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t next = (i + 1) % 4;
        add_face_pair(builder, {reveal[i], reveal[next], loop[next], loop[i]});
        builder.add_quad(loop[i].front, loop[next].front, loop[next].back, loop[i].back);
    }
    for (const std::size_t i : std::array<std::size_t, 6>{1, 2, 3, 5, 6, 7}) {
        const std::size_t next = (i + 1) % plan.size();
        builder.add_quad(bottom[i], bottom[next], upper[next], upper[i]);
    }
    const std::array<uint32_t, 8> base{bottom[7], bottom[6], bottom[5], bottom[4], bottom[3], bottom[2], bottom[1], bottom[0]};
    builder.add_polygon(base);
    // Every face is flat: each maps as flat faces from the piece's frame, so the merlons of a run continue each other.
    builder.map_planar(first_facet, Kit_texture_frame{});
    builder.add_hard_creases(first_facet);
}

// A merlon's coping: a saddleback over a square merlon, a slab along the top lines of the two other forms.
void add_merlon_coping(Kit_mesh_builder& builder, const Battlement_form& form, const float center_x)
{
    const float half   = 0.5f * form.merlon;
    const float width  = form.half_thickness + form.overhang;
    const float bottom = form.top - form.cap;
    std::vector<std::vector<glm::vec3>> stations;
    if (form.style == Merlon_top::square) {
        const float reach = std::min(form.overhang, 0.2f * (form.pitch - form.merlon)); // into the crenels
        const float eaves = bottom + (0.45f * form.cap);
        for (const float x : {center_x - half - reach, center_x + half + reach}) {
            stations.push_back({{x, bottom, -width}, {x, bottom, width}, {x, eaves, width}, {x, form.top, 0.0f}, {x, eaves, -width}});
        }
        add_station_loft(builder, stations);
        return;
    }
    const float edge   = (form.style == Merlon_top::pointed) ? (bottom - form.drop) : bottom;
    const float middle = (form.style == Merlon_top::pointed) ? bottom : (bottom - form.drop);
    for (const glm::vec2 point : {glm::vec2{center_x - half, edge}, glm::vec2{center_x, middle}, glm::vec2{center_x + half, edge}}) {
        stations.push_back({
            {point.x, point.y, -width}, {point.x, point.y, width}, {point.x, point.y + form.cap, width}, {point.x, point.y + form.cap, -width}
        });
    }
    add_station_loft(builder, stations);
}

void generate_battlement(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Battlement_form form{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};

    // The breastwork under the sill band, flush with the wall it stands on.
    const float band_bottom = form.sill - form.band;
    builder.set_slot(medieval_wall_slot);
    builder.add_box(glm::vec3{-form.half_length, 0.0f, -form.half_thickness}, glm::vec3{form.half_length, band_bottom, form.half_thickness});

    // The sill band: the crenels' sill stones as one course, weathered on both edges.
    const float band_width = form.half_thickness + form.overhang;
    const float band_top   = form.half_thickness + (0.3f * form.overhang);
    const float band_edge  = form.sill - (0.4f * form.band);
    builder.set_slot(medieval_trim_slot);
    std::vector<std::vector<glm::vec3>> course;
    for (const float x : {-form.half_length, form.half_length}) {
        course.push_back({
            {x, band_bottom, -band_width}, {x, band_bottom, band_width}, {x, band_edge, band_width},
            {x, form.sill, band_top}, {x, form.sill, -band_top}, {x, band_edge, -band_width}
        });
    }
    add_station_loft(builder, course);

    // A bay is a merlon between two half crenels, so runs join into whole crenels and their ends are the breastwork's.
    for (int i = 0; i < form.bays; ++i) {
        const float center_x = (static_cast<float>(i) + 0.5f - (0.5f * static_cast<float>(form.bays))) * form.pitch;
        builder.set_slot(medieval_wall_slot);
        add_merlon(builder, form, center_x);
        builder.set_slot(medieval_trim_slot);
        add_merlon_coping(builder, form, center_x);
    }
    builder.write(mesh);
}

constexpr float tower_floor        = 0.3f;   // thickness of the top floor: the ceiling lies this far under the height
constexpr float tower_head_above   = 0.1f;   // the wall's cut rises this far above the doorway's clear height
constexpr float tower_sill         = 1.0f;   // the parapet's breastwork above the walkway
constexpr float tower_merlon       = 0.9f;   // merlons above the breastwork, their copings included
constexpr float tower_coping       = 0.14f;  // height of a merlon's coping
constexpr float tower_overhang     = 0.25f;  // the parapet stands this far out on its corbels
constexpr float tower_parapet      = 0.35f;  // thickness of the parapet
constexpr float tower_rebate       = 0.04f;  // the wall's cut is this much wider than the doorway's frame on each side
constexpr float tower_frame        = 0.28f;  // width of the doorway's jamb stones
constexpr float tower_ear          = 0.07f;  // the lintel reaches this far past the jamb stones
constexpr float tower_plinth       = 0.07f;  // the plinth course stands this far out of the batter's foot
constexpr float tower_plinth_high  = 0.35f;
constexpr float tower_slit_gap     = 0.4f;   // the lowest row of slits above the wall's cut
constexpr float tower_slit_height  = 0.9f;
constexpr float tower_slit_pitch   = 1.5f;   // from one row of slits to the next
constexpr float tower_slit_outer   = 0.14f;  // half widths of a slit: on the outer face,
constexpr float tower_slit_throat  = 0.045f; // at its narrowest, 0.4 of the wall in,
constexpr float tower_slit_inner   = 0.22f;  // and on the inner face, where the wall has room
constexpr float tower_point_margin = 0.07f;  // plan corners nearer a jamb than this along the wall are left out
constexpr int   tower_min_merlons  = 5;
constexpr int   tower_max_merlons  = 6;      // keeps a wide round tower within the kit's ceiling

// The tower's sizes and plan, shared by the generator, the connectors and the checks. A plan point is a unit corner
// times a scale: a round tower's corner radius, a square tower's half width.
class Tower_form
{
public:
    explicit Tower_form(const Kit_parameter_values& values);

    // The point of the wall line of the scale toward the direction, the lateral distance along the wall from it.
    [[nodiscard]] auto plan_point(const glm::vec2& direction, float lateral, float scale) const -> glm::vec2;

    bool                   round        {true};
    bool                   battlement   {true};
    float                  radius       {0.0f}; // of the outer face
    float                  wall         {0.0f};
    float                  inner        {0.0f}; // of the inner face
    float                  door_half    {0.0f};
    float                  door_height  {0.0f};
    float                  cut_height   {0.0f}; // the head of the wall's cut, and of the battered base
    float                  height       {0.0f}; // the top floor
    float                  soffit       {0.0f}; // the ceiling inside and the parapet's underside
    float                  wall_top     {0.0f}; // inside the top floor
    float                  batter       {0.0f}; // the batter's reach at the ground
    float                  foot         {0.0f}; // the plinth's scale
    float                  frame_front  {0.0f}; // z of the doorway's frame
    float                  corbel_height{0.0f};
    float                  lintel       {0.0f}; // height of the lintel at its ends
    float                  inscribe     {1.0f}; // a side's distance from the axis over its corners'
    int                    slit_rows    {0};    // the rows that fit
    std::vector<glm::vec2> unit;                // plan corners (x, z), counter-clockwise seen from above, by rising key
    std::vector<float>     keys;                // angle from the front (+Z) toward +X, in (-pi, pi]
    std::size_t            front        {0};    // the corner right of the front side
};

Tower_form::Tower_form(const Kit_parameter_values& values)
    : round      {values.get_enum("profile") == "round"}
    , battlement {values.get_enum("top") == "battlement"}
    , radius     {0.5f * values.get_float("width")}
    , wall       {values.get_float("wall")}
    , inner      {(0.5f * values.get_float("width")) - values.get_float("wall")}
    , door_half  {0.5f * values.get_float("opening_width")}
    , door_height{values.get_float("opening_height")}
    , cut_height {values.get_float("opening_height") + tower_head_above}
    , height     {values.get_float("height")}
    , soffit     {values.get_float("height") - tower_floor}
    , wall_top   {values.get_float("height") - (0.6f * tower_floor)}
{
    batter        = cut_height * std::tan(glm::radians(values.get_float("batter")));
    foot          = radius + batter + tower_plinth;
    corbel_height = std::min(0.4f, soffit - cut_height - 0.2f);
    lintel        = std::min(0.3f, 0.5f * (soffit - cut_height));
    if (round) {
        // Three sides per merlon; a side lies across the front, so the doorway is under a crenel.
        const int merlons = std::clamp(static_cast<int>(std::lround(2.0f * kit_pi * radius / 1.6f)), tower_min_merlons, tower_max_merlons);
        const int sides   = 3 * merlons;
        for (int h = ((sides % 2) == 0) ? (1 - sides) : (2 - sides); h <= sides; h += 2) {
            if (h == sides) {
                unit.emplace_back(0.0f, -1.0f);
                keys.push_back(kit_pi);
                continue;
            }
            const float angle = static_cast<float>(std::abs(h)) * kit_pi / static_cast<float>(sides);
            unit.emplace_back((h < 0) ? -std::sin(angle) : std::sin(angle), std::cos(angle));
            keys.push_back((h < 0) ? -angle : angle);
        }
        inscribe = std::cos(kit_pi / static_cast<float>(sides));
    } else {
        unit = {glm::vec2{-1.0f, -1.0f}, glm::vec2{-1.0f, 1.0f}, glm::vec2{1.0f, 1.0f}, glm::vec2{1.0f, -1.0f}};
        keys = {-0.75f * kit_pi, -0.25f * kit_pi, 0.25f * kit_pi, 0.75f * kit_pi};
    }
    // The frame stands out of the plinth where the base ends in it.
    frame_front = plan_point(glm::vec2{0.0f, 1.0f}, door_half + (0.5f * tower_frame), foot).y + 0.06f;
    while (keys[front] < 0.0f) {
        ++front;
    }
    // As many rows of slits as stay clear of the corbels, or of the top floor.
    const float limit = battlement ? (soffit - corbel_height - 0.15f) : (soffit - 0.2f);
    const int   rows  = values.get_int("slit_rows");
    while ((slit_rows < rows) && ((cut_height + tower_slit_gap + (static_cast<float>(slit_rows) * tower_slit_pitch) + tower_slit_height) <= limit)) {
        ++slit_rows;
    }
}

auto Tower_form::plan_point(const glm::vec2& direction, const float lateral, const float scale) const -> glm::vec2
{
    const glm::vec2 tangent{direction.y, -direction.x};
    const float     depth = round ? std::sqrt((scale * scale) - (lateral * lateral)) : scale;
    return (lateral * tangent) + (depth * direction);
}

// In double, as the formulas of the file compute it: a last bit decides which corners lie beside the doorway.
[[nodiscard]] auto plan_key(const glm::vec2& point) -> float
{
    return static_cast<float>(std::atan2(static_cast<double>(point.x), static_cast<double>(point.y)));
}

// The slits: four on a round tower, a third of a half turn before and after each side connector, the front two where the
// doorway leaves them room; two on each of a square tower's side and back faces, either side of the wall a connector joins.
void add_tower_slits(const Tower_form& form, std::vector<Kit_wall_opening>& out_openings)
{
    const float inner_half   = std::min(tower_slit_inner, 0.2f * form.inner);
    const float throat_scale = form.radius - (0.4f * form.wall);
    const auto make_jambs = [&form, inner_half, throat_scale](const glm::vec2& direction, const float offset) -> std::array<Kit_wall_jamb, 2> {
        std::array<Kit_wall_jamb, 2> jambs;
        for (std::size_t side = 0; side < 2; ++side) {
            const float sign = (side == 0) ? -1.0f : 1.0f;
            jambs[side] = Kit_wall_jamb{
                .outer  = form.plan_point(direction, offset + (sign * tower_slit_outer),  form.radius),
                .inner  = form.plan_point(direction, offset + (sign * inner_half),        form.inner),
                .throat = form.plan_point(direction, offset + (sign * tower_slit_throat), throat_scale)
            };
        }
        return jambs;
    };
    const auto add_rows = [&form, &out_openings](const std::array<Kit_wall_jamb, 2>& jambs) {
        for (int row = 0; row < form.slit_rows; ++row) {
            const float y = form.cut_height + tower_slit_gap + (static_cast<float>(row) * tower_slit_pitch);
            out_openings.push_back(Kit_wall_opening{.jambs = jambs, .low_y = y, .high_y = y + tower_slit_height});
        }
    };
    if (!form.round) {
        for (const glm::vec2 direction : {glm::vec2{-1.0f, 0.0f}, glm::vec2{1.0f, 0.0f}, glm::vec2{0.0f, -1.0f}}) {
            for (const float offset : {-0.5f * form.inner, 0.5f * form.inner}) {
                add_rows(make_jambs(direction, offset));
            }
        }
        return;
    }
    const glm::vec2 toward{0.0f, 1.0f};
    const float     cut_half    = form.door_half + tower_rebate;
    const float     outer_clear = plan_key(form.plan_point(toward, cut_half, form.radius)) + (2.0f * tower_point_margin / form.radius);
    const float     inner_clear = plan_key(form.plan_point(toward, cut_half, form.inner))  + (2.0f * tower_point_margin / form.inner);
    for (const float angle : {-kit_pi * (2.0f / 3.0f), -kit_pi / 3.0f, kit_pi / 3.0f, kit_pi * (2.0f / 3.0f)}) {
        const std::array<Kit_wall_jamb, 2> jambs = make_jambs(glm::vec2{std::sin(angle), std::cos(angle)}, 0.0f);
        const bool clear =
            (std::min(std::abs(plan_key(jambs[0].outer)), std::abs(plan_key(jambs[1].outer))) > outer_clear) &&
            (std::min(std::abs(plan_key(jambs[0].inner)), std::abs(plan_key(jambs[1].inner))) > inner_clear);
        if (clear) {
            add_rows(jambs);
        }
    }
}

// The wall, cut through by the doorway and the slits.
void add_tower_wall(Kit_mesh_builder& builder, const Tower_form& form)
{
    const glm::vec2 toward{0.0f, 1.0f};
    const float     cut_half = form.door_half + tower_rebate;
    const glm::vec2 outside  = form.plan_point(toward, cut_half, form.radius);
    const glm::vec2 inside   = form.plan_point(toward, cut_half, form.inner);
    std::vector<Kit_wall_opening> openings{Kit_wall_opening{
        .jambs  = {Kit_wall_jamb{.outer = {-outside.x, outside.y}, .inner = {-inside.x, inside.y}}, Kit_wall_jamb{.outer = outside, .inner = inside}},
        .low_y  = 0.0f,
        .high_y = form.cut_height
    }};
    add_tower_slits(form, openings);
    std::vector<glm::vec2> outer;
    std::vector<glm::vec2> inner;
    for (const glm::vec2& corner : form.unit) {
        outer.push_back(form.radius * corner);
        inner.push_back(form.inner * corner);
    }
    add_kit_ring_wall(builder, Kit_frame{}, Kit_ring_wall{
        .outer = outer, .inner = inner, .low_y = 0.0f, .high_y = form.wall_top, .openings = openings, .clearance = tower_point_margin
    });
}

// The station of a profile of (scale, y) points at a plan point.
[[nodiscard]] auto make_station(const glm::vec2& plan_point, const std::vector<glm::vec2>& profile) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> station;
    for (const glm::vec2& point : profile) {
        station.emplace_back(point.x * plan_point.x, point.y, point.x * plan_point.y);
    }
    return station;
}

// The top floor behind the corbelled parapet: a cup whose bottom is the ceiling inside and the parapet's underside.
void add_tower_head(Kit_mesh_builder& builder, const Tower_form& form)
{
    const float outer = form.radius + tower_overhang;
    const float walk  = outer - tower_parapet;
    const float sill  = form.height + tower_sill;
    const std::array<Kit_lathe_ring, 5> rings{{{outer, form.soffit}, {outer, form.height}, {outer, sill}, {walk, sill}, {walk, form.height}}};
    const std::array<uint32_t, 4>       band_slots{medieval_trim_slot, medieval_wall_slot, medieval_trim_slot, medieval_wall_slot};
    const std::array<uint32_t, 2>       end_slots{medieval_wall_slot, medieval_floor_slot};
    add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .plan = form.unit, .band_slots = band_slots, .end_slots = end_slots});

    // Merlons as runs of plan points along the parapet: around a round tower's corners, along and around a square one's.
    std::vector<std::vector<glm::vec2>> merlons;
    const std::size_t corners = form.unit.size();
    if (form.round) {
        for (std::size_t first = 0; first < corners; first += 3) {
            merlons.push_back({form.unit[(form.front + first) % corners], form.unit[(form.front + first + 1) % corners], form.unit[(form.front + first + 2) % corners]});
        }
    } else {
        // Per side: corner merlons and crenels with merlons between them; merlons are 1.6 times as wide as crenels.
        const int   crenels    = std::clamp(static_cast<int>(std::lround((2.0f * form.radius) / 2.6f)), 1, 6);
        const float crenel_run = 2.0f / ((1.6f * static_cast<float>(crenels + 1)) + static_cast<float>(crenels));
        const float merlon_run = 1.6f * crenel_run;
        for (std::size_t c = 0; c < corners; ++c) {
            const glm::vec2 corner = form.unit[c];
            const glm::vec2 along  = 0.5f * (form.unit[(c + 1) % corners] - corner);
            const glm::vec2 before = 0.5f * (corner - form.unit[(c + corners - 1) % corners]);
            merlons.push_back({corner - (merlon_run * before), corner, corner + (merlon_run * along)});
            for (int k = 1; k < crenels; ++k) {
                const float start = static_cast<float>(k) * (crenel_run + merlon_run);
                merlons.push_back({corner + (start * along), corner + ((start + merlon_run) * along)});
            }
        }
    }
    // A merlon stands a little inside the breastwork's faces; its coping is a saddleback that overhangs them.
    constexpr float inset    = 0.02f;
    constexpr float overhang = 0.04f;
    const float body_top = sill + tower_merlon - tower_coping;
    const float eaves    = body_top + (0.4f * tower_coping);
    const std::vector<glm::vec2> body{{walk + inset, sill}, {outer - inset, sill}, {outer - inset, body_top}, {walk + inset, body_top}};
    const std::vector<glm::vec2> coping{
        {walk - overhang, body_top}, {outer + overhang, body_top}, {outer + overhang, eaves},
        {0.5f * (walk + outer), sill + tower_merlon}, {walk - overhang, eaves}
    };
    for (const std::vector<glm::vec2>& merlon : merlons) {
        std::vector<std::vector<glm::vec3>> body_stations;
        std::vector<std::vector<glm::vec3>> coping_stations;
        for (const glm::vec2& point : merlon) {
            body_stations.push_back(make_station(point, body));
            coping_stations.push_back(make_station(point, coping));
        }
        builder.set_slot(medieval_wall_slot);
        // A merlon's body is flat faces, mapped as the battlement's merlons are.
        const uint32_t first_body_facet = builder.get_facet_count();
        add_station_loft(builder, body_stations);
        builder.map_planar(first_body_facet, Kit_texture_frame{});
        builder.add_hard_creases(first_body_facet);
        builder.set_slot(medieval_trim_slot);
        add_station_loft(builder, coping_stations);
    }
}

// One corbel under the parapet: a bracket out of the wall at the anchor, its nose sloped back to the wall.
void add_corbel(
    Kit_mesh_builder&    builder,
    const Tower_form& form,
    const glm::vec2&     anchor,
    const glm::vec2&     outward,
    const float          half_width,
    const float          back,
    const float          reach
)
{
    const glm::vec2 tangent{outward.y, -outward.x};
    const float     top    = form.soffit + 0.03f;
    const float     bottom = form.soffit - form.corbel_height;
    const float     nose   = form.soffit - (0.3f * form.corbel_height);
    std::vector<std::vector<glm::vec3>> stations;
    for (const float side : {-half_width, half_width}) {
        const glm::vec2 inside  = anchor + (side * tangent) - (back * outward);
        const glm::vec2 outside = anchor + (side * tangent) + (reach * outward);
        stations.push_back({{inside.x, top, inside.y}, {inside.x, bottom, inside.y}, {outside.x, nose, outside.y}, {outside.x, top, outside.y}});
    }
    add_station_loft(builder, stations);
}

// The corbels that carry the parapet: one at each corner, and along a square tower's sides.
void add_tower_corbels(Kit_mesh_builder& builder, const Tower_form& form)
{
    const std::size_t corners = form.unit.size();
    builder.set_slot(medieval_trim_slot);
    if (form.round) {
        // A corbel's sides stay inside the wall at their back and under the parapet at their nose.
        const float bend  = std::tan(kit_pi / static_cast<float>(corners));
        const float width = std::clamp(0.4f * form.radius * std::sin(kit_pi / static_cast<float>(corners)), 0.08f, 0.3f);
        for (const glm::vec2& corner : form.unit) {
            add_corbel(builder, form, form.radius * corner, corner, width, (width * bend) + 0.06f, tower_overhang - (width * bend) - 0.05f);
        }
        return;
    }
    constexpr float half_width = 0.09f;
    const float     diagonal   = std::sqrt(0.5f);
    const int       between    = std::clamp(static_cast<int>(std::lround((2.0f * form.radius) / 0.75f)) - 1, 1, 7);
    for (std::size_t c = 0; c < corners; ++c) {
        const glm::vec2 corner = form.unit[c];
        const glm::vec2 along  = 0.5f * (form.unit[(c + 1) % corners] - corner);
        add_corbel(builder, form, form.radius * corner, diagonal * corner, half_width, half_width + 0.06f, (tower_overhang / diagonal) - half_width - 0.05f);
        for (int k = 1; k <= between; ++k) {
            const glm::vec2 point = corner + ((2.0f * static_cast<float>(k) / static_cast<float>(between + 1)) * along);
            add_corbel(builder, form, form.radius * point, glm::vec2{-along.y, along.x}, half_width, 0.06f, tower_overhang - 0.05f);
        }
    }
}

// The battered base: a plinth course and the batter above it, around the tower from one side of the doorway's frame to
// the other; its ends lie inside the jamb stones.
void add_tower_base(Kit_mesh_builder& builder, const Tower_form& form)
{
    constexpr float sink     = 0.025f; // the base's back lies this far inside the wall's face at most
    const float     slope_y0 = tower_plinth_high + tower_plinth;
    // Five points at every batter: the batter's face from its foot into the wall, at most 0.15 over the cut's head.
    // The face stays at least 5 mm into the wall at its top, so a batter of 0 leaves no edge on the wall's face.
    const float run  = form.cut_height - slope_y0;
    const float back = std::max(std::min(sink, 0.15f * form.batter / run), 0.005f);
    const float rise = std::min(0.15f, back * run / std::max(form.batter, 1.0e-6f));
    std::vector<glm::vec2> profile{{form.radius - back, 0.0f}, {form.foot, 0.0f}, {form.foot, tower_plinth_high}};
    profile.emplace_back(form.radius + form.batter, slope_y0);
    profile.emplace_back(form.radius - back, form.cut_height + rise);

    // The plan's corners clear of the ends at every scale of the profile.
    const float     end_x   = form.door_half + (0.5f * tower_frame);
    const glm::vec2 toward{0.0f, 1.0f};
    const float     end_key = plan_key(form.plan_point(toward, end_x, form.radius - back)) + (tower_point_margin / form.radius);
    const auto make_end = [&form, &profile, &toward](const float x) -> std::vector<glm::vec3> {
        std::vector<glm::vec3> station;
        for (const glm::vec2& point : profile) {
            const glm::vec2 at = form.plan_point(toward, x, point.x);
            station.emplace_back(at.x, point.y, at.y);
        }
        return station;
    };
    std::vector<std::vector<glm::vec3>> stations{make_end(end_x)};
    for (std::size_t k = 0; k < form.unit.size(); ++k) {
        if (form.keys[k] > end_key) {
            stations.push_back(make_station(form.unit[k], profile));
        }
    }
    for (std::size_t k = 0; k < form.unit.size(); ++k) {
        if (form.keys[k] < -end_key) {
            stations.push_back(make_station(form.unit[k], profile));
        }
    }
    stations.push_back(make_end(-end_x));

    // A loft mapped along: the end cells are triangles, as the end stations are no scaled copies of the next; each
    // end is a fan of triangles from the profile's point at the wall's face over the cut's head.
    const std::vector<glm::vec3> points      = make_station_rings(stations);
    const std::size_t            point_count = profile.size();
    const std::size_t            band_count  = stations.size() - 1;
    std::vector<Kit_loft_cell>   cells(band_count * point_count, Kit_loft_cell::quad);
    std::fill_n(cells.begin(), point_count, Kit_loft_cell::diagonal_b);
    std::fill_n(cells.end() - static_cast<std::ptrdiff_t>(point_count), point_count, Kit_loft_cell::diagonal_b);
    constexpr std::size_t cap_apex = 3;
    std::vector<std::vector<uint32_t>> cap_pieces;
    for (std::size_t k = 1; (k + 1) < point_count; ++k) {
        cap_pieces.push_back({
            static_cast<uint32_t>(cap_apex), static_cast<uint32_t>((cap_apex + k) % point_count), static_cast<uint32_t>((cap_apex + k + 1) % point_count)
        });
    }
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(points, static_cast<int>(point_count), Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(points, static_cast<int>(point_count), ring_t);
    builder.set_slot(medieval_wall_slot);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = static_cast<int>(point_count),
        .cap_pieces    = cap_pieces,
        .cells         = cells,
        .map           = Kit_loft_map::along,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, static_cast<int>(point_count))
    });
}

// The string course over the battered base, around the whole tower.
void add_tower_string_course(Kit_mesh_builder& builder, const Tower_form& form)
{
    const float y = form.cut_height - 0.02f;
    const std::vector<glm::vec2> profile{
        {form.radius - 0.03f, y}, {form.radius + 0.06f, y + 0.04f}, {form.radius + 0.06f, y + 0.11f}, {form.radius - 0.03f, y + 0.17f}
    };
    std::vector<std::vector<glm::vec3>> stations;
    for (const glm::vec2& corner : form.unit) {
        stations.push_back(make_station(corner, profile));
    }
    // A loop of the stations mapped along; it runs around the tower, so its length is a whole tile count.
    const std::vector<glm::vec3> points = make_station_rings(stations);
    const std::size_t      rings  = stations.size();
    const int              count  = static_cast<int>(profile.size());
    std::vector<float>     ring_t;
    {
        std::vector<glm::vec3> closed = points;
        closed.insert(closed.end(), points.begin(), points.begin() + count);
        get_kit_longest_cell_t(closed, count, ring_t);
    }
    const float scale = get_kit_around_length(ring_t[rings]) / ring_t[rings];
    for (float& t : ring_t) {
        t *= scale;
    }
    std::vector<float> point_s;
    const float        around_length = get_kit_widest_cell_s(points, count, Kit_loft_wrap::closed, point_s);
    builder.set_slot(medieval_trim_slot);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = count,
        .first_end     = Kit_loft_end::loop,
        .last_end      = Kit_loft_end::loop,
        .map           = Kit_loft_map::along,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, count)
    });
}

// The doorway's surround: two jamb stones through the batter and a gabled lintel on them; the clear opening is between
// the jambs and under the lintel.
void add_tower_doorway(Kit_mesh_builder& builder, const Tower_form& form)
{
    const glm::vec2 toward{0.0f, 1.0f};
    const float jamb_outer = form.door_half + tower_frame;
    const float lintel_end = jamb_outer + tower_ear;
    // The stones' backs lie inside the wall's face at their outer edges.
    const float jamb_back   = form.plan_point(toward, jamb_outer, form.radius).y - 0.05f;
    const float lintel_back = form.plan_point(toward, lintel_end, form.radius).y - 0.05f;
    const float jamb_top    = form.door_height + (0.5f * form.lintel);
    builder.set_slot(medieval_trim_slot);
    // The jambs are long members standing upright: mapped along their height.
    builder.add_box(Kit_frame{}, glm::vec3{-jamb_outer, 0.0f, jamb_back}, glm::vec3{-form.door_half, jamb_top, form.frame_front}, make_kit_box_map_along(Kit_axis::y));
    builder.add_box(Kit_frame{}, glm::vec3{form.door_half, 0.0f, jamb_back}, glm::vec3{jamb_outer, jamb_top, form.frame_front}, make_kit_box_map_along(Kit_axis::y));
    const float y0 = form.door_height;
    const float y1 = form.door_height + form.lintel;
    const float y2 = y1 + (0.5f * form.lintel);
    std::vector<std::vector<glm::vec3>> stations;
    for (const float z : {form.frame_front + 0.04f, lintel_back}) {
        stations.push_back({{-lintel_end, y0, z}, {lintel_end, y0, z}, {lintel_end, y1, z}, {0.0f, y2, z}, {-lintel_end, y1, z}});
    }
    // The lintel is a wide stone of flat faces, mapped from the piece's frame, so its u runs along the wall.
    const uint32_t first_lintel_facet = builder.get_facet_count();
    add_station_loft(builder, stations);
    builder.map_planar(first_lintel_facet, Kit_texture_frame{});
    builder.add_hard_creases(first_lintel_facet);
}

void generate_tower(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Tower_form form{values};
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(medieval_wall_slot);
    add_tower_wall(builder, form);
    add_tower_base(builder, form);
    add_tower_string_course(builder, form);
    add_tower_doorway(builder, form);
    if (form.battlement) {
        add_tower_head(builder, form);
        add_tower_corbels(builder, form);
    } else {
        // A flat top: the floor as a course a little proud of the wall, which a further segment stands on.
        const float                         scale = form.radius + 0.04f;
        const std::array<Kit_lathe_ring, 2> rings{{{scale, form.soffit}, {scale, form.height}}};
        const std::array<uint32_t, 1>       band_slots{medieval_trim_slot};
        const std::array<uint32_t, 2>       end_slots{medieval_wall_slot, medieval_floor_slot};
        add_lathe(builder, Kit_frame{}, Kit_lathe{.rings = rings, .plan = form.unit, .band_slots = band_slots, .end_slots = end_slots});
    }
    builder.write(mesh);
}

} // anonymous namespace

void add_medieval_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "architecture.battlement";
        shape.kit             = "architecture";
        shape.display_name    = "Battlement";
        shape.description     =
            "Medieval parapet run along X on a wall top: a breastwork under a sill band and merlons with copings (square, "
            "swallowtail or pointed), each with an arrow loop; a merlon at each bay's center and half crenels at the ends, "
            "so runs join into whole crenels.";
        shape.tags            = {"obstacle", "wall", "parapet", "medieval", "tiles", "size:2x0.6"};
        shape.parameters      = {
            derive_float(make_length_parameter("length",        "Size along X", 2.0f, Kit_default_scale::modules, 0.5f, 24.0f), 1.0f, 6.0f, 0.5f),
            derive_float(make_length_parameter("height",        "Height of the crenels' sill", 0.9f, Kit_default_scale::meters, 0.2f, 3.0f), 0.8f, 1.2f, 0.05f),
            derive_float(make_length_parameter("thickness",     "Size along Z", 0.25f, Kit_default_scale::meters, 0.05f, 4.0f), 0.2f, 0.6f, 0.05f),
            derive_float(make_length_parameter("merlon_height", "Height of the merlons above the sill", 0.9f, Kit_default_scale::meters, 0.2f, 3.0f), 0.7f, 1.2f, 0.05f),
            derive_float(make_length_parameter("merlon_width",  "Nominal width of a merlon", 1.2f, Kit_default_scale::meters, 0.4f, 4.0f), 0.8f, 1.6f, 0.1f),
            derive_float(make_length_parameter("crenel_width",  "Nominal width of a crenel", 0.8f, Kit_default_scale::meters, 0.3f, 2.0f), 0.5f, 1.0f, 0.05f),
            derive_enum (make_enum_parameter  ("merlon",        "Merlon top", {"square", "swallowtail", "pointed"}, 0)),
            make_seed_parameter()
        };
        shape.material_slots  = {"wall", "trim"}; // the masonry; the sill band and the copings
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 120;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.generator       = generate_battlement;
        shape.mirror_planes   = std::vector<Kit_mirror_plane>{Kit_mirror_plane::x, Kit_mirror_plane::z};
        // The band and the copings overhang the faces, so no side fills its rectangle.
        shape.get_seam_sides  = [](const Kit_parameter_values&) { return std::vector<Kit_side>{}; };
        shape.get_connectors  = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const float half_length = 0.5f * values.get_float("length");
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
            add_side_connector(out_connectors, "start", glm::vec3{-half_length, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f, 0.0f});
            add_side_connector(out_connectors, "end",   glm::vec3{ half_length, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f, 0.0f});
            type_rider_base_connector(out_connectors);
        };
        // C10.3: a rider on a wall's top takes the wall's length and thickness.
        shape.property_mappings = {
            Kit_property_mapping{.property = Kit_standard_property::child_length,   .target = "length"},
            Kit_property_mapping{.property = Kit_standard_property::wall_thickness, .target = "thickness"}
        };
        add_face_handles(shape, "length", Kit_axis::x, {}, Kit_handle_place{0.5f, from_origin("height", 0.5f), 0.5f}); // under the sill
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 1.0f});
        add_from_base_handle(shape, "merlon_height", Kit_side::y_pos, Kit_handle_place{0.4f, 0.5f, 0.9f}, "height"); // off the middle, where an even count has a crenel
        add_line_handles(shape, "thickness", Kit_axis::z, Kit_handle_span::centered, Kit_handle_place{0.25f, 0.2f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "architecture.tower";
        shape.kit             = "architecture";
        shape.display_name    = "Tower";
        shape.description     =
            "Medieval tower segment, round or square, standing at its origin: a plinth and a battered base under a string "
            "course, a doorway in a stone surround at the front (+Z) into the hollow inside, rows of splayed arrow slits away "
            "from the side connectors, and a walkable top floor at the height behind a parapet on corbels with coped merlons, "
            "or a flat top a further segment stands on.";
        shape.tags            = {"walkable", "obstacle", "opening", "tower", "medieval", "size:3x3x1.5"};
        shape.parameters      = {
            derive_enum (make_enum_parameter  ("profile",        "Plan", {"round", "square"}, 0)),
            // In meters: the doorway and the agent fix the least width, whatever the module.
            derive_float(make_length_parameter("width",          "Outer width above the batter", 3.0f, Kit_default_scale::meters, 2.5f, 16.0f), 3.0f, 6.0f, 0.5f),
            derive_float(make_length_parameter("height",         "Height of the top floor", 1.5f, Kit_default_scale::wall_heights, 3.5f, 30.0f), 1.2f, 3.0f, 0.1f),
            derive_float(make_angle_parameter ("batter",         "Outward slope of the walls below the door's head", 4.0f, 0.0f, 10.0f), 0.0f, 8.0f, 0.5f),
            derive_float(make_length_parameter("wall",           "Wall thickness", 0.4f, Kit_default_scale::meters, 0.2f, 0.7f), 0.3f, 0.6f, 0.05f),
            make_length_parameter("opening_width",  "Clear width of the doorway", 1.2f, Kit_default_scale::meters, 0.8f, 1.8f),
            make_length_parameter("opening_height", "Clear height of the doorway, under the lintel", 2.2f, Kit_default_scale::meters, 2.0f, 3.4f),
            derive_enum (make_enum_parameter  ("top",            "Top: a crenellated parapet, or flat for stacking", {"battlement", "flat"}, 0)),
            derive_int  (make_count_parameter ("slit_rows",      "Rows of arrow slits above the doorway, as many as the height has room for", 1, 0, 2), 0, 2),
            make_seed_parameter()
        };
        shape.material_slots  = {"wall", "trim", "floor"}; // the masonry; the dressed stone; the walkable top
        shape.normal_style    = Kit_normal_style::smooth_with_hard_edges;
        shape.hard_edge_angle_degrees = 30.0f;
        shape.default_shading = Kit_shading::smooth;
        shape.triangle_budget = 1540;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.generator       = generate_tower;
        shape.origin_rule     = Kit_origin_rule::base_contains_origin; // the doorway leaves the base's front open
        shape.check_combination = [](const Kit_parameter_values& values) -> std::string {
            const float inside = values.get_float("width") - (2.0f * values.get_float("wall"));
            const float door_w = values.get_float("opening_width");
            const float door_h = values.get_float("opening_height");
            if (inside < (door_w + 0.4f)) {
                return fmt::format("{}: the inside, {} m wide, is narrower than the doorway's {} m and 0.4 m", values.get_shape()->id, print_short_length(inside, door_w + 0.4f), print_check_length(door_w));
            }
            if (values.get_float("height") < (door_h + tower_head_above + 0.8f)) {
                return fmt::format("{}: height {} m leaves no top floor above the doorway's {} m and 0.9 m", values.get_shape()->id, print_short_length(values.get_float("height"), door_h + tower_head_above + 0.8f), print_check_length(door_h));
            }
            return {};
        };
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const Tower_form form{values};
            const float         need    = (2.0f * agent.radius) + kit_opening_margin;
            const std::string   opening = check_kit_opening(*values.get_shape(), 2.0f * form.door_half, form.door_height, agent);
            if (!opening.empty()) {
                return opening;
            }
            if ((2.0f * form.inner * form.inscribe) < need) {
                return fmt::format("{}: the inside is narrower than the agent's {} m", values.get_shape()->id, print_check_length(need));
            }
            if (form.battlement && ((2.0f * (form.radius + tower_overhang - tower_parapet) * form.inscribe) < need)) {
                return fmt::format("{}: the walkway is narrower than the agent's {} m", values.get_shape()->id, print_check_length(need));
            }
            return {};
        };
        shape.get_connectors = [](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const Tower_form form{values};
            const float         middle = form.radius - (0.5f * form.wall); // walls joined to the sides end inside the tower's wall
            add_base_and_top_connectors(out_connectors, form.height);
            add_side_connector(out_connectors, "opening_front", glm::vec3{0.0f, 0.0f, form.frame_front}, glm::vec3{0.0f, 0.0f, 1.0f});
            add_side_connector(out_connectors, "left",  glm::vec3{-middle, 0.0f, 0.0f}, glm::vec3{-1.0f, 0.0f,  0.0f});
            add_side_connector(out_connectors, "right", glm::vec3{ middle, 0.0f, 0.0f}, glm::vec3{ 1.0f, 0.0f,  0.0f});
            add_side_connector(out_connectors, "back",  glm::vec3{0.0f, 0.0f, -middle}, glm::vec3{ 0.0f, 0.0f, -1.0f});
        };
        add_from_base_handle(shape, "height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 0.5f});
        add_line_handles(shape, "opening_width", Kit_axis::x, Kit_handle_span::inside, Kit_handle_place{0.5f, 0.15f, 1.0f});
        add_from_base_handle(shape, "opening_height", Kit_side::y_pos, Kit_handle_place{0.5f, 0.5f, 1.0f});
        add_line_handles(shape, "width", Kit_axis::x, Kit_handle_span::centered, Kit_handle_place{0.5f, 0.6f, 0.5f});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
