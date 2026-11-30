#ifndef __GBUFFER_HLSLI__
#define __GBUFFER_HLSLI__

#include "Model/Renderer/RasterSurface.hlsli"

static const uint kNumGBufferTargets = 6;

struct GBufferTargets
{
    float4 positionAndCoverage : SV_Target0;
    float4 shadingNormalAndMetallic : SV_Target1;
    float4 geometryNormalAndRoughness : SV_Target2;
    float4 baseColor : SV_Target3;
    float4 emissive : SV_Target4;
    float4 vertexNormal : SV_Target5;
};

GBufferTargets EncodeGBuffer(RasterSurface surface)
{
    GBufferTargets targets;
    targets.positionAndCoverage = float4(surface.position, 1.0);
    targets.shadingNormalAndMetallic = float4(surface.shadingNormal, surface.metallic);
    targets.geometryNormalAndRoughness = float4(surface.geometryNormal, surface.roughness);
    targets.baseColor = surface.baseColor;
    targets.emissive = float4(surface.emissive, 0.0);
    targets.vertexNormal = float4(surface.vertexNormal, 0.0);
    return targets;
}

static const uint kGBufferPositionTarget = 0;
static const uint kGBufferGeometryNormalTarget = 2;

float3 DecodeGBufferPosition(float4 positionAndCoverage)
{
    return positionAndCoverage.xyz;
}

float3 DecodeGBufferGeometryNormal(float4 geometryNormalAndRoughness)
{
    return geometryNormalAndRoughness.xyz;
}

float DecodeGBufferRoughness(float4 geometryNormalAndRoughness)
{
    return geometryNormalAndRoughness.w;
}

bool DecodeGBuffer(float4 targets[kNumGBufferTargets], out RasterSurface surface)
{
    surface.position = DecodeGBufferPosition(targets[kGBufferPositionTarget]);
    surface.shadingNormal = targets[1].xyz;
    surface.metallic = targets[1].w;
    surface.geometryNormal = DecodeGBufferGeometryNormal(targets[kGBufferGeometryNormalTarget]);
    surface.roughness = DecodeGBufferRoughness(targets[kGBufferGeometryNormalTarget]);
    surface.baseColor = targets[3];
    surface.emissive = targets[4].rgb;
    surface.vertexNormal = targets[5].xyz;
    return targets[kGBufferPositionTarget].w != 0.0;
}

#endif
