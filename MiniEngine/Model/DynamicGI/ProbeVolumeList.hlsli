#ifndef __PROBE_VOLUME_LIST_HLSLI__
#define __PROBE_VOLUME_LIST_HLSLI__

#include "Core/Shaders/IrradianceProbes.hlsli"
#include "Model/DynamicGI/ProbeRays.hlsli"
#include "Model/DynamicGI/SpikeLimit.hlsli"

static const uint kMaxProbeVolumes = 8;

struct ProbeVolumeConstants
{
    IrradianceProbeGrid grid;
    float blendWeight;
    float distanceSharpness;
    float backFaceDistanceScale;
    uint randomRayRotation;
    SpikeLimit spikeLimit;
};

struct ProbeVolumeList
{
    uint volumeCount;
    uint probeCount;
    ProbeVolumeConstants volumes[kMaxProbeVolumes];
};

ProbeVolumeConstants GetVolumeOfProbe(ProbeVolumeList list, uint probe)
{
    uint volume = 0;
    for (uint candidate = 1; candidate < list.volumeCount; ++candidate)
    {
        if (probe >= list.volumes[candidate].grid.firstProbe)
            volume = candidate;
    }
    return list.volumes[volume];
}

ProbeRays GetProbeRaysOfVolume(ProbeRays rays, ProbeVolumeConstants volume)
{
    if (volume.randomRayRotation == 0)
        rays.rotation = float4x4(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0);
    return rays;
}

#endif
