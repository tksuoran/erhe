#include "geometry_graph/nodes/transform_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

namespace editor {

namespace {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

constexpr erhe::property::Enum_entry c_rotation_mode_entries[] = {
    {"Euler (deg)", static_cast<int32_t>(Transform_node::Rotation_mode::euler_degrees)},
    {"Quaternion",  static_cast<int32_t>(Transform_node::Rotation_mode::quaternion)},
};
const erhe::property::Enum_info c_rotation_mode_enum_info{"Rotation_mode", c_rotation_mode_entries};

[[nodiscard]] auto visible_for_rotation_mode(const Transform_node::Rotation_mode mode) -> Property_ui::Visible_when
{
    return [mode](const erhe::property::Dependency_object& object) -> bool {
        return static_cast<const Transform_node&>(object).get_rotation_mode() == mode;
    };
}

} // anonymous namespace

auto Transform_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Transform_node");
    return s_id;
}

auto Transform_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Transform_node::translation_property = Property<glm::vec3>::register_member(
    "translation", Transform_node::property_owner_type(), &Transform_node::m_translation,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui     = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Translation"}
    },
    mark_node_dirty
);

const Property<Transform_node::Rotation_mode> Transform_node::rotation_mode_property =
    Property<Transform_node::Rotation_mode>::register_member(
        "rotation_mode", Transform_node::property_owner_type(),
        c_rotation_mode_enum_info, &Transform_node::m_rotation_mode,
        Property_metadata{
            .flags  = erhe::property::Property_flags::none,
            .ui     = Property_ui{.group = "Parameters", .label = "Rotation mode"}
        },
        mark_node_dirty
    );

const Property<glm::vec3> Transform_node::rotation_degrees_property = Property<glm::vec3>::register_member(
    "rotation", Transform_node::property_owner_type(), &Transform_node::m_rotation_degrees,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{
            .step         = 0.1f,
            .group        = "Parameters",
            .label        = "Rotation (deg)", // stored in degrees, plain row
            .visible_when = visible_for_rotation_mode(Rotation_mode::euler_degrees)
        }
    },
    mark_node_dirty
);

const Property<glm::vec4> Transform_node::rotation_quaternion_property = Property<glm::vec4>::register_member(
    "rotation_quaternion", Transform_node::property_owner_type(), &Transform_node::m_rotation_quaternion,
    Property_metadata{
        .default_value = glm::vec4{0.0f, 0.0f, 0.0f, 1.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{
            .step         = 0.01f,
            .group        = "Parameters",
            .label        = "Rotation (quat xyzw)",
            .visible_when = visible_for_rotation_mode(Rotation_mode::quaternion)
        }
    },
    mark_node_dirty
);

const Property<glm::vec3> Transform_node::scale_property = Property<glm::vec3>::register_member(
    "scale", Transform_node::property_owner_type(), &Transform_node::m_scale,
    Property_metadata{
        .default_value = glm::vec3{1.0f, 1.0f, 1.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Scale"}
    },
    mark_node_dirty
);

Transform_node::Transform_node(const std::size_t pin_key)
    : Geometry_graph_node{(pin_key == Geometry_pin_key::part) ? "Transform Part" : "Transform"}
    , m_pin_key          {pin_key}
{
    make_input_pin(m_pin_key, "in", m_pin_key == Geometry_pin_key::part);
    make_input_pin(Geometry_pin_key::vec3_value, "translation");
    make_input_pin(Geometry_pin_key::vec3_value, "rotation");
    make_input_pin(Geometry_pin_key::vec3_value, "scale");
    make_input_pin(Geometry_pin_key::mat4_value, "matrix");
    make_output_pin(m_pin_key, "out");
}

auto Transform_node::get_transform() const -> glm::mat4
{
    const glm::vec3 translation = get_input(1).get_vec3(m_translation);
    const glm::vec3 scale       = get_input(3).get_vec3(m_scale);

    glm::mat4 transform{1.0f};
    transform = glm::translate(transform, translation);
    if (m_rotation_mode == Rotation_mode::quaternion) {
        // The "rotation" input pin is Euler-only (vec3); quaternion mode
        // rotates by the parameter, normalized so hand-authored values
        // need not be exactly unit length (zero-length falls back to
        // identity).
        const glm::quat rotation{m_rotation_quaternion.w, m_rotation_quaternion.x, m_rotation_quaternion.y, m_rotation_quaternion.z};
        const float length_squared = glm::dot(rotation, rotation);
        if (length_squared > 0.0f) {
            transform = transform * glm::mat4_cast(glm::normalize(rotation));
        }
    } else {
        const glm::vec3 rotation_degrees = get_input(2).get_vec3(m_rotation_degrees);
        transform = glm::rotate(transform, glm::radians(rotation_degrees.z), glm::vec3{0.0f, 0.0f, 1.0f});
        transform = glm::rotate(transform, glm::radians(rotation_degrees.y), glm::vec3{0.0f, 1.0f, 0.0f});
        transform = glm::rotate(transform, glm::radians(rotation_degrees.x), glm::vec3{1.0f, 0.0f, 0.0f});
    }
    transform = glm::scale(transform, scale);
    return get_input(4).get_mat4() * transform; // identity when unlinked
}

void Transform_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    if (!get_input(0).get_geometry() && !get_input(0).get_part()) {
        set_output(0, Geometry_payload{});
        return;
    }

    const glm::mat4 transform = get_transform();
    if (transform == glm::mat4{1.0f}) {
        // Copy-on-write: an identity transform passes the upstream
        // payload through unchanged instead of copying it. Safe because
        // nodes never mutate shared upstream payloads.
        set_output(0, get_input(0));
        return;
    }

    if (m_pin_key == Geometry_pin_key::part) {
        set_output(
            0,
            Geometry_payload{
                .value = is_kit_part_transform(transform)
                    ? transform_kit_parts(get_input(0).get_part(), transform)
                    : make_refused_kit_part(c_kit_part_transform_refusal)
            }
        );
        return;
    }

    const std::shared_ptr<erhe::geometry::Geometry> source      = get_input(0).get_geometry();
    std::shared_ptr<erhe::geometry::Geometry>       destination = std::make_shared<erhe::geometry::Geometry>("transformed");
    destination->copy_with_transform(*source.get(), erhe::geometry::to_geo_mat4f(transform));
    set_output(0, Geometry_payload{.value = destination, .normal_style = get_input(0).normal_style});
}

auto Transform_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    const std::shared_ptr<const Kit_part_list> part = get_output(0).get_part();
    if (part && (part->get_refusal() != nullptr)) {
        warnings.push_back(*part->get_refusal());
    } else if ((m_pin_key == Geometry_pin_key::part) && !is_kit_part_transform(get_transform())) {
        warnings.emplace_back(c_kit_part_transform_refusal);
    }
    return warnings;
}

