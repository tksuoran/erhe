#include "erhe_graphics/image_encoder.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <astcenc.h>
#include <encoder/basisu_bc15_spmd.h>
#include <encoder/basisu_bc7e_scalar.h>
#include <encoder/basisu_resampler.h>
#include <encoder/basisu_resampler_filters.h>
#include <lancir.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace erhe::graphics {

namespace {

[[nodiscard]] auto srgb_to_linear_table() -> const std::array<float, 256>&
{
    static const std::array<float, 256> table = []() {
        std::array<float, 256> result{};
        for (std::size_t i = 0; i < 256; ++i) {
            const float c = static_cast<float>(i) / 255.0f;
            result[i] = (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return result;
    }();
    return table;
}

constexpr std::size_t linear_to_srgb_table_size = 4096;

[[nodiscard]] auto linear_to_srgb_table() -> const std::array<std::uint8_t, linear_to_srgb_table_size>&
{
    static const std::array<std::uint8_t, linear_to_srgb_table_size> table = []() {
        std::array<std::uint8_t, linear_to_srgb_table_size> result{};
        for (std::size_t i = 0; i < linear_to_srgb_table_size; ++i) {
            const float l = static_cast<float>(i) / static_cast<float>(linear_to_srgb_table_size - 1);
            const float c = (l <= 0.0031308f) ? (l * 12.92f) : ((1.055f * std::pow(l, 1.0f / 2.4f)) - 0.055f);
            result[i] = static_cast<std::uint8_t>(std::clamp(std::lround(c * 255.0f), 0L, 255L));
        }
        return result;
    }();
    return table;
}

[[nodiscard]] auto to_boundary_op(const Mip_edge edge) -> basisu::Resampler::Boundary_Op
{
    switch (edge) {
        case Mip_edge::wrap:   return basisu::Resampler::BOUNDARY_WRAP;
        case Mip_edge::mirror: return basisu::Resampler::BOUNDARY_REFLECT;
        case Mip_edge::clamp:
        default:               return basisu::Resampler::BOUNDARY_CLAMP;
    }
}

// The source texel an index past an edge reads, per Mip_edge; a level smaller
// than the Lanczos margin is read several times over.
[[nodiscard]] auto edge_index(const int index, const int size, const Mip_edge edge) -> int
{
    if ((index >= 0) && (index < size)) {
        return index;
    }
    switch (edge) {
        case Mip_edge::wrap: {
            const int wrapped = index % size;
            return (wrapped < 0) ? (wrapped + size) : wrapped;
        }
        case Mip_edge::mirror: {
            const int period    = 2 * size;
            const int remainder = index % period;
            const int reflected = (remainder < 0) ? (remainder + period) : remainder;
            return (reflected < size) ? reflected : ((period - 1) - reflected);
        }
        case Mip_edge::clamp:
        default: return std::clamp(index, 0, size - 1);
    }
}

// The parameters are user settings: the ranges the filters are defined over.
[[nodiscard]] auto get_lobes(const Mip_filtering& filtering) -> double
{
    return static_cast<double>(std::clamp(filtering.lobes, 2.0f, 4.0f));
}

[[nodiscard]] auto get_kaiser_alpha(const Mip_filtering& filtering) -> double
{
    return static_cast<double>(std::clamp(filtering.kaiser_alpha, 0.0f, 16.0f));
}

[[nodiscard]] auto sinc(const double x) -> double
{
    if (std::abs(x) < 1.0e-12) {
        return 1.0;
    }
    const double pi_x = 3.141592653589793 * x;
    return std::sin(pi_x) / pi_x;
}

// Modified Bessel function of the first kind of order zero, by its power series.
[[nodiscard]] auto bessel_i0(const double x) -> double
{
    const double quarter_square = 0.25 * x * x;
    double       term           = 1.0;
    double       sum            = 1.0;
    for (int i = 1; i < 64; ++i) {
        term *= quarter_square / (static_cast<double>(i) * static_cast<double>(i));
        sum  += term;
        if (term < (1.0e-17 * sum)) {
            break;
        }
    }
    return sum;
}

[[nodiscard]] auto kaiser_weight(const double x, const double lobes, const double alpha) -> double
{
    if (std::abs(x) >= lobes) {
        return 0.0;
    }
    const double t = x / lobes;
    return sinc(x) * (bessel_i0(alpha * std::sqrt(1.0 - (t * t))) / bessel_i0(alpha));
}

[[nodiscard]] auto mitchell_weight(const double x) -> double
{
    constexpr double b = 1.0 / 3.0;
    constexpr double c = 1.0 / 3.0;
    const double     t = std::abs(x);
    if (t < 1.0) {
        return (((12.0 - (9.0 * b) - (6.0 * c)) * (t * t * t)) + ((-18.0 + (12.0 * b) + (6.0 * c)) * (t * t)) + (6.0 - (2.0 * b))) / 6.0;
    }
    if (t < 2.0) {
        return (((-b - (6.0 * c)) * (t * t * t)) + (((6.0 * b) + (30.0 * c)) * (t * t)) + ((-(12.0 * b) - (48.0 * c)) * t) + ((8.0 * b) + (24.0 * c))) / 6.0;
    }
    return 0.0;
}

[[nodiscard]] auto kernel_weight(const Mip_filter filter, const double x, const double lobes, const double alpha) -> double
{
    return (filter == Mip_filter::kaiser) ? kaiser_weight(x, lobes, alpha) : mitchell_weight(x);
}

[[nodiscard]] auto kernel_support(const Mip_filter filter, const double lobes) -> double
{
    return (filter == Mip_filter::kaiser) ? lobes : 2.0;
}

// The source texels and weights of every destination texel of one axis: the
// kernel stretched by the reduction factor, normalized to sum one per texel.
class Kernel_axis
{
public:
    void build(const int src_size, const int dst_size, const Mip_edge edge, const Mip_filtering& filtering)
    {
        m_offset.clear();
        m_source_index.clear();
        m_weight.clear();
        const double lobes   = get_lobes(filtering);
        const double alpha   = get_kaiser_alpha(filtering);
        const double scale   = static_cast<double>(src_size) / static_cast<double>(dst_size);
        const double reach   = kernel_support(filtering.filter, lobes) * scale;
        for (int i = 0; i < dst_size; ++i) {
            m_offset.push_back(static_cast<int>(m_weight.size()));
            const double center = ((static_cast<double>(i) + 0.5) * scale) - 0.5;
            const int    first  = static_cast<int>(std::ceil (center - reach));
            const int    last   = static_cast<int>(std::floor(center + reach));
            const std::size_t tap_begin = m_weight.size();
            double            sum       = 0.0;
            for (int j = first; j <= last; ++j) {
                const double weight = kernel_weight(filtering.filter, (static_cast<double>(j) - center) / scale, lobes, alpha);
                if (weight == 0.0) {
                    continue;
                }
                m_source_index.push_back(edge_index(j, src_size, edge));
                m_weight.push_back(static_cast<float>(weight));
                sum += weight;
            }
            ERHE_VERIFY(sum > 0.0);
            const float normalization = static_cast<float>(1.0 / sum);
            for (std::size_t tap = tap_begin, end = m_weight.size(); tap < end; ++tap) {
                m_weight[tap] *= normalization;
            }
        }
        m_offset.push_back(static_cast<int>(m_weight.size()));
    }

    [[nodiscard]] auto get_first_tap(const int i) const -> int { return m_offset[static_cast<std::size_t>(i)]; }
    [[nodiscard]] auto get_tap_end  (const int i) const -> int { return m_offset[static_cast<std::size_t>(i) + 1]; }
    [[nodiscard]] auto get_source_index(const int tap) const -> int   { return m_source_index[static_cast<std::size_t>(tap)]; }
    [[nodiscard]] auto get_weight      (const int tap) const -> float { return m_weight      [static_cast<std::size_t>(tap)]; }

private:
    std::vector<int>   m_offset;       // dst_size + 1 entries into the taps
    std::vector<int>   m_source_index;
    std::vector<float> m_weight;
};

[[nodiscard]] auto get_box_resample_filter() -> const basisu::resample_filter&
{
    const int index = basisu::find_resample_filter("box");
    ERHE_VERIFY(index >= 0);
    return basisu::g_resample_filters[index];
}

// n = 2 v - 1 of a texel's RGB, normalized; false below 2 / 255, where the direction is noise.
[[nodiscard]] auto decode_unit_vector(const float* texel, std::array<float, 3>& n) -> bool
{
    n = {(2.0f * texel[0]) - 1.0f, (2.0f * texel[1]) - 1.0f, (2.0f * texel[2]) - 1.0f};
    const float length = std::sqrt((n[0] * n[0]) + (n[1] * n[1]) + (n[2] * n[2]));
    if (length < (2.0f / 255.0f)) {
        return false;
    }
    n = {n[0] / length, n[1] / length, n[2] / length};
    return true;
}

class Contributor_list
{
public:
    Contributor_list(const int src_size, const int dst_size, const Mip_edge edge)
    {
        const basisu::resample_filter& resample_filter = get_box_resample_filter();
        m_list = basisu::Resampler::make_clist(src_size, dst_size, to_boundary_op(edge), resample_filter.func, resample_filter.support, 1.0f, 0.0f);
        ERHE_VERIFY(m_list != nullptr);
    }
    ~Contributor_list() noexcept
    {
        basisu::Resampler::free_clist(m_list);
    }
    Contributor_list(const Contributor_list&) = delete;
    auto operator=(const Contributor_list&) -> Contributor_list& = delete;

    [[nodiscard]] auto operator[](const int i) const -> const basisu::Resampler::Contrib_List& { return m_list[i]; }

private:
    basisu::Resampler::Contrib_List* m_list{nullptr};
};

// The levels of an RGBA8 image, one at a time: kept in float (linear light for
// sRGB RGB), so a level is resampled from the one above without requantizing.
class Mip_resampler
{
public:
    // A float level 0 used as is: the box chain of the vectors of a widening.
    Mip_resampler(std::vector<float>&& level_0, const int width, const int height, const Mip_filtering& filtering)
        : m_width    {width}
        , m_height   {height}
        , m_srgb     {false}
        , m_filtering{filtering}
        , m_level    {std::move(level_0)}
    {
    }

    Mip_resampler(
        const std::span<const std::uint8_t> level_0,
        const int                           width,
        const int                           height,
        const bool                          srgb,
        const Mip_filtering&                filtering,
        const Mip_roughness_widening&       widening = {}
    )
        : m_width    {width}
        , m_height   {height}
        , m_srgb     {srgb}
        , m_filtering{filtering}
    {
        if ((!widening.unit_vectors.empty()) && (widening.strength > 0.0f) && (widening.roughness_factor > 0.0f)) {
            ERHE_VERIFY(!srgb);
            ERHE_VERIFY(widening.unit_vectors.size() == (static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4));
            ERHE_VERIFY((widening.channel >= 0) && (widening.channel < 4));
            m_widening = widening;
            std::vector<float> normals(widening.unit_vectors.size());
            for (std::size_t i = 0, end = normals.size(); i < end; i += 4) {
                float n[3];
                for (std::size_t c = 0; c < 3; ++c) {
                    n[c] = ((2.0f * static_cast<float>(widening.unit_vectors[i + c])) / 255.0f) - 1.0f;
                }
                n[0] *= widening.vector_xy_scale;
                n[1] *= widening.vector_xy_scale;
                const float length = std::sqrt((n[0] * n[0]) + (n[1] * n[1]) + (n[2] * n[2]));
                if (length < 1.0e-6f) {
                    n[0] = 0.0f; n[1] = 0.0f; n[2] = 1.0f;
                } else {
                    for (float& value : n) {
                        value /= length;
                    }
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    normals[i + c] = (0.5f * n[c]) + 0.5f;
                }
                normals[i + 3] = 1.0f;
            }
            Mip_filtering box_filtering{};
            box_filtering.edge_u = filtering.edge_u;
            box_filtering.edge_v = filtering.edge_v;
            m_vector_chain = std::make_unique<Mip_resampler>(std::move(normals), width, height, box_filtering);
        }

        const std::array<float, 256>& to_linear = srgb_to_linear_table();
        const std::size_t value_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
        m_level.resize(value_count);
        for (std::size_t i = 0; i < value_count; ++i) {
            const bool decode = srgb && ((i % 4) != 3);
            m_level[i] = decode ? to_linear[level_0[i]] : (static_cast<float>(level_0[i]) / 255.0f);
        }
        if (filtering.content != Mip_content::color) {
            ERHE_VERIFY(!srgb);
            for (std::size_t i = 0; i < value_count; i += 4) {
                std::array<float, 3> n;
                if (!decode_unit_vector(&m_level[i], n)) {
                    n = {0.0f, 0.0f, 1.0f};
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    m_level[i + c] = (0.5f * n[c]) + 0.5f;
                }
            }
        }
    }

    [[nodiscard]] auto get_width () const -> int { return m_width; }
    [[nodiscard]] auto get_height() const -> int { return m_height; }

    // To max(1, size / 2) on both axes.
    void next_level()
    {
        const int dst_width  = std::max(1, m_width  / 2);
        const int dst_height = std::max(1, m_height / 2);
        switch (m_filtering.filter) {
            case Mip_filter::lanczos:  next_level_lanczos(dst_width, dst_height); break;
            case Mip_filter::kaiser:
            case Mip_filter::mitchell: next_level_kernel (dst_width, dst_height); break;
            case Mip_filter::box:
            default:                   next_level_box    (dst_width, dst_height); break;
        }
        m_width  = dst_width;
        m_height = dst_height;
        ++m_level_index;
        if (m_vector_chain) {
            m_vector_chain->next_level();
        }
    }

    void write_rgba8(std::vector<std::uint8_t>& out) const
    {
        const std::array<std::uint8_t, linear_to_srgb_table_size>& to_srgb = linear_to_srgb_table();
        out.resize(m_level.size());
        if (m_filtering.content != Mip_content::color) {
            write_unit_vectors_rgba8(out);
        } else {
            for (std::size_t i = 0, end = m_level.size(); i < end; ++i) {
                const float value = m_level[i];
                if (m_srgb && ((i % 4) != 3)) {
                    const std::size_t index = static_cast<std::size_t>(std::lround(value * static_cast<float>(linear_to_srgb_table_size - 1)));
                    out[i] = to_srgb[std::min(index, linear_to_srgb_table_size - 1)];
                } else {
                    out[i] = static_cast<std::uint8_t>(std::clamp(std::lround(value * 255.0f), 0L, 255L));
                }
            }
        }
        widen_roughness(out);
    }

private:
    // Float rounding leaves the mean of equal normals up to 1.8e-7 short; two 8-bit normals one code apart, 7.7e-6.
    static constexpr float c_no_spread = 1.0e-6f;

    // The source's level 0 keeps its bytes; a byte only grows, and only where something is added.
    void widen_roughness(std::vector<std::uint8_t>& out) const
    {
        if ((!m_vector_chain) || (m_level_index == 0)) {
            return;
        }
        const float                factor  = m_widening.roughness_factor;
        const std::size_t          channel = static_cast<std::size_t>(m_widening.channel);
        const std::vector<float>& means   = m_vector_chain->m_level;
        for (std::size_t i = 0, end = m_level.size(); i < end; i += 4) {
            const float mx = (2.0f * means[i    ]) - 1.0f;
            const float my = (2.0f * means[i + 1]) - 1.0f;
            const float mz = (2.0f * means[i + 2]) - 1.0f;
            const float r  = std::clamp(std::sqrt((mx * mx) + (my * my) + (mz * mz)), 0.0f, 1.0f);
            if ((1.0f - r) < c_no_spread) {
                continue;
            }
            float added = 0.0f; // strength / kappa
            if (r <= 0.0f) {
                added = std::numeric_limits<float>::infinity();
            } else {
                const float inverse_kappa = (1.0f - (r * r)) / ((3.0f * r) - (r * r * r));
                added = m_widening.strength * inverse_kappa;
            }
            const float g       = m_level[i + channel];
            const float alpha   = (factor * g) * (factor * g);
            const float alpha_p = std::min(1.0f, std::sqrt((alpha * alpha) + added));
            const float g_p     = std::min(1.0f, std::sqrt(alpha_p) / factor);
            const std::uint8_t code = static_cast<std::uint8_t>(std::clamp(std::lround(g_p * 255.0f), 0L, 255L));
            out[i + channel] = std::max(out[i + channel], code);
        }
    }

    static auto to_code(const float n) -> std::uint8_t
    {
        return static_cast<std::uint8_t>(std::clamp(std::lround(((0.5f * n) + 0.5f) * 255.0f), 0L, 255L));
    }

    // Alpha is not a vector component: it is encoded as in the color path.
    static auto alpha_code(const float value) -> std::uint8_t
    {
        return static_cast<std::uint8_t>(std::clamp(std::lround(value * 255.0f), 0L, 255L));
    }

    void write_unit_vectors_rgba8(std::vector<std::uint8_t>& out) const
    {
        const bool xy_only = (m_filtering.content == Mip_content::unit_vector_xy);
        for (std::size_t i = 0, end = m_level.size(); i < end; i += 4) {
            std::array<float, 3> n;
            if (!decode_unit_vector(&m_level[i], n)) {
                // the flat normal (128, 128, 255)
                out[i] = 128; out[i + 1] = 128; out[i + 2] = xy_only ? 0 : 255;
                out[i + 3] = xy_only ? 255 : alpha_code(m_level[i + 3]);
                continue;
            }
            if (xy_only) {
                if (n[2] < 0.0f) {
                    const float xy_length = std::sqrt((n[0] * n[0]) + (n[1] * n[1]));
                    n = (xy_length < 1.0e-6f) ? std::array<float, 3>{0.0f, 0.0f, 1.0f} : std::array<float, 3>{n[0] / xy_length, n[1] / xy_length, 0.0f};
                }
                out[i] = to_code(n[0]); out[i + 1] = to_code(n[1]); out[i + 2] = 0; out[i + 3] = 255;
            } else {
                out[i] = to_code(n[0]); out[i + 1] = to_code(n[1]); out[i + 2] = to_code(n[2]);
                out[i + 3] = alpha_code(m_level[i + 3]);
            }
        }
    }

    void next_level_box(const int dst_width, const int dst_height)
    {
        const Contributor_list columns{m_width,  dst_width,  m_filtering.edge_u};
        const Contributor_list rows   {m_height, dst_height, m_filtering.edge_v};

        // Horizontal pass: m_height rows of dst_width texels.
        m_scratch.assign(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(m_height) * 4, 0.0f);
        for (int y = 0; y < m_height; ++y) {
            const float* src_row = &m_level  [static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width)  * 4];
            float*       dst_row = &m_scratch[static_cast<std::size_t>(y) * static_cast<std::size_t>(dst_width) * 4];
            for (int x = 0; x < dst_width; ++x) {
                const basisu::Resampler::Contrib_List& contributors = columns[x];
                float* out = &dst_row[static_cast<std::size_t>(x) * 4];
                for (int k = 0; k < contributors.n; ++k) {
                    const float  weight = contributors.p[k].weight;
                    const float* in     = &src_row[static_cast<std::size_t>(contributors.p[k].pixel) * 4];
                    for (int c = 0; c < 4; ++c) {
                        out[c] += weight * in[c];
                    }
                }
            }
        }

        // Vertical pass into the new level, clamped: a sinc filter rings past [0, 1].
        m_level.assign(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height) * 4, 0.0f);
        const std::size_t row_values = static_cast<std::size_t>(dst_width) * 4;
        for (int y = 0; y < dst_height; ++y) {
            const basisu::Resampler::Contrib_List& contributors = rows[y];
            float* dst_row = &m_level[static_cast<std::size_t>(y) * row_values];
            for (int k = 0; k < contributors.n; ++k) {
                const float  weight  = contributors.p[k].weight;
                const float* src_row = &m_scratch[static_cast<std::size_t>(contributors.p[k].pixel) * row_values];
                for (std::size_t i = 0; i < row_values; ++i) {
                    dst_row[i] += weight * src_row[i];
                }
            }
            for (std::size_t i = 0; i < row_values; ++i) {
                dst_row[i] = std::clamp(dst_row[i], 0.0f, 1.0f);
            }
        }
    }

    // Two separable passes over the weight tables, which the resampler keeps.
    void next_level_kernel(const int dst_width, const int dst_height)
    {
        m_kernel_u.build(m_width,  dst_width,  m_filtering.edge_u, m_filtering);
        m_kernel_v.build(m_height, dst_height, m_filtering.edge_v, m_filtering);

        // Horizontal pass: m_height rows of dst_width texels.
        m_scratch.assign(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(m_height) * 4, 0.0f);
        for (int y = 0; y < m_height; ++y) {
            const float* src_row = &m_level  [static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width)   * 4];
            float*       dst_row = &m_scratch[static_cast<std::size_t>(y) * static_cast<std::size_t>(dst_width) * 4];
            for (int x = 0; x < dst_width; ++x) {
                float* out = &dst_row[static_cast<std::size_t>(x) * 4];
                for (int tap = m_kernel_u.get_first_tap(x), end = m_kernel_u.get_tap_end(x); tap < end; ++tap) {
                    const float  weight = m_kernel_u.get_weight(tap);
                    const float* in     = &src_row[static_cast<std::size_t>(m_kernel_u.get_source_index(tap)) * 4];
                    for (int c = 0; c < 4; ++c) {
                        out[c] += weight * in[c];
                    }
                }
            }
        }

        // Vertical pass into the new level, clamped: a sinc lobe rings past [0, 1].
        m_level.assign(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height) * 4, 0.0f);
        const std::size_t row_values = static_cast<std::size_t>(dst_width) * 4;
        for (int y = 0; y < dst_height; ++y) {
            float* dst_row = &m_level[static_cast<std::size_t>(y) * row_values];
            for (int tap = m_kernel_v.get_first_tap(y), end = m_kernel_v.get_tap_end(y); tap < end; ++tap) {
                const float  weight  = m_kernel_v.get_weight(tap);
                const float* src_row = &m_scratch[static_cast<std::size_t>(m_kernel_v.get_source_index(tap)) * row_values];
                for (std::size_t i = 0; i < row_values; ++i) {
                    dst_row[i] += weight * src_row[i];
                }
            }
            for (std::size_t i = 0; i < row_values; ++i) {
                dst_row[i] = std::clamp(dst_row[i], 0.0f, 1.0f);
            }
        }
    }

    // LANCIR replicates the edge texel, so the level is resized from a padded
    // copy whose margin holds what the axis' Mip_edge reads past the edge.
    void next_level_lanczos(const int dst_width, const int dst_height)
    {
        fill_padded();
        const int padded_width  = m_width  + (2 * lanczos_margin);
        const int padded_height = m_height + (2 * lanczos_margin);
        m_next.assign(static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height) * 4, 0.0f);
        avir::CLancIRParams params{};
        params.kx = static_cast<double>(m_width)  / static_cast<double>(dst_width);
        params.ky = static_cast<double>(m_height) / static_cast<double>(dst_height);
        params.ox = static_cast<double>(lanczos_margin); // LANCIR adds the centering half step itself
        params.oy = static_cast<double>(lanczos_margin);
        params.la = get_lobes(m_filtering);
        const int line_count = m_lanczos.resizeImage<float, float>(
            m_scratch.data(), padded_width, padded_height,
            m_next.data(), dst_width, dst_height,
            4, &params
        );
        ERHE_VERIFY(line_count == dst_height);
        for (float& value : m_next) {
            value = std::clamp(value, 0.0f, 1.0f); // a Lanczos lobe overshoots [0, 1]
        }
        m_level.swap(m_next);
    }

    void fill_padded()
    {
        const int padded_width  = m_width  + (2 * lanczos_margin);
        const int padded_height = m_height + (2 * lanczos_margin);
        m_scratch.assign(static_cast<std::size_t>(padded_width) * static_cast<std::size_t>(padded_height) * 4, 0.0f);
        for (int y = 0; y < padded_height; ++y) {
            const int    src_y   = edge_index(y - lanczos_margin, m_height, m_filtering.edge_v);
            const float* src_row = &m_level  [static_cast<std::size_t>(src_y) * static_cast<std::size_t>(m_width)      * 4];
            float*       dst_row = &m_scratch[static_cast<std::size_t>(y)     * static_cast<std::size_t>(padded_width) * 4];
            for (int x = 0; x < padded_width; ++x) {
                const int src_x = edge_index(x - lanczos_margin, m_width, m_filtering.edge_u);
                std::memcpy(&dst_row[static_cast<std::size_t>(x) * 4], &src_row[static_cast<std::size_t>(src_x) * 4], 4 * sizeof(float));
            }
        }
    }

    // Lanczos at 4 lobes and step 2 reaches 8 source texels, the widest setting.
    static constexpr int lanczos_margin = 8;

    int                m_width;
    int                m_height;
    bool               m_srgb;
    Mip_filtering      m_filtering;
    std::vector<float> m_level;
    std::vector<float> m_scratch;
    std::vector<float> m_next;
    int                            m_level_index{0};
    Mip_roughness_widening         m_widening;
    std::unique_ptr<Mip_resampler> m_vector_chain; // box mean of the level 0 normals, unnormalized
    Kernel_axis        m_kernel_u;
    Kernel_axis        m_kernel_v;
    avir::CLancIR      m_lanczos; // holds its buffers between calls and is not thread-safe
};

