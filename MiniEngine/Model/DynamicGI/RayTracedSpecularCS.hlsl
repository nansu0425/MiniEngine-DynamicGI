#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/DynamicGI/HitReflection.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"
#include "Model/Raytracing/HitSurface.hlsli"
#include "Model/Raytracing/HitTextureLod.hlsli"
#include "Model/Raytracing/RayHitDistance.hlsli"
#include "Model/Raytracing/SurfaceRay.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/Random.hlsli"
#include "Core/Shaders/SpecularRoughnessThresholds.hlsli"

struct SpecularHitTextureLod
{
    uint method;
    float pixelConeAngle;
    float roughnessConeAngleScale;
};

cbuffer Constants : register(b0)
{
    GILights Lights;
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint Seed;
    uint DistanceTexelsPerSide;
    ProbeVolumeList Volumes;
    SpecularRoughnessThresholds RoughnessThresholds;
    SpecularHitTextureLod HitTextureLod;
};

Texture2D<float4> ProbesIrradiance : register(t6);
Texture2D<float2> ProbesDistance : register(t7);
Texture2D<float> ProbesBackFaceRatio : register(t8);
Texture2D<float4> ProbesOffset : register(t9);
Texture2D<float> ShadowMap : register(t10);
SamplerComparisonState ShadowMapSampler : register(s0);
SamplerState LinearClamp : register(s1);
RWTexture2D<float4> SpecularRaySamples : register(u0);
RWTexture2D<float4> SpecularRayDirections : register(u1);

struct SpecularRaySample
{
    float3 radiance;
    float hitDistance;
};

ProbeIrradianceLookup GetProbeIrradianceLookupOfPoint(float3 position)
{
    const ProbeVolumeConstants volumeOfPoint = GetVolumeOfPoint(Volumes, position);
    const ProbeDistanceAtlas distanceAtlas = MakeProbeDistanceAtlas(ProbesDistance, DistanceTexelsPerSide);
    const ProbeVolume volume = MakeProbeVolume(MakeProbePositions(volumeOfPoint.grid, ProbesOffset), ProbesIrradiance, distanceAtlas, ProbesBackFaceRatio);
    return MakeProbeIrradianceLookup(volumeOfPoint.weighting, volume, LinearClamp);
}

SpecularRaySample TraceSpecularRay(RayDesc ray, RayCone cone)
{
    SpecularRaySample sample;
    RayHit rayHit;
    if (!TraceClosestHit(ray, kCullSingleSidedBackFaces, rayHit))
    {
        sample.radiance = Lights.sceneLights.skyRadiance;
        sample.hitDistance = kRayMissDistance;
        return sample;
    }

    const HitSurface surface = GetHitSurface(rayHit, GetHitRayCone(HitTextureLod.method, cone, ray.Direction, rayHit.t));
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, -ray.Direction);
    const ProbeIrradianceLookup probes = GetProbeIrradianceLookupOfPoint(surface.position);
    const float directionalLightVisibility = GetHitDirectionalLightVisibility(surface, Lights, ShadowMap, ShadowMapSampler);
    sample.radiance = surface.emissive + GetHitReflectedRadiance(surface, brdf, Lights, directionalLightVisibility, probes);
    sample.hitDistance = rayHit.t;
    return sample;
}

RayCone DescribeReflectedRayCone(GltfBrdfInput brdf, RasterSurface surface)
{
    RayCone cone;
    cone.width = HitTextureLod.pixelConeAngle * distance(ViewerPos, surface.position);
    cone.spreadAngle = HitTextureLod.pixelConeAngle + HitTextureLod.roughnessConeAngleScale * GetGgxReflectionDeviation(brdf.alpha);
    return cone;
}

struct SpecularRay
{
    GltfBrdfSample reflection;
    SpecularRaySample sample;
};

SpecularRay SampleSpecularRay(GltfBrdfInput brdf, RasterSurface surface, inout Random random)
{
    SpecularRay specularRay;
    specularRay.reflection = SampleGltfSpecularLobe(brdf, random.rand2());
    specularRay.sample.radiance = 0.0;
    specularRay.sample.hitDistance = 0.0;
    RayDesc ray;
    if (specularRay.reflection.pdf > 0.0 && DescribeSurfaceRay(surface.position, surface.geometryNormal, specularRay.reflection.direction, ray))
        specularRay.sample = TraceSpecularRay(ray, DescribeReflectedRayCone(brdf, surface));
    return specularRay;
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= Width || DTid.y >= Height)
        return;

    RasterSurface surface;
    if (!LoadGBuffer(DTid, surface) || UsesOnlyProbeSpecular(RoughnessThresholds, surface.roughness))
    {
        SpecularRaySamples[DTid] = 0.0;
        SpecularRayDirections[DTid] = 0.0;
        return;
    }

    const float3 view = normalize(ViewerPos - surface.position);
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, view);
    Random random = MakeRandom(Seed, DTid, 0);
    const SpecularRay specularRay = SampleSpecularRay(brdf, surface, random);
    const bool hasRaySample = specularRay.reflection.pdf > 0.0 && all(isfinite(specularRay.sample.radiance));
    SpecularRaySamples[DTid] = hasRaySample ? float4(specularRay.sample.radiance, specularRay.sample.hitDistance) : 0.0;
    SpecularRayDirections[DTid] = hasRaySample ? float4(specularRay.reflection.direction, specularRay.reflection.pdf) : 0.0;
}
