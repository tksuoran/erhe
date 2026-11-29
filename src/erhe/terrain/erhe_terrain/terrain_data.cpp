#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

namespace erhe::terrain {

auto is_valid_region_size(const int region_size) -> bool
{
    return
        (region_size == 64)  ||
        (region_size == 128) ||
        (region_size == 256) ||
        (region_size == 512) ||
        (region_size == 1024);
}

auto c_str(const Texture_map_method method) -> const char*
{
    switch (method) {
        case Texture_map_method::area_transport: return "area_transport";
        case Texture_map_method::isotropic:      return "isotropic";
        default:                                 return "?";
    }
}

auto parse_texture_map_method(const std::string_view identifier) -> std::optional<Texture_map_method>
{
    for (const Texture_map_method method : {Texture_map_method::area_transport, Texture_map_method::isotropic}) {
        if (identifier == c_str(method)) {
            return method;
        }
    }
    return {};
}

auto is_valid_sample_spacing(const float sample_spacing) -> bool
{
    return std::isfinite(sample_spacing) && (sample_spacing >= min_sample_spacing) && (sample_spacing <= max_sample_spacing);
}

Region::Region(const int region_size, const Region_displacements displacements)
    : m_size   {region_size}
    , m_heights(static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size), 0.0f)
    , m_surface(static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size), Surface_sample{})
    , m_walkability(static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size), Walkability::automatic)
    , m_color(static_cast<std::size_t>(region_size) * static_cast<std::size_t>(region_size), Color_sample{})
{
    ERHE_VERIFY(is_valid_region_size(region_size));
    if (displacements == Region_displacements::present) {
        m_texture_displacements.assign(m_heights.size(), glm::vec2{0.0f, 0.0f});
    }
}

auto Region::has_texture_displacements() const -> bool
{
    return !m_texture_displacements.empty();
}

auto Region::get_texture_displacements() const -> std::span<const glm::vec2>
{
    return std::span<const glm::vec2>{m_texture_displacements};
}

auto Region::get_texture_displacements() -> std::span<glm::vec2>
{
    return std::span<glm::vec2>{m_texture_displacements};
}

auto Region::get_texture_displacement(const int i, const int j) const -> glm::vec2
{
    ERHE_VERIFY(has_texture_displacements());
    return m_texture_displacements[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)];
}

void Region::set_texture_displacement(const int i, const int j, const glm::vec2 displacement)
{
    ERHE_VERIFY(has_texture_displacements());
    m_texture_displacements[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)] = displacement;
}

auto Region::get_size() const -> int
{
    return m_size;
}

auto Region::get_heights() -> std::span<float>
{
    return std::span<float>{m_heights};
}

auto Region::get_heights() const -> std::span<const float>
{
    return std::span<const float>{m_heights};
}

auto Region::get_height(const int i, const int j) const -> float
{
    return m_heights[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)];
}

void Region::set_height(const int i, const int j, const float height)
{
    m_heights[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)] = height;
}

auto is_canonical_surface_sample(const Surface_sample sample) -> bool
{
    if (!sample.is_painted()) {
        return sample == Surface_sample{};
    }
    return
        ((sample.flags & static_cast<std::uint8_t>(~surface_flags_known)) == 0) &&
        (sample.base < surface_entry_count) && (sample.overlay < surface_entry_count) &&
        (sample.blend < 255) &&
        ((sample.blend == 0) == (sample.overlay == sample.base));
}

auto is_valid_walkability(const Walkability value) -> bool
{
    return (value == Walkability::automatic) || (value == Walkability::walkable) || (value == Walkability::blocked);
}

auto c_str(const Walkability value) -> const char*
{
    switch (value) {
        case Walkability::automatic: return "automatic";
        case Walkability::walkable:  return "walkable";
        case Walkability::blocked:   return "blocked";
        default:                     return "?";
    }
}

auto Region::get_walkability_storage() -> std::span<Walkability>
{
    return std::span<Walkability>{m_walkability};
}

auto Region::get_walkability() const -> std::span<const Walkability>
{
    return std::span<const Walkability>{m_walkability};
}

auto Region::get_walkability_sample(const int i, const int j) const -> Walkability
{
    return m_walkability[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)];
}

void Region::set_walkability_sample(const int i, const int j, const Walkability value)
{
    ERHE_VERIFY(is_valid_walkability(value));
    m_walkability[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)] = value;
}

