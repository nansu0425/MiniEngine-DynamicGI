#pragma once

#include "Model/DynamicGI/ProbeRelocation.h"
#include "Model/DynamicGI/ProbeWeighting.h"
#include "Model/DynamicGI/SpikeLimit.h"
#include "Model/Renderer/IrradianceProbeGrid.h"

__declspec(align(16)) struct ProbeVolumeConstants
{
    IrradianceProbeGrid grid;
    DirectX::XMFLOAT3 boundsMin;
    float blendWeight;
    DirectX::XMFLOAT3 boundsMax;
    float distanceSharpness;
    float backFaceDistanceScale;
    uint32_t randomRayRotation;
    uint32_t uniformRaysPerProbe;
    uint32_t guidedRaysPerProbe;
    uint32_t emissiveSamplesPerProbe;
    ProbeWeighting::Constants weighting;
    SpikeLimit::Constants spikeLimit;
    ProbeRelocation::Constants relocation;
};
static_assert(sizeof(ProbeVolumeConstants) == 208, "ProbeVolumeList.hlsli의 ProbeVolumeConstants가 cbuffer 배열에서 차지하는 간격과 다르다");
static_assert(offsetof(ProbeVolumeConstants, boundsMin) == 48, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 boundsMin의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, blendWeight) == 60, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 blendWeight의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, boundsMax) == 64, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 boundsMax의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, distanceSharpness) == 76, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 distanceSharpness의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, randomRayRotation) == 84, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 randomRayRotation의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, uniformRaysPerProbe) == 88, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 uniformRaysPerProbe의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, emissiveSamplesPerProbe) == 96, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 emissiveSamplesPerProbe의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, weighting) == 112, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 weighting의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, spikeLimit) == 160, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 spikeLimit의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, relocation) == 176, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 relocation의 위치가 다르다");

constexpr uint32_t kMaxProbeVolumes = 8;

__declspec(align(16)) struct ProbeVolumeList
{
    uint32_t volumeCount;
    uint32_t probeCount;
    ProbeVolumeConstants volumes[kMaxProbeVolumes];
};
static_assert(offsetof(ProbeVolumeList, volumes) == 16, "ProbeVolumeList.hlsli의 ProbeVolumeList와 volumes의 위치가 다르다");

inline uint32_t FindVolumeIndexOfProbe(const ProbeVolumeList& list, uint32_t probe)
{
    uint32_t volume = 0;
    for (uint32_t candidate = 1; candidate < list.volumeCount; ++candidate)
    {
        if (probe >= list.volumes[candidate].grid.firstProbe)
            volume = candidate;
    }
    return volume;
}

inline const ProbeVolumeConstants& FindVolumeOfProbe(const ProbeVolumeList& list, uint32_t probe)
{
    return list.volumes[FindVolumeIndexOfProbe(list, probe)];
}
