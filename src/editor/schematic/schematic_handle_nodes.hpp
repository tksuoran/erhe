#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_handle_drag_input.hpp"
#include "schematic/schematic_handle.hpp"

#include <glm/glm.hpp>

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Kit_field_reader;

inline constexpr std::string_view c_handle_distance_type_name {"handle_distance"};
inline constexpr std::string_view c_handle_angle_type_name    {"handle_angle"};
inline constexpr std::string_view c_handle_point_type_name    {"handle_point"};
inline constexpr std::string_view c_schematic_anchor_parameter{"anchor"}; // the uid of a scene node

[[nodiscard]] auto is_schematic_handle_type(std::string_view type_name) -> bool;

// A value source with a handle in the viewports, placed in the frame of its anchor (doc/editor/schematic_view.md "Handle nodes").
// The output has the value of the parameter, or of its input pin when that has a link, held within the range.
class Schematic_handle_node : public Geometry_graph_node
{
public:
    Schematic_handle_node(App_context& context, const char* label, std::size_t value_pin_key);

    // The placement at the evaluated inputs and where the anchor is now.
    [[nodiscard]] virtual auto get_handle() const -> Schematic_handle = 0;

    [[nodiscard]] virtual auto get_value_json() const -> nlohmann::json = 0; // as the output has it, whether evaluated or not; null: not finite
    // The output pin that drives the value, which no drag may set then; null for none.
    [[nodiscard]] auto get_value_driver() const -> const erhe::graph::Pin*;
    // Within a parameter gesture: the value from now on is the start, and the start moved from where the pressed handle was.
    virtual void begin_drag() = 0;
    virtual void drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap) = 0;
    [[nodiscard]] virtual auto get_pointer_snap() const -> Kit_pointer_snap { return Kit_pointer_snap::translate; }
    virtual void write_readout(std::string& out) const = 0; // "<name> <value>", with the unit
    virtual void write_change (std::string& out) const = 0; // since begin_drag()

    // Null for none, and while it is not in the scene.
    [[nodiscard]] auto get_anchor    () const -> std::shared_ptr<erhe::scene::Node>;
    [[nodiscard]] auto get_anchor_uid() const -> const std::string&; // empty: the handle is in the frame of the scene
    void set_anchor(const std::shared_ptr<erhe::scene::Node>& node); // of the owner's scene, or null

    // For Scene_schematic, which finds the anchor of a uid that was read.
    [[nodiscard]] auto is_anchor_missing     () const -> bool; // no scene node of the uid is known, in the scene or in the undo history
    [[nodiscard]] auto take_search_request   () -> bool;       // whether to look in the whole scene: a new uid, or a doubled one gone
    void note_gone_uid(const std::string& uid);                // of a node that left the scene
    void offer_anchor(const std::shared_ptr<erhe::scene::Node>& node); // takes it when it has the uid; a second one leaves none

    void imgui() override;
    [[nodiscard]] auto has_unregistered_parameters() const -> bool override { return true; }
    void unregistered_parameters_imgui(App_context& context) override;
    [[nodiscard]] auto get_warnings              () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_referenced_scene_node () const -> std::shared_ptr<erhe::scene::Node> override { return get_anchor(); }
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    static const erhe::property::Property<glm::vec3> origin_property;
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

protected:
    static constexpr std::size_t c_value_slot {0};
    static constexpr std::size_t c_origin_slot{1};

    // Why the value or its range is odd; null when it is not.
    [[nodiscard]] virtual auto get_range_problem() const -> const char* = 0;
    [[nodiscard]] auto is_linked(std::size_t input_slot) const -> bool;
    [[nodiscard]] auto get_vec3_input(std::size_t input_slot, const glm::vec3& constant) const -> glm::vec3;
    // The frame the placement is in; the problem of the anchor, null when there is none.
    [[nodiscard]] auto read_frame(glm::mat4& out_world_from_frame) const -> const char*;
    // The rows of the value, and of the other inputs and parameters of the kind.
    virtual void value_imgui() = 0;
    virtual void kind_imgui() = 0;
    [[nodiscard]] auto vec3_row (std::size_t input_slot, glm::vec3& constant) -> bool;
    [[nodiscard]] auto float_row(const char* label, float& value) -> bool;
    [[nodiscard]] auto constant_vec3_row(const char* label, glm::vec3& value) -> bool; // of a parameter without a pin
    [[nodiscard]] auto anchor_row() -> bool; // whether the anchor changed

    // A number that is not finite is null in JSON.
    static void write_float(nlohmann::json& out, const char* key, float value);
    static void read_float (Kit_field_reader& reader, const char* key, float& out);
    static void read_vec3  (Kit_field_reader& reader, const char* key, glm::vec3& out);
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string; // the refusal, for which a part may be read
    // The fields of the kind beside those of the base, for the refusal of unknown ones.
    virtual void read_kind_fields(Kit_field_reader& reader) = 0;

    App_context& m_context;
    glm::vec3    m_origin{0.0f};

private:
    enum class Anchor_search : unsigned int {
        done = 0,
        pending, // in the whole scene
        ambiguous
    };
    std::string                      m_anchor_uid;
    std::weak_ptr<erhe::scene::Node> m_anchor;
    Anchor_search                    m_anchor_search{Anchor_search::done};
};

// A handle whose value is a number.
class Scalar_handle_node : public Schematic_handle_node
{
public:
    Scalar_handle_node(App_context& context, const char* label, float value, float min_value, float max_value);

