#pragma once

#include <memory>
#include <vector>

namespace erhe           { class Item_base; }
namespace erhe::property { class Dependency_property; }

namespace editor {

class App_context;

// The properties whose shown pose an edit replaces (doc/editor/editor.md "Adopting a pose").
class Pose_adoption
{
public:
    Pose_adoption();
    Pose_adoption(const std::shared_ptr<erhe::Item_base>& item, std::vector<const erhe::property::Dependency_property*> properties);

    [[nodiscard]] auto is_empty() const -> bool;
    [[nodiscard]] auto get_item() const -> const std::shared_ptr<erhe::Item_base>&;

    // The edit: the authored values show. Does nothing while can_adopt_playback_pose() says no.
    void drop(App_context& context) const;

    // Undo and give-up: the pose at the playhead shows again, if the animation player shows one.
    void show(App_context& context) const;

private:
    std::shared_ptr<erhe::Item_base>                        m_item;
    std::vector<const erhe::property::Dependency_property*> m_properties;
};

// The requested properties that show a pose an edit may adopt now. Changes nothing; a property with an expression is left out.
[[nodiscard]] auto find_pose_adoption(
    const App_context&                                             context,
    const std::shared_ptr<erhe::Item_base>&                        item,
    const std::vector<const erhe::property::Dependency_property*>& properties
) -> Pose_adoption;

}
