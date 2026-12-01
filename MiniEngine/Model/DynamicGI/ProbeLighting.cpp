#include "Model/DynamicGI/ProbeLighting.h"
#include "Model/DynamicGI/GILights.h"
#include "Model/DynamicGI/ProbeGuide.h"
#include "Model/Raytracing/HitTextureLod.h"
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
#include <span>

using namespace Math;
using namespace Graphics;

namespace
{
    constexpr uint32_t kProbeIrradianceTexelsPerSide = 8;
    constexpr uint32_t kProbeTileBorderTexels = 1;
    constexpr uint32_t kProbeAtlasGroupSize = 8;
    constexpr uint32_t kMaxDistanceTexelsPerSide = 32;
    constexpr uint32_t kMaxProbeAtlasTilesPerRow = 128;
    static_assert(kMaxProbeAtlasTilesPerRow * kMaxProbeAtlasTilesPerRow >= ProbeLighting::kMaxProbeCount,
        "probe 수가 상한일 때 tile 을 정사각형에 가깝게 놓는 한 줄의 tile 수가 kMaxProbeAtlasTilesPerRow 보다 크다");
    static_assert(kMaxProbeAtlasTilesPerRow * (kMaxDistanceTexelsPerSide + 2 * kProbeTileBorderTexels) <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION,
        "probe atlas 의 한 변이 D3D12 의 2D texture 한 변 상한을 넘는다");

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

    std::vector<IrradianceProbeGrid> s_Grids;
    uint32_t s_DistanceTexelsPerSide = 0;
    bool s_ResetRequested = true;
    ProbeLighting::Progress s_Progress = {};
    std::mt19937 s_Random;

    __declspec(align(16)) struct SharedProbeRays
    {
        Matrix4 rotation;
        uint32_t update;
    };

    __declspec(align(16)) struct SharedProbeEmissiveSampling
    {
        uint32_t emissiveTriangleCount;
        uint32_t update;
    };

    ProbeVolumeList s_Volumes = {};

