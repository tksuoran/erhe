#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <string>

namespace editor {

// One draw of the stream Kit_random(seed, stream) at an index; depends on nothing else.
class Random_node : public Geometry_graph_node
{
public:
    Random_node();

    void evaluate(Geometry_graph&) override;
    [[nodiscard]] auto makes_draws() const -> bool override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<int>         seed_property;
    static const erhe::property::Property<std::string> stream_property;
    static const erhe::property::Property<int>         index_property;
    static const erhe::property::Property<float>       minimum_property;
    static const erhe::property::Property<float>       maximum_property;

private:
    [[nodiscard]] auto get_draw_index() const -> int;

    int         m_seed   {1};
    std::string m_stream {"random"};
    int         m_index  {0};
    float       m_minimum{0.0f};
    float       m_maximum{1.0f};
};

}
