#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Named tags of facets (doc/erhe/geometry.md "Facet tags").

namespace erhe::geometry {

inline constexpr std::size_t max_facet_tag_count       = 64; // one bit each
inline constexpr std::size_t max_facet_tag_name_length = 64; // bytes

// The facet attribute that holds the bits; it exists only in a mesh that carries tags.
inline constexpr const char* c_facet_tags_attribute = "tags";

// Tags that operations and sources write.
inline constexpr const char* c_tag_bevel = "bevel";
inline constexpr const char* c_tag_rim   = "rim";
inline constexpr const char* c_tag_seam  = "seam";
inline constexpr const char* c_tag_cap   = "cap";
inline constexpr const char* c_tag_side  = "side";
inline constexpr const char* c_tag_hole  = "hole";
inline constexpr const char* c_tag_inner = "inner";

inline constexpr const char* c_tag_mirrored = "mirrored";

// Whether a new facet of an operation also has the tags of its source facets.
enum class Facet_tag_carry : unsigned int {
    none = 0,    // it replaces an edge, a vertex or a hole
    from_sources // it lies in them
};

// Why the text is no tag name; empty when it is one.
[[nodiscard]] auto check_facet_tag_name(std::string_view name) -> std::string;

// Where the bits of one table are in another one.
class Facet_tag_remap
{
public:
    [[nodiscard]] auto apply(uint64_t tags) const -> uint64_t;

    std::array<uint64_t, max_facet_tag_count> masks{}; // by the bit of the source; 0: the name is left out
};

// The names of the bits of one geometry.
class Facet_tag_names
{
public:
    // The bit of the name; 0 when no facet can have it.
    [[nodiscard]] auto get_mask    (std::string_view name) const -> uint64_t;
    [[nodiscard]] auto get_names   () const -> std::span<const std::string> { return m_names; } // name i is bit i
    // The names that found no room or are none, each once.
    [[nodiscard]] auto get_left_out() const -> std::span<const std::string> { return m_left_out; }
    [[nodiscard]] auto is_empty    () const -> bool { return m_names.empty() && m_left_out.empty(); }

    // The bit of the name, which is added when it is new; 0 when it is left out.
    auto add  (std::string_view name) -> uint64_t;
    // Adds the names of the bits in `used`, in their order.
    auto merge(const Facet_tag_names& other, uint64_t used) -> Facet_tag_remap;
    void clear();

private:
    void leave_out(std::string_view name);

    std::vector<std::string> m_names;
    std::vector<std::string> m_left_out;
};

// For a warning of the names that are left out; empty when there are none.
[[nodiscard]] auto describe_left_out_facet_tags(const Facet_tag_names& names) -> std::string;

} // namespace erhe::geometry