void encode_bc7_level(
    const std::vector<std::uint8_t>& pixels,
    const int                        width,
    const int                        height,
    const bool                       srgb,
    std::vector<std::uint8_t>&       out
)
{
    static std::once_flag s_init;
    std::call_once(s_init, []() { bc7e_scalar::bc7e_compress_block_init(); });
    bc7e_scalar::bc7e_compress_block_params params{};
    bc7e_scalar::bc7e_compress_block_params_init_ultrafast(&params, srgb);

    const int block_columns = (width  + 3) / 4;
    const int block_rows    = (height + 3) / 4;
    std::vector<std::uint32_t> block_texels(static_cast<std::size_t>(block_columns) * 16);
    std::vector<std::uint64_t> blocks      (static_cast<std::size_t>(block_columns) * 2);
    for (int block_row = 0; block_row < block_rows; ++block_row) {
        for (int block_column = 0; block_column < block_columns; ++block_column) {
            for (int texel = 0; texel < 16; ++texel) {
                const int x = std::min((block_column * 4) + (texel % 4), width  - 1);
                const int y = std::min((block_row    * 4) + (texel / 4), height - 1);
                std::memcpy(
                    &block_texels[(static_cast<std::size_t>(block_column) * 16) + texel],
                    &pixels[((static_cast<std::size_t>(y) * width) + x) * 4],
                    4
                );
            }
        }
        bc7e_scalar::bc7e_compress_blocks(static_cast<std::uint32_t>(block_columns), blocks.data(), block_texels.data(), &params);
        const std::uint8_t* block_bytes = reinterpret_cast<const std::uint8_t*>(blocks.data());
        out.insert(out.end(), block_bytes, block_bytes + (blocks.size() * sizeof(std::uint64_t)));
    }
}

