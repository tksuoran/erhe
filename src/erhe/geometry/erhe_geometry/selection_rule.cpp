#include "erhe_geometry/selection_rule.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/topology.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <tuple>

namespace erhe::geometry {

namespace {

using Form = Selection_form;
using Kind = Selection_rule::Kind;

[[nodiscard]] auto normalize_or_zero(const glm::dvec3& v) -> glm::dvec3
{
    const double length = glm::length(v);
    return (length > 0.0) ? (v / length) : glm::dvec3{0.0};
}

[[nodiscard]] auto combine(const Kind kind, const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr
{
    const std::shared_ptr<Selection_rule> rule = std::make_shared<Selection_rule>();
    rule->kind          = kind;
    rule->a             = a;
    rule->b             = b;
    rule->has_edge_term = (kind == Kind::between) || (kind == Kind::outline) || a->has_edge_term || (b && b->has_edge_term);
    return rule;
}

[[nodiscard]] auto is_combination(const Kind kind) -> bool
{
    return (kind == Kind::both) || (kind == Kind::either) || (kind == Kind::without);
}

class Rule_writer
{
public:
    explicit Rule_writer(const std::size_t max_length)
        : m_max_length{max_length}
    {
    }

    void write(const Selection_rule& rule)
    {
        if (is_full()) { // a rule whose parts are shared can be far longer as text
            return;
        }
        switch (rule.kind) {
            case Kind::all:      m_text += "all"; break;
            case Kind::tag:      write_tag(rule.tag); break;
            case Kind::slope:    write_slope(rule); break;
            case Kind::sharp:    m_text += fmt::format("sharp {:.6g}{}", rule.most_degrees, (rule.bend == Edge_bend::both) ? "" : (rule.bend == Edge_bend::convex) ? " convex" : " concave"); break;
            case Kind::boundary: m_text += "boundary"; break;
            case Kind::between:  write_call("between", rule); break;
            case Kind::outline:  write_call("outline", rule); break;
            case Kind::both:     write_pair(rule, " and "); break;
            case Kind::either:   write_pair(rule, " or "); break;
            case Kind::without:  write_pair(rule, " without "); break;
            case Kind::none_of:  m_text += "not "; write_operand(*rule.a, Kind::none_of); break;
        }
    }

    [[nodiscard]] auto take() -> std::string
    {
        if (is_full()) {
            std::size_t length = m_max_length;
            while ((length > 0) && ((static_cast<unsigned char>(m_text[length]) & 0xc0u) == 0x80u)) {
                --length; // not inside a character of a tag
            }
            m_text.resize(length);
            m_text += "...";
        }
        return std::move(m_text);
    }

private:
    [[nodiscard]] auto is_full() const -> bool { return m_text.size() > m_max_length; }

    void write_tag(const std::string& name)
    {
        const bool is_word = std::ranges::all_of(name, [](const char c) {
            return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-');
        });
        m_text += is_word ? fmt::format("tag {}", name) : fmt::format("tag '{}'", name);
    }

    void write_slope(const Selection_rule& rule)
    {
        const std::string axis = fmt::format("({:.3g}, {:.3g}, {:.3g})", rule.axis.x, rule.axis.y, rule.axis.z);
        m_text += (rule.least_degrees <= 0.0)
            ? fmt::format("normal {} within {:.6g}", axis, rule.most_degrees)
            : fmt::format("slope {:.6g} to {:.6g} from {}", rule.least_degrees, rule.most_degrees, axis);
    }

    void write_call(const char* const name, const Selection_rule& rule)
    {
        m_text += name;
        m_text += '(';
        write(*rule.a);
        if (rule.b) {
            m_text += ", ";
            write(*rule.b);
        }
        m_text += ')';
    }

    void write_pair(const Selection_rule& rule, const char* const word)
    {
        write_operand(*rule.a, rule.kind);
        m_text += word;
        write_operand(*rule.b, rule.kind);
    }

    void write_operand(const Selection_rule& rule, const Kind parent)
    {
        const bool needs_parentheses = is_combination(rule.kind) && ((rule.kind != parent) || (parent == Kind::without));
        m_text += needs_parentheses ? "(" : "";
        write(rule);
        m_text += needs_parentheses ? ")" : "";
    }

    std::size_t m_max_length;
    std::string m_text;
};

class Rule_evaluator
{
public:
    Rule_evaluator(const Selection_rule& rule, const Geometry& geometry, const Form form, Selection_scratch& scratch, std::vector<std::string>& out_missing_tags)
        : m_geometry    {geometry}
        , m_mesh        {geometry.get_mesh()}
        , m_scratch     {scratch}
        , m_missing_tags{out_missing_tags}
        , m_used_tags   {get_used_facet_tags(geometry.get_facet_tags())}
    {
        scratch.facet_normals.clear();
        scratch.edge_uses    .clear();
        scratch.edges        .clear();
        scratch.results      .clear();
        scratch.used_mask_count = 0;
        out_missing_tags     .clear();
        collect_facets();
        if ((form == Form::edges) || rule.has_edge_term) {
            collect_edges();
        }
    }

    // The index of the mask of the rule.
    auto evaluate(const Selection_rule& rule, const Form form) -> std::size_t // NOLINT(misc-no-recursion)
    {
        for (const Selection_scratch::Result& result : m_scratch.results) {
            if ((result.rule == &rule) && (result.form == form)) {
                return result.mask;
            }
        }
        const std::size_t mask = make_mask(rule, form);
        m_scratch.results.push_back({.rule = &rule, .form = form, .mask = mask});
        return mask;
    }

private:
    void collect_facets()
    {
        for (const GEO::index_t facet : m_mesh.facets) {
            const GEO::index_t corner_count = m_mesh.facets.nb_vertices(facet);
            glm::dvec3         vector_area{0.0};
            double             squared_edge_lengths = 0.0;
            for (GEO::index_t i = 0; i < corner_count; ++i) {
                const glm::dvec3 along = get_position(facet, (i + 1) % corner_count) - get_position(facet, i);
                squared_edge_lengths += glm::dot(along, along);
            }
            for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
                const glm::dvec3 origin = get_position(facet, 0);
                vector_area += glm::cross(get_position(facet, i) - origin, get_position(facet, i + 1) - origin);
            }
            m_scratch.facet_normals.push_back(get_facet_normal_or_zero(vector_area, squared_edge_lengths));
        }
    }

    void collect_edges()
    {
        uint32_t corner_index = 0;
        for (const GEO::index_t facet : m_mesh.facets) {
            const GEO::index_t corner_count = m_mesh.facets.nb_vertices(facet);
            for (GEO::index_t i = 0; i < corner_count; ++i) {
                const GEO::index_t v0 = m_mesh.facets.vertex(facet, i);
                const GEO::index_t v1 = m_mesh.facets.vertex(facet, (i + 1) % corner_count);
                if (v0 != v1) { // a repeated corner is no edge
                    m_scratch.edge_uses.push_back({.edge = std::minmax({v0, v1}), .corner = corner_index, .facet = facet, .is_forward = v0 < v1});
                }
                ++corner_index;
            }
        }
        std::sort(
            m_scratch.edge_uses.begin(), m_scratch.edge_uses.end(),
            [](const Selection_scratch::Edge_use& lhs, const Selection_scratch::Edge_use& rhs) -> bool {
                return std::tie(lhs.edge, lhs.corner) < std::tie(rhs.edge, rhs.corner);
            }
        );
        for (std::size_t first = 0, use_count = m_scratch.edge_uses.size(); first < use_count; ) {
            std::size_t end = first + 1;
            while ((end < use_count) && (m_scratch.edge_uses[end].edge == m_scratch.edge_uses[first].edge)) {
                ++end;
            }
            if (const std::optional<Selection_scratch::Edge> edge = make_edge(first, end - first); edge.has_value()) {
                m_scratch.edges.push_back(edge.value());
            }
            first = end;
        }
    }

    // Nothing for a flat edge, which no selection holds: this is the one place that knows of them.
    [[nodiscard]] auto make_edge(const std::size_t first_use, const std::size_t use_count) const -> std::optional<Selection_scratch::Edge>
    {
        Selection_scratch::Edge edge{.first_use = first_use, .use_count = use_count, .angle_degrees = -1.0, .bend = Edge_bend::both};
        if (use_count != 2) {
            return edge;
        }
        const Selection_scratch::Edge_use& use_a    = m_scratch.edge_uses[first_use];
        const Selection_scratch::Edge_use& use_b    = m_scratch.edge_uses[first_use + 1];
        const glm::dvec3                   normal_a = m_scratch.facet_normals[use_a.facet];
        const glm::dvec3                   normal_b = m_scratch.facet_normals[use_b.facet];
        if ((normal_a == glm::dvec3{0.0}) || (normal_b == glm::dvec3{0.0})) {
            return edge;
        }
        edge.angle_degrees = get_angle_degrees(normal_a, normal_b);
        if (use_a.is_forward != use_b.is_forward) { // else the facets face opposite ways, and the edge bends neither way
            if (is_flat_edge_angle(edge.angle_degrees)) {
                return std::nullopt;
            }
            const glm::dvec3 along = get_vertex_position(use_a.edge.second) - get_vertex_position(use_a.edge.first);
            const double     side  = glm::dot(glm::cross(normal_a, normal_b), use_a.is_forward ? along : -along);
            edge.bend = (side > 0.0) ? Edge_bend::convex : (side < 0.0) ? Edge_bend::concave : Edge_bend::both;
        }
        return edge;
    }

    auto make_mask(const Selection_rule& rule, const Form form) -> std::size_t // NOLINT(misc-no-recursion)
    {
        switch (rule.kind) {
            case Kind::all:
            case Kind::tag:
            case Kind::slope:    return (form == Form::facets) ? fill_facets(rule) : fill_edges_of_facets(evaluate(rule, Form::facets));
            case Kind::sharp:
            case Kind::boundary:
            case Kind::between:
            case Kind::outline:  return (form == Form::edges) ? fill_edges(rule) : fill_facets_of_edges(evaluate(rule, Form::edges));
            default:             return fill_combination(rule, form);
        }
    }

    auto take_mask(const Form form) -> std::size_t
    {
        const std::size_t index = m_scratch.used_mask_count++;
        if (index == m_scratch.masks.size()) {
            m_scratch.masks.emplace_back();
        }
        m_scratch.masks[index].assign((form == Form::facets) ? m_scratch.facet_normals.size() : m_scratch.edges.size(), uint8_t{0});
        return index;
    }

    auto fill_facets(const Selection_rule& rule) -> std::size_t
    {
        const std::size_t               index     = take_mask(Form::facets);
        std::vector<uint8_t>&           mask      = m_scratch.masks[index];
        const std::span<const uint64_t> tags      = m_geometry.get_facet_tags();
        const uint64_t                  tag       = (rule.kind == Kind::tag) ? (m_geometry.get_facet_tag_names().get_mask(rule.tag) & m_used_tags) : uint64_t{0};
        const bool                      is_missing = (rule.kind == Kind::tag) && (tag == 0);
        if (is_missing && (std::ranges::find(m_missing_tags, rule.tag) == m_missing_tags.end())) {
            m_missing_tags.push_back(rule.tag);
        }
        for (std::size_t facet = 0, end = mask.size(); facet < end; ++facet) {
            bool is_selected = true; // all
            if (rule.kind == Kind::tag) {
                is_selected = !is_missing && ((tags[facet] & tag) != 0);
            } else if (rule.kind == Kind::slope) {
                is_selected = is_in_slope(rule, m_scratch.facet_normals[facet]);
            }
            mask[facet] = is_selected ? 1 : 0;
        }
        return index;
    }

    [[nodiscard]] static auto is_in_slope(const Selection_rule& rule, const glm::dvec3& normal) -> bool
    {
        if ((normal == glm::dvec3{0.0}) || (rule.axis == glm::dvec3{0.0})) {
            return false;
        }
        const double angle = get_angle_degrees(rule.axis, normal);
        return (angle >= (rule.least_degrees - selection_angle_slack_degrees)) && (angle <= (rule.most_degrees + selection_angle_slack_degrees));
    }

    auto fill_edges(const Selection_rule& rule) -> std::size_t // NOLINT(misc-no-recursion)
    {
        const std::size_t     a     = rule.a ? evaluate(*rule.a, Form::facets) : 0;
        const std::size_t     b     = rule.b ? evaluate(*rule.b, Form::facets) : 0;
        const std::size_t     index = take_mask(Form::edges);
        std::vector<uint8_t>& mask  = m_scratch.masks[index];
        for (std::size_t i = 0, end = mask.size(); i < end; ++i) {
            const Selection_scratch::Edge& edge = m_scratch.edges[i];
            bool is_selected = edge.use_count == 1; // boundary
            if (rule.kind == Kind::sharp) {
                is_selected = (edge.angle_degrees >= 0.0) && (edge.angle_degrees > (rule.most_degrees + selection_angle_slack_degrees)) && ((rule.bend == Edge_bend::both) || (rule.bend == edge.bend));
            } else if (rule.kind == Kind::between) {
                is_selected = is_between(edge, m_scratch.masks[a], m_scratch.masks[b]);
            } else if (rule.kind == Kind::outline) {
                is_selected = is_in_outline(edge, m_scratch.masks[a]);
            }
            mask[i] = is_selected ? 1 : 0;
        }
        return index;
    }

    [[nodiscard]] auto get_uses(const Selection_scratch::Edge& edge) const -> std::span<const Selection_scratch::Edge_use>
    {
        return std::span<const Selection_scratch::Edge_use>{m_scratch.edge_uses}.subspan(edge.first_use, edge.use_count);
    }

    [[nodiscard]] auto is_between(const Selection_scratch::Edge& edge, const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) const -> bool
    {
        for (const Selection_scratch::Edge_use& use_a : get_uses(edge)) {
            for (const Selection_scratch::Edge_use& use_b : get_uses(edge)) {
                if ((use_a.facet != use_b.facet) && (a[use_a.facet] != 0) && (b[use_b.facet] != 0)) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] auto is_in_outline(const Selection_scratch::Edge& edge, const std::vector<uint8_t>& facets) const -> bool
    {
        std::size_t selected_count = 0;
        for (const Selection_scratch::Edge_use& use : get_uses(edge)) {
            selected_count += (facets[use.facet] != 0) ? 1 : 0;
        }
        return is_outline_edge(selected_count, edge.use_count);
    }

    auto fill_edges_of_facets(const std::size_t facets) -> std::size_t
    {
        const std::size_t index = take_mask(Form::edges);
        for (std::size_t i = 0, end = m_scratch.edges.size(); i < end; ++i) {
            const Selection_scratch::Edge& edge = m_scratch.edges[i];
            const bool is_selected = std::ranges::any_of(get_uses(edge), [this, facets](const Selection_scratch::Edge_use& use) {
                return m_scratch.masks[facets][use.facet] != 0;
            });
            m_scratch.masks[index][i] = is_selected ? 1 : 0;
        }
        return index;
    }

    auto fill_facets_of_edges(const std::size_t edges) -> std::size_t
    {
        const std::size_t index = take_mask(Form::facets);
        for (std::size_t i = 0, end = m_scratch.edges.size(); i < end; ++i) {
            if (m_scratch.masks[edges][i] != 0) {
                for (const Selection_scratch::Edge_use& use : get_uses(m_scratch.edges[i])) {
                    m_scratch.masks[index][use.facet] = 1;
                }
            }
        }
        return index;
    }

    auto fill_combination(const Selection_rule& rule, const Form form) -> std::size_t // NOLINT(misc-no-recursion)
    {
        const std::size_t     a     = evaluate(*rule.a, form);
        const std::size_t     b     = rule.b ? evaluate(*rule.b, form) : a;
        const std::size_t     index = take_mask(form);
        std::vector<uint8_t>& mask  = m_scratch.masks[index];
        for (std::size_t i = 0, end = mask.size(); i < end; ++i) {
            const bool in_a = m_scratch.masks[a][i] != 0;
            const bool in_b = m_scratch.masks[b][i] != 0;
            bool is_selected = false;
            switch (rule.kind) {
                case Kind::both:    is_selected = in_a && in_b;  break;
                case Kind::either:  is_selected = in_a || in_b;  break;
                case Kind::without: is_selected = in_a && !in_b; break;
                default:            is_selected = !in_a;         break;
            }
            mask[i] = is_selected ? 1 : 0;
        }
        return index;
    }

    [[nodiscard]] auto get_vertex_position(const GEO::index_t vertex) const -> glm::dvec3
    {
        const GEO::vec3f p = get_pointf(m_mesh.vertices, vertex);
        return glm::dvec3{p.x, p.y, p.z};
    }

    [[nodiscard]] auto get_position(const GEO::index_t facet, const GEO::index_t local_corner) const -> glm::dvec3
    {
        return get_vertex_position(m_mesh.facets.vertex(facet, local_corner));
    }

    const Geometry&           m_geometry;
    const GEO::Mesh&          m_mesh;
    Selection_scratch&        m_scratch;
    std::vector<std::string>& m_missing_tags;
    uint64_t                  m_used_tags;
};

} // anonymous namespace

auto get_facet_normal_or_zero(const glm::dvec3& vector_area, const double squared_edge_lengths) -> glm::dvec3
{
    const bool has_area = glm::length(vector_area) > (selection_area_slack * squared_edge_lengths);
    return has_area ? glm::normalize(vector_area) : glm::dvec3{0.0};
}

auto get_angle_degrees(const glm::dvec3& a, const glm::dvec3& b) -> double
{
    return glm::degrees(std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)));
}

auto is_flat_edge_angle(const double angle_degrees) -> bool
{
    return angle_degrees <= selection_angle_slack_degrees;
}

auto select_all() -> Selection_rule_ptr
{
    return std::make_shared<Selection_rule>();
}

auto select_tag(const std::string_view name) -> Selection_rule_ptr
{
    const std::shared_ptr<Selection_rule> rule = std::make_shared<Selection_rule>();
    rule->kind = Kind::tag;
    rule->tag  = name;
    return rule;
}

auto select_normal(const glm::dvec3& direction, const double tolerance_degrees) -> Selection_rule_ptr
{
    return select_slope(direction, 0.0, tolerance_degrees);
}

auto select_slope(const glm::dvec3& up, const double least_degrees, const double most_degrees) -> Selection_rule_ptr
{
    const std::shared_ptr<Selection_rule> rule = std::make_shared<Selection_rule>();
    rule->kind          = Kind::slope;
    rule->axis          = normalize_or_zero(up);
    rule->least_degrees = least_degrees;
    rule->most_degrees  = most_degrees;
    return rule;
}

auto select_sharp(const double limit_degrees, const Edge_bend bend) -> Selection_rule_ptr
{
    const std::shared_ptr<Selection_rule> rule = std::make_shared<Selection_rule>();
    rule->kind          = Kind::sharp;
    rule->most_degrees  = limit_degrees;
    rule->bend          = bend;
    rule->has_edge_term = true;
    return rule;
}

auto select_boundary() -> Selection_rule_ptr
{
    const std::shared_ptr<Selection_rule> rule = std::make_shared<Selection_rule>();
    rule->kind          = Kind::boundary;
    rule->has_edge_term = true;
    return rule;
}

auto select_between(const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr
{
    return combine(Kind::between, a, b);
}

auto select_outline(const Selection_rule_ptr& a) -> Selection_rule_ptr
{
    return combine(Kind::outline, a, {});
}

auto select_both(const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr
{
    return combine(Kind::both, a, b);
}

auto select_either(const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr
{
    return combine(Kind::either, a, b);
}

auto select_without(const Selection_rule_ptr& a, const Selection_rule_ptr& b) -> Selection_rule_ptr
{
    return combine(Kind::without, a, b);
}

auto select_none_of(const Selection_rule_ptr& a) -> Selection_rule_ptr
{
    return combine(Kind::none_of, a, {});
}

auto describe_selection_rule(const Selection_rule& rule, const std::size_t max_length) -> std::string
{
    Rule_writer writer{max_length};
    writer.write(rule);
    return writer.take();
}

void evaluate_facets(
    const Selection_rule&      rule,
    const Geometry&            geometry,
    Selection_scratch&         scratch,
    std::vector<GEO::index_t>& out_facets,
    std::vector<std::string>&  out_missing_tags
)
{
    Rule_evaluator              evaluator{rule, geometry, Form::facets, scratch, out_missing_tags};
    const std::vector<uint8_t>& mask = scratch.masks[evaluator.evaluate(rule, Form::facets)];
    out_facets.clear();
    for (std::size_t facet = 0, end = mask.size(); facet < end; ++facet) {
        if (mask[facet] != 0) {
            out_facets.push_back(static_cast<GEO::index_t>(facet));
        }
    }
}

void evaluate_edges(
    const Selection_rule&        rule,
    const Geometry&              geometry,
    Selection_scratch&           scratch,
    std::vector<Selection_edge>& out_edges,
    std::vector<std::string>&    out_missing_tags
)
{
    Rule_evaluator              evaluator{rule, geometry, Form::edges, scratch, out_missing_tags};
    const std::vector<uint8_t>& mask = scratch.masks[evaluator.evaluate(rule, Form::edges)];
    out_edges.clear();
    for (std::size_t i = 0, end = mask.size(); i < end; ++i) {
        if (mask[i] != 0) {
            out_edges.push_back(scratch.edge_uses[scratch.edges[i].first_use].edge);
        }
    }
}

} // namespace erhe::geometry
