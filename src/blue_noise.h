#pragma once
// Blue-noise threshold map for ordered dithering. Portable C++ so it can be unit-tested.
#include <cstdint>
#include <vector>

namespace glyphwall {

// Builds a size x size tileable blue-noise rank map with Ulichney's void-and-cluster method.
// Returns size*size ranks: a permutation of 0 .. size*size-1, row-major. Deterministic for a given seed.
// 64x64 takes a few tens of milliseconds.
std::vector<uint16_t> MakeBlueNoise(int size, uint32_t seed = 0x9E3779B9u);

}  // namespace glyphwall
