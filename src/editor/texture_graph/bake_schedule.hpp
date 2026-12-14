#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace editor {

// A texture one pass writes and others read (doc/editor/graph_texture.md "Bake schedule").
class Bake_schedule_resource
{
public:
    std::size_t byte_count{0};
    bool        keep      {false}; // stays after its last reader
};

class Bake_schedule_pass
{
public:
    std::vector<std::size_t> reads;  // resource indices, each once
    std::vector<std::size_t> writes; // a resource has one writer
    std::size_t              scratch_byte_count{0}; // beside the writes, for the pass alone
};

class Bake_schedule
{
public:
    std::vector<std::size_t> order;              // pass indices, each after the writers of what it reads
    std::size_t              peak_byte_count{0}; // of order
    std::size_t              lower_bound    {0}; // no order has a lower peak; equal to peak_byte_count when the search finished
};

// The order of the passes with the lowest peak of live bytes (doc/editor/graph_texture.md "Bake schedule"). Each step of
// the bisection expands at most state_limit sets of finished passes. Empty order when the reads are cyclic.
[[nodiscard]] auto make_bake_schedule(
    std::span<const Bake_schedule_resource> resources,
    std::span<const Bake_schedule_pass>     passes,
    std::size_t                             state_limit = 2000
) -> Bake_schedule;

} // namespace editor
