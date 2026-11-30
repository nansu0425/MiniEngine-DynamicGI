#include "Model/DynamicGI/RayTracedSpecular.h"
#include "Model/DynamicGI/GILights.h"
#include "Core/Camera/Camera.h"
#include "Core/Display/Display.h"
#include "Model/Raytracing/CameraRays.h"
#include "Model/Raytracing/RaytracingScene.h"
#include "Model/Raytracing/SceneHeapTable.h"
#include "Core/Graphics/GraphicsCore.h"
#include "Core/Graphics/Command/CommandContext.h"
#include "Core/Graphics/Command/CommandListManager.h"
#include "Core/Graphics/Resource/ColorBuffer.h"
#include "Core/Graphics/Resource/BufferManager.h"
#include "Core/Graphics/Resource/ShadowBuffer.h"
#include "Core/Graphics/GraphicsCommon.h"

#include "Output/Model/CompiledShaders/RayTracedSpecularCS.h"
#include "Output/Model/CompiledShaders/RayTracedSpecularResolveCS.h"
#include "Output/Model/CompiledShaders/RayTracedSpecularAccumulationCS.h"
#include "Output/Model/CompiledShaders/RayTracedSpecularSpatialFilterCS.h"

#include <format>

using namespace Math;
using namespace Graphics;

namespace
{
    enum RootParameter { kConstants, kScene, kInputs = kScene + RaytracingScene::kNumRootParameters, kOutputs, kNumRootParameters };
    const uint32_t kNumInputs = kNumGBufferTargets + 5;
    const uint32_t kNumOutputs = 2;
    RootSignature s_RootSignature;
    const wchar_t kTraceScope[] = L"Ray Traced Specular";
    ComputePSO s_TracePSO(kTraceScope);

    enum ResolveRootParameter { kResolveConstants, kResolveInputs, kResolveOutputs, kNumResolveRootParameters };
    const uint32_t kNumResolveInputs = kNumGBufferTargets + 2;
    RootSignature s_ResolveRootSignature;
    const wchar_t kResolveScope[] = L"Ray Traced Specular Resolve";
    ComputePSO s_ResolvePSO(kResolveScope);

    enum AccumulationRootParameter { kAccumulationConstants, kAccumulationInputs, kAccumulationOutputs, kNumAccumulationRootParameters };
    const uint32_t kNumAccumulationInputs = kNumGBufferTargets + 4;
    const uint32_t kNumAccumulationOutputs = 4;
    RootSignature s_AccumulationRootSignature;
    const wchar_t kAccumulationScope[] = L"Ray Traced Specular Accumulation";
    ComputePSO s_AccumulationPSO(kAccumulationScope);

    enum SpatialFilterRootParameter { kSpatialFilterConstants, kSpatialFilterInputs, kSpatialFilterOutputs, kNumSpatialFilterRootParameters };
    const uint32_t kNumSpatialFilterInputs = kNumGBufferTargets + 1;
    RootSignature s_SpatialFilterRootSignature;
    const wchar_t kSpatialFilterScope[] = L"Ray Traced Specular Spatial Filter";
    ComputePSO s_SpatialFilterPSO(kSpatialFilterScope);

    SceneHeapTable s_Inputs;
    SceneHeapTable s_Outputs;
    ColorBuffer s_DemodulatedSpecularRadiance;
    ColorBuffer s_SpecularRaySamples;
    ColorBuffer s_SpecularRayDirections;
    ColorBuffer s_AccumulatedDemodulatedSpecularRadiance;
    ColorBuffer s_DemodulatedRadianceHistories[RayTracedSpecular::kNumHistories];
    ColorBuffer s_SquaredLuminanceHistories[RayTracedSpecular::kNumHistories];
    ColorBuffer s_GeometryHistories[RayTracedSpecular::kNumHistories];
    ColorBuffer s_FilteredDemodulatedSpecularRadiance;
    ColorBuffer s_PartlyFilteredDemodulatedSpecularRadiance;

