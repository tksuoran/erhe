#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include <gtest/gtest.h>

namespace editor {

TEST(Material_maker_placeholder, builds)
{
    EXPECT_NE(get_texture_node_descriptor("fill2_shape"), nullptr);
}

} // namespace editor
