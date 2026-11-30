#ifndef __HIT_LIGHTING_HLSLI__
#define __HIT_LIGHTING_HLSLI__

#include "Model/Raytracing/HitSurface.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/SurfaceShading.hlsli"
#include "Core/Shaders/SceneLights.hlsli"
#include "Model/Raytracing/LocalLightReflection.hlsli"

struct GILights
{
    SceneLights sceneLights;
    float4x4 shadowMatrix;
};

float GetHitShadowMapVisibility(HitSurface surface, GILights lights, Texture2D<float> shadowMap, SamplerComparisonState shadowMapSampler)
{
    const bool lit = any(lights.sceneLights.directionalLightIlluminance != 0.0);
    const float3 shadowCoord = mul(lights.shadowMatrix, float4(surface.position, 1.0)).xyz;
    return lit ? GetDirectionalLightVisibility(shadowMap, shadowMapSampler, shadowCoord, surface.vertexNormal, lights.sceneLights.directionalLightDirection) : 0.0;
}

float3 GetHitDirectRadiance(HitSurface surface, GltfBrdfInput brdf, GILights lights, float directionalLightVisibility)
{
    const float3 directionalLightRadiance = EvaluateGltfBrdf(brdf, lights.sceneLights.directionalLightDirection) * lights.sceneLights.directionalLightIlluminance * (max(0.0, dot(surface.shadingNormal, lights.sceneLights.directionalLightDirection)) * directionalLightVisibility);
    return directionalLightRadiance + ReflectLocalLights(surface, brdf, lights.sceneLights);
}

#endif
