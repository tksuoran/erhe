#include "game/bot_driver.hpp"
#include "game/character_input.hpp"
#include "game/character_state.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace editor {

namespace {

[[nodiscard]] auto horizontal_distance(const glm::vec3& a, const glm::vec3& b) -> float
{
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

// Seen from above, from `point` to the segment a - b.
[[nodiscard]] auto horizontal_distance_to_segment(const glm::vec3& point, const glm::vec3& a, const glm::vec3& b) -> float
{
    const glm::vec2 p{point.x, point.z};
    const glm::vec2 s{a.x, a.z};
    const glm::vec2 e{b.x, b.z};
    const glm::vec2 d       = e - s;
    const float     d_dot_d = glm::dot(d, d);
    const float     t       = (d_dot_d > 0.0f) ? std::clamp(glm::dot(p - s, d) / d_dot_d, 0.0f, 1.0f) : 0.0f;
    return glm::length(p - (s + (t * d)));
}

[[nodiscard]] auto to_bot_failure(const Navigation_path_failure failure) -> Bot_failure
{
    switch (failure) {
        case Navigation_path_failure::no_start_polygon:  return Bot_failure::no_start_polygon;
        case Navigation_path_failure::no_end_polygon:    return Bot_failure::no_end_polygon;
        case Navigation_path_failure::different_islands: return Bot_failure::different_islands;
        case Navigation_path_failure::search_failed:     return Bot_failure::search_failed;
        case Navigation_path_failure::none:
        default:                                         return Bot_failure::search_failed;
    }
}

} // anonymous namespace

auto c_str(const Bot_state state) -> const char*
{
    switch (state) {
        case Bot_state::idle:      return "idle";
        case Bot_state::following: return "following";
        case Bot_state::arrived:   return "arrived";
        case Bot_state::no_path:   return "no_path";
        case Bot_state::stuck:     return "stuck";
        default:                   return "?";
    }
}

auto c_str(const Bot_failure failure) -> const char*
{
    switch (failure) {
        case Bot_failure::none:                   return "none";
        case Bot_failure::no_navigation_mesh:     return "no_navigation_mesh";
        case Bot_failure::no_start_polygon:       return "no_start_polygon";
        case Bot_failure::no_end_polygon:         return "no_end_polygon";
        case Bot_failure::different_islands:      return "different_islands";
        case Bot_failure::search_failed:          return "search_failed";
        case Bot_failure::partial_path_exhausted: return "partial_path_exhausted";
        default:                                  return "?";
    }
}

Bot_driver::Bot_driver(Bot_path_source& path_source, const Character_settings& character_settings, const Bot_settings& bot_settings, Bot_listener* const listener)
    : m_path_source       {path_source}
    , m_listener          {listener}
    , m_character_settings{character_settings}
    , m_speed_scale       {std::clamp(bot_settings.speed_scale, 0.0f, character_settings.max_speed_scale)}
{
    // The radii, heights and times of doc/editor/character_controller.md "Bots", from the character's own settings.
    constexpr float infinity     = std::numeric_limits<float>::infinity();
    const float     speed        = character_settings.walk_speed * m_speed_scale;
    const float     acceleration = character_settings.ground_acceleration;
    const float     slope        = glm::radians(character_settings.max_slope);
    const float     slope_cosine = std::cos(slope);
    m_arrival_radius = character_settings.radius;
    m_climb_rise     = character_settings.max_climb + (m_arrival_radius * std::tan(slope));
    m_stuck_time     = ((speed > 0.0f) && (acceleration > 0.0f) && (slope_cosine > 0.0f))
        ? ((2.0f * speed / acceleration) + (m_arrival_radius / (speed * slope_cosine)))
        : infinity;
    m_leave_distance = (acceleration > 0.0f) ? (m_arrival_radius + ((speed * speed) / acceleration)) : infinity;
    const float cell_height = path_source.get_cell_height();
    m_reach_height = m_climb_rise + cell_height;
    m_fall_height  = character_settings.max_climb + cell_height;
}

void Bot_driver::set_goal(const glm::vec3& goal)
{
    const bool keeps_path =
        m_goal.has_value() &&
        !m_plan_pending &&
        ((m_state == Bot_state::following) || (m_state == Bot_state::arrived)) &&
        (glm::distance(goal, m_planned_goal) <= m_arrival_radius);
    m_goal = goal;
    if (!keeps_path) {
        m_plan_pending = true;
    }
}

void Bot_driver::clear_goal()
{
    m_goal.reset();
    m_plan_pending  = false;
    m_state         = Bot_state::idle;
    m_failure       = Bot_failure::none;
    m_corner_index  = 0;
    m_path.found    = false;
    m_path.complete = false;
    m_path.length   = 0.0f;
    m_path.corners.clear();
}

void Bot_driver::on_navigation_changed()
{
    if (m_goal.has_value() && ((m_state == Bot_state::following) || (m_state == Bot_state::stuck) || (m_state == Bot_state::no_path))) {
        m_plan_pending = true;
    }
}

void Bot_driver::on_teleported()
{
    m_ground_height.reset(); // a teleport is no fall
    if (m_goal.has_value()) {
        m_plan_pending = true;
    }
}

void Bot_driver::stop(const Bot_state state, const Bot_failure failure)
{
    m_state   = state;
    m_failure = failure;
    if (state == Bot_state::stuck) {
        ++m_stuck_count;
    }
    if (m_listener != nullptr) {
        m_listener->on_bot_stopped(*this, state);
    }
}

auto Bot_driver::reaches(const glm::vec3& position, const glm::vec3& corner) const -> bool
{
    return (horizontal_distance(position, corner) <= m_arrival_radius) && (std::abs(position.y - corner.y) <= m_reach_height);
}

void Bot_driver::plan(const glm::vec3& position)
{
    ++m_plan_count;
    m_planned_goal = m_goal.value();
    m_corner_index = 0;
    const float cell_height = m_path_source.get_cell_height();
    m_reach_height = m_climb_rise + cell_height;
    m_fall_height  = m_character_settings.max_climb + cell_height;
    if (!m_path_source.find_path(position, m_planned_goal, m_path)) {
        m_path.found    = false;
        m_path.complete = false;
        m_path.length   = 0.0f;
        m_path.corners.clear();
        stop(Bot_state::no_path, Bot_failure::no_navigation_mesh);
        return;
    }
    if (!m_path.found || m_path.corners.empty()) {
        stop(Bot_state::no_path, to_bot_failure(m_path.failure));
        return;
    }
    m_state   = Bot_state::following;
    m_failure = Bot_failure::none;
    // The first corner is the start snapped onto the mesh: a leg of its own when the bot is not at it.
    m_corner_index = ((m_path.corners.size() > 1) && reaches(position, m_path.corners.front())) ? 1 : 0;
    restart_progress(position);
}

void Bot_driver::restart_progress(const glm::vec3& position)
{
    m_progress_distance = horizontal_distance(position, m_path.corners[m_corner_index]);
    m_progress_time     = 0.0f;
}

void Bot_driver::reach_end(const glm::vec3& position)
{
    if (m_path.complete) {
        stop(Bot_state::arrived, Bot_failure::none);
        return;
    }
    // A partial path's end: plan again from here; a plan that ends within reach again gets no closer.
    plan(position);
    if ((m_state == Bot_state::following) && !m_path.complete && reaches(position, m_path.corners.back())) {
        stop(Bot_state::no_path, Bot_failure::partial_path_exhausted);
    }
}

void Bot_driver::update(const Character_state& state, const float dt, Character_input& input)
{
    input             = Character_input{};
    input.speed_scale = m_speed_scale;
    if (state.is_grounded()) {
        // Landing lower than the fall height below the last ground: the bot fell off its path.
        if (m_goal.has_value() && m_ground_height.has_value() && ((m_ground_height.value() - state.position.y) > m_fall_height)) {
            m_plan_pending = true;
        }
        m_ground_height = state.position.y;
    }
    if (m_plan_pending) {
        m_plan_pending = false;
        plan(state.position);
    }
    if (m_state != Bot_state::following) {
        return;
    }
    follow(state, dt, input);
}

void Bot_driver::follow(const Character_state& state, const float dt, Character_input& input)
{
    const glm::vec3&  position = state.position;
    const std::size_t last     = m_path.corners.size() - 1;

    while ((m_corner_index < last) && reaches(position, m_path.corners[m_corner_index])) {
        ++m_corner_index;
        restart_progress(position);
    }
    const glm::vec3 corner   = m_path.corners[m_corner_index];
    const float     distance = horizontal_distance(position, corner);
    const glm::vec2 to_corner{corner.x - position.x, corner.z - position.z};
    const glm::vec2 velocity {state.velocity.x, state.velocity.z};
    const float     braking  = m_character_settings.ground_braking;

    bool brake = false;
    if (m_corner_index == last) {
        // At rest within the arrival radius: here plus the braking drift of the speed in any direction.
        const float speed_squared = glm::dot(velocity, velocity);
        const float drift = (braking > 0.0f)
            ? (speed_squared / (2.0f * braking))
            : ((speed_squared > 0.0f) ? std::numeric_limits<float>::infinity() : 0.0f);
        if ((std::abs(position.y - corner.y) <= m_reach_height) && ((distance + drift) <= m_arrival_radius)) {
            reach_end(position);
            return;
        }
        // Braking from the speed toward the end comes to rest at it: no move is asked meanwhile.
        const float toward = (distance > 0.0f) ? (glm::dot(velocity, to_corner) / distance) : 0.0f;
        brake = (toward > 0.0f) && (braking > 0.0f) && (distance <= ((toward * toward) / (2.0f * braking)));
    }

    // Only a segment the bot has been on: corner_index > 0 means it was within reach of the segment's first corner.
    if (m_corner_index > 0) {
        const float off_path = horizontal_distance_to_segment(position, m_path.corners[m_corner_index - 1], corner);
        if (off_path > m_leave_distance) {
            plan(position);
            return;
        }
    }

    // Progress: the reach radius closer to the corner within the stuck time, plus two steps for its two parts'
    // rounding to whole steps.
    m_progress_time += dt;
    if (distance <= (m_progress_distance - m_arrival_radius)) {
        m_progress_distance = distance;
        m_progress_time     = 0.0f;
    } else if (m_progress_time > (m_stuck_time + (2.0f * dt))) {
        if ((m_corner_index == last) && reaches(position, corner)) {
            reach_end(position);
        } else {
            stop(Bot_state::stuck, Bot_failure::none);
        }
        return;
    }

    if (brake || (distance <= 0.0f)) {
        return;
    }
    const glm::vec3 direction{to_corner.x / distance, 0.0f, to_corner.y / distance};
    input.move_direction = direction;
    input.facing_yaw     = yaw_of_direction(direction);
}

auto Bot_driver::get_state() const -> Bot_state
{
    return m_state;
}

auto Bot_driver::get_failure() const -> Bot_failure
{
    return m_failure;
}

auto Bot_driver::get_goal() const -> std::optional<glm::vec3>
{
    return m_goal;
}

auto Bot_driver::get_path() const -> const Navigation_path_result&
{
    return m_path;
}

auto Bot_driver::get_corner_index() const -> std::size_t
{
    return m_corner_index;
}

auto Bot_driver::get_plan_count() const -> uint64_t
{
    return m_plan_count;
}

auto Bot_driver::get_arrival_radius() const -> float
{
    return m_arrival_radius;
}

auto Bot_driver::get_reach_height() const -> float
{
    return m_reach_height;
}

auto Bot_driver::get_fall_height() const -> float
{
    return m_fall_height;
}

auto Bot_driver::get_stuck_time() const -> float
{
    return m_stuck_time;
}

auto Bot_driver::get_leave_distance() const -> float
{
    return m_leave_distance;
}

auto Bot_driver::get_remaining_length(const glm::vec3& position) const -> float
{
    if (m_path.corners.empty()) {
        return 0.0f;
    }
    const std::size_t corner_index = std::min(m_corner_index, m_path.corners.size() - 1);
    float length = glm::distance(position, m_path.corners[corner_index]);
    for (std::size_t i = corner_index + 1; i < m_path.corners.size(); ++i) {
        length += glm::distance(m_path.corners[i - 1], m_path.corners[i]);
    }
    return length;
}

void Bot_driver::get_report(const glm::vec3& position, Bot_report& out_report) const
{
    out_report.state                = m_state;
    out_report.failure              = m_failure;
    out_report.goal                 = m_goal;
    out_report.plan_pending         = m_plan_pending;
    out_report.corner_index         = m_corner_index;
    out_report.corner_count         = m_path.corners.size();
    out_report.path_complete        = m_path.found && m_path.complete;
    out_report.path_length          = m_path.found ? m_path.length : 0.0f;
    out_report.remaining_length     = get_remaining_length(position);
    out_report.distance_to_goal     = m_goal.has_value() ? std::optional<float>{glm::distance(position, m_goal.value())} : std::optional<float>{};
    out_report.distance_to_path_end = m_path.corners.empty() ? std::optional<float>{} : std::optional<float>{glm::distance(position, m_path.corners.back())};
    out_report.plan_count           = m_plan_count;
    out_report.stuck_count          = m_stuck_count;
    out_report.arrival_radius       = m_arrival_radius;
    out_report.reach_height         = m_reach_height;
    out_report.fall_height          = m_fall_height;
    out_report.stuck_time           = m_stuck_time;
    out_report.leave_distance       = m_leave_distance;
    out_report.speed_scale          = m_speed_scale;
}

void Bot_driver::describe(const glm::vec3& position, Character_driver_description& out_description) const
{
    out_description.name = "bot";
    Bot_report report{};
    get_report(position, report);
    out_description.bot = report;
}

auto Bot_driver::get_path_corners() const -> std::span<const glm::vec3>
{
    return m_path.corners;
}

} // namespace editor
