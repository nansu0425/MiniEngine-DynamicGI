#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/Raytracing/RayHitDistance.hlsli"
#include "Model/DynamicGI/SameSurface.hlsli"
#include "Core/Shaders/GltfBrdf.hlsli"
#include "Core/Shaders/Random.hlsli"
#include "Core/Shaders/SpecularDemodulation.hlsli"
#include "Core/Shaders/SpecularRoughnessThresholds.hlsli"

struct NeighborRayReuse
{
    uint enabled;
    uint samples;
    float radius;
    SameSurfaceThresholds sameSurface;
};

cbuffer Constants : register(b0)
{
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint Seed;
    NeighborRayReuse Reuse;
    SpecularRoughnessThresholds RoughnessThresholds;
};

Texture2D<float4> SpecularRaySamples : register(t6);
Texture2D<float4> SpecularRayDirections : register(t7);
RWTexture2D<float4> DemodulatedSpecularRadiance : register(u0);

static const float kGoldenAngle = 2.39996322972865332;
static const float kMinReuseWeightSum = 1e-6;
static const float kMinReuseDistanceRatio = 1e-4;

struct StoredSpecularRay
{
    float3 radiance;
    float hitDistance;
    float3 direction;
    float pdf;
};

StoredSpecularRay LoadSpecularRay(uint2 pixel)
{
    const float4 sample = SpecularRaySamples[pixel];
    const float4 direction = SpecularRayDirections[pixel];
    StoredSpecularRay ray;
    ray.radiance = sample.rgb;
    ray.hitDistance = sample.a;
    ray.direction = direction.xyz;
    ray.pdf = direction.w;
    return ray;
}

float3 GetReflectionWeight(GltfBrdfInput brdf, float3 direction, float pdf)
{
    float distribution;
    return EvaluateGltfSpecularLobe(brdf, direction, distribution) * (max(0.0, dot(brdf.normal, direction)) / pdf);
}

float3 EstimateWithOwnRay(GltfBrdfInput brdf, StoredSpecularRay ray)
{
    if (ray.pdf <= 0.0)
        return 0.0;
    const float3 estimate = GetReflectionWeight(brdf, ray.direction, ray.pdf) * ray.radiance;
    return all(isfinite(estimate)) ? estimate / GetSpecularDemodulationAlbedo(brdf) : 0.0;
}

struct RatioEstimate
{
    float3 weightedRadiance;
    float3 weightSum;
};

void IncludeTap(inout RatioEstimate estimate, GltfBrdfInput brdf, float3 direction, float pdf, float3 radiance)
{
    const float3 weight = GetReflectionWeight(brdf, direction, pdf);
    if (!all(isfinite(direction)) || !all(isfinite(weight)))
        return;
    estimate.weightedRadiance += weight * radiance;
    estimate.weightSum += weight;
}

bool FindReuseDirection(SurfaceGeometry surface, float cameraDistance, SurfaceGeometry tap, StoredSpecularRay ray, out float3 direction)
{
    direction = ray.direction;
    if (!HitsAnything(ray.hitDistance))
        return true;
    const float3 toHit = tap.position + ray.hitDistance * ray.direction - surface.position;
    const float lengthSquared = dot(toHit, toHit);
    const float minDistance = kMinReuseDistanceRatio * cameraDistance;
    direction = toHit * rsqrt(lengthSquared);
    return lengthSquared > minDistance * minDistance;
}

int2 FindTapPixel(uint2 pixel, uint index, uint neighbors, float rotation)
{
    const float radius = Reuse.radius * sqrt((index + 0.5) / neighbors);
    const float angle = index * kGoldenAngle + rotation;
    return int2(floor(float2(pixel) + 0.5 + radius * float2(cos(angle), sin(angle))));
}

float3 EstimateWithNeighborRays(RasterSurface surface, GltfBrdfInput brdf, StoredSpecularRay ownRay, uint2 pixel)
{
    RatioEstimate estimate;
    estimate.weightedRadiance = 0.0;
    estimate.weightSum = 0.0;
    if (ownRay.pdf > 0.0)
        IncludeTap(estimate, brdf, ownRay.direction, ownRay.pdf, ownRay.radiance);

    SurfaceGeometry geometry;
    geometry.position = surface.position;
    geometry.geometryNormal = surface.geometryNormal;
    const float cameraDistance = distance(surface.position, ViewerPos);
    Random random = MakeRandom(Seed, pixel, 1);
    const float rotation = 2.0 * kPi * random.rand();
    const uint neighbors = Reuse.samples - 1;
    for (uint i = 0; i < neighbors; ++i)
    {
        const int2 tapPixel = FindTapPixel(pixel, i, neighbors, rotation);
        if (any(tapPixel < 0) || tapPixel.x >= (int)Width || tapPixel.y >= (int)Height)
            continue;
        const StoredSpecularRay ray = LoadSpecularRay(tapPixel);
        if (ray.pdf <= 0.0 || ray.hitDistance == 0.0)
            continue;
        SurfaceGeometry tap;
        tap.position = LoadGBufferPosition(tapPixel);
        tap.geometryNormal = LoadGBufferGeometryNormal(tapPixel);
        if (!IsSameSurface(Reuse.sameSurface, geometry, cameraDistance, tap))
            continue;
        float3 direction;
        if (!FindReuseDirection(geometry, cameraDistance, tap, ray, direction))
            continue;
        const float3 radiance = dot(surface.geometryNormal, direction) > 0.0 ? ray.radiance : 0.0;
        IncludeTap(estimate, brdf, direction, ray.pdf, radiance);
    }

    const float3 resolved = select(estimate.weightSum > kMinReuseWeightSum, estimate.weightedRadiance / estimate.weightSum, (float3)0.0);
    return select(isfinite(resolved), resolved, (float3)0.0);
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
    const StoredSpecularRay ownRay = LoadSpecularRay(DTid);
    float3 radiance;
    if (Reuse.enabled != 0)
        radiance = EstimateWithNeighborRays(surface, brdf, ownRay, DTid);
    else
        radiance = EstimateWithOwnRay(brdf, ownRay);
    DemodulatedSpecularRadiance[DTid] = float4(radiance, 0.0);
}
