#include "level/kit_part_list.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_most_parts = std::numeric_limits<std::size_t>::max();

void run_list(const Kit_part_list& list, const Kit_part_placement& placement, Kit_mesh_builder& builder)
{
    const Kit_part_list::Content& content = list.get_content();
    if (const Kit_part_list::Joined* const joined = std::get_if<Kit_part_list::Joined>(&content); joined != nullptr) {
        run_list(*joined->first,  placement, builder);
        run_list(*joined->second, placement, builder);
        return;
    }
    if (const Kit_part_list::Transformed* const transformed = std::get_if<Kit_part_list::Transformed>(&content); transformed != nullptr) {
        run_list(*transformed->list, placement.compose(transformed->transform), builder);
        return;
    }
    if (const Kit_part_list::Repeated* const repeated = std::get_if<Kit_part_list::Repeated>(&content); repeated != nullptr) {
        run_list(*repeated->list, placement, builder);
        glm::dmat4 transform{1.0};
        for (int i = 1; i < repeated->count; ++i) {
            transform = repeated->step * transform;
            run_list(*repeated->list, placement.compose(transform), builder);
        }
        return;
    }
    if (const Kit_part_list::Welded* const welded = std::get_if<Kit_part_list::Welded>(&content); welded != nullptr) {
        const uint32_t first_vertex = static_cast<uint32_t>(builder.get_positions().size());
        const uint32_t first_facet  = builder.get_facet_count();
        run_list(*welded->list, placement, builder);
        builder.weld_from(first_vertex, first_facet);
        if (welded->edges == Kit_weld_edges::by_angle) {
            builder.add_hard_edges_by_angle(first_facet, builder.get_crease_degrees());
        }
        return;
    }
    if (const Kit_part_list::Branched* const branched = std::get_if<Kit_part_list::Branched>(&content); branched != nullptr) {
        Kit_wind_branch branch = branched->branch;
        branch.root = placement.place_point(branch.root);
        branch.tip  = placement.place_point(branch.tip);
        Kit_wind_branch_scope scope{builder, branch};
        if (branched->weights == Kit_part_w1::stated) {
            scope.set_w1(branched->w1);
        }
        const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
        run_list(*branched->list, placement, builder);
        if (branched->weights == Kit_part_w1::by_end) {
            builder.set_w1_by_end(first);
        }
        return;
    }
    if (const Kit_part_list::Leaf* const leaf = std::get_if<Kit_part_list::Leaf>(&content); leaf != nullptr) {
        const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
        run_list(*leaf->list, placement, builder);
        if (first < builder.get_positions().size()) {
            const bool  is_height = (leaf->measure == Kit_leaf_measure::height);
            const float inner     = glm::length(placement.place_vector(leaf->inner * (is_height ? kit_y_axis : glm::vec3{1.0f, 0.0f, 0.0f})));
            const glm::vec3 attachment = placement.place_point(leaf->attachment);
            if (is_height) {
                builder.set_leaf_x_by_height(first, attachment, glm::normalize(placement.place_vector(kit_y_axis)), inner, leaf->tip_x);
            } else {
                builder.set_leaf_x_by_distance(first, attachment, inner, leaf->tip_x);
            }
        }
        return;
    }
    if (std::holds_alternative<Kit_part_list::Refused>(content)) {
        return;
    }
    const Kit_part_list::Part& part = std::get<Kit_part_list::Part>(content);
    builder.set_slot(part.slot);
    part.block->add_to(builder, placement.place(part.frame), placement);
}

} // anonymous namespace

Kit_part_placement::Kit_part_placement(const glm::dmat4& matrix)
    : m_matrix        {matrix}
    , m_is_translation{glm::dmat3{matrix} == glm::dmat3{1.0}}
{
}

auto Kit_part_placement::compose(const glm::dmat4& inner) const -> Kit_part_placement
{
    return Kit_part_placement{m_matrix.has_value() ? (m_matrix.value() * inner) : inner};
}

auto Kit_part_placement::place_point(const glm::vec3& point) const -> glm::vec3
{
    return m_matrix.has_value() ? glm::vec3{m_matrix.value() * glm::dvec4{point, 1.0}} : point;
}

auto Kit_part_placement::place_vector(const glm::vec3& vector) const -> glm::vec3
{
    return (m_matrix.has_value() && !m_is_translation) ? glm::vec3{glm::dmat3{m_matrix.value()} * glm::dvec3{vector}} : vector;
}

auto Kit_part_placement::place(const Kit_frame& frame) const -> Kit_frame
{
    return Kit_frame{.origin = place_point(frame.origin), .x = place_vector(frame.x), .y = place_vector(frame.y), .z = place_vector(frame.z)};
}

auto Kit_part_placement::place(const Kit_texture_frame& frame) const -> Kit_texture_frame
{
    return Kit_texture_frame{.origin = place_point(frame.origin), .x_axis = place_vector(frame.x_axis), .up_axis = place_vector(frame.up_axis)};
}

Kit_part_block::~Kit_part_block() noexcept = default;

