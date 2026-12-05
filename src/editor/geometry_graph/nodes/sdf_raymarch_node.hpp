#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"

#include "erhe_math/aabb.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::primitive { class Material; }
namespace erhe::sdf { class Sdf_function; }

namespace editor {

// Voxel size range and narrow band of every SDF grid node, and the box of sdf_rasterize and sdf_raymarch
// (doc/editor/geometry_nodes.md "SDF").
constexpr float  sdf_min_voxel_size      = 0.005f;
constexpr float  sdf_max_voxel_size      = 1.0f;
constexpr int    sdf_narrow_band_width   = 3;     // half width of the narrow band, in voxels
constexpr float  sdf_min_box_size        = 0.001f;
// 512^3: a box past this is refused, since a function with an infinite
// Lipschitz bound is sampled at every voxel of the box.
constexpr double sdf_max_box_voxel_count = 512.0 * 512.0 * 512.0;

class Sdf_box_settings
{
public:
    float     voxel_size{0.05f}; // clamped to [sdf_min_voxel_size, sdf_max_voxel_size]
    bool      auto_box  {true};
    glm::vec3 center    {0.0f};
    glm::vec3 size      {2.0f};
};

// What sdf_rasterize / sdf_raymarch do with the function on their input; evaluate() and the warnings both read it.
class Sdf_box_plan
{
public:
    bool             has_function   {false};
    bool             wrong_dimension{false};
    bool             unbounded      {false}; // auto box requested, the function is unbounded
    bool             too_many_voxels{false};
    bool             too_small      {false}; // a box axis no longer than twice the band: the shrunk box is empty
    float            min_box_size   {0.0f};  // the size each box axis must exceed
    float            band           {0.0f};  // the narrow band; the shape is max(f, distance to the box shrunk by it)
    double           voxel_count    {0.0};   // voxels covering the box
    erhe::math::Aabb box            {};
};

// Auto: the function bounds grown by the band plus one voxel, the explicit box when unbounded.
[[nodiscard]] auto make_sdf_box_plan(const Sdf_box_settings& settings, const erhe::sdf::Sdf_function* function) -> Sdf_box_plan;

// sdf_raymarch: a sink that publishes its input function and box to the owning
// Graph_mesh, raymarched in the viewports at every scene node the graph controls
// (doc/editor/geometry_nodes.md "Viewport preview"). Built in every configuration.
class App_scenes;

class Sdf_raymarch_node : public Geometry_graph_node
{
public:
    Sdf_raymarch_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void on_removed_from_graph() override;
    void capture_evaluation_state(const Geometry_graph_node& live) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float>     voxel_size_property;
    static const erhe::property::Property<bool>      auto_box_property;
    static const erhe::property::Property<glm::vec3> center_property;
    static const erhe::property::Property<glm::vec3> size_property;

    // Main thread, when the run finishes: adopts what the shadow evaluated (plan and input), asks the
    // renderer for the input's status (a failed lit program the run built), gives the input its buffer (none without a renderer) and publishes
    // both to the owning Graph_mesh; nothing when the shadow did not evaluate.
    void take_evaluated(Sdf_raymarch_node& from, Sdf_raymarch_renderer* renderer);

    // Main thread (Sdf_raymarch_draw_failed_message): a draw of the published input failed to build its
    // program or pipeline variant; a ready status becomes compile_failed until the next publish.
    void on_draw_failed(std::uint64_t source_hash);

    // Main thread: the name of the material each id shades with, the hosting scene's default
    // material for a null one ("" when there is none); get_geometry_graph reports them.
    [[nodiscard]] auto get_material_names() const -> std::vector<std::string>;

private:
    [[nodiscard]] auto make_input_plan() const -> Sdf_box_plan;
    void publish();
    // The published material of the id, the hosting scene's default material for a null one.
    [[nodiscard]] auto get_effective_material(std::size_t index) const -> std::shared_ptr<erhe::primitive::Material>;
    // Remakes the mixed-model warnings when a material's change serial moved since they were made.
    void update_material_warnings() const;
    // The first id whose material's BxDF model differs from that of id 0, which shades every id
    // (doc/editor/geometry_nodes.md "Materials of the raymarched function").
    [[nodiscard]] auto make_mixed_bxdf_warning() const -> std::optional<std::string>;
    // Two ids whose normal textures decode differently: one program decodes the layout of the first
    // material that binds a normal texture; none when they agree.
    [[nodiscard]] auto make_mixed_normal_encoding_warning() const -> std::optional<std::string>;

    float                                     m_voxel_size{0.05f};
    bool                                      m_auto_box  {true};
    glm::vec3                                 m_center    {0.0f};
    glm::vec3                                 m_size      {2.0f};
    Sdf_box_plan                              m_plan      {}; // of the last evaluate(), so the warnings walk no bounds per frame
    Sdf_raymarch_source                       m_published;
    bool                                      m_evaluated {false};
    Sdf_raymarch_status                       m_status    {Sdf_raymarch_status::pending};
    // Shadow side: the source hash the live node published (its draws' keys are prebuilt), and
    // whether a lit program the run built for one of those keys failed.
    std::uint64_t                             m_drawn_source_hash{0};
    bool                                      m_lit_failed{false};
    // By id, resolved at take_evaluated(): the published material, the scene's default for a null one.
    std::array<std::shared_ptr<erhe::primitive::Material>, sdf_raymarch_material_count> m_effective_materials;
    // The mixed-model warnings and the change serials of m_effective_materials they were made at.
    mutable std::array<std::uint64_t, sdf_raymarch_material_count> m_warning_serials{};
    mutable std::optional<std::string>        m_mixed_bxdf_warning;
    mutable std::optional<std::string>        m_mixed_normal_warning;
};

// Main thread: on_draw_failed() of every sdf_raymarch node of the scenes' geometry graphs.
void report_sdf_raymarch_draw_failure(App_scenes& app_scenes, std::uint64_t source_hash);

}
