#ifndef __SPIKE_LIMIT_HLSLI__
#define __SPIKE_LIMIT_HLSLI__

#include "Core/Shaders/ShaderUtility.hlsli"

struct SpikeLimit
{
    float sigmas;
    float floor;
};

struct LuminanceMoments
{
    float mean;
    float meanSquare;
};

LuminanceMoments MakeLuminanceMoments(float3 meanRadiance, float meanSquaredLuminance)
{
    LuminanceMoments moments;
    moments.mean = RGBToLuminance(meanRadiance);
    moments.meanSquare = meanSquaredLuminance;
    return moments;
}

float3 LimitSpike(SpikeLimit limit, LuminanceMoments moments, float3 radiance)
{
    if (limit.sigmas <= 0.0)
        return radiance;

    const float luminanceDeviation = sqrt(max(0.0, moments.meanSquare - moments.mean * moments.mean));
    const float largestLuminance = max(moments.mean + limit.sigmas * luminanceDeviation, limit.floor);
    const float luminance = RGBToLuminance(radiance);
    return luminance > largestLuminance ? radiance * (largestLuminance / luminance) : radiance;
}

#endif
