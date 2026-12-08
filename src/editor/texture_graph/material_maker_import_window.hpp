#pragma once

#include "app_message.hpp"
#include "texture_graph/graph_attribution.hpp"
#include "texture_graph/material_maker_import.hpp"

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <filesystem>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>

namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}
namespace erhe::primitive {
    class Material;
}
namespace erhe::scene {
    class Mesh;
}

namespace editor {

class App_context;
class App_message_bus;
class Graph_mesh;
class Graph_texture;
class Scene_root;

class Material_maker_import_request
{
public:
    std::filesystem::path          path;
    std::string                    name{};      // the Graph Texture's name; empty takes the file's stem
    Graph_attribution              attribution{};
    Material_maker_import_material material{Material_maker_import_material::none};
    Material_maker_group_mode      groups{Material_maker_group_mode::keep};
    std::shared_ptr<erhe::scene::Mesh> assign_mesh{};       // D6: the mesh that gets the created Material; null for none
    std::optional<std::size_t>         assign_primitive{};  // its primitive; empty means all primitives
};

class Material_maker_import_outcome
{
public:
    std::string                                error;         // non-empty: nothing was imported
    std::shared_ptr<Graph_texture>             graph_texture; // the new asset in the scene's content library
    std::shared_ptr<Graph_mesh>                graph_mesh;    // the Graph Mesh of the file's 3D SDF nodes, or null (D17)
    std::shared_ptr<erhe::primitive::Material> material;      // the Material the material_output node drives, or null (D5)
    bool                                       assigned{false}; // the Material was assigned to the request's target
    Material_maker_import_report               report;
};

// Imports a .ptex into a new Graph Texture, and a Graph Mesh when it has 3D SDF nodes and a Material when asked, of
// scene_root's content library as one undo entry (doc/editor/texture_graph.md "Material Maker import"). Main thread,
// outside the ImGui iteration.
[[nodiscard]] auto import_material_maker_file(
    App_context&                         context,
    Scene_root&                          scene_root,
    const Material_maker_import_request& request
) -> Material_maker_import_outcome;

// Handed to the native file dialog's callback, which may run on another thread.
class Dialog_user_data
{
public:
    App_message_bus*          app_message_bus{nullptr};
    Material_maker_group_mode groups{Material_maker_group_mode::keep};
};

// The report of the last import, started from the texture graph window or the Asset Browser (D7, D11).
class Material_maker_import_window : public erhe::imgui::Imgui_window
{
public:
    Material_maker_import_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 context,
        App_message_bus&             app_message_bus
    );

    // Implements Imgui_window
    void imgui() override;

    // Opens the native file dialog; the chosen file is imported in the message bus pump.
    void show_file_dialog();

private:
    void on_import_message(const Material_maker_import_message& message);

    App_context&                                                        m_context;
    erhe::message_bus::Subscription<Material_maker_import_message>      m_import_subscription;
    Material_maker_group_mode                                           m_groups{Material_maker_group_mode::keep};
    Dialog_user_data                                                    m_dialog_user_data;
    bool                                                                m_has_report{false};
    std::string                                                         m_path;
    std::string                                                         m_graph_name;
    std::string                                                         m_graph_mesh_name;
    std::string                                                         m_material_name;
    bool                                                                m_assigned{false};
    bool                                                                m_assign_requested{false};
    std::string                                                         m_error;
    Material_maker_import_report                                        m_report;
};

} // namespace editor
