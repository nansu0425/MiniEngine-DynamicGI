#ifndef __SAME_SURFACE_HLSLI__
#define __SAME_SURFACE_HLSLI__

struct SameSurfaceThresholds
{
    float maxPlaneDistance;
    float minNormalCosine;
};

struct SurfaceGeometry
{
    float3 position;
    float3 geometryNormal;
};

bool IsSameSurface(SameSurfaceThresholds thresholds, SurfaceGeometry surface, float cameraDistance, SurfaceGeometry other)
{
    return abs(dot(surface.geometryNormal, other.position - surface.position)) < thresholds.maxPlaneDistance * cameraDistance &&
        dot(surface.geometryNormal, other.geometryNormal) > thresholds.minNormalCosine;
}

#endif
