#include "Model/DynamicGI/ProbeVolumeList.hlsli"

cbuffer Constants : register(b0)
{
    uint DistanceTexelsPerSide;
    SharedProbeRays Rays;
    ProbeVolumeList Volumes;
};

Texture2D<float4> RaySamples : register(t0);
Texture2D<float> RayBackFaces : register(t1);
RWTexture2D<float2> ProbesDistance : register(u0);

float GetRayKeptDistance(ProbeVolumeConstants volume, uint2 raySample)
{
    const float distance = GetProbeRayKeptDistance(volume.grid, RaySamples[raySample].a);
    return RayBackFaces[raySample] > 0.0 ? distance * volume.backFaceDistanceScale : distance;
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    const uint2 probeTexel = DTid.xy;
    if (any(probeTexel >= DistanceTexelsPerSide))
        return;

    const uint probe = DTid.z;
    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    const ProbeRays rays = GetProbeRaysOfVolume(Rays, volume);
    const float3 texelDirection = GetProbeTexelDirection(DistanceTexelsPerSide, probeTexel);

    float2 weightedMoments = 0.0;
    float weightSum = 0.0;
    for (uint ray = 0; ray < rays.uniformRaysPerProbe; ++ray)
    {
        const float weight = pow(max(0.0, dot(texelDirection, GetUniformProbeRayDirection(rays, ray))), volume.distanceSharpness);
        const float distance = GetRayKeptDistance(volume, uint2(ray, probe));
        weightedMoments += weight * float2(distance, distance * distance);
        weightSum += weight;
    }
    const float2 moments = weightSum > 0.0 ? weightedMoments / weightSum : 0.0;

    uint2 atlasSize;
    ProbesDistance.GetDimensions(atlasSize.x, atlasSize.y);
    const uint2 texel = GetProbeAtlasTexel(atlasSize.x, DistanceTexelsPerSide, probe, probeTexel);
    ProbesDistance[texel] = lerp(ProbesDistance[texel], moments, volume.blendWeight);
}
