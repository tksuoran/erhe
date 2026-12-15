#include "operations/scene_settings_edit.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "operations/operation_stack.hpp"
#include "operations/scene_settings_operation.hpp"
#include "scene/scene_root.hpp"

#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>

namespace editor {

Scene_settings_edit::Scene_settings_edit(App_context& context)
    : m_context{context}
{
}

auto Scene_settings_edit::find(const Scene_root& scene_root) -> Entry*
{
    for (Entry& entry : m_entries) {
        if (entry.scene_root.lock().get() == &scene_root) {
            return &entry;
        }
    }
    return nullptr;
}

void Scene_settings_edit::begin(Scene_root& scene_root)
{
    Entry* entry = find(scene_root);
    if (entry == nullptr) {
        std::erase_if(m_entries, [](const Entry& old_entry) { return old_entry.scene_root.expired(); });
        entry = &m_entries.emplace_back();
        entry->scene_root = scene_root.shared_from_this();
    }
    if (!entry->edited) {
        entry->before = scene_root.get_scene_settings();
    }
}

void Scene_settings_edit::item(Scene_root& scene_root, const bool changed)
{
    Entry* const entry = find(scene_root);
    ERHE_VERIFY(entry != nullptr);
    entry->edited = entry->edited || changed;
    // A Tab to the next field: the edit ends here, before that field writes.
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        commit(*entry);
    }
}

void Scene_settings_edit::end()
{
    if (!ImGui::IsAnyItemActive()) {
        commit();
    }
}

void Scene_settings_edit::commit()
{
    for (Entry& entry : m_entries) {
        commit(entry);
    }
}

void Scene_settings_edit::commit(Entry& entry)
{
    if (!entry.edited) {
        return;
    }
    entry.edited = false;
    const std::shared_ptr<Scene_root> scene_root = entry.scene_root.lock();
    if (!scene_root || !m_context.app_scenes->is_host_registered(scene_root.get())) { // a closed scene records nothing
        return;
    }
    const Scene_settings& after = scene_root->get_scene_settings();
    if (!is_same_scene_settings(entry.before, after)) {
        m_context.operation_stack->queue_applied(std::make_shared<Scene_settings_operation>(scene_root, entry.before, after, "Edit settings"));
        entry.before = after;
    }
}

}
