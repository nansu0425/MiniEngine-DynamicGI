#ifndef __GBUFFER_TEXTURES_HLSLI__
#define __GBUFFER_TEXTURES_HLSLI__

#include "Model/Renderer/GBuffer.hlsli"

Texture2D<float4> GBufferTextures[kNumGBufferTargets] : register(t0);

bool LoadGBuffer(uint2 pixel, out RasterSurface surface)
{
    float4 targets[kNumGBufferTargets];
    [unroll]
    for (uint i = 0; i < kNumGBufferTargets; ++i)
        targets[i] = GBufferTextures[i][pixel];
    return DecodeGBuffer(targets, surface);
}

float3 LoadGBufferPosition(uint2 pixel)
{
    return DecodeGBufferPosition(GBufferTextures[kGBufferPositionTarget][pixel]);
}

float3 LoadGBufferGeometryNormal(uint2 pixel)
{
    return DecodeGBufferGeometryNormal(GBufferTextures[kGBufferGeometryNormalTarget][pixel]);
}

float LoadGBufferRoughness(uint2 pixel)
{
    return DecodeGBufferRoughness(GBufferTextures[kGBufferGeometryNormalTarget][pixel]);
}

#endif
