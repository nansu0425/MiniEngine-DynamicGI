#include "Model/DynamicGI/ProbeLighting.h"
#include "Model/DynamicGI/GILights.h"
#include "Model/DynamicGI/ProbeGuide.h"
#include "Model/Raytracing/RaytracingScene.h"
#include "Model/Raytracing/SceneHeapTable.h"
#include "Core/Graphics/GraphicsCore.h"
#include "Core/Graphics/GraphicsCommon.h"
#include "Core/Graphics/Command/CommandContext.h"
#include "Core/Graphics/Command/CommandListManager.h"
#include "Core/Graphics/Resource/ColorBuffer.h"
#include "Core/Graphics/Resource/BufferManager.h"
#include "Core/Graphics/Resource/ShadowBuffer.h"
#include "Core/Scene/SettingValues.h"

#include "Output/Model/CompiledShaders/ProbeTraceCS.h"
#include "Output/Model/CompiledShaders/ProbeEmissiveTraceCS.h"
#include "Output/Model/CompiledShaders/ProbeTexelDistanceCS.h"
#include "Output/Model/CompiledShaders/ProbeRelocationCS.h"
#include "Output/Model/CompiledShaders/ProbeIrradianceUpdateCS.h"
#include "Output/Model/CompiledShaders/ProbeDistanceUpdateCS.h"
#include "Output/Model/CompiledShaders/ProbeBackFaceUpdateCS.h"
#include "Output/Model/CompiledShaders/ProbeGuideUpdateCS.h"
#include "Output/Model/CompiledShaders/ProbeBorderCS.h"
#include "Output/Model/CompiledShaders/ProbeScreenIrradianceCS.h"

#include <imgui.h>
#include <algorithm>
#include <format>
#include <optional>
#include <random>

using namespace Math;
using namespace Graphics;

namespace
{
    constexpr uint32_t kProbeIrradianceTexelsPerSide = 8;
    constexpr uint32_t kProbeTileBorderTexels = 1;
    constexpr uint32_t kProbeAtlasGroupSize = 8;

    const wchar_t kTraceScope[] = L"Probe Trace";
    const wchar_t kEmissiveTraceScope[] = L"Probe Emissive Trace";
    const wchar_t kTexelDistanceScope[] = L"Probes Texel Distance";
    const wchar_t kRelocationScope[] = L"Probe Relocation";
    const wchar_t kIrradianceUpdateScope[] = L"Probes Irradiance Update";
    const wchar_t kDistanceUpdateScope[] = L"Probes Distance Update";
    const wchar_t kGuideUpdateScope[] = L"Probes Guide Update";
    const wchar_t kBackFaceUpdateScope[] = L"Probes Back Face Update";
    const wchar_t kBorderCopyScope[] = L"Probe Border Copy";
    const wchar_t kScreenIrradianceScope[] = L"Probe Screen Irradiance";

    enum TraceRootParameter { kTraceConstants, kTraceScene, kTraceInputs = kTraceScene + RaytracingScene::kNumRootParameters, kTraceOutputs, kNumTraceRootParameters };
    enum EmissiveTraceRootParameter { kEmissiveTraceConstants, kEmissiveTraceScene, kEmissiveTraceInputs = kEmissiveTraceScene + RaytracingScene::kNumRootParameters, kEmissiveTraceOutputs,
        kNumEmissiveTraceRootParameters };
    enum TexelDistanceRootParameter { kTexelDistanceConstants, kTexelDistanceScene,
        kTexelDistanceInputs = kTexelDistanceScene + RaytracingScene::kNumRootParameters, kTexelDistanceOutputs, kNumTexelDistanceRootParameters };
    enum RelocationRootParameter { kRelocationConstants, kRelocationScene,
        kRelocationOutputs = kRelocationScene + RaytracingScene::kNumRootParameters, kNumRelocationRootParameters };
    enum UpdateRootParameter { kUpdateConstants, kUpdateInputs, kUpdateOutputs, kNumUpdateRootParameters };
    enum ScreenRootParameter { kScreenConstants, kScreenScene, kScreenInputs = kScreenScene + RaytracingScene::kNumRootParameters, kScreenOutputs,
        kNumScreenRootParameters };

    RootSignature s_TraceRootSignature;
    RootSignature s_EmissiveTraceRootSignature;
    RootSignature s_TexelDistanceRootSignature;
    RootSignature s_RelocationRootSignature;
    RootSignature s_UpdateRootSignature;
    RootSignature s_ScreenRootSignature;
    ComputePSO s_TracePSO(L"Probe Trace");
    ComputePSO s_EmissiveTracePSO(L"Probe Emissive Trace");
    ComputePSO s_TexelDistancePSO(L"Probes Texel Distance");
    ComputePSO s_RelocationPSO(L"Probe Relocation");
    ComputePSO s_IrradianceUpdatePSO(L"Probes Irradiance Update");
    ComputePSO s_DistanceUpdatePSO(L"Probes Distance Update");
    ComputePSO s_BackFaceUpdatePSO(L"Probes Back Face Update");
    ComputePSO s_GuideUpdatePSO(L"Probes Guide Update");
    ComputePSO s_BorderPSO(L"Probe Border Copy");
    ComputePSO s_ScreenPSO(L"Probe Screen Irradiance");

    SceneHeapTable s_TraceInputs;
    SceneHeapTable s_TraceOutputs;
    SceneHeapTable s_EmissiveTraceInputs;
    SceneHeapTable s_EmissiveTraceOutputs;
    SceneHeapTable s_TexelDistanceInputs;
    SceneHeapTable s_TexelDistanceOutputs;
    SceneHeapTable s_RelocationOutputs;
    SceneHeapTable s_ScreenInputs;
    SceneHeapTable s_ScreenOutputs;
    ColorBuffer s_WeightedRayDirections;
    ColorBuffer s_RaySamples;
    ColorBuffer s_RayBackFaces;
    ColorBuffer s_EmissiveSamples;
    ColorBuffer s_ProbesIrradiance;
    ColorBuffer s_ProbesDistance;
    ColorBuffer s_ProbesTexelDistance;
    ColorBuffer s_ProbesBackFaceRatio;
    ColorBuffer s_ProbesOffset;
    ColorBuffer s_ProbesGuide;
    ColorBuffer s_ScreenIrradiance;

