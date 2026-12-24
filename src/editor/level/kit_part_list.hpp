#pragma once

#include "level/kit_frame.hpp"
#include "level/kit_mesh_builder.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>

// A recorded list of building block calls (doc/editor/level_kit_shapes.md "Part lists").

namespace editor {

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
    // One more than the highest slot the block names itself, beside that of the part.
    [[nodiscard]] virtual auto get_slot_count() const -> std::size_t { return 0; }
    // Whether the block puts vertices on wind branches of its own, so that it can be on no other.
    [[nodiscard]] virtual auto has_wind_branch() const -> bool { return false; }
};

// The hard edges of a weld beside those its parts have.
enum class Kit_weld_edges : unsigned int {
    by_angle = 0, // the sharper edges that now reach a hard one
    named         // none
};
[[nodiscard]] auto c_str(Kit_weld_edges edges) -> const char*;

// What the leaf coordinate of parts rises with.
enum class Kit_leaf_measure : unsigned int {
    distance = 0, // from the attachment
    height        // over the attachment, along the y of the parts
};

// The w1 of parts on a wind branch.
enum class Kit_part_w1 : unsigned int {
    by_place = 0, // the projection on the branch, but where a block states it
    stated,       // one value, but where a block states it
    by_end        // Kit_mesh_builder::set_w1_by_end()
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
    // The vertices of the parts that lie at one place are one (Kit_mesh_builder::weld_from()).
    class Welded
    {
    public:
        std::shared_ptr<const Kit_part_list> list;
        Kit_weld_edges                       edges{Kit_weld_edges::by_angle};
    };
    // The vertices of the parts belong to a level 1 wind branch (doc/editor/level_tools.md "Wind data").
    class Branched
    {
    public:
        std::shared_ptr<const Kit_part_list> list;
        Kit_wind_branch                      branch;
        Kit_part_w1                          weights{Kit_part_w1::by_place};
        float                                w1     {1.0f}; // Kit_part_w1::stated
    };
    // The leaf coordinate of the vertices: Kit_mesh_builder::set_leaf_x_by_distance() or set_leaf_x_by_height().
    class Leaf
    {
    public:
        std::shared_ptr<const Kit_part_list> list;
        glm::vec3                            attachment{0.0f};
        float                                inner     {0.0f};
        float                                tip_x     {1.0f};
        Kit_leaf_measure                     measure   {Kit_leaf_measure::distance};
    };
    // A part its node could not make. A run leaves it out; a sink that needs every part refuses the list.
    class Refused
    {
    public:
        std::string reason;
    };
    using Content = std::variant<Part, Joined, Transformed, Repeated, Welded, Branched, Leaf, Refused>;

    explicit Kit_part_list(Content&& content);
    Kit_part_list(const Kit_part_list&)  = delete;
    void operator=(const Kit_part_list&) = delete;

    [[nodiscard]] auto get_content   () const -> const Content&;
    // The block calls the list expands to; stays at the largest value instead of wrapping around.
    [[nodiscard]] auto get_part_count() const -> std::size_t;
    // One more than the highest slot of a part.
    [[nodiscard]] auto get_slot_count() const -> std::size_t;
    // Whether a part is on a wind branch.
    [[nodiscard]] auto has_wind_branch() const -> bool;
    // The reason of the first part that is refused; null: none is.
    [[nodiscard]] auto get_refusal   () const -> const std::string*;
    [[nodiscard]] auto check_placed  () const -> std::string; // empty when the parts stay near enough and of a size to make

private:
    // How far the frames of the parts are from the origin, and what they scale by at least and at most.
    class Placed
    {
    public:
        double reach{0.0};
        double least{1.0};
        double most {1.0};
        double ratio{0.0}; // the greatest reach of one part over its own least scale
    };
    [[nodiscard]] static auto measure(const glm::dmat4& transform) -> Placed;

    Content            m_content;
    std::size_t        m_part_count{0};
    std::size_t        m_slot_count{0};
    bool               m_has_wind_branch{false};
    Placed             m_placed;
    const std::string* m_refusal   {nullptr}; // of this list or of one it holds
};

// The farthest a piece reaches from its origin, and a part from that of the shape, in meters; and the most a part is scaled by, or its inverse.
constexpr float c_most_kit_reach      = 1.0e6f;
constexpr float c_most_kit_part_scale = 1.0e4f;

// The most parts a list may have to be run.
constexpr std::size_t c_max_kit_part_count = 10000;

[[nodiscard]] auto make_kit_part      (const std::shared_ptr<const Kit_part_block>& block, const Kit_frame& frame, uint32_t slot) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto make_refused_kit_part(std::string&& reason) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto join_kit_parts     (const std::shared_ptr<const Kit_part_list>& first, const std::shared_ptr<const Kit_part_list>& second) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto transform_kit_parts(const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& transform) -> std::shared_ptr<const Kit_part_list>;
// The list count (at least 1) times, instance i under the step applied i times, from 0.
[[nodiscard]] auto repeat_kit_parts   (const std::shared_ptr<const Kit_part_list>& list, const glm::mat4& step, int count) -> std::shared_ptr<const Kit_part_list>;
// The list on one skin: parts that meet share their points.
[[nodiscard]] auto weld_kit_parts     (const std::shared_ptr<const Kit_part_list>& list, Kit_weld_edges edges) -> std::shared_ptr<const Kit_part_list>;
// The list on the branch; refused where a part is on one already, or the branch has no length.
[[nodiscard]] auto branch_kit_parts   (const std::shared_ptr<const Kit_part_list>& list, const Kit_wind_branch& branch, Kit_part_w1 weights, float w1) -> std::shared_ptr<const Kit_part_list>;
[[nodiscard]] auto set_kit_parts_leaf (const std::shared_ptr<const Kit_part_list>& list, const glm::vec3& attachment, float inner, float tip_x, Kit_leaf_measure measure) -> std::shared_ptr<const Kit_part_list>;

inline constexpr const char* c_kit_part_transform_refusal = "A part cannot be mirrored or flattened";
// Finite, and neither mirrors nor flattens: a mirrored block would be inside out.
[[nodiscard]] auto is_kit_part_transform(const glm::mat4& transform) -> bool;

// Calls the blocks in order, each with its slot; the builder's own slot is as before afterwards.
void run_kit_part_list(const Kit_part_list& list, Kit_mesh_builder& builder);

} // namespace editor
