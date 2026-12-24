#pragma once

#include "erhe_geometry/corner_frame.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

// doc/editor/operations.md "Normal commands"

namespace editor {

class App_context;
class Operation;

enum class Normal_command : unsigned int {
    reset_smooth        = 0,
    reset_flat          = 1,
    reset_by_angle      = 2,
    flatten             = 3,
    align               = 4,
    copy                = 5,
    paste_normal        = 6,
    paste_frame         = 7,
    flip_handedness     = 8,
    regenerate_tangents = 9
};

inline constexpr float c_default_reset_angle_degrees = 30.0f;

class Normal_command_options
{
public:
    float reset_angle_degrees{c_default_reset_angle_degrees}; // reset_by_angle only
};

enum class Normal_command_status : unsigned int {
    queued    = 0,
    unchanged = 1, // the selection has these values already
    copied    = 2,
    refused   = 3
};

class Normal_command_result
{
public:
    [[nodiscard]] auto is_queued() const -> bool { return status == Normal_command_status::queued; }

    Normal_command_status      status         {Normal_command_status::refused};
    std::shared_ptr<Operation> operation      {}; // one entry for all edited meshes
    std::size_t                changed_corners{0};
    std::size_t                changed_meshes {0}; // mesh primitives, those of one shared Geometry once
    std::string                message        {}; // why nothing is queued or copied
};

[[nodiscard]] auto c_str      (Normal_command command) -> const char*; // the undo entry's name
[[nodiscard]] auto get_tooltip(Normal_command command) -> const char*;

// Runs the command on the corners of the component selection; queues nothing itself.
// copied_frame holds world space values: copy writes it and the paste commands read it.
[[nodiscard]] auto make_normal_command(
    App_context&                                 context,
    Normal_command                               command,
    const Normal_command_options&                options,
    std::optional<erhe::geometry::Corner_frame>& copied_frame
) -> Normal_command_result;

} // namespace editor
