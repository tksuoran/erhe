#include "operations/amount_limit.hpp"

#include <fmt/format.h>

#include <cmath>

namespace editor {

using erhe::geometry::operation::Limit_cause;

auto c_str(const Limit_cause cause) -> const char*
{
    switch (cause) {
        case Limit_cause::edge:  return "edge";
        case Limit_cause::facet: return "facet";
        case Limit_cause::reach: return "reach";
        default:                 return "none";
    }
}

auto describe_room(const float limit) -> std::string
{
    if (!(limit > 0.0f)) {
        return "0";
    }
    const double step = std::pow(10.0, std::floor(std::log10(static_cast<double>(limit))) - 3.0);
    return fmt::format("{:.4g}", std::floor(static_cast<double>(limit) / step) * step);
}

auto describe_room(const Amount_limit& limit) -> std::string
{
    return ((limit.asked < 0.0f) ? "-" : "") + describe_room(limit.limit);
}

auto describe_limit_place(const Amount_limit& limit, const std::string_view of_what) -> std::string
{
    return (limit.cause == Limit_cause::edge)
        ? fmt::format("an edge {:.4g} long is used up", limit.edge_length)
        : (limit.cause == Limit_cause::reach)
            ? fmt::format("face {}{} is reached", limit.facet, of_what)
            : fmt::format("face {}{} has no room left", limit.facet, of_what);
}

auto describe_turned_walls(const std::size_t count) -> std::string
{
    return (count == 1)
        ? std::string{"1 side face lies on the face beside it or goes through it"}
        : fmt::format("{} side faces lie on the faces beside them or go through them", count);
}

} // namespace editor
