#include "Core/Shaders/IrradianceProbes.hlsli"

cbuffer Constants : register(b0)
{
    uint Probe;
    uint HasProbe;
};

Texture2D<float4> ProbesIrradiance : register(t0);
RWTexture2D<float4> SelectedProbeIrradiance : register(u0);

[numthreads(kProbeIrradianceTexelsPerSide, kProbeIrradianceTexelsPerSide, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    uint2 atlasSize;
    ProbesIrradiance.GetDimensions(atlasSize.x, atlasSize.y);
    SelectedProbeIrradiance[DTid.xy] = HasProbe != 0 ? ProbesIrradiance[GetProbeAtlasTexel(atlasSize.x, kProbeIrradianceTexelsPerSide, Probe, DTid.xy)] : float4(0.0, 0.0, 0.0, 0.0);
}
