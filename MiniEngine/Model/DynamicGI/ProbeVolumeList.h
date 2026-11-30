#pragma once

#include "Model/DynamicGI/ProbeRelocation.h"
#include "Model/DynamicGI/SpikeLimit.h"
#include "Model/Renderer/IrradianceProbeGrid.h"

__declspec(align(16)) struct ProbeVolumeConstants
{
    IrradianceProbeGrid grid;
    float blendWeight;
    float distanceSharpness;
    float backFaceDistanceScale;
    uint32_t randomRayRotation;
    uint32_t uniformRaysPerProbe;
    uint32_t guidedRaysPerProbe;
    uint32_t emissiveSamplesPerProbe;
    uint32_t classification;
    float maxBackFaceRatio;
    SpikeLimit::Constants spikeLimit;
    ProbeRelocation::Constants relocation;
};
static_assert(sizeof(ProbeVolumeConstants) == 144, "ProbeVolumeList.hlsli의 ProbeVolumeConstants가 cbuffer 배열에서 차지하는 간격과 다르다");
static_assert(offsetof(ProbeVolumeConstants, blendWeight) == 48, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 blendWeight의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, randomRayRotation) == 60, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 randomRayRotation의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, uniformRaysPerProbe) == 64, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 uniformRaysPerProbe의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, emissiveSamplesPerProbe) == 72, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 emissiveSamplesPerProbe의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, classification) == 76, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 classification의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, maxBackFaceRatio) == 80, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 maxBackFaceRatio의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, spikeLimit) == 96, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 spikeLimit의 위치가 다르다");
static_assert(offsetof(ProbeVolumeConstants, relocation) == 112, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 relocation의 위치가 다르다");

constexpr uint32_t kMaxProbeVolumes = 8;

__declspec(align(16)) struct ProbeVolumeList
{
    uint32_t volumeCount;
    uint32_t probeCount;
    ProbeVolumeConstants volumes[kMaxProbeVolumes];
};
static_assert(offsetof(ProbeVolumeList, volumes) == 16, "ProbeVolumeList.hlsli의 ProbeVolumeList와 volumes의 위치가 다르다");
