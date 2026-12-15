#include "erhe_scene/scene_host.hpp"
#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

namespace erhe::scene {

Scene_host::~Scene_host() noexcept = default;

void Scene_host::on_curve_changed(const std::shared_ptr<Curve>&, Curve_change)
{
}

auto Scene_host::get_curve_write_refusal(const Curve&) const -> std::string
{
    return {};
}

auto Scene_host::find_hosted_item(const std::string_view name_or_path) -> erhe::Item_base*
{
    Scene* const scene = get_hosted_scene();
    if (scene == nullptr) {
        return nullptr;
    }
    // The root node is not in the buckets for_each_node visits.
    const std::shared_ptr<Node> root_node = scene->get_root_node();
    // A path (Hierarchy::get_path()) names one node from the root node down;
    // a bare name is the older form and is looked up below, so a file that
    // stored a name keeps resolving.
    if (root_node && (name_or_path.find('/') != std::string_view::npos)) {
        erhe::Hierarchy* const found = erhe::find_by_path(*root_node, name_or_path);
        if (found != nullptr) {
            return found;
        }
    }
    const std::string_view name = name_or_path;
    if (root_node && (root_node->get_name() == name)) {
        return root_node.get();
    }
    erhe::Item_base* result = nullptr;
    scene->for_each_node(
        [&](const std::shared_ptr<Node>& node) {
            if (node->get_name() == name) {
                result = node.get();
                return false;
            }
            return true;
        }
    );
    return result;
}

} // namespace erhe::scene
