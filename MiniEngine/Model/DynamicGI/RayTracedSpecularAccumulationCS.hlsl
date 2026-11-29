#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/Raytracing/CameraRays.hlsli"
#include "Core/Shaders/SpecularRoughnessThresholds.hlsli"
#include "Model/DynamicGI/SameSurface.hlsli"

cbuffer Constants : register(b0)
{
    float4x4 ViewProj;
    float4x4 HistoryViewProj;
    CameraRays HistoryRays;
    SpecularRoughnessThresholds RoughnessThresholds;
    SameSurfaceThresholds HistorySameSurfaceThresholds;
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint HasHistory;
    uint MaxAccumulatedFrames;
};

Texture2D<float4> DemodulatedSpecularRadiance : register(t6);
Texture2D<float4> DemodulatedRadianceHistory : register(t7);
Texture2D<float4> GeometryHistory : register(t8);
RWTexture2D<float4> AccumulatedDemodulatedSpecularRadiance : register(u0);
RWTexture2D<float4> NextDemodulatedRadianceHistory : register(u1);
RWTexture2D<float4> NextGeometryHistory : register(u2);

bool ProjectToPixel(float4x4 viewProj, float3 position, out float2 pixel)
{
    const float4 clip = mul(viewProj, float4(position, 1.0));
    const float2 ndc = clip.xy / clip.w;
    pixel = float2(0.5 * Width * (ndc.x + 1.0), 0.5 * Height * (1.0 - ndc.y));
    return clip.w > 0.0 && all(isfinite(pixel));
}

bool IsTapRangeOnScreen(float2 historyPixel)
{
    return all(isfinite(historyPixel)) && all(historyPixel >= -1.0) && historyPixel.x < Width && historyPixel.y < Height;
}

float4 DescribeGeometryHistory(RasterSurface surface)
{
    return float4(surface.geometryNormal, distance(surface.position, ViewerPos));
}

float3 GetHistoryPosition(int2 texel, float cameraDistance)
{
    const RayDesc ray = GetViewportRay(HistoryRays, float2(texel) + 0.5 - HistoryRays.viewportOffset);
    return ray.Origin + cameraDistance * ray.Direction;
}

bool SeesSameSurface(SurfaceGeometry surface, float cameraDistance, int2 texel)
{
    const float4 geometry = GeometryHistory[texel];
    SurfaceGeometry history;
    history.position = GetHistoryPosition(texel, geometry.w);
    history.geometryNormal = geometry.xyz;
    return IsSameSurface(HistorySameSurfaceThresholds, surface, cameraDistance, history);
}

float4 ReprojectHistory(RasterSurface surface, uint2 pixel)
{
    if (HasHistory == 0)
        return 0.0;

    float2 historyProjection, currentProjection;
    if (!ProjectToPixel(HistoryViewProj, surface.position, historyProjection) || !ProjectToPixel(ViewProj, surface.position, currentProjection))
        return 0.0;
    const float2 historyPixel = float2(pixel) + historyProjection - currentProjection;
    if (!IsTapRangeOnScreen(historyPixel))
        return 0.0;
    const float2 firstTexel = floor(historyPixel);
    const float2 fraction = historyPixel - firstTexel;
    const float cameraDistance = distance(surface.position, ViewerPos);
    SurfaceGeometry surfaceGeometry;
    surfaceGeometry.position = surface.position;
    surfaceGeometry.geometryNormal = surface.geometryNormal;

    float4 sum = 0.0;
    float weightSum = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const int2 offset = int2(i & 1, i >> 1);
        const int2 texel = int2(firstTexel) + offset;
        if (any(texel < 0) || texel.x >= (int)Width || texel.y >= (int)Height)
            continue;
        const float4 history = DemodulatedRadianceHistory[texel];
        if (history.a <= 0.0 || !SeesSameSurface(surfaceGeometry, cameraDistance, texel))
            continue;
        const float2 axisWeights = lerp(1.0 - fraction, fraction, float2(offset));
        const float weight = axisWeights.x * axisWeights.y;
        sum += weight * history;
        weightSum += weight;
    }
    return weightSum > 0.0 ? sum / weightSum : 0.0;
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= Width || DTid.y >= Height)
        return;

    RasterSurface surface;
    if (!LoadGBuffer(DTid, surface) || UsesOnlyProbeSpecular(RoughnessThresholds, surface.roughness))
    {
        AccumulatedDemodulatedSpecularRadiance[DTid] = 0.0;
        NextDemodulatedRadianceHistory[DTid] = 0.0;
        NextGeometryHistory[DTid] = 0.0;
        return;
    }

    const float4 history = ReprojectHistory(surface, DTid);
    const float frames = min(history.a + 1.0, (float)MaxAccumulatedFrames);
    const float3 current = DemodulatedSpecularRadiance[DTid].rgb;
    const float4 accumulated = float4(frames <= 1.0 ? current : lerp(history.rgb, current, 1.0 / frames), frames);
    AccumulatedDemodulatedSpecularRadiance[DTid] = accumulated;
    NextDemodulatedRadianceHistory[DTid] = accumulated;
    NextGeometryHistory[DTid] = DescribeGeometryHistory(surface);
}