// bc5 encodes R and G, bc4 R. Edge blocks clamp like the BC7 path.
void encode_bc45_level(
    const std::vector<std::uint8_t>& pixels,
    const int                        width,
    const int                        height,
    const Block_encode_format        encode_format,
    std::vector<std::uint8_t>&       out
)
{
    static std::once_flag s_init;
    std::call_once(s_init, []() { basisu::bc_spmd::init(); });

    const int         block_columns = (width  + 3) / 4;
    const int         block_rows    = (height + 3) / 4;
    const std::size_t block_bytes   = (encode_format == Block_encode_format::bc5) ? 16 : 8;
    std::vector<basisu::color_rgba> block_texels(static_cast<std::size_t>(block_columns) * 16);
    const std::size_t offset = out.size();
    out.resize(offset + (static_cast<std::size_t>(block_columns) * static_cast<std::size_t>(block_rows) * block_bytes));
    for (int block_row = 0; block_row < block_rows; ++block_row) {
        for (int block_column = 0; block_column < block_columns; ++block_column) {
            for (int texel = 0; texel < 16; ++texel) {
                const int x = std::min((block_column * 4) + (texel % 4), width  - 1);
                const int y = std::min((block_row    * 4) + (texel / 4), height - 1);
                std::memcpy(
                    &block_texels[(static_cast<std::size_t>(block_column) * 16) + texel],
                    &pixels[((static_cast<std::size_t>(y) * width) + x) * 4],
                    4
                );
            }
        }
        void* row_blocks = out.data() + offset + (static_cast<std::size_t>(block_row) * static_cast<std::size_t>(block_columns) * block_bytes);
        if (encode_format == Block_encode_format::bc5) {
            basisu::bc_spmd::encode_bc5(row_blocks, block_texels.data(), static_cast<std::uint32_t>(block_columns), false, true);
        } else {
            basisu::bc_spmd::encode_bc4(row_blocks, block_texels.data(), static_cast<std::uint32_t>(block_columns), false, true);
        }
    }
}