auto Region::is_walkability_automatic() const -> bool
{
    return std::all_of(m_walkability.begin(), m_walkability.end(), [](const Walkability value) { return value == Walkability::automatic; });
}

auto Region::get_color_storage() -> std::span<Color_sample>
{
    return std::span<Color_sample>{m_color};
}

auto Region::get_color() const -> std::span<const Color_sample>
{
    return std::span<const Color_sample>{m_color};
}

auto Region::get_color_sample(const int i, const int j) const -> Color_sample
{
    return m_color[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)];
}

void Region::set_color_sample(const int i, const int j, const Color_sample sample)
{
    m_color[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)] = sample;
}

auto Region::is_color_neutral() const -> bool
{
    return std::all_of(m_color.begin(), m_color.end(), [](const Color_sample sample) { return sample.is_neutral(); });
}

auto Region::get_surface_storage() -> std::span<Surface_sample>
{
    return std::span<Surface_sample>{m_surface};
}

auto Region::get_surface() const -> std::span<const Surface_sample>
{
    return std::span<const Surface_sample>{m_surface};
}

auto Region::get_surface_sample(const int i, const int j) const -> Surface_sample
{
    return m_surface[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)];
}

void Region::set_surface_sample(const int i, const int j, const Surface_sample sample)
{
    ERHE_VERIFY(is_canonical_surface_sample(sample));
    m_surface[(static_cast<std::size_t>(j) * static_cast<std::size_t>(m_size)) + static_cast<std::size_t>(i)] = sample;
}

auto Region::is_surface_unpainted() const -> bool
{
    // Unpainted samples are all zero.
    return std::all_of(m_surface.begin(), m_surface.end(), [](const Surface_sample sample) { return sample == Surface_sample{}; });
}

auto make_sample_normal(
    const float  center,
    const float* x_minus,
    const float* x_plus,
    const float* z_minus,
    const float* z_plus,
    const float  sample_spacing
) -> glm::vec3
{
    float dx = 0.0f;
    if ((x_minus != nullptr) && (x_plus != nullptr)) {
        dx = (*x_plus - *x_minus) / (2.0f * sample_spacing);
    } else if (x_plus != nullptr) {
        dx = (*x_plus - center) / sample_spacing;
    } else if (x_minus != nullptr) {
        dx = (center - *x_minus) / sample_spacing;
    }
    float dz = 0.0f;
    if ((z_minus != nullptr) && (z_plus != nullptr)) {
        dz = (*z_plus - *z_minus) / (2.0f * sample_spacing);
    } else if (z_plus != nullptr) {
        dz = (*z_plus - center) / sample_spacing;
    } else if (z_minus != nullptr) {
        dz = (center - *z_minus) / sample_spacing;
    }
    return glm::normalize(glm::vec3{-dx, 1.0f, -dz});
}

Terrain_data::Terrain_data(const float sample_spacing, const int region_size)
    : m_sample_spacing{sample_spacing}
    , m_region_size   {region_size}
{
    ERHE_VERIFY(is_valid_sample_spacing(sample_spacing));
    ERHE_VERIFY(is_valid_region_size(region_size));
}

auto Terrain_data::get_sample_spacing() const -> float
{
    return m_sample_spacing;
}

auto Terrain_data::get_region_size() const -> int
{
    return m_region_size;
}

auto Terrain_data::get_region_of_sample(const glm::ivec2 sample) const -> glm::ivec2
{
    return glm::ivec2{floor_div(sample.x, m_region_size), floor_div(sample.y, m_region_size)};
}

auto Terrain_data::get_region_sample_rectangle(const glm::ivec2 region) const -> Sample_rectangle
{
    const glm::ivec2 first = region * m_region_size;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{m_region_size, m_region_size}};
}

auto Terrain_data::get_regions() const -> const Region_map&
{
    return m_regions;
}

auto Terrain_data::get_region_count() const -> std::size_t
{
    return m_regions.size();
}

auto Terrain_data::get_sample_count() const -> std::size_t
{
    const std::size_t per_region = static_cast<std::size_t>(m_region_size) * static_cast<std::size_t>(m_region_size);
    return m_regions.size() * per_region;
}

auto Terrain_data::find_region(const glm::ivec2 region) -> Region*
{
    const Region_map::iterator i = m_regions.find(region);
    return (i != m_regions.end()) ? i->second.get() : nullptr;
}

