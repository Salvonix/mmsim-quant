#include <doctest/doctest.h>

#include "mmsim/version.hpp"

TEST_CASE("version matches the project version") {
    CHECK(mmsim::version() == "0.1.0");
}