Kit_part_list::Kit_part_list(Content&& content)
    : m_content{std::move(content)}
{
    const auto take = [this](const Kit_part_list& list, const std::size_t count) {
        const std::size_t part_count = (list.m_part_count <= (c_most_parts / count)) ? (list.m_part_count * count) : c_most_parts;
        m_part_count = (part_count <= (c_most_parts - m_part_count)) ? (m_part_count + part_count) : c_most_parts;
        m_slot_count = std::max(m_slot_count, list.m_slot_count);
        m_refusal    = (m_refusal != nullptr) ? m_refusal : list.m_refusal;
        m_has_wind_branch = m_has_wind_branch || list.m_has_wind_branch;
        m_placed.reach    = std::max(m_placed.reach, list.m_placed.reach);
        m_placed.least    = std::min(m_placed.least, list.m_placed.least);
        m_placed.most     = std::max(m_placed.most,  list.m_placed.most);
        m_placed.ratio    = std::max(m_placed.ratio, list.m_placed.ratio);
    };
    if (const Joined* const joined = std::get_if<Joined>(&m_content); joined != nullptr) {
        take(*joined->first,  1);
        take(*joined->second, 1);
    } else if (const Transformed* const transformed = std::get_if<Transformed>(&m_content); transformed != nullptr) {
        take(*transformed->list, 1);
        const Placed by = measure(transformed->transform);
        m_placed = Placed{
            .reach = by.reach + (by.most * m_placed.reach),
            .least = by.least * m_placed.least,
            .most  = by.most * m_placed.most,
            .ratio = (by.reach / (by.least * m_placed.least)) + ((by.most / by.least) * m_placed.ratio)
        };
    } else if (const Repeated* const repeated = std::get_if<Repeated>(&m_content); repeated != nullptr) {
        take(*repeated->list, static_cast<std::size_t>(repeated->count));
        const Placed by    = measure(repeated->step);
        const double steps = static_cast<double>(repeated->count - 1);
        const double most  = std::pow(std::max(by.most, 1.0), steps);
        const double least = std::pow(std::min(by.least, 1.0), steps);
        m_placed = Placed{
            .reach = most * ((steps * by.reach) + m_placed.reach),
            .least = least * m_placed.least,
            .most  = most * m_placed.most,
            .ratio = (most / least) * (((steps * by.reach) / m_placed.least) + m_placed.ratio)
        };
    } else if (const Welded* const welded = std::get_if<Welded>(&m_content); welded != nullptr) {
        take(*welded->list, 1);
    } else if (const Branched* const branched = std::get_if<Branched>(&m_content); branched != nullptr) {
        take(*branched->list, 1);
        m_has_wind_branch = true;
    } else if (const Leaf* const leaf = std::get_if<Leaf>(&m_content); leaf != nullptr) {
        take(*leaf->list, 1);
    } else if (const Refused* const refused = std::get_if<Refused>(&m_content); refused != nullptr) {
        m_refusal = &refused->reason;
    } else {
        m_part_count = 1;
        const Part& part = std::get<Part>(m_content);
        m_slot_count = std::max(static_cast<std::size_t>(part.slot) + 1, part.block->get_slot_count());
        m_has_wind_branch = part.block->has_wind_branch();
        m_placed = measure(glm::dmat4{glm::dvec4{part.frame.x, 0.0}, glm::dvec4{part.frame.y, 0.0}, glm::dvec4{part.frame.z, 0.0}, glm::dvec4{part.frame.origin, 1.0}});
    }
}

auto Kit_part_list::measure(const glm::dmat4& transform) -> Placed
{
    std::array<double, 3> lengths{glm::length(glm::dvec3{transform[0]}), glm::length(glm::dvec3{transform[1]}), glm::length(glm::dvec3{transform[2]})};
    std::ranges::sort(lengths);
    // The least height of the unit box: the length of the shortest side where the sides are at right angles.
    const double reach = glm::length(glm::dvec3{transform[3]});
    const double least = glm::determinant(glm::dmat3{transform}) / (lengths[1] * lengths[2]);
    return Placed{.reach = reach, .least = least, .most = lengths[2], .ratio = reach / least};
}

auto Kit_part_list::check_placed() const -> std::string
{
    constexpr double c_noise = 1.0 + 1.0e-3; // of many turns, each a float
    if (!(m_placed.reach <= c_most_kit_reach)) {
        return fmt::format("A part is placed {:.6g} m from the origin; it takes up to {}", m_placed.reach, c_most_kit_reach);
    }
    if (!((m_placed.most / c_noise) <= c_most_kit_part_scale) || !((m_placed.least * c_noise * c_most_kit_part_scale) >= 1.0)) {
        return fmt::format("A part is scaled by {:.6g} to {:.6g}; it takes {} to {}", m_placed.least, m_placed.most, 1.0f / c_most_kit_part_scale, c_most_kit_part_scale);
    }
    // Past this the rounding of a position is no longer small against the part.
    if (!((m_placed.ratio / c_noise) <= c_most_kit_reach)) {
        return fmt::format("A part is {:.6g} times its scale from the origin, where its points would be one; it takes up to {}", m_placed.ratio, c_most_kit_reach);
    }
    return {};
}