auto Transform_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {translation_property, 1, get_input(1).get_vec3(m_translation)},
        {rotation_degrees_property, 2, get_input(2).get_vec3(m_rotation_degrees)},
        {scale_property, 3, get_input(3).get_vec3(m_scale)}
    });
}

void Transform_node::imgui()
{
    if (graph_input_row(get_input_pins()[1], "Translation", m_translation, get_input(1).get_vec3(m_translation))) { mark_dirty(); }
    const char* rotation_mode_names[] = { "Euler (deg)", "Quaternion" };
    int rotation_mode = static_cast<int>(m_rotation_mode);
    graph_parameter_row("Rotation mode");
    if (imgui_enum_combo("rotation mode", rotation_mode, rotation_mode_names, IM_ARRAYSIZE(rotation_mode_names), content_scale())) {
        m_rotation_mode = static_cast<Rotation_mode>(rotation_mode);
        mark_dirty();
    }
    if (m_rotation_mode == Rotation_mode::quaternion) {
        graph_parameter_row("Rotation (quat xyzw)");
        if (ImGui::DragFloat4("##rotation_quaternion", &m_rotation_quaternion.x, 0.01f)) { mark_dirty(); }
    } else {
        if (graph_input_row(get_input_pins()[2], "Rotation (deg)", m_rotation_degrees, get_input(2).get_vec3(m_rotation_degrees), Graph_drag{.speed = 0.1f})) { mark_dirty(); }
    }
    if (graph_input_row(get_input_pins()[3], "Scale", m_scale, get_input(3).get_vec3(m_scale))) { mark_dirty(); }
    graph_show_warnings(*this);
}

void Transform_node::write_parameters(nlohmann::json& out) const
{
    write_vec3(out, "translation", m_translation);
    out["rotation_mode"] = static_cast<int>(m_rotation_mode);
    write_vec3(out, "rotation",            m_rotation_degrees);
    write_vec4(out, "rotation_quaternion", m_rotation_quaternion);
    write_vec3(out, "scale",       m_scale);
}

void Transform_node::read_parameters(const nlohmann::json& in)
{
    m_translation         = read_vec3(in, "translation", m_translation);
    m_rotation_mode       = read_enum_index(in, "rotation_mode", m_rotation_mode, Rotation_mode::quaternion);
    m_rotation_degrees    = read_vec3(in, "rotation",            m_rotation_degrees);
    m_rotation_quaternion = read_vec4(in, "rotation_quaternion", m_rotation_quaternion);
    m_scale               = read_vec3(in, "scale",       m_scale);
    mark_dirty();
}

}