auto Terrain_data::find_region(const glm::ivec2 region) const -> const Region*
{
    const Region_map::const_iterator i = m_regions.find(region);
    return (i != m_regions.end()) ? i->second.get() : nullptr;
}

auto Terrain_data::add_region(const glm::ivec2 region) -> Region&
{
    const Region_displacements displacements = has_texture_displacements() ? Region_displacements::present : Region_displacements::absent;
    return insert_region(region, std::make_unique<Region>(m_region_size, displacements));
}

auto Terrain_data::insert_region(const glm::ivec2 region, std::unique_ptr<Region> heights) -> Region&
{
    ERHE_VERIFY(heights);
    ERHE_VERIFY(heights->get_size() == m_region_size);
    ERHE_VERIFY(heights->has_texture_displacements() == has_texture_displacements());
    ERHE_VERIFY(!m_regions.contains(region));
    Region& result = *heights;
    m_regions.emplace(region, std::move(heights));
    return result;
}

auto Terrain_data::remove_region(const glm::ivec2 region) -> std::unique_ptr<Region>
{
    const Region_map::iterator i = m_regions.find(region);
    if (i == m_regions.end()) {
        return {};
    }
    std::unique_ptr<Region> result = std::move(i->second);
    m_regions.erase(i);
    return result;
}

