#include "Model/DynamicGI/ProbeRayHit.hlsli"
#include "Model/DynamicGI/ProbePositions.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"

cbuffer Constants : register(b0)
{
    uint DistanceTexelsPerSide;
    ProbeVolumeList Volumes;
};

Texture2D<float4> ProbesOffset : register(t0);
RWTexture2D<float> ProbesTexelDistance : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    const uint2 probeTexel = DTid.xy;
    if (any(probeTexel >= DistanceTexelsPerSide))
        return;

    const uint probe = DTid.z;
    const IrradianceProbeGrid grid = GetVolumeOfProbe(Volumes, probe).grid;
    RayHit rayHit;
    float distance;
    TraceProbeRayHit(grid, GetProbePosition(MakeProbePositions(grid, ProbesOffset), GetProbeCoordinate(grid, probe)), GetProbeTexelDirection(DistanceTexelsPerSide, probeTexel), rayHit,
        distance);
    uint2 atlasSize;
    ProbesTexelDistance.GetDimensions(atlasSize.x, atlasSize.y);
    ProbesTexelDistance[GetProbeAtlasTexel(atlasSize.x, DistanceTexelsPerSide, probe, probeTexel)] = distance;
}
