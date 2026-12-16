#pragma once

#include "animation/key_mark_cache.hpp"
#include "animation/playback_time.hpp"

#include "erhe_property/dependency_object.hpp"
#include "erhe_scene/animation_evaluator.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe           { class Item_base; }
namespace erhe::property { class Dependency_property; }
namespace erhe::scene    { class Animation; class Animation_sequence; class Scene; class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class App_message_bus;
class Scene_root;
struct Removed_items;

enum class Playback_state : unsigned int {
    stopped = 0, // every target shows its authored value
    paused,      // the targets show the pose at the playhead
    playing
};

[[nodiscard]] auto c_str(Playback_state state) -> const char*;

// What the scene plays, one at a time.
enum class Playback_source : unsigned int {
    animation = 0, // one animation alone, the preview of the Animation window
    sequence       // the scene's sequence, Scene.sequence
};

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
    // The bus is null for a scene outside the editor's message bus.
    Scene_animation(App_message_bus* app_message_bus, erhe::scene::Scene& scene);
    ~Scene_animation() noexcept;
    Scene_animation(const Scene_animation&) = delete;
    Scene_animation& operator=(const Scene_animation&) = delete;

    // Prepare phase, once per frame: advances a playing scene and applies what a change asked for.
    void update(int64_t advance_ns);

    // Stops the scene first. Returns false, with nothing changed, for the sequence of a scene that names none.
    auto set_source(Playback_source source) -> bool;
    [[nodiscard]] auto get_source() const -> Playback_source;
    [[nodiscard]] auto has_source() const -> bool; // false: no animation, and play() does nothing

    // The animation of the preview, which becomes the source; null takes it out. The previous source's targets show their
    // authored values again.
    void set_animation(const std::shared_ptr<erhe::scene::Animation>& animation);
    [[nodiscard]] auto get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&;

    // What Scene.sequence names, whatever the source; null: none.
    [[nodiscard]] auto get_sequence() const -> const std::shared_ptr<erhe::scene::Animation_sequence>&;

    // The lanes of what the source plays.
    [[nodiscard]] auto get_lanes() const -> const erhe::scene::Animation_lanes&;

    // Whether the source plays the animation.
    [[nodiscard]] auto plays(const erhe::scene::Animation& animation) const -> bool;
    // Whether the source drives a node `is_affected` accepts.
    [[nodiscard]] auto drives(const std::function<bool(const erhe::scene::Node&)>& is_affected) const -> bool;

    // The clip of the sequence whose animation takes the keys while the sequence is the source; empty: none. Returns why
    // it cannot be chosen, with nothing changed then: an index without a clip, or the preview is the source.
    [[nodiscard]] auto set_edit_clip(std::optional<std::size_t> clip_index) -> std::string;
    [[nodiscard]] auto get_edit_clip_refusal() const -> std::string; // of any clip now
    [[nodiscard]] auto get_edit_clip() const -> std::optional<std::size_t>;
    // Sequence_edit_operation took clips out of the sequence and then put clips in; both lists ascend.
    void on_clips_changed(std::span<const std::size_t> removed, std::span<const std::size_t> added);

    // The edit target (doc/editor/editor.md "Keyframing"): the animation of the preview or of the edit clip; null: none.
    [[nodiscard]] auto get_edit_animation() const -> std::shared_ptr<erhe::scene::Animation>;
    // The time in the edit target at a time of the playhead's axis; empty outside the edit clip.
    [[nodiscard]] auto get_edit_time(float time) const -> std::optional<float>;
    // The inverse: the time of the playhead's axis at which the edit target is at `edit_time`; empty without an edit clip.
    [[nodiscard]] auto find_time_of_edit_time(float edit_time) const -> std::optional<float>;
    // Where a key at a time past the edit clip goes when the clip grows with it; empty when the clip does not.
    [[nodiscard]] auto get_extended_edit_time(float time) const -> std::optional<float>;
    [[nodiscard]] auto get_edit_time_refusal (float time) const -> std::string; // of a time without an edit time