template <typename Sample, typename Self, typename Get_span>
auto Terrain_data::find_sample_in(Self& self, const glm::ivec2 sample, Get_span get_span) -> Sample*
{
    using Region_pointer = std::conditional_t<std::is_const_v<Sample>, const Region*, Region*>;
    const glm::ivec2     region_coordinate = self.get_region_of_sample(sample);
    const Region_pointer region            = self.find_region(region_coordinate);
    if (region == nullptr) {
        return nullptr;
    }
    const int         size  = self.m_region_size;
    const glm::ivec2  local = sample - (region_coordinate * size);
    const std::size_t index = (static_cast<std::size_t>(local.y) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(local.x);
    return &get_span(*region)[index];
}

auto Terrain_data::find_sample(const glm::ivec2 sample) const -> const float*
{
    return find_sample_in<const float>(*this, sample, [](const Region& region) { return region.get_heights(); });
}

auto Terrain_data::find_sample(const glm::ivec2 sample) -> float*
{
    return find_sample_in<float>(*this, sample, [](Region& region) { return region.get_heights(); });
}

auto Terrain_data::find_surface_sample(const glm::ivec2 sample) const -> const Surface_sample*
{
    return find_sample_in<const Surface_sample>(*this, sample, [](const Region& region) { return region.get_surface(); });
}

auto Terrain_data::set_surface_sample(const glm::ivec2 sample, const Surface_sample value) -> bool
{
    ERHE_VERIFY(is_canonical_surface_sample(value));
    Surface_sample* const target = find_sample_in<Surface_sample>(*this, sample, [](Region& region) { return region.get_surface_storage(); });
    if (target == nullptr) {
        return false;
    }
    *target = value;
    return true;
}

auto Terrain_data::find_walkability_sample(const glm::ivec2 sample) const -> const Walkability*
{
    return find_sample_in<const Walkability>(*this, sample, [](const Region& region) { return region.get_walkability(); });
}

auto Terrain_data::set_walkability_sample(const glm::ivec2 sample, const Walkability value) -> bool
{
    ERHE_VERIFY(is_valid_walkability(value));
    Walkability* const target = find_sample_in<Walkability>(*this, sample, [](Region& region) { return region.get_walkability_storage(); });
    if (target == nullptr) {
        return false;
    }
    *target = value;
    return true;
}

auto Terrain_data::find_color_sample(const glm::ivec2 sample) const -> const Color_sample*
{
    return find_sample_in<const Color_sample>(*this, sample, [](const Region& region) { return region.get_color(); });
}

auto Terrain_data::set_color_sample(const glm::ivec2 sample, const Color_sample value) -> bool
{
    Color_sample* const target = find_sample_in<Color_sample>(*this, sample, [](Region& region) { return region.get_color_storage(); });
    if (target == nullptr) {
        return false;
    }
    *target = value;
    return true;
}

auto Terrain_data::is_allocated(const glm::ivec2 sample) const -> bool
{
    return find_region(get_region_of_sample(sample)) != nullptr;
}

auto Terrain_data::has_quad(const glm::ivec2 quad) const -> bool
{
    return
        is_allocated(quad) &&
        is_allocated(quad + glm::ivec2{1, 0}) &&
        is_allocated(quad + glm::ivec2{0, 1}) &&
        is_allocated(quad + glm::ivec2{1, 1});
}

void Terrain_data::get_overlapping_regions(const Sample_rectangle& samples, std::vector<glm::ivec2>& out_regions) const
{
    out_regions.clear();
    for_each_region_overlap(
        samples,
        [&](const glm::ivec2 region_coordinate, const Sample_rectangle&) {
            out_regions.push_back(region_coordinate);
        }
    );
}

auto Terrain_data::get_allocated_bounds() const -> Sample_rectangle
{
    Sample_rectangle bounds{};
    for (const Region_map::value_type& entry : m_regions) {
        bounds.include(get_region_sample_rectangle(entry.first));
    }
    return bounds;
}

auto Terrain_data::get_sample_normal(const glm::ivec2 sample) const -> glm::vec3
{
    const float* const center = find_sample(sample);
    ERHE_VERIFY(center != nullptr);
    return make_sample_normal(
        *center,
        find_sample(sample + glm::ivec2{-1,  0}),
        find_sample(sample + glm::ivec2{ 1,  0}),
        find_sample(sample + glm::ivec2{ 0, -1}),
        find_sample(sample + glm::ivec2{ 0,  1}),
        m_sample_spacing
    );
}

auto Terrain_data::locate_quad(const glm::vec2 position) const -> std::optional<Quad_location>
{
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        return {};
    }
    const float spacing = m_sample_spacing;
    const float fx      = position.x / spacing;
    const float fz      = position.y / spacing;
    const float fi      = std::floor(fx);
    const float fj      = std::floor(fz);
    if ((std::fabs(fi) > 1.0e9f) || (std::fabs(fj) > 1.0e9f)) {
        return {};
    }
    const glm::ivec2 base{static_cast<int>(fi), static_cast<int>(fj)};
    const float      u0 = fx - fi;
    const float      v0 = fz - fj;

    // A position on the far edge of the allocated area belongs to the quad before it.
    const std::array<glm::ivec2, 4> offsets{glm::ivec2{0, 0}, glm::ivec2{-1, 0}, glm::ivec2{0, -1}, glm::ivec2{-1, -1}};
    for (const glm::ivec2 offset : offsets) {
        if ((offset.x != 0) && (u0 != 0.0f)) {
            continue;
        }
        if ((offset.y != 0) && (v0 != 0.0f)) {
            continue;
        }
        const glm::ivec2 quad = base + offset;
        if (!has_quad(quad)) {
            continue;
        }
        const float u = (offset.x != 0) ? 1.0f : u0;
        const float v = (offset.y != 0) ? 1.0f : v0;
        Quad_location out{.quad = quad};
        if (v >= u) {
            // Triangle 00, 01, 11
            out.weights = glm::vec4{1.0f - v, 0.0f, v - u, u};
        } else {
            // Triangle 00, 11, 10
            out.weights = glm::vec4{1.0f - u, u - v, 0.0f, v};
        }
        return out;
    }
    return {};
}

namespace {

const std::array<glm::ivec2, 4> c_quad_corners{glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}};

}

auto Terrain_data::get_height(const glm::vec2 position) const -> std::optional<float>
{
    const std::optional<Quad_location> located = locate_quad(position);
    if (!located.has_value()) {
        return {};
    }
    const Quad_location& location = located.value();
    float height = 0.0f;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const float weight = location.weights[static_cast<glm::length_t>(corner)];
        if (weight == 0.0f) {
            continue;
        }
        const float term = weight * *find_sample(location.quad + c_quad_corners[corner]);
        height = height + term;
    }
    return height;
}

auto Terrain_data::get_normal(const glm::vec2 position) const -> std::optional<glm::vec3>
{
    const std::optional<Quad_location> located = locate_quad(position);
    if (!located.has_value()) {
        return {};
    }
    const Quad_location& location = located.value();
    glm::vec3 normal{0.0f};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const float weight = location.weights[static_cast<glm::length_t>(corner)];
        if (weight == 0.0f) {
            continue;
        }
        normal += weight * get_sample_normal(location.quad + c_quad_corners[corner]);
    }
    return glm::normalize(normal);
}

