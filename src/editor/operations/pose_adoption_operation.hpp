#pragma once

#include "animation/pose_adoption.hpp"
#include "operations/operation.hpp"

#include <vector>

namespace editor {

// First in the undo entry of a property edit that adopted a pose; the operations after it write the values.
class Pose_adoption_operation : public Operation
{
public:
    explicit Pose_adoption_operation(std::vector<Pose_adoption>&& adoptions);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void announce(App_context& context) const;

    std::vector<Pose_adoption> m_adoptions;
};

}
