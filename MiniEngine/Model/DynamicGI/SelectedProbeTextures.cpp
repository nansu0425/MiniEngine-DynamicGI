#include "Model/DynamicGI/SelectedProbeTextures.h"
#include "Model/DynamicGI/ProbeGuide.h"
#include "Core/Graphics/Command/CommandContext.h"
#include "Core/Graphics/Pipeline/PipelineState.h"
#include "Core/Graphics/Pipeline/RootSignature.h"
#include "Core/Graphics/Resource/ColorBuffer.h"
#include "Core/Profiling/EngineProfiling.h"

#include "Output/Model/CompiledShaders/SelectedProbeGuideCS.h"
#include "Output/Model/CompiledShaders/SelectedProbeIrradianceCS.h"

namespace
{
    enum RootParameter { kConstants, kProbesTexture, kOutput, kNumRootParameters };

    struct Constants
    {
        uint32_t probe;
        uint32_t hasProbe;
    };

    RootSignature s_RootSignature;
    ComputePSO s_GuidePSO(L"Selected Probe Guide");
    ComputePSO s_IrradiancePSO(L"Selected Probe Irradiance");
    ColorBuffer s_SelectedProbeGuide;
    ColorBuffer s_SelectedProbeIrradiance;

    void CopySelectedProbeTexels(ComputeContext& context, const ComputePSO& pso, ColorBuffer& probesTexture, ColorBuffer& selectedProbeTexture)
    {
        context.SetPipelineState(pso);
        context.TransitionResource(probesTexture, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.TransitionResource(selectedProbeTexture, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        context.SetDynamicDescriptor(kProbesTexture, 0, probesTexture.GetSRV());
        context.SetDynamicDescriptor(kOutput, 0, selectedProbeTexture.GetUAV());
        context.Dispatch(1, 1, 1);
        context.TransitionResource(selectedProbeTexture, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
}

void SelectedProbeTextures::Initialize(void)
{
    s_RootSignature.Reset(kNumRootParameters, 0);
    s_RootSignature[kConstants].InitAsConstants(0, sizeof(Constants) / sizeof(uint32_t));
    s_RootSignature[kProbesTexture].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 1);
    s_RootSignature[kOutput].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 1);
    s_RootSignature.Finalize(L"Selected Probe Textures");

    s_GuidePSO.SetRootSignature(s_RootSignature);
    s_GuidePSO.SetComputeShader(g_pSelectedProbeGuideCS, sizeof(g_pSelectedProbeGuideCS));
    s_GuidePSO.Finalize();

    s_IrradiancePSO.SetRootSignature(s_RootSignature);
    s_IrradiancePSO.SetComputeShader(g_pSelectedProbeIrradianceCS, sizeof(g_pSelectedProbeIrradianceCS));
    s_IrradiancePSO.Finalize();

    s_SelectedProbeGuide.Create(L"Selected Probe Guide", kProbeGuideTexelsPerSide, kProbeGuideTexelsPerSide, 1, DXGI_FORMAT_R32G32_FLOAT);
    s_SelectedProbeIrradiance.Create(L"Selected Probe Irradiance", kProbeIrradianceTexelsPerSide, kProbeIrradianceTexelsPerSide, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);
}

void SelectedProbeTextures::Shutdown(void)
{
    s_SelectedProbeIrradiance.Destroy();
    s_SelectedProbeGuide.Destroy();
}

void SelectedProbeTextures::Update(ComputeContext& context, const ProbeLighting::Probes& probes, std::optional<uint32_t> probe)
{
    if (probes.guide.GetResource() == nullptr || probes.irradiance.GetResource() == nullptr)
        return;

    ScopedTimer _prof(L"Selected Probe Textures", context);

    const Constants constants = { probe.value_or(0), probe ? 1u : 0u };
    context.SetRootSignature(s_RootSignature);
    context.SetConstantArray(kConstants, sizeof(constants) / sizeof(uint32_t), &constants);
    CopySelectedProbeTexels(context, s_GuidePSO, probes.guide, s_SelectedProbeGuide);
    CopySelectedProbeTexels(context, s_IrradiancePSO, probes.irradiance, s_SelectedProbeIrradiance);
}

ColorBuffer& SelectedProbeTextures::GetGuide(void)
{
    return s_SelectedProbeGuide;
}

ColorBuffer& SelectedProbeTextures::GetIrradiance(void)
{
    return s_SelectedProbeIrradiance;
}

void SelectedProbeTextures::ListResources(std::vector<GIProfiling::Resource>& resources)
{
    resources.push_back({ &s_SelectedProbeGuide, GIProfiling::ResourceRole::kDebug });
    resources.push_back({ &s_SelectedProbeIrradiance, GIProfiling::ResourceRole::kDebug });
}
