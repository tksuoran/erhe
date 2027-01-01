#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_blocks.hpp"

#include "erhe_property/dependency_property.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace editor {

// Typed rows of two values, each scaled and moved by the inputs, after the points of the linked profile.
class Profile_node : public Geometry_graph_node
{
public:
    Profile_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<glm::vec2> scale_property;
    static const erhe::property::Property<glm::vec2> offset_property;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    [[nodiscard]] auto get_pair(std::size_t first_slot, const glm::vec2& constant) const -> glm::vec2;

    std::vector<glm::vec2> m_rows  {{0.5f, 0.0f}, {0.5f, 1.0f}};
    glm::vec2              m_scale {1.0f};
    glm::vec2              m_offset{0.0f};
};

// The lathe building block of the level kit as a part: add_lathe(), the rings of a profile around the y of its frame.
class Lathe_part_node : public Geometry_graph_node
{
public:
    Lathe_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int>             segments_property;
    static const erhe::property::Property<Kit_lathe_phase> phase_property;
    static const erhe::property::Property<Kit_lathe_cap>   bottom_property;
    static const erhe::property::Property<Kit_lathe_cap>   top_property;
    static const erhe::property::Property<float>           bottom_y_property;
    static const erhe::property::Property<float>           top_y_property;
    static const erhe::property::Property<int>             slot_property;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The lathe of the inputs, without rings and plan.
    [[nodiscard]] auto get_lathe() const -> Kit_lathe;
    // Empty when the inputs make a solid; the frame and what a region's own block checks are not looked at.
    [[nodiscard]] auto get_refusal() const -> std::string;
    // wide: the most the plan or the point scales make of a radius.
    [[nodiscard]] auto get_region_refusal (float wide) const -> std::string;
    [[nodiscard]] auto get_profile_refusal(const Kit_profile& profile, const Kit_lathe& lathe, float wide) const -> std::string;
    [[nodiscard]] auto has_region() const -> bool; // linked
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;

    int             m_segments{16};
    Kit_lathe_phase m_phase   {Kit_lathe_phase::point};
    Kit_lathe_cap   m_bottom  {Kit_lathe_cap::polygon};
    Kit_lathe_cap   m_top     {Kit_lathe_cap::polygon};
    float           m_bottom_y{0.0f};
    float           m_top_y   {1.0f};
    int             m_slot    {0};
};

}
