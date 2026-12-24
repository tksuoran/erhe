#include "geometry_graph/nodes/random_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_random.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

[[nodiscard]] auto to_int(const double value) -> int64_t
{
    if (std::isnan(value)) {
        return 0;
    }
    constexpr double lowest  = static_cast<double>(std::numeric_limits<int>::lowest());
    constexpr double highest = static_cast<double>(std::numeric_limits<int>::max());
    return static_cast<int64_t>(std::clamp(value, lowest, highest));
}

// Uniform over the whole numbers in [minimum, maximum], both ends included; the one nearest the lower end when there is none.
[[nodiscard]] auto draw_int(const uint32_t draw, const float minimum, const float maximum) -> int
{
    const double  lower = std::min(minimum, maximum);
    const double  upper = std::max(minimum, maximum);
    const int64_t first = to_int(std::ceil(lower));
    const int64_t last  = to_int(std::floor(upper));
    if (first > last) {
        return static_cast<int>(to_int(std::round(lower)));
    }
    const uint64_t count = static_cast<uint64_t>(last - first) + 1; // at most 2^32
    return static_cast<int>(first + static_cast<int64_t>((static_cast<uint64_t>(draw) * count) >> 32));
}

} // anonymous namespace

auto Random_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Random_node");
    return s_id;
}

auto Random_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Random_node::seed_property = Property<int>::register_member(
    "seed", Random_node::property_owner_type(), &Random_node::m_seed,
    Property_metadata{
        .default_value = 1,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.group = "Parameters", .label = "Seed"}
    },
    mark_node_dirty
);

const Property<std::string> Random_node::stream_property = Property<std::string>::register_member(
    "stream", Random_node::property_owner_type(), &Random_node::m_stream,
    Property_metadata{
        .default_value = std::string{"random"},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.group = "Parameters", .label = "Stream"}
    },
    mark_node_dirty
);

const Property<int> Random_node::index_property = Property<int>::register_member(
    "index", Random_node::property_owner_type(), &Random_node::m_index,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.min = 0.0f, .max = 1000000.0f, .group = "Parameters", .label = "Index"}
    },
    mark_node_dirty
);

const Property<float> Random_node::minimum_property = Property<float>::register_member(
    "minimum", Random_node::property_owner_type(), &Random_node::m_minimum,
    Property_metadata{
        .flags = erhe::property::Property_flags::none,
        .ui    = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Minimum"}
    },
    mark_node_dirty
);

const Property<float> Random_node::maximum_property = Property<float>::register_member(
    "maximum", Random_node::property_owner_type(), &Random_node::m_maximum,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Maximum"}
    },
    mark_node_dirty
);

Random_node::Random_node()
    : Geometry_graph_node{"Random"}
{
    make_input_pin(Geometry_pin_key::int_value,   "seed");
    make_input_pin(Geometry_pin_key::int_value,   "index");
    make_input_pin(Geometry_pin_key::float_value, "minimum");
    make_input_pin(Geometry_pin_key::float_value, "maximum");
    make_output_pin(Geometry_pin_key::float_value, "float");
    make_output_pin(Geometry_pin_key::int_value,   "int");
}

auto Random_node::makes_draws() const -> bool
{
    return true;
}

void Random_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const int   seed    = get_input(0).get_int(m_seed);
    const int   index   = get_draw_index();
    const float minimum = get_input(2).get_float(m_minimum);
    const float maximum = get_input(3).get_float(m_maximum);

    Kit_random random = m_stream.empty() ? Kit_random{seed} : Kit_random{seed, m_stream}; // without a name, the generators' own stream
    random.skip(static_cast<uint64_t>(index));
    Kit_random int_random = random; // both outputs come from the one draw
    set_output(0, Geometry_payload{.value = random.next_range(minimum, maximum)});
    set_output(1, Geometry_payload{.value = draw_int(int_random.next_u32(), minimum, maximum)});
}

auto Random_node::get_draw_index() const -> int
{
    return std::max(0, get_input(1).get_int(m_index));
}

auto Random_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {seed_property, 0, get_input(0).get_int(m_seed)},
        {index_property, 1, get_draw_index()},
        {minimum_property, 2, get_input(2).get_float(m_minimum)},
        {maximum_property, 3, get_input(3).get_float(m_maximum)}
    });
}

void Random_node::imgui()
{
    if (graph_input_row(get_input_pins()[0], "Seed", m_seed, get_input(0).get_int(m_seed), Graph_drag{.speed = 0.1f})) { mark_dirty(); }
    graph_parameter_row("Stream");
    if (ImGui::InputText("##stream", &m_stream)) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[1], "Index", m_index, get_draw_index(), Graph_drag{.speed = 0.1f, .min_value = 0.0f, .max_value = 1000000.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[2], "Minimum", m_minimum, get_input(2).get_float(m_minimum))) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[3], "Maximum", m_maximum, get_input(3).get_float(m_maximum))) { mark_dirty(); }
    graph_text_line();
    ImGui::Text("= %f", static_cast<double>(get_output(0).get_float()));
    graph_line_pin(get_output_pins()[0]);
    graph_text_line();
    ImGui::Text("= %d", get_output(1).get_int());
    graph_line_pin(get_output_pins()[1]);
}

void Random_node::write_parameters(nlohmann::json& out) const
{
    out["seed"]    = m_seed;
    out["stream"]  = m_stream;
    out["index"]   = m_index;
    out["minimum"] = m_minimum;
    out["maximum"] = m_maximum;
}

void Random_node::read_parameters(const nlohmann::json& in)
{
    m_seed    = read_json_number(in, "seed",    m_seed);
    m_stream  = in.value("stream",  m_stream);
    m_index   = read_json_number(in, "index",   m_index);
    m_minimum = read_json_number(in, "minimum", m_minimum);
    m_maximum = read_json_number(in, "maximum", m_maximum);
    mark_dirty();
}

}
