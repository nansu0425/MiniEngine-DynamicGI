#include "Model/DynamicGI/ProbeRays.hlsli"
#include "Model/DynamicGI/ProbeEmissiveSamples.hlsli"
#include "Model/DynamicGI/ProbePositions.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/ShaderUtility.hlsli"

cbuffer Constants : register(b0)
{
    SharedProbeEmissiveSampling EmissiveSampling;
    SharedProbeRays Rays;
    ProbeVolumeList Volumes;
};

Texture2D<float4> RaySamples : register(t0);
Texture2D<float4> EmissiveSamples : register(t1);
StructuredBuffer<EmissiveTriangle> EmissiveTriangles : register(t2);
Texture2D<float4> ProbesOffset : register(t3);
Texture2D<float4> WeightedRayDirections : register(t4);
RWTexture2D<float4> ProbesIrradiance : register(u0);

float3 EstimateIrradianceFromRaySamples(ProbeRays rays, uint probe, float3 texelDirection)
{
    float3 weightedRadiance = 0.0;
    float weightSum = 0.0;
    for (uint ray = 0; ray < GetProbeRayCount(rays); ++ray)
    {
        const float4 weightedDirection = WeightedRayDirections[uint2(ray, probe)];
        const float weight = weightedDirection.w * max(0.0, dot(texelDirection, weightedDirection.xyz));
        weightedRadiance += weight * RaySamples[uint2(ray, probe)].rgb;
        weightSum += weight;
    }
    return weightSum > 0.0 ? weightedRadiance / weightSum : 0.0;
}

float3 EstimateIrradianceFromEmissiveSamples(ProbeVolumeConstants volume, uint probe, float3 texelDirection)
{
    const ProbeEmissiveSampling sampling = GetProbeEmissiveSamplingOfVolume(EmissiveSampling, volume);
    if (!HasEmissiveSamples(sampling))
        return 0.0;

    const ProbePositions positions = MakeProbePositions(volume.grid, ProbesOffset);
    const float3 origin = GetProbePosition(positions, GetProbeCoordinate(volume.grid, probe));
    float3 weightedIrradiance = 0.0;
    for (uint sample = 0; sample < sampling.samplesPerProbe; ++sample)
    {
        const EmissivePoint emissivePoint = SampleProbeEmissivePoint(sampling, EmissiveTriangles, probe, sample);
        const float weight = max(0.0, dot(texelDirection, normalize(emissivePoint.position - origin)));
        weightedIrradiance += weight * EmissiveSamples[uint2(sample, probe)].rgb;
    }
    return weightedIrradiance / (kPi * sampling.samplesPerProbe);
}

struct StoredIrradiance
{
    float3 irradiance;
    float squaredLuminance;
};

StoredIrradiance GetStoredIrradiance(uint2 texel)
{
    const float4 stored = ProbesIrradiance[texel];
    StoredIrradiance storedIrradiance;
    storedIrradiance.irradiance = stored.rgb;
    storedIrradiance.squaredLuminance = stored.a;
    return storedIrradiance;
}

[numthreads(kProbeIrradianceTexelsPerSide, kProbeIrradianceTexelsPerSide, 1)]
void main(uint3 Gid : SV_GroupID, uint3 GTid : SV_GroupThreadID)
{
    const uint probe = Gid.x;
    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    const float3 texelDirection = GetProbeTexelDirection(kProbeIrradianceTexelsPerSide, GTid.xy);
    const float3 irradiance = EstimateIrradianceFromRaySamples(GetProbeRaysOfVolume(Rays, volume), probe, texelDirection) +
        EstimateIrradianceFromEmissiveSamples(volume, probe, texelDirection);

    uint2 atlasSize;
    ProbesIrradiance.GetDimensions(atlasSize.x, atlasSize.y);
    const uint2 texel = GetProbeAtlasTexel(atlasSize.x, kProbeIrradianceTexelsPerSide, probe, GTid.xy);
    const StoredIrradiance stored = GetStoredIrradiance(texel);
    const float3 limitedIrradiance = LimitSpike(volume.spikeLimit, MakeLuminanceMoments(stored.irradiance, stored.squaredLuminance), irradiance);
    const float limitedLuminance = RGBToLuminance(limitedIrradiance);
    const float3 blendedIrradiance = lerp(stored.irradiance, limitedIrradiance, volume.blendWeight);
    const float blendedSquaredLuminance = lerp(stored.squaredLuminance, limitedLuminance * limitedLuminance, volume.blendWeight);
    ProbesIrradiance[texel] = float4(blendedIrradiance, blendedSquaredLuminance);
}
