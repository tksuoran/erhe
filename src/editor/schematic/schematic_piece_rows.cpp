#include "schematic/schematic_piece_rows.hpp"
#include "app_context.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_parameter_rows.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape_library.hpp"
#include "level/level_kits.hpp"
#include "scene/scene_root.hpp"

#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene/mesh.hpp"

#include <imgui/imgui.h>

namespace editor {

namespace {

class Schematic_piece_rows final : public ISchematic_piece_rows
{
public:
    explicit Schematic_piece_rows(App_context& context)
        : m_context{context}
        , m_editor {std::make_shared<Kit_piece_editor>(context)}
    {
    }

    // Implements ISchematic_piece_rows
    void mark_dirty() override
    {
        m_editor->mark_dirty();
    }

    void imgui(const Schematic_piece_node& node) override
    {
        const std::shared_ptr<erhe::scene::Node> scene_node = node.get_referenced_scene_node();
        const std::shared_ptr<erhe::scene::Mesh> piece      = std::dynamic_pointer_cast<erhe::scene::Mesh>(scene_node);
        graph_text_line();
        if (!piece || node.get_shape_text().empty()) {
            ImGui::TextUnformatted(node.get_shape_text().empty() && scene_node ? scene_node->get_type_name().data() : node.get_shape_text().c_str());
            return;
        }
        m_editor->update(piece);
        ImGui::TextUnformatted(m_editor->get_shape_text().c_str());
        const Kit_shape_definition* const shape = m_editor->get_shape();
        if (shape == nullptr) {
            graph_wrapped_text(ImVec4{1.0f, 0.35f, 0.35f, 1.0f}, m_editor->get_problem().c_str());
            return;
        }
        Kit_row_edit edit = Kit_row_edit::none;
        for (std::size_t i = 0, end = shape->parameters.size(); i < end; ++i) {
            graph_parameter_row(shape->parameters[i].name.c_str());
            if (i < node.get_input_pins().size()) { // the pins follow a record change at the schematic's next update()
                graph_line_pin(node.get_input_pins ()[i]);
                graph_line_pin(node.get_output_pins()[i]);
            }
            const std::string* const driver = m_editor->get_driver(i);
            edit = merge(edit, kit_parameter_row(m_editor->get_values(), i, Kit_row_label::recorded, m_editor->get_lengths(), driver));
            if (driver != nullptr) {
                graph_line(); // Schematic_piece_node::get_canvas_content() counts it
                m_editor->on_driver_action(i, kit_driver_line(shape->parameters[i], *driver, Kit_row_label::recorded));
            }
        }
        if (!m_editor->get_message().empty()) {
            graph_wrapped_text(ImVec4{1.0f, 0.35f, 0.35f, 1.0f}, m_editor->get_message().c_str());
        }
        if (edit != Kit_row_edit::none) {
            m_editor->on_edit(edit);
        }
    }

private:
    App_context&                      m_context;
    std::shared_ptr<Kit_piece_editor> m_editor;
};

} // anonymous namespace

Schematic_level_kits::Schematic_level_kits(App_context& context)
    : m_context      {context}
    , m_value_preview{context}
{
}

auto Schematic_level_kits::find_shape(const std::string_view shape_id) const -> const Kit_shape_definition*
{
    return m_context.level_kits->get_library().find(shape_id);
}

auto Schematic_level_kits::read_shown_values(const erhe::scene::Node& node, Kit_parameter_values& out_values) const -> std::string
{
    return m_context.level_kits->read_shown_values(node, out_values);
}

auto Schematic_level_kits::settle_values(const erhe::scene::Node& node, Kit_parameter_values& io_values) const -> std::string
{
    // Scene items are hosted by their Scene_root.
    if (const Scene_root* const scene_root = static_cast<const Scene_root*>(node.get_item_host()); (scene_root != nullptr) && (io_values.get_derive_mask() != 0)) {
        const Kit_lengths lengths = m_context.level_kits->get_lengths(*scene_root);
        io_values.resolve_derived(lengths.module, lengths.wall_height);
    }
    std::string problem = io_values.validate();
    if (problem.empty() && io_values.get_shape()->check_combination) {
        problem = io_values.get_shape()->check_combination(io_values);
    }
    return problem;
}

void Schematic_level_kits::read_connections(const erhe::scene::Node& node, const Kit_uid_finder& find, std::vector<Schematic_connection>& out) const
{
    out.clear();
    const Level_kits& level_kits = *m_context.level_kits;
    if (node.has_local_value(Kit_piece::attachment_property.get())) {
        for (const Kit_attachment& attachment : read_kit_attachments(node)) {
            const Kit_attachment_status status = level_kits.get_attachment_status(node, attachment, find);
            out.push_back(
                Schematic_connection{
                    .kind             = Schematic_connection_kind::connector,
                    .state            = (status.state == Kit_attachment_state::active) ? Schematic_connection_state::active : Schematic_connection_state::dormant,
                    .connector        = attachment.connector,
                    .target_uid       = attachment.target,
                    .target_connector = attachment.target_connector,
                    .target           = status.target,
                    .target_id        = status.target ? status.target->get_id() : 0,
                    .reason           = status.reason
                }
            );
        }
    }
    if (node.has_local_value(Kit_piece::surface_attachment_property.get())) {
        const Kit_surface_attachment_status status = level_kits.get_surface_attachment_status(node, find);
        if (status.state != Kit_surface_attachment_state::none) {
            out.push_back(
                Schematic_connection{
                    .kind             = Schematic_connection_kind::surface,
                    .state            = is_surface_attached(status.state) ? Schematic_connection_state::active : Schematic_connection_state::dormant,
                    .connector        = {},
                    .target_uid       = status.attachment.target,
                    .target_connector = {},
                    .target           = status.target,
                    .target_id        = status.target ? status.target->get_id() : 0,
                    .reason           = status.reason
                }
            );
        }
    }
}

void Schematic_level_kits::read_connectors(const erhe::scene::Node& node, std::vector<Schematic_connector>& out) const
{
    out.clear();
    std::vector<Kit_connector> connectors;
    if (!m_context.level_kits->get_local_connectors(node, connectors, Kit_connector_set::all).empty()) {
        return;
    }
    const Kit_connector_switches switches = m_context.level_kits->get_connector_switches(node, connectors);
    for (std::size_t i = 0, end = connectors.size(); i < end; ++i) {
        out.push_back(
            Schematic_connector{
                .name  = connectors[i].name,
                .types = connectors[i].types,
                .state = switches.is_enabled(connectors[i].name, i) ? Kit_connector_state::enabled : Kit_connector_state::disabled
            }
        );
    }
}

auto Schematic_level_kits::make_rows() -> std::unique_ptr<ISchematic_piece_rows>
{
    return std::make_unique<Schematic_piece_rows>(m_context);
}

} // namespace editor
