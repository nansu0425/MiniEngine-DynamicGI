#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/DynamicGI/SameSurface.hlsli"

cbuffer Constants : register(b0)
{
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint TapSpacing;
    SameSurfaceThresholds SameSurface;
};

Texture2D<float4> DemodulatedSpecularRadiance : register(t6);
RWTexture2D<float4> FilteredDemodulatedSpecularRadiance : register(u0);

struct SurfaceGeometryAndRoughness
{
    SurfaceGeometry geometry;
    float roughness;
};

SurfaceGeometryAndRoughness LoadSurfaceGeometryAndRoughness(uint2 pixel)
{
    SurfaceGeometryAndRoughness surface;
    surface.geometry.position = LoadGBufferPosition(pixel);
    surface.geometry.geometryNormal = LoadGBufferGeometryNormal(pixel);
    surface.roughness = LoadGBufferRoughness(pixel);
    return surface;
}

float GetRoughnessWeight(float centerRoughness, float tapRoughness)
{
    return saturate(1.0 - abs(centerRoughness - tapRoughness) / (0.99 * centerRoughness * centerRoughness + 0.01));
}

float GetTapWeight(SurfaceGeometryAndRoughness center, float cameraDistance, SurfaceGeometryAndRoughness tap)
{
    if (!IsSameSurface(SameSurface, center.geometry, cameraDistance, tap.geometry))
        return 0.0;
    return GetRoughnessWeight(center.roughness, tap.roughness);
}

bool HasRadiance(float4 radiance)
{
    return radiance.a > 0.0;
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= Width || DTid.y >= Height)
        return;

    const float4 centerRadiance = DemodulatedSpecularRadiance[DTid];
    if (!HasRadiance(centerRadiance))
    {
        FilteredDemodulatedSpecularRadiance[DTid] = 0.0;
        return;
    }

    const SurfaceGeometryAndRoughness center = LoadSurfaceGeometryAndRoughness(DTid);
    const float cameraDistance = distance(center.geometry.position, ViewerPos);
    float3 weightedRadiance = centerRadiance.rgb;
    float weightSum = 1.0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            if (x == 0 && y == 0)
                continue;
            const int2 tapPixel = int2(DTid) + int2(x, y) * (int)TapSpacing;
            if (any(tapPixel < 0) || tapPixel.x >= (int)Width || tapPixel.y >= (int)Height)
                continue;
            const float4 tapRadiance = DemodulatedSpecularRadiance[tapPixel];
            if (!HasRadiance(tapRadiance))
                continue;
            const float weight = GetTapWeight(center, cameraDistance, LoadSurfaceGeometryAndRoughness(tapPixel));
            weightedRadiance += weight * tapRadiance.rgb;
            weightSum += weight;
        }
    }
    FilteredDemodulatedSpecularRadiance[DTid] = float4(weightedRadiance / weightSum, centerRadiance.a);
}
