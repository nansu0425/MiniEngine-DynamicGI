#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/DynamicGI/HitReflection.hlsli"
#include "Model/Raytracing/HitSurface.hlsli"
#include "Model/Raytracing/SurfaceRay.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/Random.hlsli"
#include "Core/Shaders/SpecularDemodulation.hlsli"
#include "Core/Shaders/SpecularRoughnessThresholds.hlsli"

cbuffer Constants : register(b0)
{
    GILights Lights;
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint Seed;
    uint SamplesPerFrame;
    uint DistanceTexelsPerSide;
    ProbeWeighting Weighting;
    IrradianceProbeGrid Grid;
    SpecularRoughnessThresholds RoughnessThresholds;
};

Texture2D<float4> ProbesIrradiance : register(t6);
Texture2D<float2> ProbesDistance : register(t7);
Texture2D<float> ProbesBackFaceRatio : register(t8);
Texture2D<float4> ProbesOffset : register(t9);
Texture2D<float> ShadowMap : register(t10);
SamplerComparisonState ShadowMapSampler : register(s0);
SamplerState LinearClamp : register(s1);
RWTexture2D<float4> DemodulatedSpecularRadiance : register(u0);

float3 TraceReflectedRadiance(RayDesc ray, ProbeIrradianceLookup probes)
{
    RayHit rayHit;
    if (!TraceClosestHit(ray, kCullSingleSidedBackFaces, rayHit))
        return Lights.sceneLights.skyRadiance;

    const HitSurface surface = GetHitSurface(rayHit, kSharpestTextureLod);
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, -ray.Direction);
    return surface.emissive + GetHitReflectedRadiance(surface, brdf, Lights, ShadowMap, ShadowMapSampler, probes);
}

float3 EstimateSpecularRadiance(GltfBrdfInput brdf, RasterSurface surface, ProbeIrradianceLookup probes, inout Random random)
{
    const GltfBrdfSample reflection = SampleGltfSpecularLobe(brdf, random.rand2());
    RayDesc ray;
    if (all(reflection.weight == 0.0) || !DescribeSurfaceRay(surface.position, surface.geometryNormal, reflection.direction, ray))
        return 0.0;
    return reflection.weight * TraceReflectedRadiance(ray, probes);
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= Width || DTid.y >= Height)
        return;

    RasterSurface surface;
    if (!LoadGBuffer(DTid, surface) || UsesOnlyProbeSpecular(RoughnessThresholds, surface.roughness))
    {
        DemodulatedSpecularRadiance[DTid] = 0.0;
        return;
    }

    const float3 view = normalize(ViewerPos - surface.position);
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, view);
    const ProbeDistanceAtlas distanceAtlas = MakeProbeDistanceAtlas(ProbesDistance, DistanceTexelsPerSide);
    const ProbeVolume volume = MakeProbeVolume(MakeProbePositions(Grid, ProbesOffset), ProbesIrradiance, distanceAtlas, ProbesBackFaceRatio);
    const ProbeIrradianceLookup probes = MakeProbeIrradianceLookup(Weighting, volume, LinearClamp);

    float3 sum = 0.0;
    uint samples = 0;
    for (uint i = 0; i < SamplesPerFrame; ++i)
    {
        Random random = MakeRandom(Seed, DTid, i);
        const float3 estimate = EstimateSpecularRadiance(brdf, surface, probes, random);
        if (!all(isfinite(estimate)))
            continue;
        sum += estimate;
        ++samples;
    }
    DemodulatedSpecularRadiance[DTid] = float4(samples > 0 ? sum / (samples * GetSpecularDemodulationAlbedo(brdf)) : 0.0, 0.0);
}