class Astc_encoder
{
public:
    Astc_encoder(const bool srgb, const Cpu_astc_effort effort)
    {
        const astcenc_profile profile = srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR;
        astcenc_config config{};
        astcenc_error error = astcenc_config_init(profile, 4, 4, 1, (effort == Cpu_astc_effort::fast) ? ASTCENC_PRE_FASTEST : ASTCENC_PRE_MEDIUM, 0, &config);
        if ((error == ASTCENC_SUCCESS) && (effort == Cpu_astc_effort::medium_dual_plane)) {
            // A single plane result never ends the search, and dual plane is tried unless the channels are almost the same.
            astcenc_config very_thorough{};
            error = astcenc_config_init(profile, 4, 4, 1, ASTCENC_PRE_VERYTHOROUGH, 0, &very_thorough);
            config.tune_db_limit                          = very_thorough.tune_db_limit;
            config.tune_2plane_early_out_limit_correlation = 0.99f;
        }
        if (error == ASTCENC_SUCCESS) {
            error = astcenc_context_alloc(&config, 1, &m_context, nullptr);
        }
        if (error != ASTCENC_SUCCESS) {
            log_texture->warn("astcenc encoder setup failed: {}", astcenc_get_error_string(error));
            m_context = nullptr;
        }
    }
    ~Astc_encoder() noexcept
    {
        if (m_context != nullptr) {
            astcenc_context_free(m_context);
        }
    }
    Astc_encoder(const Astc_encoder&) = delete;
    Astc_encoder& operator=(const Astc_encoder&) = delete;

