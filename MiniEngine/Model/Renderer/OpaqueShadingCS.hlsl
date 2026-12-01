#include "Model/Renderer/GBufferTextures.hlsli"
#include "Model/Renderer/SurfaceRadiance.hlsli"
#include "Core/Shaders/SurfaceShading.hlsli"
#include "Core/Shaders/IrradianceProbes.hlsli"
#include "Core/Shaders/SceneLights.hlsli"
#include "Model/Raytracing/LocalLightReflection.hlsli"
#include "Model/Raytracing/DirectionalLightVisibility.hlsli"
#include "Core/Shaders/SpecularDemodulation.hlsli"
#include "Core/Shaders/SpecularRoughnessThresholds.hlsli"

struct ImageBasedLighting
{
    float intensity;
    float radianceMipRange;
    float radianceMipBias;
};

cbuffer Constants : register(b0)
{
    float4x4 ShadowMatrix;
    float3 ViewerPos;
    uint Width;
    uint Height;
    uint IndirectIrradianceSource;
    uint ShadingOutput;
    uint HasIndirectSpecular;
    SceneLights Lights;
    IrradianceProbeGrid Probes;
    SpecularRoughnessThresholds IndirectSpecularThresholds;
    ImageBasedLighting IBL;
}

static const uint kShadingOutputLit = 0;
static const uint kShadingOutputIndirectIrradiance = 1;
static const uint kShadingOutputIndirectRadiance = 2;
static const uint kShadingOutputIndirectSpecularRadiance = 3;

static const uint kIndirectIrradianceNone = 0;
static const uint kProbesIndirectIrradiance = 1;
static const uint kScreenIndirectIrradiance = 2;
static const uint kImageBasedIndirectIrradiance = 3;

Texture2D<float> ShadowMap : register(t6);
Texture2D<float3> IndirectRadiance : register(t7);
Texture2D<float4> ProbesIndirectIrradiance : register(t8);
Texture2D<float3> ScreenIndirectIrradiance : register(t9);
Texture2D<float3> DemodulatedTracedSpecularRadiance : register(t10);
Texture2D<float> ImageBasedLightOcclusion : register(t11);
TextureCube<float3> IrradianceCube : register(t12);
TextureCube<float3> RadianceCube : register(t13);
RWTexture2D<float3> SceneColor : register(u0);
SamplerComparisonState ShadowMapSampler : register(s0);
SamplerState LinearClamp : register(s1);

float GetImageBasedLightScale(uint2 pixel)
{
    return IBL.intensity * ImageBasedLightOcclusion[pixel];
}

float3 GetImageBasedSpecularRadiance(RasterSurface surface, GltfBrdfInput brdf, uint2 pixel)
{
    const float mip = surface.roughness * IBL.radianceMipRange + IBL.radianceMipBias;
    const float3 radiance = RadianceCube.SampleLevel(LinearClamp, reflect(-brdf.view, brdf.normal), mip);
    return GetImageBasedLightScale(pixel) * GetGltfSpecularAlbedo(brdf) * radiance;
}

float3 GetIndirectIrradiance(RasterSurface surface, uint2 pixel)
{
    if (IndirectIrradianceSource == kImageBasedIndirectIrradiance)
        return GetImageBasedLightScale(pixel) * IrradianceCube.SampleLevel(LinearClamp, surface.shadingNormal, 0.0);
    if (IndirectIrradianceSource == kScreenIndirectIrradiance)
        return ScreenIndirectIrradiance[pixel];
    if (IndirectIrradianceSource == kProbesIndirectIrradiance)
        return SampleIrradianceProbes(ProbesIndirectIrradiance, LinearClamp, Probes, surface.position, surface.shadingNormal);
    return 0.0;
}

float3 GetIndirectSpecularRadiance(RasterSurface surface, GltfBrdfInput brdf, float3 irradiance, uint2 pixel)
{
    if (IndirectIrradianceSource == kImageBasedIndirectIrradiance)
        return GetImageBasedSpecularRadiance(surface, brdf, pixel);
    if (!HasIndirectSpecular)
        return 0.0;
    const float3 tracedRadiance = GetSpecularDemodulationAlbedo(brdf) * DemodulatedTracedSpecularRadiance[pixel];
    const float3 probeRadiance = GetGltfSpecularAlbedo(brdf) * irradiance;
    return lerp(tracedRadiance, probeRadiance, GetProbeSpecularWeight(IndirectSpecularThresholds, surface.roughness));
}

float3 GetIndirectRadiance(RasterSurface surface, float3 view, uint2 pixel)
{
    if (IndirectIrradianceSource == kIndirectIrradianceNone)
        return IndirectRadiance[pixel];

    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, view);
    const float3 irradiance = GetIndirectIrradiance(surface, pixel);
    const float3 diffuseRadiance = kPi * EvaluateGltfDiffuseLobeForIrradiance(brdf) * irradiance;
    return diffuseRadiance + GetIndirectSpecularRadiance(surface, brdf, irradiance, pixel);
}

float3 GetLocalLightsRadiance(RasterSurface surface, float3 view)
{
    const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, view);
    return ReflectLocalLights(surface, brdf, Lights);
}

float GetPixelDirectionalLightVisibility(RasterSurface surface)
{
    if (Lights.directionalLightShadow == kDirectionalLightShadowRay)
    {
        const bool lit = any(Lights.directionalLightIlluminance != 0.0);
        return lit && IsDirectionalLightVisible(surface, Lights.directionalLightDirection) ? 1.0 : 0.0;
    }
    const float3 shadowCoord = mul(ShadowMatrix, float4(surface.position, 1.0)).xyz;
    return GetDirectionalLightVisibility(ShadowMap, ShadowMapSampler, shadowCoord, surface.vertexNormal, Lights.directionalLightDirection);
}

float3 GetSceneColor(RasterSurface surface, uint2 pixel)
{
    if (ShadingOutput == kShadingOutputIndirectIrradiance)
        return GetIndirectIrradiance(surface, pixel);

    const float3 view = normalize(ViewerPos - surface.position);
    if (ShadingOutput == kShadingOutputIndirectSpecularRadiance)
    {
        const GltfBrdfInput brdf = MakeGltfBrdfInput(surface.baseColor.rgb, surface.metallic, surface.roughness, surface.shadingNormal, view);
        return GetIndirectSpecularRadiance(surface, brdf, GetIndirectIrradiance(surface, pixel), pixel);
    }
    const float3 indirectRadiance = GetIndirectRadiance(surface, view, pixel);
    if (ShadingOutput == kShadingOutputIndirectRadiance)
        return indirectRadiance;

    return GetOutgoingRadiance(surface, view, GetPixelDirectionalLightVisibility(surface), Lights, indirectRadiance) + GetLocalLightsRadiance(surface, view);
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= Width || DTid.y >= Height)
        return;

    RasterSurface surface;
    if (!LoadGBuffer(DTid.xy, surface))
        return;

    SceneColor[DTid.xy] = GetSceneColor(surface, DTid.xy);
}
