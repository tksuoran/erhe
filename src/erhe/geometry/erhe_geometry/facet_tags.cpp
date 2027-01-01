#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry_log.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <bit>

namespace erhe::geometry {

auto check_facet_tag_name(const std::string_view name) -> std::string
{
    if (name.empty()) {
        return "A tag has a name";
    }
    if (name.size() > max_facet_tag_name_length) {
        return fmt::format("The name of a tag has up to {} bytes, this one {}", max_facet_tag_name_length, name.size());
    }
    if ((name.front() == ' ') || (name.back() == ' ')) {
        return "The name of a tag does not begin or end with a space";
    }
    const auto is_control = [](const char c) -> bool {
        return (static_cast<unsigned char>(c) < 0x20u) || (static_cast<unsigned char>(c) == 0x7fu);
    };
    if (std::ranges::any_of(name, is_control)) {
        return "The name of a tag has no control characters";
    }
    return {};
}

auto Facet_tag_remap::apply(uint64_t tags) const -> uint64_t
{
    uint64_t result = 0;
    while (tags != 0) {
        result |= masks[static_cast<std::size_t>(std::countr_zero(tags))];
        tags &= (tags - 1);
    }
    return result;
}

auto Facet_tag_names::get_mask(const std::string_view name) const -> uint64_t
{
    for (std::size_t i = 0, end = m_names.size(); i < end; ++i) {
        if (m_names[i] == name) {
            return uint64_t{1} << i;
        }
    }
    return 0;
}

auto Facet_tag_names::add(const std::string_view name) -> uint64_t
{
    if (const uint64_t mask = get_mask(name); mask != 0) {
        return mask;
    }
    if ((m_names.size() >= max_facet_tag_count) || !check_facet_tag_name(name).empty()) {
        leave_out(name);
        return 0;
    }
    m_names.emplace_back(name);
    return uint64_t{1} << (m_names.size() - 1);
}

auto Facet_tag_names::merge(const Facet_tag_names& other, const uint64_t used) -> Facet_tag_remap
{
    Facet_tag_remap remap;
    for (std::size_t i = 0, end = other.m_names.size(); i < end; ++i) {
        if ((used & (uint64_t{1} << i)) != 0) {
            remap.masks[i] = add(other.m_names[i]);
        }
    }
    for (const std::string& name : other.m_left_out) {
        leave_out(name);
    }
    return remap;
}

void Facet_tag_names::clear()
{
    m_names.clear();
    m_left_out.clear();
}

void Facet_tag_names::leave_out(const std::string_view name)
{
    if (std::ranges::find(m_left_out, name) != m_left_out.end()) {
        return;
    }
    m_left_out.emplace_back(name);
    log_geometry->warn("facet tag '{}' is left out: {}", name, (m_names.size() >= max_facet_tag_count) ? "a mesh has up to 64 tags" : check_facet_tag_name(name));
}

auto describe_left_out_facet_tags(const Facet_tag_names& names) -> std::string
{
    const std::span<const std::string> left_out = names.get_left_out();
    if (left_out.empty()) {
        return {};
    }
    constexpr std::size_t shown_count = 3;
    std::string text;
    for (std::size_t i = 0; i < std::min(left_out.size(), shown_count); ++i) {
        text += fmt::format("{}'{}'", (i == 0) ? "" : ", ", left_out[i]);
    }
    if (left_out.size() > shown_count) {
        text += fmt::format(" and {} more", left_out.size() - shown_count);
    }
    return fmt::format("Facet tags are left out: {}. A mesh has up to {} tags, with names of up to {} bytes", text, max_facet_tag_count, max_facet_tag_name_length);
}

} // namespace erhe::geometry