auto c_str(const Kit_weld_edges edges) -> const char*
{
    switch (edges) {
        case Kit_weld_edges::by_angle: return "by_angle";
        case Kit_weld_edges::named:    return "named";
        default:                       return "?";
    }
}

auto Kit_part_list::get_content() const -> const Content&
{
    return m_content;
}

auto Kit_part_list::get_part_count() const -> std::size_t
{
    return m_part_count;
}

auto Kit_part_list::get_slot_count() const -> std::size_t
{
    return m_slot_count;
}

auto Kit_part_list::has_wind_branch() const -> bool
{
    return m_has_wind_branch;
}

auto Kit_part_list::get_refusal() const -> const std::string*
{
    return m_refusal;
}

namespace {

[[nodiscard]] auto refuse_misplaced(std::shared_ptr<const Kit_part_list>&& list) -> std::shared_ptr<const Kit_part_list>
{
    std::string refusal = (list->get_refusal() == nullptr) ? list->check_placed() : std::string{};
    return refusal.empty() ? std::move(list) : make_refused_kit_part(std::move(refusal));
}

} // anonymous namespace

auto make_kit_part(const std::shared_ptr<const Kit_part_block>& block, const Kit_frame& frame, const uint32_t slot) -> std::shared_ptr<const Kit_part_list>
{
    return refuse_misplaced(std::make_shared<const Kit_part_list>(Kit_part_list::Part{.block = block, .frame = frame, .slot = slot}));
}

auto make_refused_kit_part(std::string&& reason) -> std::shared_ptr<const Kit_part_list>
{
    return std::make_shared<const Kit_part_list>(Kit_part_list::Refused{.reason = std::move(reason)});
}

auto join_kit_parts(const std::shared_ptr<const Kit_part_list>& first, const std::shared_ptr<const Kit_part_list>& second) -> std::shared_ptr<const Kit_part_list>
{
    return std::make_shared<const Kit_part_list>(Kit_part_list::Joined{.first = first, .second = second});
}

auto transform_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& transform) -> std::shared_ptr<const Kit_part_list>
{
    return refuse_misplaced(std::make_shared<const Kit_part_list>(Kit_part_list::Transformed{.list = list, .transform = glm::dmat4{transform}}));
}

auto repeat_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& step, const int count) -> std::shared_ptr<const Kit_part_list>
{
    ERHE_VERIFY(count >= 1);
    return refuse_misplaced(std::make_shared<const Kit_part_list>(Kit_part_list::Repeated{.list = list, .step = glm::dmat4{step}, .count = count}));
}

auto weld_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const Kit_weld_edges edges) -> std::shared_ptr<const Kit_part_list>
{
    return std::make_shared<const Kit_part_list>(Kit_part_list::Welded{.list = list, .edges = edges});
}

auto branch_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const Kit_wind_branch& branch, const Kit_part_w1 weights, const float w1) -> std::shared_ptr<const Kit_part_list>
{
    if (list->has_wind_branch()) {
        return make_refused_kit_part("A part is on a wind branch already, and a part is on one alone");
    }
    if (branch.root == branch.tip) {
        return make_refused_kit_part("The root and the tip of the wind branch are one point");
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(std::array{branch.root, branch.tip})); !refusal.empty()) {
        return make_refused_kit_part(std::move(refusal));
    }
    return std::make_shared<const Kit_part_list>(Kit_part_list::Branched{.list = list, .branch = branch, .weights = weights, .w1 = w1});
}

auto set_kit_parts_leaf(const std::shared_ptr<const Kit_part_list>& list, const glm::vec3& attachment, const float inner, const float tip_x, const Kit_leaf_measure measure) -> std::shared_ptr<const Kit_part_list>
{
    if (std::string refusal = check_kit_reach(std::max(get_kit_reach(std::array{attachment}), inner)); !refusal.empty()) {
        return make_refused_kit_part(std::move(refusal));
    }
    return std::make_shared<const Kit_part_list>(Kit_part_list::Leaf{.list = list, .attachment = attachment, .inner = inner, .tip_x = tip_x, .measure = measure});
}

auto is_kit_part_transform(const glm::mat4& transform) -> bool
{
    for (glm::length_t column = 0; column < 4; ++column) {
        for (glm::length_t row = 0; row < 3; ++row) {
            if (!std::isfinite(transform[column][row])) {
                return false;
            }
        }
    }
    return glm::determinant(glm::dmat3{glm::dmat4{transform}}) > 0.0;
}

void run_kit_part_list(const Kit_part_list& list, Kit_mesh_builder& builder)
{
    ERHE_VERIFY(list.get_part_count() <= c_max_kit_part_count);
    const uint32_t saved_slot = builder.get_slot();
    run_list(list, Kit_part_placement{}, builder);
    builder.set_slot(saved_slot);
}

} // namespace editor