    IrradianceProbeGrid s_Grid = {};
    uint32_t s_UniformRaysPerProbe = 0;
    uint32_t s_GuidedRaysPerProbe = 0;
    uint32_t s_DistanceTexelsPerSide = 0;
    uint32_t s_EmissiveSamplesPerProbe = 0;
    bool s_ResetRequested = true;
    ProbeLighting::Progress s_Progress = {};
    std::mt19937 s_Random;

    __declspec(align(16)) struct ProbeRays
    {
        Matrix4 rotation;
        uint32_t uniformRaysPerProbe;
        uint32_t guidedRaysPerProbe;
        uint32_t update;
    };

    __declspec(align(16)) struct ProbeEmissiveSampling
    {
        uint32_t samplesPerProbe;
        uint32_t emissiveTriangleCount;
        uint32_t update;
    };

    __declspec(align(16)) struct ProbeVolumeConstants
    {
        IrradianceProbeGrid grid;
        float blendWeight;
        float distanceSharpness;
        float backFaceDistanceScale;
        uint32_t randomRayRotation;
        SpikeLimit::Constants spikeLimit;
    };
    static_assert(sizeof(ProbeVolumeConstants) == 80, "ProbeVolumeList.hlsli의 ProbeVolumeConstants가 cbuffer 배열에서 차지하는 간격과 다르다");
    static_assert(offsetof(ProbeVolumeConstants, blendWeight) == 48, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 blendWeight의 위치가 다르다");
    static_assert(offsetof(ProbeVolumeConstants, randomRayRotation) == 60, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 randomRayRotation의 위치가 다르다");
    static_assert(offsetof(ProbeVolumeConstants, spikeLimit) == 64, "ProbeVolumeList.hlsli의 ProbeVolumeConstants와 spikeLimit의 위치가 다르다");

    constexpr uint32_t kMaxProbeVolumes = 8;

    __declspec(align(16)) struct ProbeVolumeList
    {
        uint32_t volumeCount;
        uint32_t probeCount;
        ProbeVolumeConstants volumes[kMaxProbeVolumes];
    };
    static_assert(offsetof(ProbeVolumeList, volumes) == 16, "ProbeVolumeList.hlsli의 ProbeVolumeList와 volumes의 위치가 다르다");

    __declspec(align(16)) struct TraceConstants
    {
        uint32_t distanceTexelsPerSide;
        ProbeWeighting::Constants weighting;
        ProbeEmissiveSampling emissiveSampling;
        GILights lights;
        ProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(TraceConstants, volumes) == 672, "ProbeTraceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct EmissiveTraceConstants
    {
        ProbeEmissiveSampling emissiveSampling;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(EmissiveTraceConstants, volumes) == 16, "ProbeEmissiveTraceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct IrradianceUpdateConstants
    {
        ProbeEmissiveSampling emissiveSampling;
        ProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(IrradianceUpdateConstants, volumes) == 96, "ProbeIrradianceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct BlendUpdateConstants
    {
        ProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(BlendUpdateConstants, volumes) == 80, "ProbeGuideUpdateCS.hlsl와 ProbeBackFaceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct DistanceUpdateConstants
    {
        uint32_t distanceTexelsPerSide;
        ProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(DistanceUpdateConstants, volumes) == 96, "ProbeDistanceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    struct Relocation
    {
        ProbeRelocation::Settings settings;
        float maxBackFaceRatio;

        bool operator==(const Relocation&) const = default;
    };

    std::optional<Relocation> s_RelocationOfProbes;

    __declspec(align(16)) struct RelocationConstants
    {
        float maxBackFaceRatio;
        float maxOffset;
        float maxPushScale;
        float minPushScale;
        float minFrontFaceDistance;
        IrradianceProbeGrid grid;
        ProbeRays rays;
    };

    __declspec(align(16)) struct TexelDistanceConstants
    {
        uint32_t distanceTexelsPerSide;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(TexelDistanceConstants, volumes) == 16, "ProbeTexelDistanceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct BorderConstants
    {
        uint32_t texelsPerSide;
    };

    __declspec(align(16)) struct ScreenConstants
    {
        uint32_t width;
        uint32_t height;
        uint32_t distanceTexelsPerSide;
        ProbeWeighting::Constants weighting;
        IrradianceProbeGrid grid;
    };

    constexpr uint32_t kMaxProbesPerAxis = 64;
    constexpr float kProbeCountTolerance = 0.001f;

    uint32_t CountProbesAlong(float dimension, float spacing)
    {
        const float count = ceilf(dimension / spacing - kProbeCountTolerance);
        return (uint32_t)std::max(2.0f, std::min(count, (float)kMaxProbesPerAxis));
    }

    bool IsSamePlacement(const IrradianceProbeGrid& a, const IrradianceProbeGrid& b)
    {
        return XMVector3Equal(a.origin, b.origin) && XMVector3Equal(a.spacing, b.spacing);
    }

    bool HasSameCounts(const IrradianceProbeGrid& a, const IrradianceProbeGrid& b)
    {
        return std::equal(std::begin(a.counts), std::end(a.counts), b.counts);
    }

    Matrix4 MakeRandomRotation(void)
    {
        std::uniform_real_distribution<float> uniform(0.0f, 1.0f);
        const float u1 = uniform(s_Random);
        const float u2 = XM_2PI * uniform(s_Random);
        const float u3 = XM_2PI * uniform(s_Random);
        const float a = sqrtf(1.0f - u1);
        const float b = sqrtf(u1);
        const Quaternion rotation(XMVectorSet(a * sinf(u2), a * cosf(u2), b * sinf(u3), b * cosf(u3)));
        return Matrix4(Matrix3(rotation));
    }

    uint32_t GetProbeTileSize(uint32_t texelsPerSide)
    {
        return texelsPerSide + 2 * kProbeTileBorderTexels;
    }

    uint32_t GetProbeAtlasTilesPerRow(const IrradianceProbeGrid& grid)
    {
        return grid.counts[0] * grid.counts[1];
    }

    void CreateProbeAtlas(ColorBuffer& atlas, const wchar_t* name, const IrradianceProbeGrid& grid, uint32_t texelsPerSide, DXGI_FORMAT format)
    {
        const uint32_t tileSize = GetProbeTileSize(texelsPerSide);
        const uint32_t tilesPerRow = GetProbeAtlasTilesPerRow(grid);
        const uint32_t rows = DivideByMultiple(GetProbeCount(grid), tilesPerRow);
        atlas.Create(name, tilesPerRow * tileSize, rows * tileSize, 1, format);
    }

    uint32_t GetRaysPerProbe(void)
    {
        return s_UniformRaysPerProbe + s_GuidedRaysPerProbe;
    }

    constexpr uint32_t kMaxDistanceTexelsPerSide = 32;
    uint32_t s_DistanceTexelsPerSideSetting = 8;

    uint32_t ClampDistanceTexelsPerSide(uint32_t texelsPerSide)
    {
        return std::max(1u, std::min(texelsPerSide, kMaxDistanceTexelsPerSide));
    }

    void ShowSettings(void)
    {
        const uint32_t step = 1;
        ImGui::InputScalar("Distance Texels per Side", ImGuiDataType_U32, &s_DistanceTexelsPerSideSetting, &step);
        ImGui::SetItemTooltip("Texels along each side of a probe's octahedral distance map. The irradiance map keeps 8.");
        TuningSection::MakeItemResettable("Distance Texels per Side");
        s_DistanceTexelsPerSideSetting = ClampDistanceTexelsPerSide(s_DistanceTexelsPerSideSetting);
    }

    void SaveSettings(TuningSection::Values& values)
    {
        values["Distance Texels per Side"] = std::to_string(s_DistanceTexelsPerSideSetting);
    }

    void LoadSettings(const TuningSection::Values& values)
    {
        SettingValues::ReadUInt(values, "Distance Texels per Side", s_DistanceTexelsPerSideSetting);
        s_DistanceTexelsPerSideSetting = ClampDistanceTexelsPerSide(s_DistanceTexelsPerSideSetting);
    }

    TuningSection s_Section("Dynamic GI/Probes", ShowSettings, SaveSettings, LoadSettings);

    void FitProbeLayoutTo(const IrradianceProbeGrid& grid, const ProbeLighting::Settings& settings)
    {
        if (HasSameCounts(grid, s_Grid) && settings.uniformRaysPerProbe == s_UniformRaysPerProbe && settings.guidedRaysPerProbe == s_GuidedRaysPerProbe &&
            s_DistanceTexelsPerSideSetting == s_DistanceTexelsPerSide)
        {
            if (!IsSamePlacement(grid, s_Grid))
            {
                s_Grid = grid;
                s_ResetRequested = true;
            }
            return;
        }

        ScopedTimer _prof(L"Probe Layout Create");
        g_CommandManager.IdleGPU();
        CreateProbeAtlas(s_ProbesIrradiance, L"Probes Irradiance", grid, kProbeIrradianceTexelsPerSide, DXGI_FORMAT_R32G32B32A32_FLOAT);
        CreateProbeAtlas(s_ProbesDistance, L"Probes Distance", grid, s_DistanceTexelsPerSideSetting, DXGI_FORMAT_R32G32_FLOAT);
        CreateProbeAtlas(s_ProbesTexelDistance, L"Probes Texel Distance", grid, s_DistanceTexelsPerSideSetting, DXGI_FORMAT_R32_FLOAT);
        s_Grid = grid;
        s_UniformRaysPerProbe = settings.uniformRaysPerProbe;
        s_GuidedRaysPerProbe = settings.guidedRaysPerProbe;
        s_DistanceTexelsPerSide = s_DistanceTexelsPerSideSetting;
        s_WeightedRayDirections.Create(L"Probe Weighted Ray Directions", GetRaysPerProbe(), GetProbeCount(grid), 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_RaySamples.Create(L"Probe Ray Samples", GetRaysPerProbe(), GetProbeCount(grid), 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_RayBackFaces.Create(L"Probe Ray Back Faces", GetRaysPerProbe(), GetProbeCount(grid), 1, DXGI_FORMAT_R8_UNORM);
        s_ProbesBackFaceRatio.Create(L"Probes Back Face Ratio", GetProbeCount(grid), 1, 1, DXGI_FORMAT_R32_FLOAT);
        s_ProbesOffset.Create(L"Probes Offset", GetProbeCount(grid), 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_ProbesGuide.Create(L"Probes Guide", kProbeGuideTexelCount, GetProbeCount(grid), 1, DXGI_FORMAT_R32G32_FLOAT);
        s_ResetRequested = true;
    }

    void FitEmissiveSamplesTo(uint32_t probeCount, uint32_t samplesPerProbe)
    {
        s_EmissiveSamplesPerProbe = samplesPerProbe;
        const uint32_t width = std::max(samplesPerProbe, 1u);
        if (s_EmissiveSamples.GetWidth() == width && s_EmissiveSamples.GetHeight() == probeCount)
            return;

        g_CommandManager.IdleGPU();
        s_EmissiveSamples.Create(L"Probe Emissive Samples", width, probeCount, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }

    bool HasEmissiveSamples(const ProbeEmissiveSampling& sampling)
    {
        return sampling.samplesPerProbe > 0 && sampling.emissiveTriangleCount > 0;
    }

    ProbeVolumeConstants DescribeProbeVolume(const IrradianceProbeGrid& grid, const ProbeLighting::Settings& settings)
    {
        const float settledBlendWeight = 1.0f - settings.hysteresis;
        const float blendWeight = std::max(settledBlendWeight, 1.0f / (s_Progress.updates + 1));
        const bool keepsOldIrradiance = blendWeight == settledBlendWeight && blendWeight < 1.0f;
        return {
            .grid = grid,
            .blendWeight = blendWeight,
            .distanceSharpness = settings.distanceSharpness,
            .backFaceDistanceScale = settings.backFaceDistanceScale,
            .randomRayRotation = settings.randomRayRotation,
            .spikeLimit = SpikeLimit::DescribeConstants(settings.spikeLimit, keepsOldIrradiance),
        };
    }

    ProbeVolumeList DescribeProbeVolumes(const ProbeLighting::Settings& settings)
    {
        ProbeVolumeList volumes = { .volumeCount = 1, .probeCount = GetProbeCount(s_Grid) };
        volumes.volumes[0] = DescribeProbeVolume(s_Grid, settings);
        return volumes;
    }

    void TraceEmissiveSamples(ComputeContext& context, const ProbeEmissiveSampling& sampling, const ProbeVolumeList& volumes,
        const RaytracingScene::EmissiveTriangles& emissiveTriangles, const GIFrameInputs& inputs)
    {
        ScopedTimer _prof(kEmissiveTraceScope, context);

        const EmissiveTraceConstants constants = { .emissiveSampling = sampling, .volumes = volumes };
        s_EmissiveTraceInputs.PointTo(0, s_ProbesOffset, s_ProbesOffset.GetSRV());
        s_EmissiveTraceInputs.PointTo(1, emissiveTriangles.buffer, emissiveTriangles.buffer.GetSRV());
        s_EmissiveTraceOutputs.PointTo(0, s_EmissiveSamples, s_EmissiveSamples.GetUAV());
        context.SetRootSignature(s_EmissiveTraceRootSignature);
        context.SetPipelineState(s_EmissiveTracePSO);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_EmissiveSamples, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.SetDynamicConstantBufferView(kEmissiveTraceConstants, sizeof(constants), &constants);
        inputs.scene.Bind(context, kEmissiveTraceScene);
        s_EmissiveTraceInputs.Bind(context, kEmissiveTraceInputs);
        s_EmissiveTraceOutputs.Bind(context, kEmissiveTraceOutputs);
        context.Dispatch2D(sampling.samplesPerProbe, GetProbeCount(s_Grid));
    }

    void CopyProbeTileBorders(ComputeContext& context, ColorBuffer& atlas, uint32_t texelsPerSide)
    {
        const BorderConstants constants = { .texelsPerSide = texelsPerSide };
        const uint32_t tileSize = GetProbeTileSize(texelsPerSide);
        context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(constants), &constants);
        context.SetDynamicDescriptor(kUpdateOutputs, 0, atlas.GetUAV());
        context.Dispatch3D(tileSize, tileSize, GetProbeCount(s_Grid), kProbeAtlasGroupSize, kProbeAtlasGroupSize, 1);
    }

    void MeasureTexelDistances(ComputeContext& context, const ProbeVolumeList& volumes, const GIFrameInputs& inputs)
    {
        ScopedTimer _prof(kTexelDistanceScope, context);

        const TexelDistanceConstants constants = { .distanceTexelsPerSide = s_DistanceTexelsPerSide, .volumes = volumes };
        s_TexelDistanceInputs.PointTo(0, s_ProbesOffset, s_ProbesOffset.GetSRV());
        s_TexelDistanceOutputs.PointTo(0, s_ProbesTexelDistance, s_ProbesTexelDistance.GetUAV());
        context.SetRootSignature(s_TexelDistanceRootSignature);
        context.SetPipelineState(s_TexelDistancePSO);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesTexelDistance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.SetDynamicConstantBufferView(kTexelDistanceConstants, sizeof(constants), &constants);
        inputs.scene.Bind(context, kTexelDistanceScene);
        s_TexelDistanceInputs.Bind(context, kTexelDistanceInputs);
        s_TexelDistanceOutputs.Bind(context, kTexelDistanceOutputs);
        context.Dispatch3D(s_DistanceTexelsPerSide, s_DistanceTexelsPerSide, GetProbeCount(s_Grid), kProbeAtlasGroupSize, kProbeAtlasGroupSize, 1);

        context.InsertUAVBarrier(s_ProbesTexelDistance);
        context.SetRootSignature(s_UpdateRootSignature);
        context.SetPipelineState(s_BorderPSO);
        CopyProbeTileBorders(context, s_ProbesTexelDistance, s_DistanceTexelsPerSide);
    }

    std::optional<Relocation> DescribeRelocation(const ProbeLighting::Settings& settings)
    {
        if (!settings.relocation.enabled)
            return std::nullopt;
        return Relocation{ settings.relocation, settings.weighting.maxBackFaceRatio };
    }

    void RelocateProbes(ComputeContext& context, const Relocation& relocation, const GIFrameInputs& inputs)
    {
        ScopedTimer _prof(kRelocationScope, context);

        const float shortestSpacing = GetShortestProbeSpacing(s_Grid);
        RelocationConstants constants = {
            .maxBackFaceRatio = relocation.maxBackFaceRatio,
            .maxOffset = relocation.settings.maxOffset * shortestSpacing,
            .maxPushScale = relocation.settings.maxPushScale,
            .minPushScale = relocation.settings.minPushScale,
            .minFrontFaceDistance = relocation.settings.minFrontFaceDistance * shortestSpacing,
            .grid = s_Grid,
        };
        s_RelocationOutputs.PointTo(0, s_ProbesOffset, s_ProbesOffset.GetUAV());
        context.SetRootSignature(s_RelocationRootSignature);
        context.SetPipelineState(s_RelocationPSO);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        inputs.scene.Bind(context, kRelocationScene);
        s_RelocationOutputs.Bind(context, kRelocationOutputs);
        for (uint32_t iteration = 0; iteration < relocation.settings.iterations; ++iteration)
        {
            constants.rays = { MakeRandomRotation(), s_UniformRaysPerProbe };
            context.SetDynamicConstantBufferView(kRelocationConstants, sizeof(constants), &constants);
            context.Dispatch1D(GetProbeCount(s_Grid), 64);
            context.InsertUAVBarrier(s_ProbesOffset);
        }
    }

    void FitScreenIrradianceTo(uint32_t width, uint32_t height)
    {
        if (s_ScreenIrradiance.GetWidth() == width && s_ScreenIrradiance.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_ScreenIrradiance.Create(L"Probe Screen Irradiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }
}

void ProbeLighting::Initialize(void)
{
    s_TraceRootSignature.Reset(kNumTraceRootParameters, 2);
    s_TraceRootSignature[kTraceConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_TraceRootSignature, kTraceScene);
    s_TraceRootSignature[kTraceInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 6);
    s_TraceRootSignature[kTraceOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 3);
    s_TraceRootSignature.InitStaticSampler(0, SamplerShadowDesc);
    s_TraceRootSignature.InitStaticSampler(1, SamplerLinearClampDesc);
    s_TraceRootSignature.Finalize(L"Probe Trace");

    s_TracePSO.SetRootSignature(s_TraceRootSignature);
    s_TracePSO.SetComputeShader(g_pProbeTraceCS, sizeof(g_pProbeTraceCS));
    s_TracePSO.Finalize();

    s_EmissiveTraceRootSignature.Reset(kNumEmissiveTraceRootParameters, 0);
    s_EmissiveTraceRootSignature[kEmissiveTraceConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_EmissiveTraceRootSignature, kEmissiveTraceScene);
    s_EmissiveTraceRootSignature[kEmissiveTraceInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 2);
    s_EmissiveTraceRootSignature[kEmissiveTraceOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_EmissiveTraceRootSignature.Finalize(L"Probe Emissive Trace");

    s_EmissiveTracePSO.SetRootSignature(s_EmissiveTraceRootSignature);
    s_EmissiveTracePSO.SetComputeShader(g_pProbeEmissiveTraceCS, sizeof(g_pProbeEmissiveTraceCS));
    s_EmissiveTracePSO.Finalize();

    s_TexelDistanceRootSignature.Reset(kNumTexelDistanceRootParameters, 0);
    s_TexelDistanceRootSignature[kTexelDistanceConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_TexelDistanceRootSignature, kTexelDistanceScene);
    s_TexelDistanceRootSignature[kTexelDistanceInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1);
    s_TexelDistanceRootSignature[kTexelDistanceOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_TexelDistanceRootSignature.Finalize(L"Probes Texel Distance");

    s_TexelDistancePSO.SetRootSignature(s_TexelDistanceRootSignature);
    s_TexelDistancePSO.SetComputeShader(g_pProbeTexelDistanceCS, sizeof(g_pProbeTexelDistanceCS));
    s_TexelDistancePSO.Finalize();

    s_RelocationRootSignature.Reset(kNumRelocationRootParameters, 0);
    s_RelocationRootSignature[kRelocationConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_RelocationRootSignature, kRelocationScene);
    s_RelocationRootSignature[kRelocationOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_RelocationRootSignature.Finalize(L"Probe Relocation");

    s_RelocationPSO.SetRootSignature(s_RelocationRootSignature);
    s_RelocationPSO.SetComputeShader(g_pProbeRelocationCS, sizeof(g_pProbeRelocationCS));
    s_RelocationPSO.Finalize();

    s_UpdateRootSignature.Reset(kNumUpdateRootParameters, 0);
    s_UpdateRootSignature[kUpdateConstants].InitAsConstantBuffer(0);
    s_UpdateRootSignature[kUpdateInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 5);
    s_UpdateRootSignature[kUpdateOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_UpdateRootSignature.Finalize(L"Probes Update");

    s_IrradianceUpdatePSO.SetRootSignature(s_UpdateRootSignature);
    s_IrradianceUpdatePSO.SetComputeShader(g_pProbeIrradianceUpdateCS, sizeof(g_pProbeIrradianceUpdateCS));
    s_IrradianceUpdatePSO.Finalize();

    s_DistanceUpdatePSO.SetRootSignature(s_UpdateRootSignature);
    s_DistanceUpdatePSO.SetComputeShader(g_pProbeDistanceUpdateCS, sizeof(g_pProbeDistanceUpdateCS));
    s_DistanceUpdatePSO.Finalize();

    s_BackFaceUpdatePSO.SetRootSignature(s_UpdateRootSignature);
    s_BackFaceUpdatePSO.SetComputeShader(g_pProbeBackFaceUpdateCS, sizeof(g_pProbeBackFaceUpdateCS));
    s_BackFaceUpdatePSO.Finalize();

    s_GuideUpdatePSO.SetRootSignature(s_UpdateRootSignature);
    s_GuideUpdatePSO.SetComputeShader(g_pProbeGuideUpdateCS, sizeof(g_pProbeGuideUpdateCS));
    s_GuideUpdatePSO.Finalize();

    s_BorderPSO.SetRootSignature(s_UpdateRootSignature);
    s_BorderPSO.SetComputeShader(g_pProbeBorderCS, sizeof(g_pProbeBorderCS));
    s_BorderPSO.Finalize();

    s_ScreenRootSignature.Reset(kNumScreenRootParameters, 1);
    s_ScreenRootSignature[kScreenConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_ScreenRootSignature, kScreenScene);
    s_ScreenRootSignature[kScreenInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumGBufferTargets + 4);
    s_ScreenRootSignature[kScreenOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_ScreenRootSignature.InitStaticSampler(0, SamplerLinearClampDesc);
    s_ScreenRootSignature.Finalize(L"Probe Screen Irradiance");

    s_ScreenPSO.SetRootSignature(s_ScreenRootSignature);
    s_ScreenPSO.SetComputeShader(g_pProbeScreenIrradianceCS, sizeof(g_pProbeScreenIrradianceCS));
    s_ScreenPSO.Finalize();

    s_TraceInputs.Create(6);
    s_TraceOutputs.Create(3);
    s_EmissiveTraceInputs.Create(2);
    s_EmissiveTraceOutputs.Create(1);
    s_TexelDistanceInputs.Create(1);
    s_TexelDistanceOutputs.Create(1);
    s_RelocationOutputs.Create(1);
    s_ScreenInputs.Create(kNumGBufferTargets + 4);
    s_ScreenOutputs.Create(1);
}

void ProbeLighting::Shutdown(void)
{
    s_WeightedRayDirections.Destroy();
    s_RaySamples.Destroy();
    s_RayBackFaces.Destroy();
    s_EmissiveSamples.Destroy();
    s_ProbesIrradiance.Destroy();
    s_ProbesDistance.Destroy();
    s_ProbesTexelDistance.Destroy();
    s_ProbesBackFaceRatio.Destroy();
    s_ProbesOffset.Destroy();
    s_ProbesGuide.Destroy();
    s_ScreenIrradiance.Destroy();
}

void ProbeLighting::Reset(void)
{
    s_ResetRequested = true;
}

ProbeLighting::Progress ProbeLighting::GetProgress(void)
{
    return s_Progress;
}

void ProbeLighting::ListResources(std::vector<GIProfiling::Resource>& resources)
{
    for (const ColorBuffer* probeData : { &s_ProbesIrradiance, &s_ProbesDistance, &s_ProbesTexelDistance, &s_ProbesBackFaceRatio, &s_ProbesOffset, &s_ProbesGuide })
        resources.push_back({ probeData, GIProfiling::ResourceRole::kProbeData });
    for (const ColorBuffer* rayBuffer : { &s_WeightedRayDirections, &s_RaySamples, &s_RayBackFaces, &s_EmissiveSamples })
        resources.push_back({ rayBuffer, GIProfiling::ResourceRole::kRayBuffer });
    resources.push_back({ &s_ScreenIrradiance, GIProfiling::ResourceRole::kScreen });
}

IrradianceProbeGrid ProbeLighting::DescribeGrid(const Volume& volume)
{
    const Vector3 dimensions = Max(volume.bounds.GetDimensions(), Vector3(1e-3f));
    const Vector3 spacing = volume.settings.probeSpacing;
    IrradianceProbeGrid grid = {};
    grid.counts[0] = CountProbesAlong(dimensions.GetX(), spacing.GetX());
    grid.counts[1] = CountProbesAlong(dimensions.GetY(), spacing.GetY());
    grid.counts[2] = CountProbesAlong(dimensions.GetZ(), spacing.GetZ());
    const Vector3 counts((float)grid.counts[0], (float)grid.counts[1], (float)grid.counts[2]);
    grid.spacing = spacing;
    grid.origin = (volume.bounds.GetMin() + (dimensions - spacing * counts) * 0.5f) + spacing * 0.5f;
    return grid;
}

void ProbeLighting::DescribeWorkload(GIProfiling::Workload& workload)
{
    const uint64_t probeCount = GetProbeCount(s_Grid);
    const uint64_t distanceTexelCount = probeCount * s_DistanceTexelsPerSide * s_DistanceTexelsPerSide;
    const uint64_t screenPixelCount = (uint64_t)s_ScreenIrradiance.GetWidth() * s_ScreenIrradiance.GetHeight();
    workload.passes.insert(workload.passes.end(), {
        { kTraceScope, "ray", probeCount * GetRaysPerProbe() },
        { kEmissiveTraceScope, "sample", probeCount * s_EmissiveSamplesPerProbe },
        { kRelocationScope, "probe", probeCount },
        { kTexelDistanceScope, "texel", distanceTexelCount },
        { kIrradianceUpdateScope, "probe", probeCount },
        { kDistanceUpdateScope, "texel", distanceTexelCount },
        { kGuideUpdateScope, "probe", probeCount },
        { kBackFaceUpdateScope, "probe", probeCount },
        { kBorderCopyScope, "probe", probeCount },
        { kScreenIrradianceScope, "pixel", screenPixelCount },
    });
    workload.conditions.insert(workload.conditions.end(), {
        { "Probes", std::format("{} x {} x {} = {}", s_Grid.counts[0], s_Grid.counts[1], s_Grid.counts[2], probeCount) },
        { "Probe Spacing", std::format("{} x {} x {}", (float)s_Grid.spacing.GetX(), (float)s_Grid.spacing.GetY(), (float)s_Grid.spacing.GetZ()) },
        { "Rays per Probe", std::format("{} uniform + {} guided", s_UniformRaysPerProbe, s_GuidedRaysPerProbe) },
        { "Emissive Samples per Probe", std::to_string(s_EmissiveSamplesPerProbe) },
        { "Distance Texels per Side", std::to_string(s_DistanceTexelsPerSide) },
        { "Screen Irradiance", std::format("{} x {}", s_ScreenIrradiance.GetWidth(), s_ScreenIrradiance.GetHeight()) },
    });
}

void ProbeLighting::Update(ComputeContext& context, const Volume& volume, const GIFrameInputs& inputs)
{
    ScopedTimer _prof(L"Probe Lighting", context);

    const Settings& settings = volume.settings;
    FitProbeLayoutTo(DescribeGrid(volume), settings);
    FitEmissiveSamplesTo(GetProbeCount(s_Grid), settings.emissiveSamplesPerProbe);
    const std::optional<Relocation> relocation = DescribeRelocation(settings);
    if (relocation != s_RelocationOfProbes)
    {
        s_RelocationOfProbes = relocation;
        s_ResetRequested = true;
    }
    if (s_ResetRequested)
    {
        ScopedTimer _resetProf(L"Probes Reset", context);
        context.TransitionResource(s_ProbesIrradiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.ClearUAV(s_ProbesIrradiance);
        context.TransitionResource(s_ProbesDistance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.ClearUAV(s_ProbesDistance);
        context.TransitionResource(s_ProbesBackFaceRatio, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.ClearUAV(s_ProbesBackFaceRatio);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.ClearUAV(s_ProbesOffset);
        context.TransitionResource(s_ProbesGuide, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        context.ClearUAV(s_ProbesGuide);
        s_Random.seed(0);
        if (relocation)
            RelocateProbes(context, *relocation, inputs);
        s_Progress.updates = 0;
        MeasureTexelDistances(context, DescribeProbeVolumes(settings), inputs);
        ++s_Progress.resets;
        s_ResetRequested = false;
    }

    const ProbeVolumeList volumes = DescribeProbeVolumes(settings);
    const uint32_t probeCount = volumes.probeCount;
    const Matrix4 rotation = settings.randomRayRotation ? MakeRandomRotation() : Matrix4(kIdentity);
    const ProbeRays rays = {
        .rotation = rotation,
        .uniformRaysPerProbe = s_UniformRaysPerProbe,
        .guidedRaysPerProbe = s_GuidedRaysPerProbe,
        .update = s_Progress.updates,
    };
    const RaytracingScene::EmissiveTriangles emissiveTriangles = inputs.scene.GetEmissiveTriangles();
    const ProbeEmissiveSampling emissiveSampling = {
        .samplesPerProbe = settings.emissiveSamplesPerProbe,
        .emissiveTriangleCount = emissiveTriangles.count,
        .update = s_Progress.updates,
    };

    {
        ScopedTimer _traceProf(kTraceScope, context);

        const TraceConstants constants = {
            .distanceTexelsPerSide = s_DistanceTexelsPerSide,
            .weighting = ProbeWeighting::DescribeConstants(settings.weighting),
            .emissiveSampling = emissiveSampling,
            .lights = DescribeGILights(inputs),
            .rays = rays,
            .volumes = volumes,
        };
        s_TraceInputs.PointTo(0, inputs.shadowMap, inputs.shadowMap.GetSRV());
        s_TraceInputs.PointTo(1, s_ProbesIrradiance, s_ProbesIrradiance.GetSRV());
        s_TraceInputs.PointTo(2, s_ProbesDistance, s_ProbesDistance.GetSRV());
        s_TraceInputs.PointTo(3, s_ProbesBackFaceRatio, s_ProbesBackFaceRatio.GetSRV());
        s_TraceInputs.PointTo(4, s_ProbesOffset, s_ProbesOffset.GetSRV());
        s_TraceInputs.PointTo(5, s_ProbesGuide, s_ProbesGuide.GetSRV());
        s_TraceOutputs.PointTo(0, s_RaySamples, s_RaySamples.GetUAV());
        s_TraceOutputs.PointTo(1, s_RayBackFaces, s_RayBackFaces.GetUAV());
        s_TraceOutputs.PointTo(2, s_WeightedRayDirections, s_WeightedRayDirections.GetUAV());

        context.SetRootSignature(s_TraceRootSignature);
        context.SetPipelineState(s_TracePSO);
        context.TransitionResource(inputs.shadowMap, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesIrradiance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesDistance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesBackFaceRatio, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesGuide, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_RaySamples, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.TransitionResource(s_RayBackFaces, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.TransitionResource(s_WeightedRayDirections, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.SetDynamicConstantBufferView(kTraceConstants, sizeof(constants), &constants);
        inputs.scene.Bind(context, kTraceScene);
        s_TraceInputs.Bind(context, kTraceInputs);
        s_TraceOutputs.Bind(context, kTraceOutputs);
        context.Dispatch2D(GetRaysPerProbe(), probeCount);
    }

    if (HasEmissiveSamples(emissiveSampling))
    {
        TraceEmissiveSamples(context, emissiveSampling, volumes, emissiveTriangles, inputs);
    }

    {
        ScopedTimer _updateProf(L"Probes Update", context);

        context.SetRootSignature(s_UpdateRootSignature);
        context.TransitionResource(s_WeightedRayDirections, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_RaySamples, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_EmissiveSamples, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(s_ProbesIrradiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.TransitionResource(s_ProbesDistance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.SetDynamicDescriptor(kUpdateInputs, 0, s_RaySamples.GetSRV());

        const IrradianceUpdateConstants irradianceConstants = {
            .emissiveSampling = emissiveSampling,
            .rays = rays,
            .volumes = volumes,
        };
        {
            ScopedTimer _prof(kIrradianceUpdateScope, context);
            context.SetPipelineState(s_IrradianceUpdatePSO);
            context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(irradianceConstants), &irradianceConstants);
            context.SetDynamicDescriptor(kUpdateInputs, 1, s_EmissiveSamples.GetSRV());
            if (HasEmissiveSamples(emissiveSampling))
                context.SetDynamicDescriptor(kUpdateInputs, 2, emissiveTriangles.buffer.GetSRV());
            context.SetDynamicDescriptor(kUpdateInputs, 3, s_ProbesOffset.GetSRV());
            context.SetDynamicDescriptor(kUpdateInputs, 4, s_WeightedRayDirections.GetSRV());
            context.SetDynamicDescriptor(kUpdateOutputs, 0, s_ProbesIrradiance.GetUAV());
            context.Dispatch(probeCount);
        }

        const BlendUpdateConstants blendConstants = { .rays = rays, .volumes = volumes };

        const DistanceUpdateConstants distanceConstants = {
            .distanceTexelsPerSide = s_DistanceTexelsPerSide,
            .rays = rays,
            .volumes = volumes,
        };
        {
            ScopedTimer _prof(kDistanceUpdateScope, context);
            context.TransitionResource(s_RayBackFaces, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            context.SetPipelineState(s_DistanceUpdatePSO);
            context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(distanceConstants), &distanceConstants);
            context.SetDynamicDescriptor(kUpdateInputs, 1, s_RayBackFaces.GetSRV());
            context.SetDynamicDescriptor(kUpdateOutputs, 0, s_ProbesDistance.GetUAV());
            context.Dispatch3D(s_DistanceTexelsPerSide, s_DistanceTexelsPerSide, probeCount, kProbeAtlasGroupSize, kProbeAtlasGroupSize, 1);
        }

        if (s_GuidedRaysPerProbe > 0)
        {
            ScopedTimer _prof(kGuideUpdateScope, context);
            context.TransitionResource(s_ProbesGuide, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            context.SetPipelineState(s_GuideUpdatePSO);
            context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(blendConstants), &blendConstants);
            context.SetDynamicDescriptor(kUpdateOutputs, 0, s_ProbesGuide.GetUAV());
            context.Dispatch1D(probeCount, 64);
        }

        {
            ScopedTimer _prof(kBackFaceUpdateScope, context);
            context.TransitionResource(s_ProbesBackFaceRatio, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            context.SetPipelineState(s_BackFaceUpdatePSO);
            context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(blendConstants), &blendConstants);
            context.SetDynamicDescriptor(kUpdateInputs, 0, s_RayBackFaces.GetSRV());
            context.SetDynamicDescriptor(kUpdateOutputs, 0, s_ProbesBackFaceRatio.GetUAV());
            context.Dispatch1D(probeCount, 64);
        }

        {
            ScopedTimer _prof(kBorderCopyScope, context);
            context.InsertUAVBarrier(s_ProbesIrradiance);
            context.InsertUAVBarrier(s_ProbesDistance);
            context.SetPipelineState(s_BorderPSO);
            CopyProbeTileBorders(context, s_ProbesIrradiance, kProbeIrradianceTexelsPerSide);
            CopyProbeTileBorders(context, s_ProbesDistance, s_DistanceTexelsPerSide);
        }
    }

    ++s_Progress.updates;
}

void ProbeLighting::EstimateScreenIrradiance(ComputeContext& context, const ProbeWeighting::Settings& weighting, const GIFrameInputs& inputs, uint32_t width,
    uint32_t height)
{
    ScopedTimer _prof(kScreenIrradianceScope, context);

    FitScreenIrradianceTo(width, height);

    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        s_ScreenInputs.PointTo(i, g_GBuffer[i], g_GBuffer[i].GetSRV());
    s_ScreenInputs.PointTo(kNumGBufferTargets, s_ProbesIrradiance, s_ProbesIrradiance.GetSRV());
    s_ScreenInputs.PointTo(kNumGBufferTargets + 1, s_ProbesDistance, s_ProbesDistance.GetSRV());
    s_ScreenInputs.PointTo(kNumGBufferTargets + 2, s_ProbesBackFaceRatio, s_ProbesBackFaceRatio.GetSRV());
    s_ScreenInputs.PointTo(kNumGBufferTargets + 3, s_ProbesOffset, s_ProbesOffset.GetSRV());
    s_ScreenOutputs.PointTo(0, s_ScreenIrradiance, s_ScreenIrradiance.GetUAV());

    const ScreenConstants constants = {
        .width = width,
        .height = height,
        .distanceTexelsPerSide = s_DistanceTexelsPerSide,
        .weighting = ProbeWeighting::DescribeConstants(weighting),
        .grid = s_Grid,
    };
    context.SetRootSignature(s_ScreenRootSignature);
    context.SetPipelineState(s_ScreenPSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_ProbesIrradiance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_ProbesDistance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_ProbesBackFaceRatio, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_ScreenIrradiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.SetDynamicConstantBufferView(kScreenConstants, sizeof(constants), &constants);
    inputs.scene.Bind(context, kScreenScene);
    s_ScreenInputs.Bind(context, kScreenInputs);
    s_ScreenOutputs.Bind(context, kScreenOutputs);
    context.Dispatch2D(width, height);
}

ProbeLighting::Probes ProbeLighting::GetProbes(void)
{
    return {
        .grid = s_Grid,
        .irradiance = s_ProbesIrradiance,
        .distance = s_ProbesDistance,
        .texelDistance = s_ProbesTexelDistance,
        .backFaceRatio = s_ProbesBackFaceRatio,
        .offset = s_ProbesOffset,
        .distanceTexelsPerSide = s_DistanceTexelsPerSide,
        .guide = s_ProbesGuide,
        .weightedRayDirections = s_WeightedRayDirections,
        .raySamples = s_RaySamples,
        .raysPerProbe = GetRaysPerProbe(),
        .uniformRaysPerProbe = s_UniformRaysPerProbe,
        .emissiveSamples = s_EmissiveSamples,
    };
}

ColorBuffer& ProbeLighting::GetScreenIrradiance(void)
{
    return s_ScreenIrradiance;
}
