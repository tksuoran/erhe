#include "erhe_verify/verify.hpp"

#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    erhe_disable_core_dumps(); // the death tests
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
