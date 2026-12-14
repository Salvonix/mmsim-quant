#pragma once

#include <string_view>

namespace mmsim {

// Library version, kept in step with the CMake project version.
std::string_view version() noexcept;

}  // namespace mmsim
