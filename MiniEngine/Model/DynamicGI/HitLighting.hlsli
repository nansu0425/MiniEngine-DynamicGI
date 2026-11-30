#ifndef __HIT_LIGHTING_HLSLI__
#define __HIT_LIGHTING_HLSLI__

#include "Model/Raytracing/HitSurface.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/SurfaceShading.hlsli"
#include "Core/Shaders/SceneLights.hlsli"
#include "Model/Raytracing/LocalLightReflection.hlsli"
#include "Model/Raytracing/DirectionalLightVisibility.hlsli"

struct GILights
{
    SceneLights sceneLights;
    float4x4 shadowMatrix;
};

float GetHitDirectionalLightVisibility(HitSurface surface, GILights lights, Texture2D<float> shadowMap, SamplerComparisonState shadowMapSampler)
{
    if (all(lights.sceneLights.directionalLightIlluminance == 0.0))
        return 0.0;
    if (lights.sceneLights.directionalLightShadow == kDirectionalLightShadowRay)
        return IsDirectionalLightVisible(surface, lights.sceneLights.directionalLightDirection) ? 1.0 : 0.0;
    const float3 shadowCoord = mul(lights.shadowMatrix, float4(surface.position, 1.0)).xyz;
    return GetDirectionalLightVisibility(shadowMap, shadowMapSampler, shadowCoord, surface.vertexNormal, lights.sceneLights.directionalLightDirection);
}

float3 GetHitDirectRadiance(HitSurface surface, GltfBrdfInput brdf, GILights lights, float directionalLightVisibility)
{
    const float3 directionalLightRadiance = EvaluateGltfBrdf(brdf, lights.sceneLights.directionalLightDirection) * lights.sceneLights.directionalLightIlluminance * (max(0.0, dot(surface.shadingNormal, lights.sceneLights.directionalLightDirection)) * directionalLightVisibility);
    return directionalLightRadiance + ReflectLocalLights(surface, brdf, lights.sceneLights);
}

#endif
