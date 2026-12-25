#pragma once

#include <cstddef>

namespace ion {
// Audio is made in blocks of this many frames.
inline constexpr std::size_t kBlockSize = 64;
}  // namespace ion
