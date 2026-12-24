#pragma once

#include "app_message.hpp"
#include "transform/mesh_frame_transform.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace erhe::scene    { class Mesh; }

namespace editor {

enum class Component_edit_block : unsigned int;

class App_context;
class App_message_bus;
class Property_editor;

// The Properties window's "Selected Elements" group: Normal, Tangent and Handedness of the corners the mesh component
// selection names (doc/editor/properties_window.md "Selected elements").
class Selected_element_rows
{
public:
    Selected_element_rows(App_context& context, App_message_bus& app_message_bus);

    // Adds nothing without a live selection of a component mode.
    void add_rows(Property_editor& editor, float indent);
    // After show_entries(): gives up an edit whose row was not drawn.
    void end_lost_edit();
    void abandon_edit();

private:
    enum class Field : unsigned int { none = 0, normal, tangent };

    class Part
    {
    public:
        std::weak_ptr<erhe::scene::Mesh>        mesh;
        std::size_t                             primitive_index{0};
        std::weak_ptr<erhe::geometry::Geometry> geometry;
        Component_edit_block                    block{};
    };

    // One row's vector over the corners: the first corner's value and the components the others differ in.
    class Shown_vector
    {
    public:
        glm::vec3     value{0.0f};
        std::uint32_t mixed{0};
    };

    void mark_stale        ();
    void refresh           ();
    [[nodiscard]] auto are_parts_live() const -> bool;
    void summary_row       ();
    void vector_row        (Field field);
    void handedness_row    ();
    void refusal_row       ();
    [[nodiscard]] auto get_edited_components() const -> std::uint32_t;
    [[nodiscard]] auto begin_edit() -> bool;
    void apply             (const Frame_values& values);
    void end_edit          ();
    void cancel_edit       ();
    void drop_edit         ();

    App_context& m_context;

    // What is shown, read again after a change of the selection, the mode, a geometry or a stored frame.
    bool              m_stale{true};
    std::vector<Part> m_parts;
    std::size_t       m_corner_count{0};
    std::uint64_t     m_corner_key{0};   // of the meshes and corners shown
    bool              m_editable{false}; // some mesh of the selection takes frame edits
    Shown_vector      m_normal;
    Shown_vector      m_tangent;
    float             m_handedness{1.0f};
    bool              m_handedness_mixed{false};
    std::string       m_summary;
    std::vector<GEO::index_t> m_corner_scratch;
    std::vector<GEO::index_t> m_vertex_scratch;

    // The edit of one vector row, from its first change until no widget of the row is active.
    Field             m_field{Field::none};
    Field             m_ignored_field{Field::none}; // of an edit that ended under a still active widget
    std::uint64_t     m_serial{0};
    glm::vec3         m_held{0.0f};
    Shown_vector      m_begin;
    std::uint32_t     m_entered{0}; // mixed components given a value, which may be the one shown
    int               m_seen_frame{0};
    int               m_escape_frame{-1};
    Frame_values_refusal m_refusal{Frame_values_refusal::none};
    const char*       m_refusal_text{nullptr}; // kept after a refused edit ended

    erhe::message_bus::Subscription<Mesh_component_mode_changed_message>      m_mode_subscription;
    erhe::message_bus::Subscription<Mesh_component_selection_changed_message> m_selection_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message>            m_geometry_subscription;
    erhe::message_bus::Subscription<Corner_frames_edited_message>             m_frames_subscription;
};

} // namespace editor