auto Terrain_data::get_height_range(float& out_min, float& out_max) const -> bool
{
    if (m_regions.empty()) {
        return false;
    }
    float lowest  = std::numeric_limits<float>::max();
    float highest = std::numeric_limits<float>::lowest();
    for (const Region_map::value_type& entry : m_regions) {
        for (const float height : entry.second->get_heights()) {
            lowest  = std::min(lowest, height);
            highest = std::max(highest, height);
        }
    }
    out_min = lowest;
    out_max = highest;
    return true;
}

auto Terrain_data::hash_heights() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    for (const Region_map::value_type& entry : m_regions) {
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.x)));
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.y)));
        const std::span<const float> heights = entry.second->get_heights();
        if constexpr (std::endian::native == std::endian::little) {
            hasher.update(std::as_bytes(heights));
        } else {
            std::array<std::byte, 1024> block{};
            std::size_t                 fill = 0;
            for (const float height : heights) {
                const std::uint32_t bits = std::bit_cast<std::uint32_t>(height);
                for (std::size_t b = 0; b < 4; ++b) {
                    block[fill + b] = static_cast<std::byte>((bits >> (8 * b)) & 0xffu);
                }
                fill += 4;
                if (fill == block.size()) {
                    hasher.update(std::span<const std::byte>{block.data(), fill});
                    fill = 0;
                }
            }
            hasher.update(std::span<const std::byte>{block.data(), fill});
        }
    }
    return hasher.finish();
}

auto Terrain_data::hash_surface() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    for (const Region_map::value_type& entry : m_regions) {
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.x)));
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.y)));
        // Four single byte fields: the same bytes on every byte order.
        hasher.update(std::as_bytes(entry.second->get_surface()));
    }
    return hasher.finish();
}

auto Terrain_data::hash_walkability() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    for (const Region_map::value_type& entry : m_regions) {
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.x)));
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.y)));
        hasher.update(std::as_bytes(entry.second->get_walkability()));
    }
    return hasher.finish();
}

auto Terrain_data::hash_color() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    for (const Region_map::value_type& entry : m_regions) {
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.x)));
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.y)));
        // Four single byte fields (red, green, blue, wetness): the same bytes on every byte order.
        hasher.update(std::as_bytes(entry.second->get_color()));
    }
    return hasher.finish();
}

template <typename Visit>
void Terrain_data::for_each_region_overlap(const Sample_rectangle& rectangle, Visit&& visit) const
{
    if (rectangle.is_empty()) {
        return;
    }
    const glm::ivec2 first_region = get_region_of_sample(rectangle.min);
    const glm::ivec2 last_region  = get_region_of_sample(rectangle.max - glm::ivec2{1, 1});
    for (int ry = first_region.y; ry <= last_region.y; ++ry) {
        for (int rx = first_region.x; rx <= last_region.x; ++rx) {
            const glm::ivec2    region_coordinate{rx, ry};
            const Region* const region = find_region(region_coordinate);
            if (region == nullptr) {
                continue;
            }
            visit(region_coordinate, rectangle.intersect(get_region_sample_rectangle(region_coordinate)));
        }
    }
}

namespace {

auto row_index(const glm::ivec2 sample, const Sample_rectangle& layout) -> std::size_t
{
    return
        (static_cast<std::size_t>(sample.y - layout.min.y) * static_cast<std::size_t>(layout.width())) +
        static_cast<std::size_t>(sample.x - layout.min.x);
}

}

void Terrain_data::gather_heights(
    const Sample_rectangle&    rectangle,
    std::vector<float>&        out_heights,
    std::vector<std::uint8_t>& out_valid
) const
{
    const std::size_t count = static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height());
    out_heights.assign(count, 0.0f);
    out_valid.assign(count, 0);
    read_heights(rectangle, std::span<float>{out_heights});
    for_each_region_overlap(
        rectangle,
        [&](const glm::ivec2, const Sample_rectangle& overlap) {
            for (int j = overlap.min.y; j < overlap.max.y; ++j) {
                std::memset(&out_valid[row_index(glm::ivec2{overlap.min.x, j}, rectangle)], 1, static_cast<std::size_t>(overlap.width()));
            }
        }
    );
}

