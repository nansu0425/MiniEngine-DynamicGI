#ifndef __HIT_TEXTURE_LOD_HLSLI__
#define __HIT_TEXTURE_LOD_HLSLI__

#include "Model/Raytracing/RaytracingScene.hlsli"

static const float kSmallestNormalFloat = 1.175494351e-38;

static const uint kRayConeHitTextureLod = 1;

struct HitRayCone
{
    float3 direction;
    float width;
};

HitRayCone MakeSharpestHitRayCone(void)
{
    HitRayCone cone;
    cone.direction = 0.0;
    cone.width = 0.0;
    return cone;
}

struct RayCone
{
    float width;
    float spreadAngle;
};

HitRayCone GetHitRayCone(uint hitTextureLod, RayCone cone, float3 direction, float hitDistance)
{
    if (hitTextureLod != kRayConeHitTextureLod)
        return MakeSharpestHitRayCone();

    HitRayCone hitCone;
    hitCone.direction = direction;
    hitCone.width = cone.width + cone.spreadAngle * hitDistance;
    return hitCone;
}

float GetGgxReflectionDeviation(float alpha)
{
    const float alphaSquared = alpha * alpha;
    return sqrt(0.5 * alphaSquared / max(1.0 - alphaSquared, kSmallestNormalFloat));
}

struct HitTextureFootprint
{
    bool readsSharpestMip;
    float log2ProjectedWidthOverTriangleSize;
};

HitTextureFootprint MeasureHitTextureFootprint(HitRayCone cone, float3 worldEdgeCross)
{
    HitTextureFootprint footprint;
    footprint.readsSharpestMip = cone.width <= 0.0;
    const float worldArea = length(worldEdgeCross);
    const float projectedArea = max(abs(dot(cone.direction, worldEdgeCross)), kSmallestNormalFloat);
    footprint.log2ProjectedWidthOverTriangleSize = log2(cone.width) + 0.5 * log2(worldArea) - log2(projectedArea);
    return footprint;
}

float GetMaterialTextureLod(HitTriangle hitTriangle, uint texture, HitTextureFootprint footprint)
{
    if (footprint.readsSharpestMip)
        return kSharpestTextureLod;

    TriangleUV uv = hitTriangle.triangleUV0;
    if (ReadsUV1(hitTriangle.material, texture))
        uv = hitTriangle.triangleUV1;
    const float2 edge1 = uv.vertex1 - uv.vertex0;
    const float2 edge2 = uv.vertex2 - uv.vertex0;
    const float uvArea = abs(edge1.x * edge2.y - edge2.x * edge1.y);
    const uint2 size = GetMaterialTextureSize(hitTriangle, texture);
    return footprint.log2ProjectedWidthOverTriangleSize + 0.5 * log2(uvArea * size.x * size.y);
}

float4 SampleFilteredMaterialTexture(HitTriangle hitTriangle, uint texture, HitTextureFootprint footprint)
{
    return SampleMaterialTexture(hitTriangle, texture, GetMaterialTextureLod(hitTriangle, texture, footprint));
}

#endif
