#ifndef __SPECULAR_DEMODULATION_HLSLI__
#define __SPECULAR_DEMODULATION_HLSLI__

#include "Core/Shaders/GltfBrdf.hlsli"

static const float kMinSpecularDemodulationAlbedo = 1e-4;

float3 GetSpecularDemodulationAlbedo(GltfBrdfInput brdf)
{
    return max(GetGltfSpecularAlbedo(brdf), kMinSpecularDemodulationAlbedo);
}

#endif
