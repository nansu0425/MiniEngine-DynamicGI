#include "Model/DynamicGI/ProbeClassification.hlsli"
#include "Model/DynamicGI/ProbeRelocation.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"

cbuffer Constants : register(b0)
{
    ProbeVolumeList Volumes;
};

Texture2D<float> ProbesBackFaceRatio : register(t0);
Texture2D<float4> ProbesOffset : register(t1);
RWByteAddressBuffer Census : register(u0);

static const uint kInsideGeometryAddress = 0;
static const uint kFirstRelocationResultAddress = 4;

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    const uint probe = DTid.x;
    if (probe >= Volumes.probeCount)
        return;

    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    const uint3 coordinate = GetProbeCoordinate(volume.grid, probe);
    if (IsProbeInsideGeometry(volume.weighting.maxBackFaceRatio, GetProbeBackFaceRatio(ProbesBackFaceRatio, volume.grid, coordinate)))
        Census.InterlockedAdd(kInsideGeometryAddress, 1);
    const uint result = GetProbeRelocationResult(MakeProbePositions(volume.grid, ProbesOffset), coordinate);
    Census.InterlockedAdd(kFirstRelocationResultAddress + 4 * result, 1);
}
