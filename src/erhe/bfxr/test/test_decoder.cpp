#include "erhe_bfxr/decoder.hpp"

#include <gtest/gtest.h>

namespace erhe::bfxr::test {

TEST(Decoder, an_unknown_synth_is_an_error)
{
    std::string error;
    EXPECT_FALSE(render_sound(Sound{.synth_type = "Stackr", .name = "Old", .params = {}}, 1, error).has_value());
    EXPECT_NE(error.find("Stackr"), std::string::npos);
}

} // namespace erhe::bfxr::test
