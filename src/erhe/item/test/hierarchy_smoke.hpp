#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace erhe::item::test {

class Smoke_limit
{
public:
    double      duration_seconds{std::numeric_limits<double>::infinity()};
    std::size_t operations      {std::numeric_limits<std::size_t>::max()};
};

struct Smoke_result
{
    uint64_t    seed{0};
    std::size_t operations{0};
    std::size_t nodes_created{0};
    std::size_t reparents{0};
    std::size_t removes{0};
    std::size_t clones{0};
    std::size_t iterations{0};
    std::size_t sanity_checks{0};
    std::size_t errors{0};
};

// Runs hierarchy smoke test until the first of the limits.
// Fully deterministic given the same seed and operation limit.
// Returns statistics about what was done.
auto run_hierarchy_smoke(uint64_t seed, const Smoke_limit& limit) -> Smoke_result;

} // namespace erhe::item::test
