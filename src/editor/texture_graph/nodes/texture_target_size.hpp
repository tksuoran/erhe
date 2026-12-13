#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <optional>
#include <vector>

// The resolution of the buffer node and the iteration zone (doc/editor/texture_graph.md "Buffer node").
namespace editor {

enum class Target_size_mode : unsigned int
{
    relative = 0, // a scale of the largest node that consumes the target
    absolute = 1
};

inline constexpr const char* c_target_size_mode_labels[] = { "Relative", "Absolute" };
inline constexpr const char* c_target_size_mode_keys  [] = { "relative", "absolute" };
inline constexpr int         c_target_size_mode_count    = 2;

inline constexpr const char* c_target_scale_labels[] = { "0.25", "0.5", "1.0", "2.0" };
inline constexpr float       c_target_scale_values[] = {  0.25f,  0.5f,  1.0f,  2.0f };
inline constexpr int         c_target_scale_count    = 4;

// What a relative target without a consumer renders at: the size of a preview.
inline constexpr int c_unconsumed_target_size = 128;

// The relative size behind a consumer of consumer_size, clamped to the size table.
[[nodiscard]] auto scale_target_size(int consumer_size, float scale) -> int;

// The size choice of one target, and the size a relative one resolved to.
class Target_size
{
public:
    explicit Target_size(Target_size_mode mode);

    // The size the target renders at.
    [[nodiscard]] auto get_size       () const -> int;
    [[nodiscard]] auto get_mode       () const -> Target_size_mode;
    [[nodiscard]] auto get_scale      () const -> float;
    [[nodiscard]] auto get_size_index () const -> int;
    [[nodiscard]] auto get_scale_index() const -> int;
    void set_mode       (Target_size_mode mode);
    void set_size_index (int index);
    void set_scale_index(int index);

    // Called by Texture_graph::resolve_target_sizes() alone.
    void set_resolved_size(int size);

    // Writes "size" (the absolute choice, never the resolved size), "size_mode" and "size_scale".
    void write(nlohmann::json& out) const;

    // Takes each key that is present; "size" without "size_mode" sets absolute. True when a choice changed.
    [[nodiscard]] auto read(const nlohmann::json& in) -> bool;

private:
    Target_size_mode m_mode;
    int              m_size_index   {2}; // 512
    int              m_scale_index  {2}; // 1.0
    int              m_resolved_size{c_unconsumed_target_size};
};

enum class Target_size_role : unsigned int
{
    inlined  = 0, // owns no target: its consumers read what it reads
    fixed    = 1, // an output or an absolute target
    relative = 2
};

// A node as the resolution sees it; the links cross group boundaries.
class Target_size_vertex
{
public:
    Target_size_role           role {Target_size_role::inlined};
    int                        size {0};    // the result, for a relative target
    float                      scale{1.0f};
    std::vector<std::size_t>   consumers;   // vertices linked to the outputs
    std::optional<std::size_t> loop_begin;  // an iteration end's begin, whose image has the end's size
};

// Sets the size of every relative vertex from its largest consumer, whose own size may be relative too.
void resolve_relative_sizes(std::vector<Target_size_vertex>& vertices);

} // namespace editor
