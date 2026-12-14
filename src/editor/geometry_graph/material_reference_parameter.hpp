#pragma once

#include "assets/asset_reference.hpp"

#include <memory>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace erhe::primitive { class Material; }

namespace editor {

class App_context;
class Geometry_graph_node;

// A node parameter that picks a material from the owning asset's scene
// content library; held by Geometry_output_node and Material_node. The key
// is saved by name and resolved lazily on the main thread (R4).
class Material_reference_parameter
{
public:
    Material_reference_parameter(App_context& context, std::string_view user_label);

    // Main thread only. Scene-local misses do not latch, so calls double as
    // the retry. Does not mark any node dirty.
    void resolve(const Geometry_graph_node& node);

    [[nodiscard]] auto get_material() const -> std::shared_ptr<erhe::primitive::Material>;

    // The picker (retry + index stepper); marks the node dirty on an edit
    // and when a deferred reference resolves.
    void imgui(Geometry_graph_node& node);

    // Writes "material" (the key, even while unresolved) / reads it (key only).
    void write(nlohmann::json& out) const;
    void read (const nlohmann::json& in);

private:
    App_context&    m_context;
    Asset_reference m_reference;
};

}
