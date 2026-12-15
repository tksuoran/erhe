#pragma once

#include "animation/key_mark_cache.hpp"

#include "erhe_scene/animation_evaluator.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace erhe           { class Item_base; }
namespace erhe::property { class Dependency_property; }
namespace erhe::scene    { class Animation; class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class App_message_bus;
struct Removed_items;

enum class Playback_state : unsigned int {
    stopped = 0, // every target shows its authored value
    paused,      // the targets show the pose at the playhead
    playing
};

[[nodiscard]] auto c_str(Playback_state state) -> const char*;

enum class Playback_loop : unsigned int {
    once = 0,
    repeat
};

// What an edit of a scene's animation does to its targets.
enum class Pose_after_edit : unsigned int {
    sample = 0, // they show the pose, also after a stop: a key edit
    as_shown    // they show it only when they did before the edit
};

// The animation playback of one scene, a member of its Scene_root (doc/editor/editor.md "Scene playback"). Main thread.
class Scene_animation
{
public:
    explicit Scene_animation(App_message_bus* app_message_bus); // null for a scene outside the editor's message bus

    // Prepare phase, once per frame: advances a playing scene and applies what a change asked for.
    void update(int64_t advance_ns);

    // The played animation, which is the scene's edit target; null: none. The previous one's targets show their authored values again.
    void set_animation(const std::shared_ptr<erhe::scene::Animation>& animation);
    [[nodiscard]] auto get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&;

    void play ();
    void pause(); // keeps the pose the playhead is on
    void stop (); // rewinds and gives the targets their authored values
    void seek (float time); // clamped to the range; applied by the next update()

    // The range is the user's; the keys of the animation only extend it. One end pushes the other.
    void set_start_time(float time);
    void set_end_time  (float time);
    void set_speed     (float speed); // negative plays backwards
    void set_loop      (Playback_loop loop);

    [[nodiscard]] auto get_state     () const -> Playback_state;
    [[nodiscard]] auto is_playing    () const -> bool;
    [[nodiscard]] auto get_loop      () const -> Playback_loop;
    [[nodiscard]] auto get_speed     () const -> float;
    [[nodiscard]] auto get_time      () const -> float;
    [[nodiscard]] auto get_start_time() const -> float;
    [[nodiscard]] auto get_end_time  () const -> float;

    // The channels or keys of the played animation changed; editor::on_animation_edited() is what an edit calls.
    void on_animation_edited(Pose_after_edit pose);

    void on_items_removed(const Removed_items& removed);

    // What the animation holds of the property at the playhead; read from a cache every change here reports to.
    [[nodiscard]] auto get_key_mark(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Key_mark;

    // The properties of one item show the pose at the playhead again (Pose_adoption); nothing while the scene is stopped.
    void show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties);

private:
    void advance           (int64_t advance_ns);
    void set_time          (int64_t time_ns);
    void set_range         (int64_t start_ns, int64_t end_ns);
    void refresh_time_range();
    void on_channels_changed();
    void request_apply     ();
    void apply             ();
    void clear_applied     ();

    App_message_bus*                        m_app_message_bus{nullptr};
    std::shared_ptr<erhe::scene::Animation> m_animation;
    erhe::scene::Animation_evaluator        m_evaluator; // built again with every change of m_animation or its channels and keys
    Key_mark_cache                          m_key_marks;
    Playback_state                          m_state          {Playback_state::stopped};
    Playback_loop                           m_loop           {Playback_loop::repeat};
    float                                   m_speed          {1.0f};
    int64_t                                 m_time_ns        {0};
    int64_t                                 m_start_time_ns  {0};
    int64_t                                 m_end_time_ns    {10'000'000'000};
    bool                                    m_apply_requested{false};
};

// The playback an edit of the item asks: that of the scene the item belongs to, null when that is no open scene.
[[nodiscard]] auto find_scene_animation(const App_context& context, const erhe::Item_base& item) -> Scene_animation*;

// The playback that has `animation` as its source, null when no open scene does.
[[nodiscard]] auto find_playback_of(const App_context& context, const erhe::scene::Animation& animation) -> Scene_animation*;

// Every edit of an animation, its undo and its redo call this after the change.
void on_animation_edited(
    const App_context&                             context,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    Pose_after_edit                                pose = Pose_after_edit::sample
);

// Stops each scene whose animation drives a node `is_affected` accepts: an edit of the authored pose calls it first, since
// the animated layer would hide what it writes and be what it reads.
void stop_playback_targeting(const App_context& context, const std::function<bool(const erhe::scene::Node&)>& is_affected);

} // namespace editor
