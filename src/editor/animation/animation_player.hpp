#pragma once

#include "animation/animation_keying.hpp"
#include "animation/key_mark_cache.hpp"

#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace erhe        { class Item_base; class Item_host; }
namespace erhe::property { class Dependency_property; }
namespace erhe::scene { class Animation; class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class App_message_bus;

// What an edit of the active animation does to its targets.
enum class Pose_after_edit : unsigned int {
    sample = 0, // they show the pose, also after a stop: a key edit
    as_shown    // they show it only when they did before the edit
};

// Owns animation playback state for the editor: the active animation, the
// play position and the transport state (playing / looping / speed).
//
// Applying writes the animated layer (doc/erhe/property_system.md D5) of the target
// prims, never their authored transform: a transform edited while playing
// edits the pose the animation plays over, a save writes that authored pose,
// and stop() puts every target back on it.
//
// update() is called once per frame from Editor::tick(), independent of any
// ImGui window visibility, so playback continues even when the Animation
// window is hidden. Applying the animation writes the sampled TRS values to
// the target nodes, updates the scene node transforms and sends
// Animation_update_message so tools (e.g. Transform_tool) can refresh.
class Animation_player
{
public:
    Animation_player(App_context& context, App_message_bus& app_message_bus);

    // Called once per frame from Editor::tick() with the wall-clock frame
    // duration in seconds.
    void update(float dt_s);

    void set_animation(const std::shared_ptr<erhe::scene::Animation>& animation);
    [[nodiscard]] auto get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&;

    void play ();
    void pause(); // keeps the pose the playhead is on
    // Pause, rewind to the start and drop the animated layer of every target
    // (doc/erhe/property_system.md D5), so each target holds the transform it
    // authored again.
    void stop ();

    // stop() when the active animation has a channel targeting a node
    // `is_affected` accepts. What an authored-pose edit (Reset Bones to Bind
    // Pose, Clear, Paste Pose) calls first: the animated layer would hide the
    // transforms it writes, and after the stop the transforms it reads are the
    // authored ones. Returns true when it stopped playback.
    auto stop_if_targeting(const std::function<bool(const erhe::scene::Node&)>& is_affected) -> bool;

    // Seek to an absolute animation time (clamped to [start, end]) and apply.
    void seek(float time);

    // Timeline range (LightWave-style scene range): user-editable and
    // independent of the active animation; animation keys only ever extend it
    // (refresh_time_range()), never shrink it. Setting one end pushes the
    // other end if needed and keeps the play position in range.
    void set_start_time(float time);
    void set_end_time  (float time);

    void set_speed  (float speed);
    void set_looping(bool looping);

    [[nodiscard]] auto is_playing    () const -> bool;
    [[nodiscard]] auto is_looping    () const -> bool;
    [[nodiscard]] auto get_speed     () const -> float;
    [[nodiscard]] auto get_time      () const -> float;
    [[nodiscard]] auto get_start_time() const -> float;
    [[nodiscard]] auto get_end_time  () const -> float;

    // Called after keyframe data of the given animation has been modified
    // (edit / undo / redo): refreshes the cached time range, keeps the play
    // position in range and re-applies the current pose.
    void on_animation_edited(const std::shared_ptr<erhe::scene::Animation>& animation, Pose_after_edit pose = Pose_after_edit::sample);

    // What the active animation holds of the property at the playhead; read from a cache every change here reports to.
    [[nodiscard]] auto get_key_mark(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Key_mark;

    // The properties of one item show the pose at the playhead again (Pose_adoption); nothing while no pose is shown.
    void show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties);

    // Autokey (LightWave-style): when not off, finished edits of the Transform
    // tool and of the Properties rows key the edited properties into the active
    // animation at the current time (make_autokey_operation()).
    void set_autokey_mode(Autokey_mode mode);
    [[nodiscard]] auto get_autokey_mode() const -> Autokey_mode;

private:
    void set_time(float time);
    void refresh_time_range();
    void apply();
    void clear_applied();

    // Scene close: drop the active animation when the closing scene's
    // content library hosts it - stops the player applying a dead scene's
    // animation every frame.
    void on_close_scene(erhe::Item_host* closing_host);
    // Content removed without a scene closing (undo of a glTF import).
    void on_items_removed(const Removed_items& removed);

    App_context& m_context;

    erhe::message_bus::Subscription<Close_scene_message>   m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;

    std::shared_ptr<erhe::scene::Animation> m_animation;

    Key_mark_cache m_key_marks;

    Autokey_mode m_autokey_mode{Autokey_mode::off};

    bool  m_playing        {false};
    bool  m_looping        {true};
    float m_speed          {1.0f};
    float m_time           {0.0f};
    float m_start_time     {0.0f};
    float m_end_time       {10.0f};
    bool  m_apply_requested{false};
    bool  m_pose_shown     {false}; // the targets show the pose at m_time, until stop()
};

}