    uint32_t s_Frame = 0;
    uint32_t s_SeedOfLastTrace = 0;
    RayTracedSpecular::NeighborRayReuse s_ReuseOfLastFrame;
    uint32_t s_MaxAccumulatedFramesOfLastFrame = 0;
    RayTracedSpecular::SpikeLimiting s_SpikeLimitingOfLastFrame;
    RayTracedSpecular::SpatialFilter s_SpatialFilterOfLastFrame;

    struct HistoryCamera
    {
        Matrix4 viewProj;
        CameraRays rays;
    };

    bool s_ResetRequested = true;
    uint32_t s_HistoryClears = 0;
    uint64_t s_LastAccumulatedFrame = 0;
    uint32_t s_LatestHistory = 0;
    HistoryCamera s_HistoryCamera;

    __declspec(align(16)) struct Constants
    {
        GILights lights;
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t seed;
        uint32_t distanceTexelsPerSide;
        ProbeWeighting::Constants weighting;
        IrradianceProbeGrid grid;
        float traceBelowRoughness;
        float probeAboveRoughness;
    };

    __declspec(align(16)) struct SameSurfaceThresholds
    {
        float maxPlaneDistance;
        float minNormalCosine;
    };

    __declspec(align(16)) struct NeighborRayReuseConstants
    {
        uint32_t enabled;
        uint32_t samples;
        float radius;
        SameSurfaceThresholds sameSurface;
    };

    __declspec(align(16)) struct ResolveConstants
    {
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t seed;
        NeighborRayReuseConstants reuse;
        float traceBelowRoughness;
        float probeAboveRoughness;
    };

    __declspec(align(16)) struct AccumulationConstants
    {
        Matrix4 viewProj;
        Matrix4 historyViewProj;
        CameraRays historyRays;
        float traceBelowRoughness;
        float probeAboveRoughness;
        SameSurfaceThresholds historySameSurfaceThresholds;
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t hasHistory;
        uint32_t maxAccumulatedFrames;
        uint32_t spikeLimitMinFrames;
        SpikeLimit::Constants spikeLimit;
    };

    __declspec(align(16)) struct SpatialFilterConstants
    {
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t tapSpacing;
        SameSurfaceThresholds sameSurface;
    };

