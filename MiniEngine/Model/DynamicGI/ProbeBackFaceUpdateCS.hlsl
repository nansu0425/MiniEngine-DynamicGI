#include "Model/DynamicGI/ProbeVolumeList.hlsli"

cbuffer Constants : register(b0)
{
    SharedProbeRays Rays;
    ProbeVolumeList Volumes;
};

Texture2D<float> RayBackFaces : register(t0);
RWTexture2D<float> ProbesBackFaceRatio : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    const uint probe = DTid.x;
    if (probe >= Volumes.probeCount)
        return;

    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    float backFaces = 0.0;
    for (uint ray = 0; ray < volume.uniformRaysPerProbe; ++ray)
        backFaces += RayBackFaces[uint2(ray, probe)];
    const float ratio = backFaces / volume.uniformRaysPerProbe;

    const uint2 texel = uint2(probe, 0);
    ProbesBackFaceRatio[texel] = lerp(ProbesBackFaceRatio[texel], ratio, volume.blendWeight);
}
