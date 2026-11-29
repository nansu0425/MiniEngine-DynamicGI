#include "Model/DynamicGI/RayTracedSpecular.h"
#include "Model/DynamicGI/GILights.h"
#include "Core/Camera/Camera.h"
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

#include <format>

using namespace Math;
using namespace Graphics;

namespace
{
    enum RootParameter { kConstants, kScene, kInputs = kScene + RaytracingScene::kNumRootParameters, kOutputs, kNumRootParameters };
    const uint32_t kNumInputs = kNumGBufferTargets + 5;
    RootSignature s_RootSignature;
    const wchar_t kTraceScope[] = L"Ray Traced Specular";
    ComputePSO s_TracePSO(kTraceScope);

    SceneHeapTable s_Inputs;
    SceneHeapTable s_Outputs;
    ColorBuffer s_DemodulatedSpecularRadiance;

    uint32_t s_Frame = 0;
    uint32_t s_SamplesPerPixelOfLastFrame = 0;

    __declspec(align(16)) struct Constants
    {
        GILights lights;
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t seed;
        uint32_t samplesPerFrame;
        uint32_t distanceTexelsPerSide;
        ProbeWeighting::Constants weighting;
        IrradianceProbeGrid grid;
        float traceBelowRoughness;
        float probeAboveRoughness;
    };

    void FitDemodulatedSpecularRadianceTo(uint32_t width, uint32_t height)
    {
        if (s_DemodulatedSpecularRadiance.GetWidth() == width && s_DemodulatedSpecularRadiance.GetHeight() == height)
            return;

        g_CommandManager.IdleGPU();
        s_DemodulatedSpecularRadiance.Create(L"Ray Traced Specular Demodulated Radiance", width, height, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }
}

void RayTracedSpecular::Initialize(void)
{
    s_RootSignature.Reset(kNumRootParameters, 2);
    s_RootSignature[kConstants].InitAsConstantBuffer(0);
    RaytracingScene::InitRootParameters(s_RootSignature, kScene);
    s_RootSignature[kInputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, kNumInputs);
    s_RootSignature[kOutputs].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_RootSignature.InitStaticSampler(0, SamplerShadowDesc);
    s_RootSignature.InitStaticSampler(1, SamplerLinearClampDesc);
    s_RootSignature.Finalize(L"Ray Traced Specular");

    s_TracePSO.SetRootSignature(s_RootSignature);
    s_TracePSO.SetComputeShader(g_pRayTracedSpecularCS, sizeof(g_pRayTracedSpecularCS));
    s_TracePSO.Finalize();

    s_Inputs.Create(kNumInputs);
    s_Outputs.Create(1);
}

void RayTracedSpecular::Shutdown(void)
{
    s_DemodulatedSpecularRadiance.Destroy();
}

void RayTracedSpecular::Trace(ComputeContext& context, const Settings& settings, const ProbeLighting::Probes& probes,
    const ProbeWeighting::Settings& weighting, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
{
    ScopedTimer _prof(kTraceScope, context);

    FitDemodulatedSpecularRadianceTo(width, height);

    Constants constants;
    constants.lights = DescribeGILights(inputs);
    XMStoreFloat3(&constants.viewerPos, inputs.camera.GetPosition());
    constants.width = width;
    constants.height = height;
    constants.seed = s_Frame++;
    constants.samplesPerFrame = settings.samplesPerFrame;
    constants.distanceTexelsPerSide = probes.distanceTexelsPerSide;
    constants.weighting = ProbeWeighting::DescribeConstants(weighting);
    constants.grid = probes.grid;
    constants.traceBelowRoughness = settings.traceBelowRoughness;
    constants.probeAboveRoughness = settings.probeAboveRoughness;
    s_SamplesPerPixelOfLastFrame = settings.samplesPerFrame;

    for (uint32_t i = 0; i < kNumGBufferTargets; ++i)
        s_Inputs.PointTo(i, g_GBuffer[i], g_GBuffer[i].GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets, probes.irradiance, probes.irradiance.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 1, probes.distance, probes.distance.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 2, probes.backFaceRatio, probes.backFaceRatio.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 3, probes.offset, probes.offset.GetSRV());
    s_Inputs.PointTo(kNumGBufferTargets + 4, inputs.shadowMap, inputs.shadowMap.GetSRV());
    s_Outputs.PointTo(0, s_DemodulatedSpecularRadiance, s_DemodulatedSpecularRadiance.GetUAV());

    context.SetRootSignature(s_RootSignature);
    context.SetPipelineState(s_TracePSO);
    for (ColorBuffer& target : g_GBuffer)
        context.TransitionResource(target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.irradiance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.distance, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.backFaceRatio, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(probes.offset, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(inputs.shadowMap, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.TransitionResource(s_DemodulatedSpecularRadiance, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.SetDynamicConstantBufferView(kConstants, sizeof(constants), &constants);
    inputs.scene.Bind(context, kScene);
    s_Inputs.Bind(context, kInputs);
    s_Outputs.Bind(context, kOutputs);
    context.Dispatch2D(width, height);
}

ColorBuffer& RayTracedSpecular::GetDemodulatedSpecularRadiance(void)
{
    return s_DemodulatedSpecularRadiance;
}

void RayTracedSpecular::ListResources(std::vector<GIProfiling::Resource>& resources)
{
    resources.push_back({ &s_DemodulatedSpecularRadiance, GIProfiling::ResourceRole::kScreen });
}

void RayTracedSpecular::DescribeWorkload(GIProfiling::Workload& workload)
{
    const uint64_t pixelCount = (uint64_t)s_DemodulatedSpecularRadiance.GetWidth() * s_DemodulatedSpecularRadiance.GetHeight();
    workload.passes.push_back({ kTraceScope, "ray", pixelCount * s_SamplesPerPixelOfLastFrame });
    workload.conditions.push_back({ "Specular Rays per Pixel", std::to_string(s_SamplesPerPixelOfLastFrame) });
}