    [[nodiscard]] auto encode_level(std::vector<std::uint8_t>& pixels, const int width, const int height, std::vector<std::uint8_t>& out) -> bool
    {
        if (m_context == nullptr) {
            return false;
        }
        const std::size_t block_count = static_cast<std::size_t>((width + 3) / 4) * static_cast<std::size_t>((height + 3) / 4);
        const std::size_t offset      = out.size();
        out.resize(offset + (block_count * 16));
        void* slices[1] = { pixels.data() };
        astcenc_image image{
            .dim_x     = static_cast<unsigned int>(width),
            .dim_y     = static_cast<unsigned int>(height),
            .dim_z     = 1,
            .data_type = ASTCENC_TYPE_U8,
            .data      = slices
        };
        const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
        const astcenc_error error = astcenc_compress_image(m_context, &image, &swizzle, out.data() + offset, block_count * 16, 0);
        static_cast<void>(astcenc_compress_reset(m_context));
        if (error != ASTCENC_SUCCESS) {
            log_texture->warn("astcenc_compress_image() failed: {}", astcenc_get_error_string(error));
            return false;
        }
        return true;
    }

private:
    astcenc_context* m_context{nullptr};
};

[[nodiscard]] auto get_encoded_format(const Block_encode_format encode_format, const bool srgb) -> erhe::dataformat::Format
{
    switch (encode_format) {
        case Block_encode_format::bc7:      return srgb ? erhe::dataformat::Format::format_bc7_srgb      : erhe::dataformat::Format::format_bc7_unorm;
        case Block_encode_format::astc_4x4: return srgb ? erhe::dataformat::Format::format_astc_4x4_srgb : erhe::dataformat::Format::format_astc_4x4_unorm;
        case Block_encode_format::bc5:      return erhe::dataformat::Format::format_bc5_unorm;
        case Block_encode_format::bc4:      return erhe::dataformat::Format::format_bc4_unorm;
        default:                            return srgb ? erhe::dataformat::Format::format_8_vec4_srgb   : erhe::dataformat::Format::format_8_vec4_unorm;
    }
}