    // The scene closes: both sources go.
    void release();

    void play ();
    void pause(); // keeps the pose the playhead is on
    void stop (); // rewinds and gives the targets their authored values
    void seek (float time); // clamped to the range; applied by the next update()

    // Range and loop of the preview; a sequence has its own. The range is the user's; the keys of the animation only
    // extend it. One end pushes the other.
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

    // The channels or keys of an animation the source plays changed; editor::on_animation_edited() is what an edit calls.
    void on_animation_edited(Pose_after_edit pose);

    void on_items_removed(const Removed_items& removed);

    // What the animation holds of the property at the playhead; read from a cache every change here reports to.
    [[nodiscard]] auto get_key_mark(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Key_mark;

    // The properties of one item show the pose at the playhead again (Pose_adoption); nothing while the scene is stopped.
    void show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties);

private:
    void advance           (int64_t advance_ns);
    void set_time          (const Playback_time& time);
    void clamp_time        ();
    void set_range         (const Playback_time& start, const Playback_time& end);
    void refresh_time_range();
    void on_source_changed ();
    void on_sequence_edited();
    void set_sequence      (const std::shared_ptr<erhe::scene::Animation_sequence>& sequence);
    void read_scene_sequence();
    void change_edit_clip  (std::optional<std::size_t> clip_index);
    [[nodiscard]] auto get_range_start  () const -> Playback_time;
    [[nodiscard]] auto get_range_end    () const -> Playback_time;
    [[nodiscard]] auto find_edit_clip   () const -> const erhe::scene::Animation_clip*;
    void request_apply     ();
    void apply             ();
    void clear_applied     ();

    App_message_bus*                        m_app_message_bus{nullptr};
    erhe::scene::Scene&                     m_scene;
    std::shared_ptr<erhe::scene::Animation> m_animation;
    std::shared_ptr<erhe::scene::Animation_sequence> m_sequence; // never null while it is the source
    std::optional<std::size_t>              m_edit_clip;
    erhe::property::Observer_token          m_scene_observer;    // of Scene.sequence
    erhe::property::Observer_token          m_sequence_observer; // of the sequence's own properties; the clips report through its callback
    erhe::scene::Animation_evaluator        m_evaluator; // built again with every change of what the source plays
    Key_mark_cache                          m_key_marks;
    Playback_source                         m_source         {Playback_source::animation};
    Playback_state                          m_state          {Playback_state::stopped};
    Playback_loop                           m_loop           {Playback_loop::repeat};
    float                                   m_speed          {1.0f};
    Playback_time                           m_time;         // the float a seek set until the playhead moves
    Playback_time                           m_start_time;
    Playback_time                           m_end_time       {make_playback_time(10.0f)};
    Playback_time                           m_sequence_end;
    bool                                    m_apply_requested{false};
};

// The playback an edit of the item asks: that of the scene the item belongs to, null when that is no open scene.
[[nodiscard]] auto find_scene_animation(const App_context& context, const erhe::Item_base& item) -> Scene_animation*;

// The scene a window without a target shows and drives: that of the hovered viewport, else of the last hovered one, else the
// active one; null when none is open.
[[nodiscard]] auto pick_playback_scene(const App_context& context) -> std::shared_ptr<Scene_root>;

// The playback whose source plays `animation`, null when no open scene does.
[[nodiscard]] auto find_playback_of(const App_context& context, const erhe::scene::Animation& animation) -> Scene_animation*;

// Every edit of an animation, its undo and its redo call this after the change.
void on_animation_edited(
    const App_context&                             context,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    Pose_after_edit                                pose = Pose_after_edit::sample
);

// Stops each scene whose source drives a node `is_affected` accepts: an edit of the authored pose calls it first, since
// the animated layer would hide what it writes and be what it reads.
void stop_playback_targeting(const App_context& context, const std::function<bool(const erhe::scene::Node&)>& is_affected);

} // namespace editor
