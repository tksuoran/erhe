#pragma once

#include <cstddef>
#include <span>

namespace power_deluxe {

enum class Sample_end : unsigned int {
    stop = 0,
    loop
};

// Reads the samples of an effect at another rate, as the Amiga plays them: each is held until the next one. A value that is
// read is the average of what is heard in its time, so the pitch is exact and a sample that loops has no gap.
class Sample_reader
{
public:
    Sample_reader() = default;

    // The samples have to outlive the reader; the step is how many of them pass for each value
    Sample_reader(std::span<const float> samples, std::size_t loop_begin, Sample_end end, double step);

    // Returns how many were filled: fewer than asked for at the end
    auto read(std::span<float> out_values) -> std::size_t;

private:
    [[nodiscard]] auto read_one() -> float;
    [[nodiscard]] auto is_at_end() const -> bool;

    std::span<const float> m_samples;
    std::size_t            m_loop_begin{0};
    Sample_end             m_end       {Sample_end::stop};
    double                 m_step      {1.0};
    std::size_t            m_index     {0};
    double                 m_part      {0.0}; // of the sample at the index that has passed
};

} // namespace power_deluxe