[[nodiscard]] auto is_rgba8(const erhe::dataformat::Format format) -> bool
{
    return (format == erhe::dataformat::Format::format_8_vec4_srgb) || (format == erhe::dataformat::Format::format_8_vec4_unorm);
}

[[nodiscard]] auto has_alpha_below_one(const std::vector<std::uint8_t>& pixels) -> bool
{
    for (std::size_t i = 3, end = pixels.size(); i < end; i += 4) {
        if (pixels[i] != 255) {
            return true;
        }
    }
    return false;
}

// The GPU ASTC encoders write no alpha (t0rakka/mango#69), so such sources stay on the CPU.
[[nodiscard]] auto can_encode_on_gpu(
    Block_compressor* const           block_compressor,
    const erhe::dataformat::Format    format,
    const std::vector<std::uint8_t>&  base_level
) -> bool
{
    if ((block_compressor == nullptr) || !block_compressor->is_available() || !block_compressor->can_encode(format)) {
        return false;
    }
    const bool astc = (format == erhe::dataformat::Format::format_astc_4x4_srgb) || (format == erhe::dataformat::Format::format_astc_4x4_unorm);
    return !astc || !has_alpha_below_one(base_level);
}

// Host pixels are encoded as stored codes, so sRGB data reaches the sRGB target unchanged.
[[nodiscard]] auto encode_level_on_gpu(
    Block_compressor&                 block_compressor,
    const std::vector<std::uint8_t>&  pixels,
    const int                         width,
    const int                         height,
    const erhe::dataformat::Format    format,
    std::vector<std::uint8_t>&        out
) -> bool
{
    const Block_compression_result result = block_compressor.compress(
        Block_compression_request{
            .pixels = std::span<const std::uint8_t>{pixels.data(), pixels.size()},
            .width  = width,
            .height = height,
            .format = format,
            .effort = Block_compression_effort::high
        }
    );
    const std::size_t level_bytes = erhe::dataformat::get_image_level_size_bytes(format, static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if ((result.status != Block_compression_status::ready) || (result.format != format) || (result.blocks.size() != level_bytes)) {
        log_texture->warn(
            "GPU encode of a {} x {} level to {} failed ({}, {} bytes); the CPU encodes the rest of the chain",
            width, height, erhe::dataformat::c_str(format), c_str(result.status), result.blocks.size()
        );
        return false;
    }
    out.insert(out.end(), result.blocks.begin(), result.blocks.end());
    return true;
}

} // anonymous namespace

