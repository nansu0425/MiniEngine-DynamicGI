#pragma once

#include <cstdint>

enum class HitTextureLod : uint32_t { kMip0, kRayCone };

inline const char* const kHitTextureLodNames[] = { "Mip0", "Ray Cone" };
