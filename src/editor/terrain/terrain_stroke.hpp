#pragma once

#include "operations/live_edit.hpp"
#include "terrain/terrain_content_follow.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_color.hpp"
#include "erhe_terrain/terrain_surface.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace erhe { class Hierarchy; }

namespace editor {

class App_context;
class Terrain;

// What Terrain_stroke::end() did.
enum class Terrain_stroke_end : unsigned int
{
    recorded = 0, // one undo entry
    unchanged     // no sample changed: nothing recorded
};

// When a stroke rebuilds the chunks its dabs dirty.
enum class Terrain_chunk_rebuild : unsigned int
{
    per_dab = 0, // on the frame of each dab: the tool, whose stroke is drawn while it runs
    at_end       // once, before end() or cancel(): MCP, whose dabs run in one call with nothing drawn between them
};

[[nodiscard]] auto c_str(Terrain_stroke_end end) -> const char*;

// One stroke of a terrain over its heights, its surface map, its walkability layer or its color layer, shared by the Terrain tool and MCP terrain_stroke
// (doc/editor/terrain.md "Strokes"): a live edit of the operation stack from begin() to end() or cancel(); main thread.
class Terrain_stroke
{
public:
    explicit Terrain_stroke(App_context& context);
    ~Terrain_stroke() noexcept;
    Terrain_stroke(const Terrain_stroke&) = delete;
    auto operator=(const Terrain_stroke&) -> Terrain_stroke& = delete;

    // Called after the stack abandoned the stroke (a scene close, the shutdown) and the samples were restored.
    void set_abandon_callback(std::function<void()> callback);

    // The settings passed terrain_brush_refusal(); the flatten reference is the height under world_position. The
    // stroke edits the layer of the settings' operation. Empty when the stroke began, else the reason.
    [[nodiscard]] auto begin(
        const std::shared_ptr<Terrain>& terrain,
        const Terrain_brush_settings&   settings,
        glm::vec3                       world_position,
        Terrain_chunk_rebuild           chunk_rebuild
    ) -> std::string;
    // The settings of the next dabs (the flatten reference and the smudge patch are kept); they passed
    // terrain_brush_refusal() and keep the stroke's layer.
    void set_settings(const Terrain_brush_settings& settings);
    // One dab at world (x, z); a smudge carries its patch (doc/erhe/terrain.md "Smudge"). Empty, else why the dab was
    // refused.
    [[nodiscard]] auto dab(glm::vec3 world_position, float time_step) -> std::string;
    // A height stroke with Terrain_content_follow::move moves the content standing on the terrain in its entry.
    [[nodiscard]] auto end   (Terrain_content_follow content_follow) -> Terrain_stroke_end;
    // Writes the samples from before the stroke back; records nothing.
    void               cancel();

    [[nodiscard]] auto is_open           () const -> bool;
    [[nodiscard]] auto get_terrain       () const -> Terrain*; // null when closed
    [[nodiscard]] auto get_settings      () const -> const Terrain_brush_settings&;
    [[nodiscard]] auto get_dab_count     () const -> std::size_t; // of the open or the last stroke
    // The most chunks one rebuild of the open or the last stroke built (per dab, or the one at the end).
    [[nodiscard]] auto get_max_rebuild_chunks() const -> std::size_t;
    // The collision bodies the last end() built: none for a surface, walkability or color stroke.
    [[nodiscard]] auto get_rebuilt_body_count() const -> std::size_t;
    // The content nodes the last end() moved (doc/editor/terrain.md "Content on the terrain").
    [[nodiscard]] auto get_moved_content_count() const -> std::size_t;

private:
    void rebuild_pending();
    void restore_before();
    void finish_record();
    [[nodiscard]] auto is_record_empty() const -> bool;
    void close();
    void on_abandoned();

    App_context&                                 m_context;
    std::shared_ptr<Terrain>                     m_terrain;
    Terrain_brush_settings                       m_settings;
    float                                        m_reference_height{0.0f}; // flatten
    erhe::terrain::Height_smudge_patch           m_smudge_patch;           // smudge
    erhe::terrain::Surface_smudge_patch          m_surface_smudge_patch;   // material smudge
    Live_edit_token                              m_token;
    Terrain_layer                                m_layer{Terrain_layer::heights};
    erhe::terrain::Dab_scratch                   m_scratch;
    erhe::terrain::Stroke_record                 m_record;         // heights
    erhe::terrain::Surface_dab_scratch           m_surface_scratch;
    erhe::terrain::Surface_stroke_record         m_surface_record; // surface map
    erhe::terrain::Walkability_dab_scratch       m_walkability_scratch;
    erhe::terrain::Walkability_stroke_record     m_walkability_record; // walkability layer
    erhe::terrain::Color_dab_scratch             m_color_scratch;
    erhe::terrain::Color_stroke_record           m_color_record;   // color layer
    Terrain_chunk_rebuild                        m_chunk_rebuild{Terrain_chunk_rebuild::per_dab};
    std::vector<erhe::terrain::Sample_rectangle> m_rectangles; // the tiles a restore writes
    std::vector<erhe::terrain::Sample_rectangle> m_pending;    // at_end: the rectangles the dabs changed since the last rebuild
    std::function<void()>                        m_abandon_callback;
    std::size_t                                  m_dab_count{0};
    std::size_t                                  m_max_rebuild_chunks{0};
    std::size_t                                  m_rebuilt_body_count{0};
    std::vector<Terrain_content_move>            m_content_moves; // of the last end(), capacity kept
    std::vector<erhe::Hierarchy*>                m_walk_stack;    // the content walk's scratch
    std::size_t                                  m_moved_content_count{0};
};

} // namespace editor