auto c_str(const Block_encoder encoder) -> const char*
{
    switch (encoder) {
        case Block_encoder::none:         return "none";
        case Block_encoder::cpu:          return "cpu";
        case Block_encoder::gpu:          return "gpu";
        case Block_encoder::gpu_then_cpu: return "gpu then cpu";
        default:                          return "?";
    }
}

auto is_identity(const Image_reduction& reduction) -> bool
{
    return (reduction.encode_format == Block_encode_format::none) && (reduction.downscale_levels == 0);
}

auto get_reduced_byte_count(const Image_info& source_info, const Image_reduction& reduction) -> std::size_t
{
    const int  width  = std::max(1, source_info.width  >> reduction.downscale_levels);
    const int  height = std::max(1, source_info.height >> reduction.downscale_levels);
    const bool srgb   = erhe::dataformat::is_srgb(source_info.format);
    const erhe::dataformat::Format format = (reduction.encode_format == Block_encode_format::none)
        ? source_info.format
        : get_encoded_format(reduction.encode_format, srgb);
    const int full_level_count = get_texture_level_count(width, height);
    const int level_count      = ((reduction.encode_format != Block_encode_format::none) && (reduction.max_level_count > 0))
        ? std::min(reduction.max_level_count, full_level_count)
        : full_level_count;
    return erhe::dataformat::get_mip_chain_byte_count(
        format,
        static_cast<std::size_t>(width),
        static_cast<std::size_t>(height),
        static_cast<std::size_t>(level_count)
    );
}