    void FitTraceOutputsTo(uint32_t width, uint32_t height)
    {
        if (s_SpecularRaySamples.GetWidth() == width && s_SpecularRaySamples.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_SpecularRaySamples.Create(L"Ray Traced Specular Ray Samples", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_SpecularRayDirections.Create(L"Ray Traced Specular Ray Directions", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }

    void FitResolveOutputTo(uint32_t width, uint32_t height)
    {
        if (s_DemodulatedSpecularRadiance.GetWidth() == width && s_DemodulatedSpecularRadiance.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_DemodulatedSpecularRadiance.Create(L"Ray Traced Specular Demodulated Radiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }

    NeighborRayReuseConstants DescribeReuseConstants(const RayTracedSpecular::NeighborRayReuse& reuse)
    {
        return { reuse.enabled ? 1u : 0u, reuse.samples, (float)reuse.radius, { reuse.maxPlaneDistance, reuse.minNormalCosine } };
    }

    void FitAccumulationTo(uint32_t width, uint32_t height)
    {
        if (s_AccumulatedDemodulatedSpecularRadiance.GetWidth() == width && s_AccumulatedDemodulatedSpecularRadiance.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_AccumulatedDemodulatedSpecularRadiance.Create(L"Ray Traced Specular Accumulated Demodulated Radiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        for (uint32_t i = 0; i < RayTracedSpecular::kNumHistories; ++i)
        {
            s_DemodulatedRadianceHistories[i].Create(std::format(L"Ray Traced Specular Demodulated Radiance History {}", i), width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
            s_SquaredLuminanceHistories[i].Create(std::format(L"Ray Traced Specular Squared Luminance History {}", i), width, height, 1, DXGI_FORMAT_R32_FLOAT);
            s_GeometryHistories[i].Create(std::format(L"Ray Traced Specular Geometry History {}", i), width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        }
        s_ResetRequested = true;
    }

    void FitSpatialFilterOutputsTo(uint32_t width, uint32_t height)
    {
        if (s_FilteredDemodulatedSpecularRadiance.GetWidth() == width && s_FilteredDemodulatedSpecularRadiance.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_FilteredDemodulatedSpecularRadiance.Create(L"Ray Traced Specular Filtered Demodulated Radiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
        s_PartlyFilteredDemodulatedSpecularRadiance.Create(L"Ray Traced Specular Partly Filtered Demodulated Radiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }

    ColorBuffer& GetSpatialFilterLevelOutput(uint32_t level, uint32_t levels)
    {
        return (levels - 1 - level) % 2 == 0 ? s_FilteredDemodulatedSpecularRadiance : s_PartlyFilteredDemodulatedSpecularRadiance;
    }

    HistoryCamera DescribeHistoryCamera(const GIFrameInputs& inputs)
    {
        return { inputs.camera.GetViewProjMatrix(), DescribeCameraRays(inputs.camera, inputs.rasterViewport) };
    }

    bool ContinuesHistory(uint64_t frame)
    {
        return !s_ResetRequested && frame == s_LastAccumulatedFrame + 1;
    }
}

void RayTracedSpecular::Initialize(void)
{
    s_RootSignature.Reset(kNumRootParameters, 2);
    s_RootSignature[kConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_RootSignature, kScene);
    s_RootSignature[kInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumInputs);
    s_RootSignature[kOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, kNumOutputs);
    s_RootSignature.InitStaticSampler(0, SamplerShadowDesc);
    s_RootSignature.InitStaticSampler(1, SamplerLinearClampDesc);
    s_RootSignature.Finalize(L"Ray Traced Specular");

    s_TracePSO.SetRootSignature(s_RootSignature);
    s_TracePSO.SetComputeShader(g_pRayTracedSpecularCS, sizeof(g_pRayTracedSpecularCS));
    s_TracePSO.Finalize();

    s_ResolveRootSignature.Reset(kNumResolveRootParameters);
    s_ResolveRootSignature[kResolveConstants].InitAsConstantBuffer(0);
    s_ResolveRootSignature[kResolveInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumResolveInputs);
    s_ResolveRootSignature[kResolveOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_ResolveRootSignature.Finalize(L"Ray Traced Specular Resolve");

    s_ResolvePSO.SetRootSignature(s_ResolveRootSignature);
    s_ResolvePSO.SetComputeShader(g_pRayTracedSpecularResolveCS, sizeof(g_pRayTracedSpecularResolveCS));
    s_ResolvePSO.Finalize();

    s_AccumulationRootSignature.Reset(kNumAccumulationRootParameters);
    s_AccumulationRootSignature[kAccumulationConstants].InitAsConstantBuffer(0);
    s_AccumulationRootSignature[kAccumulationInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumAccumulationInputs);
    s_AccumulationRootSignature[kAccumulationOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, kNumAccumulationOutputs);
    s_AccumulationRootSignature.Finalize(L"Ray Traced Specular Accumulation");

    s_AccumulationPSO.SetRootSignature(s_AccumulationRootSignature);
    s_AccumulationPSO.SetComputeShader(g_pRayTracedSpecularAccumulationCS, sizeof(g_pRayTracedSpecularAccumulationCS));
    s_AccumulationPSO.Finalize();

    s_SpatialFilterRootSignature.Reset(kNumSpatialFilterRootParameters);
    s_SpatialFilterRootSignature[kSpatialFilterConstants].InitAsConstantBuffer(0);
    s_SpatialFilterRootSignature[kSpatialFilterInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumSpatialFilterInputs);
    s_SpatialFilterRootSignature[kSpatialFilterOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_SpatialFilterRootSignature.Finalize(L"Ray Traced Specular Spatial Filter");

    s_SpatialFilterPSO.SetRootSignature(s_SpatialFilterRootSignature);
    s_SpatialFilterPSO.SetComputeShader(g_pRayTracedSpecularSpatialFilterCS, sizeof(g_pRayTracedSpecularSpatialFilterCS));
    s_SpatialFilterPSO.Finalize();

    s_Inputs.Create(kNumInputs);
    s_Outputs.Create(kNumOutputs);
}

void RayTracedSpecular::Shutdown(void)
{
    s_PartlyFilteredDemodulatedSpecularRadiance.Destroy();
    s_FilteredDemodulatedSpecularRadiance.Destroy();
    for (uint32_t i = 0; i < kNumHistories; ++i)
    {
        s_GeometryHistories[i].Destroy();
        s_SquaredLuminanceHistories[i].Destroy();
        s_DemodulatedRadianceHistories[i].Destroy();
    }
    s_AccumulatedDemodulatedSpecularRadiance.Destroy();
    s_SpecularRayDirections.Destroy();
    s_SpecularRaySamples.Destroy();
    s_DemodulatedSpecularRadiance.Destroy();
}

void RayTracedSpecular::Reset(void)
{
    s_ResetRequested = true;
}

uint32_t RayTracedSpecular::GetHistoryClears(void)
{
    return s_HistoryClears;
}

void RayTracedSpecular::Trace(ComputeContext& context, const Settings& settings, const ProbeLighting::Probes& probes,
    const ProbeWeighting::Settings& weighting, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
{
    ScopedTimer _prof(kTraceScope, context);

    FitTraceOutputsTo(width, height);

    Constants constants;
    constants.lights = DescribeGILights(inputs);
    XMStoreFloat3(&constants.viewerPos, inputs.camera.GetPosition());
    constants.width = width;
    constants.height = height;
    s_SeedOfLastTrace = s_Frame++;
    constants.seed = s_SeedOfLastTrace;
    constants.distanceTexelsPerSide = probes.distanceTexelsPerSide;
    constants.weighting = ProbeWeighting::DescribeConstants(weighting);
    constants.grid = probes.grid;
    constants.traceBelowRoughness = settings.traceBelowRoughness;
    constants.probeAboveRoughness = settings.probeAboveRoughness;

    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        s_Inputs.PointTo(i, g_GBuffer[i], g_GBuffer[i].GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets, probes.irradiance, probes.irradiance.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 1, probes.distance, probes.distance.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 2, probes.backFaceRatio, probes.backFaceRatio.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 3, probes.offset, probes.offset.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 4, inputs.shadowMap, inputs.shadowMap.GetSRV());
    s_Outputs.PointTo(0, s_SpecularRaySamples, s_SpecularRaySamples.GetUAV());
    s_Outputs.PointTo(1, s_SpecularRayDirections, s_SpecularRayDirections.GetUAV());

    context.SetRootSignature(s_RootSignature);
    context.SetPipelineState(s_TracePSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.irradiance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.distance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.backFaceRatio, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.offset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(inputs.shadowMap, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_SpecularRaySamples, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.TransitionResource(s_SpecularRayDirections, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.SetDynamicConstantBufferView(kConstants, sizeof(constants), &constants);
    inputs.scene.Bind(context, kScene);
    s_Inputs.Bind(context, kInputs);
    s_Outputs.Bind(context, kOutputs);
    context.Dispatch2D(width, height);
}

void RayTracedSpecular::Resolve(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
{
    ScopedTimer _prof(kResolveScope, context);

    FitResolveOutputTo(width, height);
    s_ReuseOfLastFrame = settings.reuse;

    ResolveConstants constants;
    XMStoreFloat3(&constants.viewerPos, inputs.camera.GetPosition());
    constants.width = width;
    constants.height = height;
    constants.seed = s_SeedOfLastTrace;
    constants.reuse = DescribeReuseConstants(settings.reuse);
    constants.traceBelowRoughness = settings.traceBelowRoughness;
    constants.probeAboveRoughness = settings.probeAboveRoughness;

    D3D12_CPU_DESCRIPTOR_HANDLE inputSRVs[kNumResolveInputs];
    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        inputSRVs[i] = g_GBuffer[i].GetSRV();
    inputSRVs[kNumGBufferTargets] = s_SpecularRaySamples.GetSRV();
    inputSRVs[kNumGBufferTargets + 1] = s_SpecularRayDirections.GetSRV();
    const D3D12_CPU_DESCRIPTOR_HANDLE outputUAV = s_DemodulatedSpecularRadiance.GetUAV();

    context.SetRootSignature(s_ResolveRootSignature);
    context.SetPipelineState(s_ResolvePSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_SpecularRaySamples, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_SpecularRayDirections, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_DemodulatedSpecularRadiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.SetDynamicConstantBufferView(kResolveConstants, sizeof(constants), &constants);
    context.SetDynamicDescriptors(kResolveInputs, 0, kNumResolveInputs, inputSRVs);
    context.SetDynamicDescriptors(kResolveOutputs, 0, 1, &outputUAV);
    context.Dispatch2D(width, height);
}

void RayTracedSpecular::Accumulate(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
{
    ScopedTimer _prof(kAccumulationScope, context);

    FitAccumulationTo(width, height);

    const uint64_t frame = Graphics::GetFrameCount();
    const bool hasHistory = ContinuesHistory(frame);
    if (!hasHistory)
    {
        ++s_HistoryClears;
        s_ResetRequested = false;
    }
    s_LastAccumulatedFrame = frame;
    s_MaxAccumulatedFramesOfLastFrame = settings.maxAccumulatedFrames;
    s_SpikeLimitingOfLastFrame = settings.spikeLimiting;

    AccumulationConstants constants;
    constants.viewProj = inputs.camera.GetViewProjMatrix();
    constants.historyViewProj = s_HistoryCamera.viewProj;
    constants.historyRays = s_HistoryCamera.rays;
    constants.traceBelowRoughness = settings.traceBelowRoughness;
    constants.probeAboveRoughness = settings.probeAboveRoughness;
    constants.historySameSurfaceThresholds = { settings.historyMaxPlaneDistance, settings.historyMinNormalCosine };
    XMStoreFloat3(&constants.viewerPos, inputs.camera.GetPosition());
    constants.width = width;
    constants.height = height;
    constants.hasHistory = hasHistory ? 1 : 0;
    constants.maxAccumulatedFrames = settings.maxAccumulatedFrames;
    constants.spikeLimitMinFrames = settings.spikeLimiting.minFrames;
    constants.spikeLimit = SpikeLimit::DescribeConstants(settings.spikeLimiting.limit, hasHistory);

    ColorBuffer& demodulatedRadianceHistory = s_DemodulatedRadianceHistories[s_LatestHistory];
    ColorBuffer& squaredLuminanceHistory = s_SquaredLuminanceHistories[s_LatestHistory];
    ColorBuffer& geometryHistory = s_GeometryHistories[s_LatestHistory];
    const uint32_t nextHistory = (s_LatestHistory + 1) % kNumHistories;
    ColorBuffer& nextDemodulatedRadianceHistory = s_DemodulatedRadianceHistories[nextHistory];
    ColorBuffer& nextSquaredLuminanceHistory = s_SquaredLuminanceHistories[nextHistory];
    ColorBuffer& nextGeometryHistory = s_GeometryHistories[nextHistory];

    D3D12_CPU_DESCRIPTOR_HANDLE inputSRVs[kNumAccumulationInputs];
    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        inputSRVs[i] = g_GBuffer[i].GetSRV();
    inputSRVs[kNumGBufferTargets] = s_DemodulatedSpecularRadiance.GetSRV();
    inputSRVs[kNumGBufferTargets + 1] = demodulatedRadianceHistory.GetSRV();
    inputSRVs[kNumGBufferTargets + 2] = geometryHistory.GetSRV();
    inputSRVs[kNumGBufferTargets + 3] = squaredLuminanceHistory.GetSRV();
    const D3D12_CPU_DESCRIPTOR_HANDLE outputUAVs[kNumAccumulationOutputs] = {
        s_AccumulatedDemodulatedSpecularRadiance.GetUAV(), nextDemodulatedRadianceHistory.GetUAV(), nextGeometryHistory.GetUAV(),
        nextSquaredLuminanceHistory.GetUAV(),
    };

    context.SetRootSignature(s_AccumulationRootSignature);
    context.SetPipelineState(s_AccumulationPSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_DemodulatedSpecularRadiance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(demodulatedRadianceHistory, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(geometryHistory, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(squaredLuminanceHistory, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_AccumulatedDemodulatedSpecularRadiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.TransitionResource(nextDemodulatedRadianceHistory, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.TransitionResource(nextGeometryHistory, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.TransitionResource(nextSquaredLuminanceHistory, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.SetDynamicConstantBufferView(kAccumulationConstants, sizeof(constants), &constants);
    context.SetDynamicDescriptors(kAccumulationInputs, 0, kNumAccumulationInputs, inputSRVs);
    context.SetDynamicDescriptors(kAccumulationOutputs, 0, kNumAccumulationOutputs, outputUAVs);
    context.Dispatch2D(width, height);

    s_LatestHistory = nextHistory;
    s_HistoryCamera = DescribeHistoryCamera(inputs);
}

void RayTracedSpecular::Filter(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
{
    s_SpatialFilterOfLastFrame = settings.filter;
    if (!settings.filter.enabled)
        return;

    ScopedTimer _prof(kSpatialFilterScope, context);

    FitSpatialFilterOutputsTo(width, height);

    SpatialFilterConstants constants;
    XMStoreFloat3(&constants.viewerPos, inputs.camera.GetPosition());
    constants.width = width;
    constants.height = height;
    constants.sameSurface = { settings.filter.maxPlaneDistance, settings.filter.minNormalCosine };

    D3D12_CPU_DESCRIPTOR_HANDLE inputSRVs[kNumSpatialFilterInputs];
    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        inputSRVs[i] = g_GBuffer[i].GetSRV();

    context.SetRootSignature(s_SpatialFilterRootSignature);
    context.SetPipelineState(s_SpatialFilterPSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    ColorBuffer* input = &s_AccumulatedDemodulatedSpecularRadiance;
    for (uint32_t level = 0; level < settings.filter.levels; ++level)
    {
        ColorBuffer& output = GetSpatialFilterLevelOutput(level, settings.filter.levels);
        constants.tapSpacing = 1u << level;
        inputSRVs[kNumGBufferTargets] = input->GetSRV();
        const D3D12_CPU_DESCRIPTOR_HANDLE outputUAV = output.GetUAV();

        context.TransitionResource(*input, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.SetDynamicConstantBufferView(kSpatialFilterConstants, sizeof(constants), &constants);
        context.SetDynamicDescriptors(kSpatialFilterInputs, 0, kNumSpatialFilterInputs, inputSRVs);
        context.SetDynamicDescriptors(kSpatialFilterOutputs, 0, 1, &outputUAV);
        context.Dispatch2D(width, height);
        input = &output;
    }
}

ColorBuffer& RayTracedSpecular::GetDemodulatedTracedRadiance(void)
{
    return s_SpatialFilterOfLastFrame.enabled ? s_FilteredDemodulatedSpecularRadiance : s_AccumulatedDemodulatedSpecularRadiance;
}

ColorBuffer& RayTracedSpecular::GetDemodulatedSpecularRadiance(void)
{
    return s_DemodulatedSpecularRadiance;
}

ColorBuffer& RayTracedSpecular::GetSpecularRaySamples(void)
{
    return s_SpecularRaySamples;
}

ColorBuffer& RayTracedSpecular::GetSpecularRayDirections(void)
{
    return s_SpecularRayDirections;
}

ColorBuffer& RayTracedSpecular::GetAccumulatedDemodulatedSpecularRadiance(void)
{
    return s_AccumulatedDemodulatedSpecularRadiance;
}

ColorBuffer& RayTracedSpecular::GetFilteredDemodulatedSpecularRadiance(void)
{
    return s_FilteredDemodulatedSpecularRadiance;
}

ColorBuffer& RayTracedSpecular::GetPartlyFilteredDemodulatedSpecularRadiance(void)
{
    return s_PartlyFilteredDemodulatedSpecularRadiance;
}

ColorBuffer& RayTracedSpecular::GetDemodulatedRadianceHistory(uint32_t index)
{
    return s_DemodulatedRadianceHistories[index];
}

ColorBuffer& RayTracedSpecular::GetSquaredLuminanceHistory(uint32_t index)
{
    return s_SquaredLuminanceHistories[index];
}

ColorBuffer& RayTracedSpecular::GetGeometryHistory(uint32_t index)
{
    return s_GeometryHistories[index];
}

void RayTracedSpecular::ListResources(std::vector<GIProfiling::Resource>& resources)
{
    resources.push_back({ &s_DemodulatedSpecularRadiance, GIProfiling::ResourceRole::kScreen });
    resources.push_back({ &s_SpecularRaySamples, GIProfiling::ResourceRole::kScreen });
    resources.push_back({ &s_SpecularRayDirections, GIProfiling::ResourceRole::kScreen });
    resources.push_back({ &s_AccumulatedDemodulatedSpecularRadiance, GIProfiling::ResourceRole::kScreen });
    for (uint32_t i = 0; i < kNumHistories; ++i)
    {
        resources.push_back({ &s_DemodulatedRadianceHistories[i], GIProfiling::ResourceRole::kScreen });
        resources.push_back({ &s_SquaredLuminanceHistories[i], GIProfiling::ResourceRole::kScreen });
        resources.push_back({ &s_GeometryHistories[i], GIProfiling::ResourceRole::kScreen });
    }
    resources.push_back({ &s_FilteredDemodulatedSpecularRadiance, GIProfiling::ResourceRole::kScreen });
    resources.push_back({ &s_PartlyFilteredDemodulatedSpecularRadiance, GIProfiling::ResourceRole::kScreen });
}

void RayTracedSpecular::DescribeWorkload(GIProfiling::Workload& workload)
{
    const uint64_t pixelCount = (uint64_t)s_DemodulatedSpecularRadiance.GetWidth() * s_DemodulatedSpecularRadiance.GetHeight();
    workload.passes.push_back({ kTraceScope, "ray", pixelCount });
    workload.passes.push_back({ kResolveScope, "pixel", pixelCount });
    workload.passes.push_back({ kAccumulationScope, "pixel", pixelCount });
    workload.passes.push_back({ kSpatialFilterScope, "pixel", s_SpatialFilterOfLastFrame.enabled ? pixelCount * s_SpatialFilterOfLastFrame.levels : 0 });
    workload.conditions.insert(workload.conditions.end(), {
        { "Reuse Neighbor Rays", s_ReuseOfLastFrame.enabled ? "on" : "off" },
        { "Reuse Samples", std::to_string(s_ReuseOfLastFrame.samples) },
        { "Reuse Radius", std::to_string(s_ReuseOfLastFrame.radius) },
        { "Max Accumulated Frames", std::to_string(s_MaxAccumulatedFramesOfLastFrame) },
        { "Limit Specular Spikes", s_SpikeLimitingOfLastFrame.limit.enabled ? "on" : "off" },
        { "Spatial Filter", s_SpatialFilterOfLastFrame.enabled ? "on" : "off" },
        { "Spatial Filter Levels", std::to_string(s_SpatialFilterOfLastFrame.levels) },
    });
}
