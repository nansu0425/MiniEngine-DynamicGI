#ifndef __PROBE_WEIGHTING_CONSTANTS_HLSLI__
#define __PROBE_WEIGHTING_CONSTANTS_HLSLI__

struct ProbeWeighting
{
    uint visibility;
    float selfShadowBias;
    float chebyshevExponent;
    float weightCrushThreshold;
    uint facing;
    float minFacingWeight;
    uint facingNormal;
    uint classification;
    float maxBackFaceRatio;
};

#endif
