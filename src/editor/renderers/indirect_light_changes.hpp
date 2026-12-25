#pragma once

#include <utility>

namespace editor {

// What changed in the scenes since the previous frame's copy, for the indirect diffuse producers.
class Indirect_light_changes
{
public:
    bool light_transport{false}; // geometry, content, lights or materials: the temporal history starts over
    bool geometry       {false}; // transforms or geometry: the probe visibility is computed again

    void add(const Indirect_light_changes& other)
    {
        light_transport = light_transport || other.light_transport;
        geometry        = geometry        || other.geometry;
    }

    // Returns the changes and starts over.
    [[nodiscard]] auto take() -> Indirect_light_changes
    {
        return std::exchange(*this, Indirect_light_changes{});
    }
};

} // namespace editor
