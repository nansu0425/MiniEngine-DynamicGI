#ifndef __HIT_REFLECTION_HLSLI__
#define __HIT_REFLECTION_HLSLI__

#include "Model/DynamicGI/HitLighting.hlsli"
#include "Model/DynamicGI/ProbeWeighting.hlsli"

struct ProbeIrradianceLookup
{
    ProbeWeighting weighting;
    ProbeVolume volume;
    SamplerState linearClamp;
};

ProbeIrradianceLookup MakeProbeIrradianceLookup(ProbeWeighting weighting, ProbeVolume volume, SamplerState linearClamp)
{
    ProbeIrradianceLookup lookup;
    lookup.weighting = weighting;
    lookup.volume = volume;
    lookup.linearClamp = linearClamp;
    return lookup;
}

float3 GetHitProbeIrradiance(HitSurface surface, ProbeIrradianceLookup probes)
{
    if (InterpolatesTrilinearly(probes.weighting))
        return SampleIrradianceProbes(probes.volume.irradianceAtlas, probes.linearClamp, probes.volume.positions.grid, surface.position, surface.shadingNormal);
    const ProbeLookupSurface lookupSurface = MakeProbeLookupSurface(surface.position, surface.geometryNormal, surface.shadingNormal);
    return SampleWeightedIrradianceProbes(probes.weighting, probes.volume, probes.linearClamp, lookupSurface);
}

float3 GetHitReflectedRadiance(HitSurface surface, GltfBrdfInput brdf, GILights lights, Texture2D<float> shadowMap, SamplerComparisonState shadowMapSampler,
    ProbeIrradianceLookup probes)
{
    const float3 indirectRadiance = kPi * EvaluateGltfDiffuseLobeForIrradiance(brdf) * GetHitProbeIrradiance(surface, probes);
    const float3 directRadiance = GetHitDirectRadiance(surface, brdf, lights, shadowMap, shadowMapSampler);
    return directRadiance + indirectRadiance;
}

#endif
