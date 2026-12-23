#pragma once

#include "schematic/schematic_piece_node.hpp"
#include "schematic/schematic_value_preview.hpp"

namespace editor {

class App_context;

// The schematic's view of Level_kits: the shape library, the shown values and the parameter rows of the Properties window.
class Schematic_level_kits final : public ISchematic_piece_services
{
public:
    explicit Schematic_level_kits(App_context& context);

    // Implements ISchematic_piece_services
    [[nodiscard]] auto find_shape       (std::string_view shape_id) const -> const Kit_shape_definition* override;
    [[nodiscard]] auto read_shown_values(const erhe::scene::Node& node, Kit_parameter_values& out_values) const -> std::string override;
    [[nodiscard]] auto settle_values    (const erhe::scene::Node& node, Kit_parameter_values& io_values) const -> std::string override;
    void read_connections(const erhe::scene::Node& node, const Kit_uid_finder& find, std::vector<Schematic_connection>& out) const override;
    void read_connectors (const erhe::scene::Node& node, std::vector<Schematic_connector>& out) const override;
    [[nodiscard]] auto make_rows        () -> std::unique_ptr<ISchematic_piece_rows> override;
    [[nodiscard]] auto get_value_preview() -> IParameter_preview* override { return &m_value_preview; }

private:
    App_context&            m_context;
    Schematic_value_preview m_value_preview;
};

} // namespace editor
