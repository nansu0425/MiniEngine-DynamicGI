#ifndef __SPECULAR_ROUGHNESS_THRESHOLDS_HLSLI__
#define __SPECULAR_ROUGHNESS_THRESHOLDS_HLSLI__

struct SpecularRoughnessThresholds
{
    float traceBelow;
    float probeAbove;
};

float GetProbeSpecularWeight(SpecularRoughnessThresholds thresholds, float roughness)
{
    roughness = saturate(roughness);
    if (roughness <= thresholds.traceBelow)
        return 0.0;
    if (roughness >= thresholds.probeAbove)
        return 1.0;
    return smoothstep(thresholds.traceBelow, thresholds.probeAbove, roughness);
}

bool UsesOnlyProbeSpecular(SpecularRoughnessThresholds thresholds, float roughness)
{
    return GetProbeSpecularWeight(thresholds, roughness) >= 1.0;
}

#endif
