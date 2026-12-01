#include "Model/DynamicGI/ProbeEmissiveSamples.hlsli"
#include "Model/DynamicGI/ProbePositions.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"
#include "Model/Raytracing/HitSurface.hlsli"

cbuffer Constants : register(b0)
{
    SharedProbeEmissiveSampling EmissiveSampling;
    ProbeVolumeList Volumes;
};

Texture2D<float4> ProbesOffset : register(t0);
StructuredBuffer<EmissiveTriangle> EmissiveTriangles : register(t1);
RWTexture2D<float4> EmissiveSamples : register(u0);

static const float kEmissiveRayOvershoot = 1.01;

float4 TraceEmissiveSample(float3 origin, EmissivePoint emissivePoint)
{
    const float3 toEmissivePoint = emissivePoint.position - origin;
    const float distance = length(toEmissivePoint);
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = toEmissivePoint / distance;
    ray.TMin = 0.0;
    ray.TMax = distance * kEmissiveRayOvershoot;

    RayHit hit;
    if (!TraceClosestHit(ray, RAY_FLAG_NONE, hit) || HitsSingleSidedBackFace(hit) || !HitsEmissiveTriangle(hit, emissivePoint.source))
        return float4(0.0, 0.0, 0.0, distance);

    const HitSurface surface = GetHitSurface(hit, MakeSharpestHitRayCone());
    const float cosine = max(0.0, dot(surface.geometryNormal, -ray.Direction));
    return float4(surface.emissive * cosine / (distance * distance * emissivePoint.areaPdf), distance);
}

void ClearSampleBeyondVolume(uint2 emissiveSample)
{
    uint2 size;
    EmissiveSamples.GetDimensions(size.x, size.y);
    if (emissiveSample.x < size.x)
        EmissiveSamples[emissiveSample] = 0.0;
}

[numthreads(8, 8, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
    const uint sample = DTid.x;
    const uint probe = DTid.y;
    if (probe >= Volumes.probeCount)
        return;

    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    const ProbeEmissiveSampling sampling = GetProbeEmissiveSamplingOfVolume(EmissiveSampling, volume);
    if (sample >= sampling.samplesPerProbe)
    {
        ClearSampleBeyondVolume(DTid);
        return;
    }

    const ProbePositions positions = MakeProbePositions(volume.grid, ProbesOffset);
    const float3 origin = GetProbePosition(positions, GetProbeCoordinate(volume.grid, probe));
    const EmissivePoint emissivePoint = SampleProbeEmissivePoint(sampling, EmissiveTriangles, probe, sample);
    EmissiveSamples[DTid] = TraceEmissiveSample(origin, emissivePoint);
}
