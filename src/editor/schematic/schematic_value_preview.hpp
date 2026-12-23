#pragma once

#include "geometry_graph/geometry_graph_owner.hpp"
#include "schematic/schematic_accepted_values.hpp"

namespace editor {

class App_context;

// The live drags of the value nodes of a schematic: the pieces show what the release will give them, without an undo
// entry (doc/editor/schematic_view.md). The state of the one drag there can be is the parameter preview of Level_kits.
class Schematic_value_preview final : public IParameter_preview
{
public:
    explicit Schematic_value_preview(App_context& context);

    // Implements IParameter_preview
    void step  (const std::shared_ptr<Geometry_graph_node>& node) override;
    void end   (const std::shared_ptr<Geometry_graph_node>& node) override;
    void commit(const std::shared_ptr<Geometry_graph_node>& node, std::string&& before_parameters, std::string&& after_parameters) override;

private:
    App_context&              m_context;
    Schematic_accepted_values m_accepted; // from the end of a drag to the entry it makes
};

} // namespace editor
