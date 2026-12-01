#pragma once

#include "Core/pch.h"

#include <algorithm>

constexpr uint32_t kProbeIrradianceTexelsPerSide = 8;

__declspec(align(16)) struct IrradianceProbeGrid
{
    Math::Vector3 origin;
    Math::Vector3 spacing;
    uint32_t counts[3];
    uint32_t firstProbe;
};
static_assert(sizeof(IrradianceProbeGrid) == 48, "IrradianceProbes.hlsli의 IrradianceProbeGrid와 크기가 다르다");

inline float GetShortestProbeSpacing(const IrradianceProbeGrid& grid)
{
    return std::min({ (float)grid.spacing.GetX(), (float)grid.spacing.GetY(), (float)grid.spacing.GetZ() });
}

inline uint32_t GetProbeCount(const IrradianceProbeGrid& grid)
{
    return grid.counts[0] * grid.counts[1] * grid.counts[2];
}

inline DirectX::XMUINT3 GetProbeCoordinate(const IrradianceProbeGrid& grid, uint32_t probe)
{
    const uint32_t probeInGrid = probe - grid.firstProbe;
    return DirectX::XMUINT3(probeInGrid % grid.counts[0], (probeInGrid / grid.counts[0]) % grid.counts[1], probeInGrid / (grid.counts[0] * grid.counts[1]));
}

inline uint32_t GetProbeIndex(const IrradianceProbeGrid& grid, const DirectX::XMUINT3& coordinate)
{
    return grid.firstProbe + coordinate.x + (coordinate.y + coordinate.z * grid.counts[1]) * grid.counts[0];
}

inline Math::Vector3 GetProbeGridPosition(const IrradianceProbeGrid& grid, uint32_t probe)
{
    const DirectX::XMUINT3 coordinate = GetProbeCoordinate(grid, probe);
    return grid.origin + Math::Vector3((float)coordinate.x, (float)coordinate.y, (float)coordinate.z) * grid.spacing;
}