    __declspec(align(16)) struct TraceConstants
    {
        uint32_t distanceTexelsPerSide;
        HitTextureLod hitTextureLod;
        SharedProbeEmissiveSampling emissiveSampling;
        GILights lights;
        SharedProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(TraceConstants, hitTextureLod) == 4, "ProbeTraceCS.hlsl의 cbuffer와 hitTextureLod의 위치가 다르다");
    static_assert(offsetof(TraceConstants, volumes) == 624, "ProbeTraceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct EmissiveTraceConstants
    {
        SharedProbeEmissiveSampling emissiveSampling;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(EmissiveTraceConstants, volumes) == 16, "ProbeEmissiveTraceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct IrradianceUpdateConstants
    {
        SharedProbeEmissiveSampling emissiveSampling;
        SharedProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(IrradianceUpdateConstants, volumes) == 96, "ProbeIrradianceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct BlendUpdateConstants
    {
        SharedProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(BlendUpdateConstants, volumes) == 80, "ProbeGuideUpdateCS.hlsl와 ProbeBackFaceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    __declspec(align(16)) struct DistanceUpdateConstants
    {
        uint32_t distanceTexelsPerSide;
        SharedProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(DistanceUpdateConstants, volumes) == 96, "ProbeDistanceUpdateCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    struct Relocation
    {
        ProbeRelocation::Settings settings;
        float maxBackFaceRatio;

        bool operator==(const Relocation&) const = default;
    };

    std::vector<std::optional<Relocation>> s_RelocationsOfProbes;

    __declspec(align(16)) struct RelocationConstants
    {
        uint32_t iteration;
        SharedProbeRays rays;
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(RelocationConstants, volumes) == 96, "ProbeRelocationCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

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
        ProbeVolumeList volumes;
    };
    static_assert(offsetof(ScreenConstants, volumes) == 16, "ProbeScreenIrradianceCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

    constexpr uint32_t kMaxProbesPerAxis = 64;
    constexpr float kProbeCountTolerance = 0.001f;

    uint32_t CountProbesAlong(float dimension, float spacing)
    {
        const float count = ceilf(dimension / spacing - kProbeCountTolerance);
        return (uint32_t)std::max(2.0f, std::min(count, (float)kMaxProbesPerAxis));
    }

    bool IsSameGrid(const IrradianceProbeGrid& a, const IrradianceProbeGrid& b)
    {
        return XMVector3Equal(a.origin, b.origin) && XMVector3Equal(a.spacing, b.spacing) &&
            std::equal(std::begin(a.counts), std::end(a.counts), b.counts) && a.firstProbe == b.firstProbe;
    }

    bool AreSameGrids(std::span<const IrradianceProbeGrid> a, std::span<const IrradianceProbeGrid> b)
    {
        return std::ranges::equal(a, b, IsSameGrid);
    }

    uint32_t CountProbesInGrids(std::span<const IrradianceProbeGrid> grids)
    {
        return grids.empty() ? 0 : grids.back().firstProbe + GetProbeCount(grids.back());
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

    uint32_t GetProbeAtlasTilesPerRow(uint32_t probeCount)
    {
        return std::max(1u, (uint32_t)ceil(sqrt((double)probeCount)));
    }

    void CreateProbeAtlas(ColorBuffer& atlas, const wchar_t* name, uint32_t probeCount, uint32_t texelsPerSide, DXGI_FORMAT format)
    {
        const uint32_t tileSize = GetProbeTileSize(texelsPerSide);
        const uint32_t tilesPerRow = GetProbeAtlasTilesPerRow(probeCount);
        const uint32_t rows = DivideByMultiple(probeCount, tilesPerRow);
        atlas.Create(name, tilesPerRow * tileSize, rows * tileSize, 1, format);
    }

    std::span<const ProbeVolumeConstants> ListVolumes(const ProbeVolumeList& volumes)
    {
        return { volumes.volumes, volumes.volumeCount };
    }

    ProbeLighting::RayCounts GetRayCounts(const ProbeVolumeConstants& volume)
    {
        return { .uniformRaysPerProbe = volume.uniformRaysPerProbe, .guidedRaysPerProbe = volume.guidedRaysPerProbe };
    }

    uint32_t GetMaxRaysPerProbe(const ProbeVolumeList& volumes)
    {
        uint32_t raysPerProbe = 0;
        for (const ProbeVolumeConstants& volume : ListVolumes(volumes))
            raysPerProbe = std::max(raysPerProbe, ProbeLighting::GetRaysPerProbe(GetRayCounts(volume)));
        return raysPerProbe;
    }

    uint32_t GetMaxEmissiveSamplesPerProbe(const ProbeVolumeList& volumes)
    {
        uint32_t samplesPerProbe = 0;
        for (const ProbeVolumeConstants& volume : ListVolumes(volumes))
            samplesPerProbe = std::max(samplesPerProbe, volume.emissiveSamplesPerProbe);
        return samplesPerProbe;
    }

    bool HaveSameRayCounts(const ProbeVolumeList& a, const ProbeVolumeList& b)
    {
        return std::ranges::equal(ListVolumes(a), ListVolumes(b), [](const ProbeVolumeConstants& x, const ProbeVolumeConstants& y) {
            return x.uniformRaysPerProbe == y.uniformRaysPerProbe && x.guidedRaysPerProbe == y.guidedRaysPerProbe;
        });
    }

    bool HasGuidedRays(const ProbeVolumeList& volumes)
    {
        return std::ranges::any_of(ListVolumes(volumes), [](const ProbeVolumeConstants& volume) { return volume.guidedRaysPerProbe > 0; });
    }

    bool HasEmissiveSamples(const SharedProbeEmissiveSampling& sampling, const ProbeVolumeList& volumes)
    {
        return sampling.emissiveTriangleCount > 0 && GetMaxEmissiveSamplesPerProbe(volumes) > 0;
    }

    uint32_t s_DistanceTexelsPerSideSetting = 8;
    HitTextureLod s_HitTextureLod = HitTextureLod::kRayCone;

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
        int hitTextureLod = (int)s_HitTextureLod;
        if (ImGui::Combo("Hit Texture LOD", &hitTextureLod, kHitTextureLodNames, IM_ARRAYSIZE(kHitTextureLodNames)))
            s_HitTextureLod = (HitTextureLod)hitTextureLod;
        ImGui::SetItemTooltip("Which mip of the material textures a probe ray reads at the point it hits. Mip0 reads the sharpest mip. "
            "Ray Cone gives each ray a cone from the probe whose solid angle is one over the probe's rays per solid angle in the ray's direction, "
            "and reads the mip whose texels match the cone's width at the hit point, given the hit triangle's texel density and the angle the ray hits it at.");
        TuningSection::MakeItemResettable("Hit Texture LOD");
    }

    void SaveSettings(TuningSection::Values& values)
    {
        values["Distance Texels per Side"] = std::to_string(s_DistanceTexelsPerSideSetting);
        values["Hit Texture LOD"] = kHitTextureLodNames[(int)s_HitTextureLod];
    }

    void LoadSettings(const TuningSection::Values& values)
    {
        SettingValues::ReadUInt(values, "Distance Texels per Side", s_DistanceTexelsPerSideSetting);
        SettingValues::ReadName(values, "Hit Texture LOD", kHitTextureLodNames, s_HitTextureLod);
        s_DistanceTexelsPerSideSetting = ClampDistanceTexelsPerSide(s_DistanceTexelsPerSideSetting);
    }

    TuningSection s_Section("Dynamic GI/Probes", ShowSettings, SaveSettings, LoadSettings);

    std::string JoinVolumeValues(const std::vector<std::string>& values)
    {
        std::string joined;
        for (const std::string& value : values)
            joined += (joined.empty() ? "" : ", ") + value;
        return joined;
    }

    void FitProbeLayoutTo(const std::vector<IrradianceProbeGrid>& grids)
    {
        const uint32_t probeCount = CountProbesInGrids(grids);
        if (probeCount == CountProbesInGrids(s_Grids) && s_DistanceTexelsPerSideSetting == s_DistanceTexelsPerSide)
        {
            if (!AreSameGrids(grids, s_Grids))
            {
                s_Grids = grids;
                s_ResetRequested = true;
            }
            return;
        }

        ScopedTimer _prof(L"Probe Layout Create");
        g_CommandManager.IdleGPU();
        CreateProbeAtlas(s_ProbesIrradiance, L"Probes Irradiance", probeCount, kProbeIrradianceTexelsPerSide, DXGI_FORMAT_R32G32B32A32_FLOAT);
        CreateProbeAtlas(s_ProbesDistance, L"Probes Distance", probeCount, s_DistanceTexelsPerSideSetting, DXGI_FORMAT_R32G32_FLOAT);
        CreateProbeAtlas(s_ProbesTexelDistance, L"Probes Texel Distance", probeCount, s_DistanceTexelsPerSideSetting, DXGI_FORMAT_R32_FLOAT);
        s_Grids = grids;
        s_DistanceTexelsPerSide = s_DistanceTexelsPerSideSetting;
        s_ProbesBackFaceRatio.Create(L"Probes Back Face Ratio", probeCount, 1, 1, DXGI_FORMAT_R32_FLOAT);
        s_ProbesOffset.Create(L"Probes Offset", probeCount, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_ProbesGuide.Create(L"Probes Guide", kProbeGuideTexelCount, probeCount, 1, DXGI_FORMAT_R32G32_FLOAT);
        s_ResetRequested = true;
    }

    void FitRayBuffersTo(const ProbeVolumeList& volumes)
    {
        const uint32_t width = GetMaxRaysPerProbe(volumes);
        if (HaveSameRayCounts(volumes, s_Volumes) && s_RaySamples.GetWidth() == width && s_RaySamples.GetHeight() == volumes.probeCount)
            return;

        ScopedTimer _prof(L"Probe Ray Buffers Create");
        g_CommandManager.IdleGPU();
        s_WeightedRayDirections.Create(L"Probe Weighted Ray Directions", width, volumes.probeCount, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_RaySamples.Create(L"Probe Ray Samples", width, volumes.probeCount, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_RayBackFaces.Create(L"Probe Ray Back Faces", width, volumes.probeCount, 1, DXGI_FORMAT_R8_UNORM);
        s_ResetRequested = true;
    }

    void FitEmissiveSamplesTo(const ProbeVolumeList& volumes)
    {
        const uint32_t width = std::max(GetMaxEmissiveSamplesPerProbe(volumes), 1u);
        if (s_EmissiveSamples.GetWidth() == width && s_EmissiveSamples.GetHeight() == volumes.probeCount)
            return;

        g_CommandManager.IdleGPU();
        s_EmissiveSamples.Create(L"Probe Emissive Samples", width, volumes.probeCount, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }

    XMFLOAT3 ToPackedFloat3(const Vector3& vector)
    {
        XMFLOAT3 stored;
        XMStoreFloat3(&stored, vector);
        return stored;
    }

    ProbeVolumeConstants DescribeProbeVolume(const IrradianceProbeGrid& grid, const ProbeLighting::Volume& volume)
    {
        const ProbeLighting::Settings& settings = volume.settings;
        const float settledBlendWeight = 1.0f - settings.hysteresis;
        const float blendWeight = std::max(settledBlendWeight, 1.0f / (s_Progress.updates + 1));
        const bool keepsOldIrradiance = blendWeight == settledBlendWeight && blendWeight < 1.0f;
        return {
            .grid = grid,
            .boundsMin = ToPackedFloat3(volume.bounds.GetMin()),
            .blendWeight = blendWeight,
            .boundsMax = ToPackedFloat3(volume.bounds.GetMax()),
            .distanceSharpness = settings.distanceSharpness,
            .backFaceDistanceScale = settings.backFaceDistanceScale,
            .randomRayRotation = settings.randomRayRotation,
            .uniformRaysPerProbe = settings.uniformRaysPerProbe,
            .guidedRaysPerProbe = settings.guidedRaysPerProbe,
            .emissiveSamplesPerProbe = settings.emissiveSamplesPerProbe,
            .weighting = ProbeWeighting::DescribeConstants(settings.weighting),
            .spikeLimit = SpikeLimit::DescribeConstants(settings.spikeLimit, keepsOldIrradiance),
            .relocation = ProbeRelocation::DescribeConstants(settings.relocation, GetShortestProbeSpacing(grid)),
        };
    }

    void TraceEmissiveSamples(ComputeContext& context, const SharedProbeEmissiveSampling& sampling, const ProbeVolumeList& volumes,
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
        context.Dispatch2D(GetMaxEmissiveSamplesPerProbe(volumes), volumes.probeCount);
    }

    void CopyProbeTileBorders(ComputeContext& context, ColorBuffer& atlas, uint32_t texelsPerSide)
    {
        const BorderConstants constants = { .texelsPerSide = texelsPerSide };
        const uint32_t tileSize = GetProbeTileSize(texelsPerSide);
        context.SetDynamicConstantBufferView(kUpdateConstants, sizeof(constants), &constants);
        context.SetDynamicDescriptor(kUpdateOutputs, 0, atlas.GetUAV());
        context.Dispatch3D(tileSize, tileSize, CountProbesInGrids(s_Grids), kProbeAtlasGroupSize, kProbeAtlasGroupSize, 1);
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
        context.Dispatch3D(s_DistanceTexelsPerSide, s_DistanceTexelsPerSide, volumes.probeCount, kProbeAtlasGroupSize, kProbeAtlasGroupSize, 1);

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

    std::vector<std::optional<Relocation>> DescribeRelocations(std::span<const ProbeLighting::Volume> volumes)
    {
        std::vector<std::optional<Relocation>> relocations;
        for (const ProbeLighting::Volume& volume : volumes)
            relocations.push_back(DescribeRelocation(volume.settings));
        return relocations;
    }

    bool RotatesAnyRays(std::span<const ProbeLighting::Volume> volumes)
    {
        return std::ranges::any_of(volumes, [](const ProbeLighting::Volume& volume) { return volume.settings.randomRayRotation; });
    }

    uint32_t GetMaxRelocationIterations(const ProbeVolumeList& volumes)
    {
        uint32_t iterations = 0;
        for (const ProbeVolumeConstants& volume : ListVolumes(volumes))
            iterations = std::max(iterations, volume.relocation.iterations);
        return iterations;
    }

    void RelocateProbes(ComputeContext& context, const ProbeVolumeList& volumes, const GIFrameInputs& inputs)
    {
        ScopedTimer _prof(kRelocationScope, context);

        RelocationConstants constants = { .volumes = volumes };
        s_RelocationOutputs.PointTo(0, s_ProbesOffset, s_ProbesOffset.GetUAV());
        context.SetRootSignature(s_RelocationRootSignature);
        context.SetPipelineState(s_RelocationPSO);
        context.TransitionResource(s_ProbesOffset, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        inputs.scene.Bind(context, kRelocationScene);
        s_RelocationOutputs.Bind(context, kRelocationOutputs);
        for (uint32_t iteration = 0; iteration < GetMaxRelocationIterations(volumes); ++iteration)
        {
            constants.iteration = iteration;
            constants.rays = { .rotation = MakeRandomRotation() };
            context.SetDynamicConstantBufferView(kRelocationConstants, sizeof(constants), &constants);
            context.Dispatch1D(volumes.probeCount, 64);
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

std::vector<IrradianceProbeGrid> ProbeLighting::DescribeGrids(std::span<const Volume> volumes)
{
    std::vector<IrradianceProbeGrid> grids;
    uint32_t firstProbe = 0;
    for (const Volume& volume : volumes)
    {
        IrradianceProbeGrid grid = DescribeGrid(volume);
        grid.firstProbe = firstProbe;
        firstProbe += GetProbeCount(grid);
        grids.push_back(grid);
    }
    return grids;
}

uint32_t ProbeLighting::CountProbes(std::span<const Volume> volumes)
{
    return CountProbesInGrids(DescribeGrids(volumes));
}

ProbeVolumeList ProbeLighting::DescribeVolumes(std::span<const Volume> volumes)
{
    ASSERT(volumes.size() <= kMaxProbeVolumes);
    const size_t volumeCount = std::min(volumes.size(), s_Grids.size());
    const std::span<const IrradianceProbeGrid> grids(s_Grids.data(), volumeCount);
    ProbeVolumeList list = { .volumeCount = (uint32_t)volumeCount, .probeCount = CountProbesInGrids(grids) };
    for (size_t volume = 0; volume < volumeCount; ++volume)
        list.volumes[volume] = DescribeProbeVolume(grids[volume], volumes[volume]);
    return list;
}

ProbeLighting::RayCounts ProbeLighting::GetRayCountsOfProbe(uint32_t probe)
{
    return GetRayCounts(FindVolumeOfProbe(s_Volumes, probe));
}

void ProbeLighting::DescribeWorkload(GIProfiling::Workload& workload)
{
    uint64_t rayCount = 0;
    uint64_t emissiveSampleCount = 0;
    std::vector<std::string> probesPerVolume;
    std::vector<std::string> probeSpacings;
    std::vector<std::string> raysPerProbe;
    std::vector<std::string> emissiveSamplesPerProbe;
    for (const ProbeVolumeConstants& volume : ListVolumes(s_Volumes))
    {
        const IrradianceProbeGrid& grid = volume.grid;
        const uint64_t probesOfVolume = GetProbeCount(grid);
        rayCount += probesOfVolume * GetRaysPerProbe(GetRayCounts(volume));
        emissiveSampleCount += probesOfVolume * volume.emissiveSamplesPerProbe;
        probesPerVolume.push_back(std::format("{} x {} x {} = {}", grid.counts[0], grid.counts[1], grid.counts[2], probesOfVolume));
        probeSpacings.push_back(std::format("{} x {} x {}", (float)grid.spacing.GetX(), (float)grid.spacing.GetY(), (float)grid.spacing.GetZ()));
        raysPerProbe.push_back(std::format("{} uniform + {} guided", volume.uniformRaysPerProbe, volume.guidedRaysPerProbe));
        emissiveSamplesPerProbe.push_back(std::to_string(volume.emissiveSamplesPerProbe));
    }

    const uint64_t probeCount = s_Volumes.probeCount;
    const uint64_t distanceTexelCount = probeCount * s_DistanceTexelsPerSide * s_DistanceTexelsPerSide;
    const uint64_t screenPixelCount = (uint64_t)s_ScreenIrradiance.GetWidth() * s_ScreenIrradiance.GetHeight();
    workload.passes.insert(workload.passes.end(), {
        { kTraceScope, "ray", rayCount },
        { kEmissiveTraceScope, "sample", emissiveSampleCount },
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
        { "Probes", std::to_string(probeCount) },
        { "Probes per Volume", JoinVolumeValues(probesPerVolume) },
        { "Probe Spacing", JoinVolumeValues(probeSpacings) },
        { "Rays per Probe", JoinVolumeValues(raysPerProbe) },
        { "Emissive Samples per Probe", JoinVolumeValues(emissiveSamplesPerProbe) },
        { "Distance Texels per Side", std::to_string(s_DistanceTexelsPerSide) },
        { "Screen Irradiance", std::format("{} x {}", s_ScreenIrradiance.GetWidth(), s_ScreenIrradiance.GetHeight()) },
    });
}

void ProbeLighting::Update(ComputeContext& context, std::span<const Volume> sceneVolumes, const GIFrameInputs& inputs)
{
    ScopedTimer _prof(L"Probe Lighting", context);

    FitProbeLayoutTo(DescribeGrids(sceneVolumes));
    const ProbeVolumeList volumesOfLayout = DescribeVolumes(sceneVolumes);
    FitRayBuffersTo(volumesOfLayout);
    FitEmissiveSamplesTo(volumesOfLayout);
    std::vector<std::optional<Relocation>> relocations = DescribeRelocations(sceneVolumes);
    if (relocations != s_RelocationsOfProbes)
    {
        s_RelocationsOfProbes = std::move(relocations);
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
        s_Progress.updates = 0;
        const ProbeVolumeList volumesOfReset = DescribeVolumes(sceneVolumes);
        if (GetMaxRelocationIterations(volumesOfReset) > 0)
            RelocateProbes(context, volumesOfReset, inputs);
        MeasureTexelDistances(context, volumesOfReset, inputs);
        ++s_Progress.resets;
        s_ResetRequested = false;
    }

    const ProbeVolumeList volumes = DescribeVolumes(sceneVolumes);
    s_Volumes = volumes;
    const uint32_t probeCount = volumes.probeCount;
    const Matrix4 rotation = RotatesAnyRays(sceneVolumes) ? MakeRandomRotation() : Matrix4(kIdentity);
    const SharedProbeRays rays = {
        .rotation = rotation,
        .update = s_Progress.updates,
    };
    const RaytracingScene::EmissiveTriangles emissiveTriangles = inputs.scene.GetEmissiveTriangles();
    const SharedProbeEmissiveSampling emissiveSampling = {
        .emissiveTriangleCount = emissiveTriangles.count,
        .update = s_Progress.updates,
    };

    {
        ScopedTimer _traceProf(kTraceScope, context);

        const TraceConstants constants = {
            .distanceTexelsPerSide = s_DistanceTexelsPerSide,
            .hitTextureLod = s_HitTextureLod,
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
        context.Dispatch2D(GetMaxRaysPerProbe(volumes), probeCount);
    }

    if (HasEmissiveSamples(emissiveSampling, volumes))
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
            if (HasEmissiveSamples(emissiveSampling, volumes))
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

        if (HasGuidedRays(volumes))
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

void ProbeLighting::EstimateScreenIrradiance(ComputeContext& context, const ProbeVolumeList& volumes, const GIFrameInputs& inputs, uint32_t width,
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
        .volumes = volumes,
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
        .volumes = s_Volumes,
        .irradiance = s_ProbesIrradiance,
        .distance = s_ProbesDistance,
        .texelDistance = s_ProbesTexelDistance,
        .backFaceRatio = s_ProbesBackFaceRatio,
        .offset = s_ProbesOffset,
        .distanceTexelsPerSide = s_DistanceTexelsPerSide,
        .guide = s_ProbesGuide,
        .weightedRayDirections = s_WeightedRayDirections,
        .raySamples = s_RaySamples,
        .emissiveSamples = s_EmissiveSamples,
    };
}

ColorBuffer& ProbeLighting::GetScreenIrradiance(void)
{
    return s_ScreenIrradiance;
}