template <typename Sample, typename Get_span>
void Terrain_data::read_samples(const Sample_rectangle& rectangle, const std::span<Sample> out, Get_span get_span) const
{
    ERHE_VERIFY(out.size() >= (static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height())));
    for_each_region_overlap(
        rectangle,
        [&](const glm::ivec2 region_coordinate, const Sample_rectangle& overlap) {
            const Sample_rectangle        region_layout = get_region_sample_rectangle(region_coordinate);
            const std::span<const Sample> samples       = get_span(*find_region(region_coordinate));
            for (int j = overlap.min.y; j < overlap.max.y; ++j) {
                const glm::ivec2 row_first{overlap.min.x, j};
                std::memcpy(&out[row_index(row_first, rectangle)], &samples[row_index(row_first, region_layout)], static_cast<std::size_t>(overlap.width()) * sizeof(Sample));
            }
        }
    );
}

template <typename Sample, typename Get_span>
void Terrain_data::write_samples(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, const std::span<const Sample> source, Get_span get_span)
{
    ERHE_VERIFY(source.size() >= (static_cast<std::size_t>(source_rectangle.width()) * static_cast<std::size_t>(source_rectangle.height())));
    const Sample_rectangle clipped = target.intersect(source_rectangle);
    for_each_region_overlap(
        clipped,
        [&](const glm::ivec2 region_coordinate, const Sample_rectangle& overlap) {
            const Sample_rectangle  region_layout = get_region_sample_rectangle(region_coordinate);
            const std::span<Sample> samples       = get_span(*find_region(region_coordinate));
            for (int j = overlap.min.y; j < overlap.max.y; ++j) {
                const glm::ivec2 row_first{overlap.min.x, j};
                std::memcpy(&samples[row_index(row_first, region_layout)], &source[row_index(row_first, source_rectangle)], static_cast<std::size_t>(overlap.width()) * sizeof(Sample));
            }
        }
    );
}

void Terrain_data::read_heights(const Sample_rectangle& rectangle, const std::span<float> out) const
{
    read_samples<float>(rectangle, out, [](const Region& region) { return region.get_heights(); });
}

void Terrain_data::write_heights(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, const std::span<const float> source)
{
    write_samples<float>(target, source_rectangle, source, [](Region& region) { return region.get_heights(); });
}

void Terrain_data::gather_surface(const Sample_rectangle& rectangle, std::vector<Surface_sample>& out_samples) const
{
    const std::size_t count = static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height());
    out_samples.assign(count, Surface_sample{});
    read_surface(rectangle, std::span<Surface_sample>{out_samples});
}

void Terrain_data::read_surface(const Sample_rectangle& rectangle, const std::span<Surface_sample> out) const
{
    read_samples<Surface_sample>(rectangle, out, [](const Region& region) { return region.get_surface(); });
}

void Terrain_data::write_surface(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, const std::span<const Surface_sample> source)
{
    const Sample_rectangle clipped = target.intersect(source_rectangle);
    for (int j = clipped.min.y; j < clipped.max.y; ++j) {
        for (int i = clipped.min.x; i < clipped.max.x; ++i) {
            ERHE_VERIFY(is_canonical_surface_sample(source[row_index(glm::ivec2{i, j}, source_rectangle)]));
        }
    }
    write_samples<Surface_sample>(target, source_rectangle, source, [](Region& region) { return region.get_surface_storage(); });
}

void Terrain_data::gather_walkability(const Sample_rectangle& rectangle, std::vector<Walkability>& out_samples) const
{
    const std::size_t count = static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height());
    out_samples.assign(count, Walkability::automatic);
    read_walkability(rectangle, std::span<Walkability>{out_samples});
}

void Terrain_data::read_walkability(const Sample_rectangle& rectangle, const std::span<Walkability> out) const
{
    read_samples<Walkability>(rectangle, out, [](const Region& region) { return region.get_walkability(); });
}

void Terrain_data::write_walkability(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, const std::span<const Walkability> source)
{
    const Sample_rectangle clipped = target.intersect(source_rectangle);
    for (int j = clipped.min.y; j < clipped.max.y; ++j) {
        for (int i = clipped.min.x; i < clipped.max.x; ++i) {
            ERHE_VERIFY(is_valid_walkability(source[row_index(glm::ivec2{i, j}, source_rectangle)]));
        }
    }
    write_samples<Walkability>(target, source_rectangle, source, [](Region& region) { return region.get_walkability_storage(); });
}