    [[nodiscard]] auto get_value() const -> float; // as the output has it, whether evaluated or not
    [[nodiscard]] auto get_value_json() const -> nlohmann::json override;
    void begin_drag() override;
    void evaluate(Geometry_graph& graph) override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;

    static const erhe::property::Property<float> value_property;
    static const erhe::property::Property<float> min_property;
    static const erhe::property::Property<float> max_property;
    static const erhe::property::Property<float> snap_property;
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

protected:
    [[nodiscard]] auto get_range_problem() const -> const char* override;
    void value_imgui() override;
    void range_imgui();
    void read_kind_fields(Kit_field_reader& reader) override;
    // The start moved by the change, in units of the value as the step of the editor is, snapped and held within the range.
    void drag_by(float change, const Schematic_drag_snap& snap, float editor_step);

    float m_value      {0.0f};
    float m_min        {0.0f};
    float m_max        {0.0f};
    float m_snap       {0.0f}; // 0: that of the transform tool
    float m_start_value{0.0f}; // of the drag
};

// The value is a distance from the origin along the axis.
class Handle_distance_node final : public Scalar_handle_node
{
public:
    explicit Handle_distance_node(App_context& context);

    [[nodiscard]] auto get_handle() const -> Schematic_handle override;
    void drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap) override;
    void write_readout   (std::string& out) const override;
    void write_change    (std::string& out) const override;
    void write_parameters(nlohmann::json& out) const override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    static const erhe::property::Property<glm::vec3> axis_property;
    static const erhe::property::Property<float>     meters_per_unit_property;
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

private:
    static constexpr std::size_t c_axis_slot{2};

    void kind_imgui() override;
    void read_kind_fields(Kit_field_reader& reader) override;

    glm::vec3 m_axis           {0.0f, 1.0f, 0.0f};
    float     m_meters_per_unit{1.0f};
};

// The value is an angle about the axis from the reference, in degrees, right-handed in the frame of the anchor.
class Handle_angle_node final : public Scalar_handle_node
{
public:
    explicit Handle_angle_node(App_context& context);

    [[nodiscard]] auto get_handle() const -> Schematic_handle override;
    void drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap) override;
    [[nodiscard]] auto get_pointer_snap() const -> Kit_pointer_snap override { return Kit_pointer_snap::rotate; }
    void write_readout   (std::string& out) const override;
    void write_change    (std::string& out) const override;
    void write_parameters(nlohmann::json& out) const override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    static const erhe::property::Property<glm::vec3> axis_property;
    static const erhe::property::Property<glm::vec3> reference_property;
    static const erhe::property::Property<float>     radius_property;
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

private:
    static constexpr std::size_t c_axis_slot     {2};
    static constexpr std::size_t c_reference_slot{3};

    void kind_imgui() override;
    void read_kind_fields(Kit_field_reader& reader) override;

    glm::vec3 m_axis     {0.0f, 1.0f, 0.0f};
    glm::vec3 m_reference{1.0f, 0.0f, 0.0f}; // the direction of 0: its part across the axis
    float     m_radius   {1.0f};             // meters in the frame of the anchor
};

// The axes of the anchor's frame that a drag of a point changes.
enum class Schematic_plane : unsigned int {
    free = 0, // all: the drag goes in the plane of the view
    xz,
    xy,
    yz
};
[[nodiscard]] auto c_str(Schematic_plane plane) -> const char*;

enum class Schematic_point_snap : unsigned int {
    step = 0, // Snap, or the Move tool's step for an axis where that is 0
    module    // the module of the level
};
[[nodiscard]] auto c_str(Schematic_point_snap snap) -> const char*;

// The value is a place, from the origin along the axes of the anchor's frame.
class Handle_point_node final : public Schematic_handle_node
{
public:
    explicit Handle_point_node(App_context& context);

    [[nodiscard]] auto get_value() const -> glm::vec3; // as the output has it, whether evaluated or not
    [[nodiscard]] auto get_value_json() const -> nlohmann::json override;
    [[nodiscard]] auto get_handle() const -> Schematic_handle override;
    void begin_drag() override;
    void drag_to(const Schematic_handle& pressed, const Schematic_handle_motion& motion, const Schematic_drag_snap& snap) override;
    void write_readout   (std::string& out) const override;
    void write_change    (std::string& out) const override;
    void evaluate(Geometry_graph& graph) override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    static const erhe::property::Property<glm::vec3>            value_property;
    static const erhe::property::Property<glm::vec3>            min_property;
    static const erhe::property::Property<glm::vec3>            max_property;
    static const erhe::property::Property<glm::vec3>            snap_property;
    static const erhe::property::Property<Schematic_point_snap> snap_to_property;
    static const erhe::property::Property<Schematic_plane>      plane_property;
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

private:
    [[nodiscard]] auto get_range_problem() const -> const char* override;
    void value_imgui() override;
    void kind_imgui() override;
    void read_kind_fields(Kit_field_reader& reader) override;

    glm::vec3            m_value      {0.0f};
    glm::vec3            m_min        {-100.0f};
    glm::vec3            m_max        {100.0f};
    glm::vec3            m_snap       {0.0f};
    Schematic_point_snap m_snap_to    {Schematic_point_snap::step};
    Schematic_plane      m_plane      {Schematic_plane::free};
    glm::vec3            m_start_value{0.0f}; // of the drag
};

} // namespace editor
