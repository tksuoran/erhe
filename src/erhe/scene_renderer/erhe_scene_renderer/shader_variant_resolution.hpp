#pragma once

#include <cstdint>
#include <span>

namespace erhe::graphics {
    class Reloadable_shader_stages;
}

namespace erhe::scene_renderer {

class Shader_variant;

// The shader a key draws with now. stages is null when no shader could be built (draw the error shader).
class Shader_variant_resolution
{
public:
    erhe::graphics::Reloadable_shader_stages* stages  {nullptr};
    Shader_variant*                           variant {nullptr};
    bool                                      stand_in{false}; // stages is the generic shader
};

enum class Shader_variant_change_kind : uint8_t {
    switched = 0, // stages and stand_in name the entry's draw shader now
    dropped  = 1  // the entry has no draw shader until its next resolution: release and resolve again
};

// An entry whose draw shader changed at a frame boundary.
class Shader_variant_change
{
public:
    Shader_variant*                           variant {nullptr};
    erhe::graphics::Reloadable_shader_stages* stages  {nullptr};
    bool                                      stand_in{false};
    Shader_variant_change_kind                kind    {Shader_variant_change_kind::switched};
};

// Registered with Shader_variant_cache::add_listener() for its lifetime.
class IShader_variant_listener
{
public:
    virtual ~IShader_variant_listener() noexcept = default;

    // Main thread, in frame_boundary(); changes is valid during the call. Must not add or remove listeners.
    virtual void on_variants_changed(std::span<const Shader_variant_change> changes) = 0;
};

} // namespace erhe::scene_renderer