auto reduce_rgba8_image(
    const Image_info&             source_info,
    std::span<const std::uint8_t> source_pixels,
    const Image_reduction&        reduction,
    Image_info&                   out_info,
    std::vector<std::uint8_t>&    out_pixels,
    Block_compressor* const       block_compressor,
    Block_encoder* const          out_encoder
) -> bool
{
    ERHE_PROFILE_FUNCTION();

    if (!is_rgba8(source_info.format) || (source_info.level_count > 1) || (source_info.depth > 1)) {
        return false;
    }
    const bool srgb = (source_info.format == erhe::dataformat::Format::format_8_vec4_srgb);

    Mip_resampler resampler{source_pixels, source_info.width, source_info.height, srgb, reduction.mip_filtering, reduction.roughness_widening};
    std::vector<std::uint8_t> level;
    if (reduction.downscale_levels > 0) {
        for (int i = 0; i < reduction.downscale_levels; ++i) {
            resampler.next_level();
        }
        resampler.write_rgba8(level);
    } else if (reduction.mip_filtering.content != Mip_content::color) {
        resampler.write_rgba8(level);
    } else {
        level.assign(source_pixels.begin(), source_pixels.end());
    }
    const int width  = resampler.get_width();
    const int height = resampler.get_height();

    out_info = source_info;
    out_info.width  = width;
    out_info.height = height;
    out_info.depth  = 1;
    out_pixels.clear();

    if (reduction.encode_format == Block_encode_format::none) {
        out_info.level_count = 1;
        out_info.row_stride  = width * 4;
        out_pixels           = std::move(level);
        if (out_encoder != nullptr) {
            *out_encoder = Block_encoder::none;
        }
        return true;
    }

    const int full_level_count = get_texture_level_count(width, height);
    const int level_count      = (reduction.max_level_count > 0) ? std::min(reduction.max_level_count, full_level_count) : full_level_count;
    out_info.level_count = level_count;
    out_info.row_stride  = 0;
    out_info.format      = get_encoded_format(reduction.encode_format, srgb);
    out_pixels.reserve(get_reduced_byte_count(source_info, reduction));

    bool use_gpu = can_encode_on_gpu(block_compressor, out_info.format, level);
    int  gpu_level_count = 0;
    std::optional<Astc_encoder> astc_encoder;
    int level_width  = width;
    int level_height = height;
    for (int level_index = 0; level_index < level_count; ++level_index) {
        if (level_index > 0) {
            resampler.next_level();
            resampler.write_rgba8(level);
            level_width  = resampler.get_width();
            level_height = resampler.get_height();
        }
        if (use_gpu) {
            use_gpu = encode_level_on_gpu(*block_compressor, level, level_width, level_height, out_info.format, out_pixels);
            if (use_gpu) {
                ++gpu_level_count;
                continue;
            }
        }
        if (reduction.encode_format == Block_encode_format::bc7) {
            encode_bc7_level(level, level_width, level_height, srgb, out_pixels);
            continue;
        }
        if ((reduction.encode_format == Block_encode_format::bc5) || (reduction.encode_format == Block_encode_format::bc4)) {
            encode_bc45_level(level, level_width, level_height, reduction.encode_format, out_pixels);
            continue;
        }
        if (!astc_encoder.has_value()) {
            astc_encoder.emplace(srgb, reduction.cpu_astc_effort);
        }
        if (!astc_encoder->encode_level(level, level_width, level_height, out_pixels)) {
            return false;
        }
    }
    if (out_encoder != nullptr) {
        *out_encoder = (gpu_level_count == level_count) ? Block_encoder::gpu : ((gpu_level_count == 0) ? Block_encoder::cpu : Block_encoder::gpu_then_cpu);
    }
    return true;
}

void make_rgba8_mip_chain(
    const std::span<const std::uint8_t>     level_0,
    const int                               width,
    const int                               height,
    const bool                              srgb,
    const Mip_filtering&                    filtering,
    const int                               level_count,
    std::vector<std::vector<std::uint8_t>>& out_levels,
    const Mip_roughness_widening&           widening
)
{
    ERHE_PROFILE_FUNCTION();

    const int full_level_count = get_texture_level_count(width, height);
    const int count            = (level_count > 0) ? std::min(level_count, full_level_count) : full_level_count;
    out_levels.resize(static_cast<std::size_t>(count));
    if ((count == 1) && (filtering.content == Mip_content::color)) {
        out_levels[0].assign(level_0.begin(), level_0.end());
        return;
    }
    Mip_resampler resampler{level_0, width, height, srgb, filtering, widening};
    if (filtering.content == Mip_content::color) {
        out_levels[0].assign(level_0.begin(), level_0.end());
    } else {
        resampler.write_rgba8(out_levels[0]);
    }
    for (int level = 1; level < count; ++level) {
        resampler.next_level();
        resampler.write_rgba8(out_levels[static_cast<std::size_t>(level)]);
    }
}

} // namespace erhe::graphics
