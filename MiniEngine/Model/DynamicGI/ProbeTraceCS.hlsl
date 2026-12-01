#include "Model/DynamicGI/ProbeRayHit.hlsli"
#include "Model/DynamicGI/ProbeGuide.hlsli"
#include "Model/DynamicGI/HitReflection.hlsli"
#include "Model/DynamicGI/ProbeEmissiveSamples.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"
#include "Model/Raytracing/HitTextureLod.hlsli"

cbuffer Constants : register(b0)
{
    uint DistanceTexelsPerSide;
    uint HitTextureLod;
    SharedProbeEmissiveSampling EmissiveSampling;
    GILights Lights;
    SharedProbeRays Rays;
    ProbeVolumeList Volumes;
};

Texture2D<float> ShadowMap : register(t0);
Texture2D<float4> ProbesIrradiance : register(t1);
Texture2D<float2> ProbesDistance : register(t2);
Texture2D<float> ProbesBackFaceRatio : register(t3);
Texture2D<float4> ProbesOffset : register(t4);
Texture2D<float2> ProbesGuide : register(t5);
SamplerComparisonState ShadowMapSampler : register(s0);
SamplerState LinearClamp : register(s1);
RWTexture2D<float4> RaySamples : register(u0);
RWTexture2D<float> RayBackFaces : register(u1);
RWTexture2D<float4> WeightedRayDirections : register(u2);

struct ProbeRaySample
{
    float3 radiance;
    float hitDistance;
    bool hitsBackFace;
};

ProbeIrradianceLookup GetProbeIrradianceLookupOfPoint(float3 position)
{
    const ProbeVolumeConstants volumeOfPoint = GetVolumeOfPoint(Volumes, position);
    const ProbeDistanceAtlas distanceAtlas = MakeProbeDistanceAtlas(ProbesDistance, DistanceTexelsPerSide);
    const ProbeVolume volume = MakeProbeVolume(MakeProbePositions(volumeOfPoint.grid, ProbesOffset), ProbesIrradiance, distanceAtlas, ProbesBackFaceRatio);
    return MakeProbeIrradianceLookup(volumeOfPoint.weighting, volume, LinearClamp);
}

ProbeRaySample TraceProbeRay(ProbeEmissiveSampling emissiveSampling, float3 origin, float3 direction, RayCone cone)
{
    ProbeRaySample sample;
    sample.hitsBackFace = false;
    RayHit rayHit;
    if (!TraceUnclampedProbeRayHit(origin, direction, rayHit, sample.hitDistance))
    {
        sample.radiance = Lights.sceneLights.skyRadiance;
        return sample;
    }
    if (HitsSingleSidedBackFace(rayHit))
    {
        sample.hitsBackFace = true;
        sample.radiance = 0.0;
        return sample;
    }

    const HitSurface surface = GetHitSurface(rayHit, GetHitRayCone(HitTextureLod, cone, direction, rayHit.t));
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, -direction);
    const ProbeIrradianceLookup probes = GetProbeIrradianceLookupOfPoint(surface.position);
    const float directionalLightVisibility = GetHitDirectionalLightVisibility(surface, Lights, ShadowMap, ShadowMapSampler);
    const float3 reflectedRadiance = GetHitReflectedRadiance(surface, brdf, Lights, directionalLightVisibility, probes);

    const float3 emissiveRadiance = HasEmissiveSamples(emissiveSampling) ? 0.0 : surface.emissive;

    sample.radiance = emissiveRadiance + reflectedRadiance;
    return sample;
}

float3 GetProbeRayDirection(ProbeRays rays, uint probe, uint ray)
{
    if (ray < rays.uniformRaysPerProbe)
        return GetUniformProbeRayDirection(rays, ray);
    return SampleProbeGuideDirection(ProbesGuide, rays, probe, ray - rays.uniformRaysPerProbe);
}

struct ProbeRayDensities
{
    float uniformRays;
    float guidedRays;
};

ProbeRayDensities GetProbeRayDensities(ProbeRays rays, uint probe, float3 direction)
{
    static const float kSphereSolidAngle = 4.0 * kPi;
    ProbeRayDensities densities;
    // 1 solid angle에 uniform ray가 몇 개?
    densities.uniformRays = rays.uniformRaysPerProbe / kSphereSolidAngle;
    // 1 solid angle에 guided ray가 몇 개?
    densities.guidedRays = rays.guidedRaysPerProbe == 0 ? 0.0 : rays.guidedRaysPerProbe * GetProbeGuideProbabilityDensity(ProbesGuide, probe, direction);
    return densities;
}

float GetProbeRayWeight(ProbeRays rays, ProbeRayDensities densities)
{
    if (rays.guidedRaysPerProbe == 0)
        return 1.0;

    // uniform ray 하나가 원래 담당하던 넓이에서 현재 ray가 차지하는 비율
    return densities.uniformRays / (densities.uniformRays + densities.guidedRays);
}

RayCone DescribeProbeRayCone(ProbeRayDensities densities)
{
    const float solidAnglePerRay = 1.0 / (densities.uniformRays + densities.guidedRays);
    RayCone cone;
    cone.width = 0.0;
    cone.spreadAngle = 2.0 * acos(clamp(1.0 - solidAnglePerRay / (2.0 * kPi), -1.0, 1.0));
    return cone;
}

void ClearRayBeyondVolume(uint2 raySample)
{
    uint2 size;
    RaySamples.GetDimensions(size.x, size.y);
    if (raySample.x >= size.x)
        return;

    WeightedRayDirections[raySample] = 0.0;
    RaySamples[raySample] = 0.0;
    RayBackFaces[raySample] = 0.0;
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    const uint ray = DTid.x;
    const uint probe = DTid.y;
    if (probe >= Volumes.probeCount)
        return;

    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    const ProbeRays rays = GetProbeRaysOfVolume(Rays, volume);
    if (ray >= GetProbeRayCount(rays))
    {
        ClearRayBeyondVolume(DTid);
        return;
    }

    const ProbePositions positions = MakeProbePositions(volume.grid, ProbesOffset);
    const float3 origin = GetProbePosition(positions, GetProbeCoordinate(volume.grid, probe));
    const float3 direction = GetProbeRayDirection(rays, probe, ray);
    const ProbeRayDensities densities = GetProbeRayDensities(rays, probe, direction);
    const ProbeRaySample sample = TraceProbeRay(GetProbeEmissiveSamplingOfVolume(EmissiveSampling, volume), origin, direction, DescribeProbeRayCone(densities));
    WeightedRayDirections[DTid] = float4(direction, GetProbeRayWeight(rays, densities));
    RaySamples[DTid] = float4(sample.radiance, sample.hitDistance);
    RayBackFaces[DTid] = sample.hitsBackFace ? 1.0 : 0.0;
}
