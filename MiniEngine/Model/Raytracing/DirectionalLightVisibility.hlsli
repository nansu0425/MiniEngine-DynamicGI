#ifndef __DIRECTIONAL_LIGHT_VISIBILITY_HLSLI__
#define __DIRECTIONAL_LIGHT_VISIBILITY_HLSLI__

#include "Model/Raytracing/RaytracingScene.hlsli"
#include "Model/Raytracing/SurfaceRay.hlsli"

template<typename Surface>
bool IsDirectionalLightVisible(Surface surface, float3 lightDirection)
{
    RayDesc ray;
    return DescribeSurfaceRay(surface.position, surface.geometryNormal, lightDirection, ray) && !IsOccluded(ray, kCullSingleSidedBackFaces);
}

#endif
