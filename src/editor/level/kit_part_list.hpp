#pragma once

#include "level/kit_frame.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

// A recorded list of building block calls (doc/editor/level_kit_shapes.md "Part lists").

namespace editor {

class Kit_mesh_builder;
class Kit_texture_frame;

// The transform a list applies to a part. Without a matrix every value keeps its bits; a pure translation keeps those of vectors.
class Kit_part_placement
{
public:
    Kit_part_placement() = default;
    explicit Kit_part_placement(const glm::dmat4& matrix);

    // `inner` applies first.
    [[nodiscard]] auto compose     (const glm::dmat4& inner) const -> Kit_part_placement;
    [[nodiscard]] auto place_point (const glm::vec3& point) const -> glm::vec3;
    [[nodiscard]] auto place_vector(const glm::vec3& vector) const -> glm::vec3;
    [[nodiscard]] auto place       (const Kit_frame& frame) const -> Kit_frame;
    [[nodiscard]] auto place       (const Kit_texture_frame& frame) const -> Kit_texture_frame;

private:
    std::optional<glm::dmat4> m_matrix;
    bool                      m_is_translation{false};
};

// One building block with its parameters; threads share it, so add_to() reads only the block.
class Kit_part_block
{
public:
    virtual ~Kit_part_block() noexcept;
    // frame is placed already; placement is for the block's other values in piece coordinates.
    virtual void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const = 0;
};

// Immutable and shared: joining, transforming and repeating make one entry that refers to the lists it is made from.
class Kit_part_list
{
public:
    class Part
    {
    public:
        std::shared_ptr<const Kit_part_block> block;
        Kit_frame                             frame;
        uint32_t                              slot{0};
    };
    class Joined
    {
    public:
        std::shared_ptr<const Kit_part_list> first;
        std::shared_ptr<const Kit_part_list> second;
    };
    class Transformed
    {
    public:
        std::shared_ptr<const Kit_part_list> list;
        glm::dmat4                           transform;
    };
    class Repeated
    {
    public:
        std::shared_ptr<const Kit_part_list> list;
        glm::dmat4                           step;
        int                                  count{1};
    };
    using Content = std::variant<Part, Joined, Transformed, Repeated>;

    explicit Kit_part_list(Content&& content);

    [[nodiscard]] auto get_content   () const -> const Content&;
    // The block calls the list expands to; stays at the largest value instead of wrapping around.
    [[nodiscard]] auto get_part_count() const -> std::size_t;

private:
    Content     m_content;
    std::size_t m_part_count;
};

// The most parts a list may have to be run.
constexpr std::size_t c_max_kit_part_count = 10000;

[[nodiscard]] auto make_kit_part      (const std::shared_ptr<const Kit_part_block>& block, const Kit_frame& frame, uint32_t slot) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto join_kit_parts     (const std::shared_ptr<const Kit_part_list>& first, const std::shared_ptr<const Kit_part_list>& second) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto transform_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& transform) -> std::shared_ptr<const Kit_part_list>;
// The list count (at least 1) times, instance i under the step applied i times, from 0.
[[nodiscard]] auto repeat_kit_parts   (const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& step, int count) -> std::shared_ptr<const Kit_part_list>;

// Finite, and neither mirrors nor flattens: a mirrored block would be inside out.
[[nodiscard]] auto is_kit_part_transform(const glm::mat4& transform) -> bool;

// Calls the blocks in order, each with its slot; the builder's own slot is as before afterwards.
void run_kit_part_list(const Kit_part_list& list, Kit_mesh_builder& builder);

} // namespace editor
