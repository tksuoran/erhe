#pragma once

#include "geometry_graph/geometry_graph_owner.hpp"

#include "erhe_scene/mesh.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Kit_shape_edits;
class Kit_shape_instances;
class Kit_shape_instances_holder;
class Kit_shape_version;
class Operation;

// The live drag of a value of a node in the graph of a kit shape: the placed pieces show what the release will give them,
// without an undo entry. The state of the one drag there can be is the parameter preview of Level_kits. Main thread.
class Kit_shape_drag final : public IParameter_preview
{
public:
    Kit_shape_drag(App_context& context, Kit_shape_edits& edits);
    ~Kit_shape_drag() noexcept override;

    // Implements IParameter_preview
    void step  (const std::shared_ptr<Geometry_graph_node>& node) override;
    void end   (const std::shared_ptr<Geometry_graph_node>& node) override;
    void commit(const std::shared_ptr<Geometry_graph_node>& node, std::string&& before_parameters, std::string&& after_parameters) override;

    // Once per frame: the pieces the budget of the step left out.
    void update();
    [[nodiscard]] auto get_waiting_piece_count() const -> std::size_t;
    [[nodiscard]] auto is_live_of(const std::string& id) const -> bool; // until the entry of the change is made

    // The last step that gave a shape as a version, when the last step gave none; null when it did.
    [[nodiscard]] auto make_last_good_version() const -> std::shared_ptr<const Kit_shape_version>;

    // The shape and the pieces as before the drag.
    void revert();
    // The entry of the change is made: the refresh queue gives the pieces their meshes from what they show.
    void forget();

private:
    // Selected ones, those in a view, the rest.
    static constexpr std::size_t c_rank_count = 3;

    class Piece
    {
    public:
        std::shared_ptr<erhe::scene::Mesh>                      mesh;
        std::optional<std::vector<erhe::scene::Mesh_primitive>> before; // set once a step is shown on it
        bool                                                    is_rest{false}; // its mesh places a piece: it rests on another, or carries one
    };
    class Rank
    {
    public:
        std::vector<Piece> pieces;
        std::size_t        next   {0}; // round robin, so that each has its turn while steps come faster than brushes
        std::size_t        waiting{0};
    };
    enum class Content_step : unsigned int {
        unchanged = 0, // the shape in use shows it already, or will at the release: its declaration changes
        changed,
        refused
    };

    void begin(const std::shared_ptr<Geometry_graph_node>& node);
    void collect_pieces();
    [[nodiscard]] auto run_step(const std::shared_ptr<Geometry_graph_node>& node) -> std::shared_ptr<Operation>;
    [[nodiscard]] auto show_content(const Geometry_graph_node& node, std::string& out_problem, std::string& out_problem_node_key) -> Content_step;
    // The change of the node alone, in the instances in use.
    [[nodiscard]] auto apply_parameters(const nlohmann::json& parameters, std::string& out_problem, std::string& out_problem_node_key) -> Content_step;
    // Any other: instances of the whole graph.
    [[nodiscard]] auto swap_instances(const nlohmann::json& parameters, std::string& out_problem, std::string& out_problem_node_key) -> Content_step;
    void give_parameters(const nlohmann::json& parameters);
    enum class Rest_step : unsigned int {
        as_followed = 0,
        complete // the last piece whose mesh places another came to show
    };
    auto show_pieces() -> Rest_step;

    App_context&     m_context;
    Kit_shape_edits& m_edits;

    bool                                        m_is_live{false};
    std::string                                 m_id;
    std::shared_ptr<const Kit_shape_version>    m_start;
    std::shared_ptr<Kit_shape_instances>        m_start_instances;
    std::shared_ptr<Kit_shape_instances_holder> m_holder;
    std::shared_ptr<Geometry_graph_node>        m_node;
    std::optional<std::size_t>                  m_node_index;  // set when a change of the node is of values alone
    nlohmann::json                              m_start_parameters;
    nlohmann::json                              m_good_parameters;
    bool                                        m_is_refused{false}; // the last step
    std::array<Rank, c_rank_count>              m_ranks;
    std::size_t                                 m_waiting_rest_count{0}; // of the waiting ones, those with is_rest
    bool                                        m_has_stepped{false}; // in this frame
    bool                                        m_is_follow_alone{false}; // the step that runs shows no other content
};

} // namespace editor
