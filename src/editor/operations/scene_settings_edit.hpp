#pragma once

#include "scene/generated/scene_settings.hpp"

#include <memory>
#include <vector>

namespace editor {

class App_context;
class Scene_root;

// Records the edits ImGui widgets write into a Scene_settings in place: one
// Scene_settings_operation per gesture (doc/editor/scene.md "Undo of scene settings").
class Scene_settings_edit
{
public:
    explicit Scene_settings_edit(App_context& context);

    void begin (Scene_root& scene_root);               // before the frame's widgets of the scene
    void item  (Scene_root& scene_root, bool changed); // after each widget
    void end   ();                                     // after the widgets of every scene
    void commit();                                     // the window stops drawing the widgets

private:
    class Entry
    {
    public:
        std::weak_ptr<Scene_root> scene_root;
        Scene_settings            before;
        bool                      edited{false}; // the scene differs from `before` by an unrecorded edit
    };

    [[nodiscard]] auto find(const Scene_root& scene_root) -> Entry*;
    void commit(Entry& entry);

    App_context&       m_context;
    std::vector<Entry> m_entries; // one per scene shown
};

}