void Terrain_data::gather_color(const Sample_rectangle& rectangle, std::vector<Color_sample>& out_samples) const
{
    const std::size_t count = static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height());
    out_samples.assign(count, Color_sample{});
    read_color(rectangle, std::span<Color_sample>{out_samples});
}

void Terrain_data::read_color(const Sample_rectangle& rectangle, const std::span<Color_sample> out) const
{
    read_samples<Color_sample>(rectangle, out, [](const Region& region) { return region.get_color(); });
}

void Terrain_data::write_color(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, const std::span<const Color_sample> source)
{
    write_samples<Color_sample>(target, source_rectangle, source, [](Region& region) { return region.get_color_storage(); });
}

auto Terrain_data::has_texture_displacements() const -> bool
{
    return m_texture_map.has_value();
}

auto Terrain_data::get_texture_map_record() const -> const std::optional<Texture_map_record>&
{
    return m_texture_map;
}

void Terrain_data::set_texture_map_freshness(const Texture_map_freshness freshness)
{
    ERHE_VERIFY(m_texture_map.has_value());
    m_texture_map->freshness = freshness;
}

void Terrain_data::swap_texture_displacements(Texture_displacements& other)
{
    const std::size_t sample_count = static_cast<std::size_t>(m_region_size) * static_cast<std::size_t>(m_region_size);
    if (other.record.has_value()) {
        ERHE_VERIFY(other.regions.size() == m_regions.size());
        for (const Region_map::value_type& entry : m_regions) {
            const Texture_displacement_map::const_iterator i = other.regions.find(entry.first);
            ERHE_VERIFY(i != other.regions.end());
            ERHE_VERIFY(i->second.size() == sample_count);
        }
    } else {
        ERHE_VERIFY(other.regions.empty());
    }
    const bool had_displacements = m_texture_map.has_value();
    std::swap(m_texture_map, other.record);
    for (Region_map::value_type& entry : m_regions) {
        // operator[] makes the entry when `other` held none, and the swap leaves it empty then.
        std::swap(entry.second->m_texture_displacements, other.regions[entry.first]);
    }
    if (!had_displacements) {
        other.regions.clear();
    }
}

auto Terrain_data::find_texture_displacement(const glm::ivec2 sample) const -> const glm::vec2*
{
    if (!has_texture_displacements()) {
        return nullptr;
    }
    return find_sample_in<const glm::vec2>(*this, sample, [](const Region& region) { return region.get_texture_displacements(); });
}

void Terrain_data::gather_texture_displacements(const Sample_rectangle& rectangle, std::vector<glm::vec2>& out) const
{
    const std::size_t count = static_cast<std::size_t>(rectangle.width()) * static_cast<std::size_t>(rectangle.height());
    out.assign(count, glm::vec2{0.0f, 0.0f});
    if (!has_texture_displacements()) {
        return;
    }
    read_samples<glm::vec2>(rectangle, std::span<glm::vec2>{out}, [](const Region& region) { return region.get_texture_displacements(); });
}

auto Terrain_data::hash_texture_displacements() const -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    for (const Region_map::value_type& entry : m_regions) {
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.x)));
        hasher.update_u64_le(static_cast<std::uint64_t>(static_cast<std::int64_t>(entry.first.y)));
        const std::span<const glm::vec2> displacements = entry.second->get_texture_displacements();
        if constexpr (std::endian::native == std::endian::little) {
            hasher.update(std::as_bytes(displacements));
        } else {
            std::array<std::byte, 1024> block{};
            std::size_t                 fill = 0;
            for (const glm::vec2 displacement : displacements) {
                for (const float component : {displacement.x, displacement.y}) {
                    const std::uint32_t bits = std::bit_cast<std::uint32_t>(component);
                    for (std::size_t b = 0; b < 4; ++b) {
                        block[fill + b] = static_cast<std::byte>((bits >> (8 * b)) & 0xffu);
                    }
                    fill += 4;
                }
                if (fill == block.size()) {
                    hasher.update(std::span<const std::byte>{block.data(), fill});
                    fill = 0;
                }
            }
            hasher.update(std::span<const std::byte>{block.data(), fill});
        }
    }
    return hasher.finish();
}

}
