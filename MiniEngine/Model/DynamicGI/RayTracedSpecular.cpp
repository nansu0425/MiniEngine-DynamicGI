#include "Model/DynamicGI/RayTracedSpecular.h"
#include "Model/DynamicGI/GILights.h"
#include "Core/Camera/Camera.h"
#include "Core/Editor/MeasurementConditions.h"
#include "Core/Scene/SettingValues.h"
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

#include <imgui.h>
#include <algorithm>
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

    __declspec(align(16)) struct HitTextureLodConstants
    {
        HitTextureLod method;
        float pixelConeAngle;
        float roughnessConeAngleScale;
    };

    __declspec(align(16)) struct Constants
    {
        GILights lights;
        XMFLOAT3 viewerPos;
        uint32_t width;
        uint32_t height;
        uint32_t seed;
        uint32_t distanceTexelsPerSide;
        ProbeVolumeList volumes;
        float traceBelowRoughness;
        float probeAboveRoughness;
        HitTextureLodConstants hitTextureLod;
    };
    static_assert(offsetof(Constants, volumes) == 544, "RayTracedSpecularCS.hlsl의 cbuffer와 volumes의 위치가 다르다");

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

    HitTextureLodConstants DescribeHitTextureLodConstants(const RayTracedSpecular::Settings& settings, const Camera& camera, uint32_t height)
    {
        const float pixelConeAngle = atanf(2.0f * tanf(camera.GetFOV() * 0.5f) / (float)height);
        return { settings.hitTextureLod, pixelConeAngle, settings.roughnessConeAngleScale };
    }

    bool ContinuesHistory(uint64_t frame)
    {
        return !s_ResetRequested && frame == s_LastAccumulatedFrame + 1;
    }

    constexpr uint32_t kMaxAccumulatedFrames = 64;
    constexpr uint32_t kMaxReuseSamples = 16;
    constexpr uint32_t kMaxReuseRadius = 32;
    constexpr uint32_t kMaxSpatialFilterLevels = 5;
    constexpr float kMaxRoughnessConeAngleScale = 2.0f;

    RayTracedSpecular::Settings s_Settings;

    RayTracedSpecular::Settings ClampSettings(RayTracedSpecular::Settings settings)
    {
        settings.probeAboveRoughness = std::max(0.0f, std::min(settings.probeAboveRoughness, 1.0f));
        settings.traceBelowRoughness = std::max(0.0f, std::min(settings.traceBelowRoughness, settings.probeAboveRoughness));
        settings.roughnessConeAngleScale = std::max(0.0f, std::min(settings.roughnessConeAngleScale, kMaxRoughnessConeAngleScale));
        settings.maxAccumulatedFrames = std::max(1u, std::min(settings.maxAccumulatedFrames, kMaxAccumulatedFrames));
        settings.historyMaxPlaneDistance = std::max(0.0f, std::min(settings.historyMaxPlaneDistance, 1.0f));
        settings.historyMinNormalCosine = std::max(0.0f, std::min(settings.historyMinNormalCosine, 1.0f));
        RayTracedSpecular::SpikeLimiting& spikeLimiting = settings.spikeLimiting;
        spikeLimiting.limit = SpikeLimit::ClampSettings(spikeLimiting.limit);
        spikeLimiting.minFrames = std::max(1u, std::min(spikeLimiting.minFrames, settings.maxAccumulatedFrames));
        RayTracedSpecular::NeighborRayReuse& reuse = settings.reuse;
        reuse.samples = std::max(1u, std::min(reuse.samples, kMaxReuseSamples));
        reuse.radius = std::max(1u, std::min(reuse.radius, kMaxReuseRadius));
        reuse.maxPlaneDistance = std::max(0.0f, std::min(reuse.maxPlaneDistance, 1.0f));
        reuse.minNormalCosine = std::max(0.0f, std::min(reuse.minNormalCosine, 1.0f));
        RayTracedSpecular::SpatialFilter& filter = settings.filter;
        filter.levels = std::max(1u, std::min(filter.levels, kMaxSpatialFilterLevels));
        filter.maxPlaneDistance = std::max(0.0f, std::min(filter.maxPlaneDistance, 1.0f));
        filter.minNormalCosine = std::max(0.0f, std::min(filter.minNormalCosine, 1.0f));
        return settings;
    }

    void ShowSpikeLimitingSettings(RayTracedSpecular::SpikeLimiting& spikeLimiting)
    {
        ImGui::Checkbox("Limit Specular Spikes", &spikeLimiting.limit.enabled);
        ImGui::SetItemTooltip("Scales down the traced light of a frame that is much brighter than a pixel's earlier frames usually are before the pixel averages it in, "
            "so a single ray that hits a bright point cannot make the pixel flash over the frames that follow. "
            "Each pixel keeps the mean and the deviation of the luminance of the frames it averaged, "
            "and a frame may be as bright as the mean plus Specular Spike Limit Sigmas deviations. Light that stays brighter raises the deviation and gets through "
            "over the frames. The light scaled away is lost. A pixel that has averaged fewer than Specular Spike Limit Min Frames frames is not limited.");
        TuningSection::MakeItemResettable("Limit Specular Spikes");
        ImGui::BeginDisabled(!spikeLimiting.limit.enabled);
        ImGui::SliderFloat("Specular Spike Limit Sigmas", &spikeLimiting.limit.sigmas, SpikeLimit::kMinSigmas, SpikeLimit::kMaxSigmas);
        ImGui::SetItemTooltip("How many deviations above the mean luminance of a pixel's frames a frame may be. Lower values cut more flashes and lose more light.");
        TuningSection::MakeItemResettable("Specular Spike Limit Sigmas");
        ImGui::DragFloat("Specular Spike Limit Floor", &spikeLimiting.limit.floor, 0.001f, 0.0f, FLT_MAX, "%.4f");
        ImGui::SetItemTooltip("The luminance Limit Specular Spikes never limits a frame below, so a pixel whose frames traced no light can still brighten.");
        TuningSection::MakeItemResettable("Specular Spike Limit Floor");
        const uint32_t step = 1;
        ImGui::InputScalar("Specular Spike Limit Min Frames", ImGuiDataType_U32, &spikeLimiting.minFrames, &step);
        ImGui::SetItemTooltip("Fewest frames a pixel must have averaged before its next frame is limited, so the mean and the deviation come from enough frames. "
            "It stays at or below Max Accumulated Frames.");
        TuningSection::MakeItemResettable("Specular Spike Limit Min Frames");
        ImGui::EndDisabled();
    }

    void ShowReuseSettings(RayTracedSpecular::NeighborRayReuse& reuse)
    {
        ImGui::Checkbox("Reuse Neighbor Rays", &reuse.enabled);
        ImGui::SetItemTooltip("Lights each pixel with its own ray and the rays of nearby pixels on the same surface. "
            "Each ray counts by how much the pixel's specular lobe reflects from the direction toward the point the ray hit, over the probability "
            "its own pixel picked the ray with, so a bright point one ray hit spreads over the pixels around it. "
            "Off, each pixel takes its own ray alone.");
        TuningSection::MakeItemResettable("Reuse Neighbor Rays");
        ImGui::BeginDisabled(!reuse.enabled);
        const uint32_t step = 1;
        ImGui::InputScalar("Reuse Samples", ImGuiDataType_U32, &reuse.samples, &step);
        ImGui::SetItemTooltip("Rays each pixel takes, its own ray included. The others come from pixels spread in a spiral within Reuse Radius, "
            "turned by a new random angle for each pixel every frame. 1 takes the pixel's own ray alone.");
        TuningSection::MakeItemResettable("Reuse Samples");
        ImGui::InputScalar("Reuse Radius", ImGuiDataType_U32, &reuse.radius, &step);
        ImGui::SetItemTooltip("Farthest a pixel whose ray is taken may be, in pixels.");
        TuningSection::MakeItemResettable("Reuse Radius");
        ImGui::DragFloat("Reuse Max Plane Distance", &reuse.maxPlaneDistance, 0.0005f, 0.0f, 1.0f, "%.4f");
        ImGui::SetItemTooltip("A pixel takes the ray of a nearby pixel only if that pixel's surface lies closer than this to the plane of the pixel's surface, "
            "as a fraction of the distance from the camera to the surface. 0 takes no ray but the pixel's own.");
        TuningSection::MakeItemResettable("Reuse Max Plane Distance");
        ImGui::SliderFloat("Reuse Min Normal Cosine", &reuse.minNormalCosine, 0.0f, 1.0f);
        ImGui::SetItemTooltip("A pixel takes the ray of a nearby pixel only if the cosine between the geometry normals of the two pixels' surfaces "
            "is above this. 1 takes no ray but the pixel's own.");
        TuningSection::MakeItemResettable("Reuse Min Normal Cosine");
        ImGui::EndDisabled();
    }

    void ShowSpatialFilterSettings(RayTracedSpecular::SpatialFilter& filter)
    {
        ImGui::Checkbox("Spatial Filter", &filter.enabled);
        ImGui::SetItemTooltip("Averages the light each pixel accumulated with the light of nearby pixels on the same surface before the pixel is shaded. "
            "Each nearby pixel counts less the more its roughness differs from the pixel's. "
            "The frames accumulated next keep the light before this average. Off, each pixel is shaded with the light it accumulated.");
        TuningSection::MakeItemResettable("Spatial Filter");
        ImGui::BeginDisabled(!filter.enabled);
        const uint32_t step = 1;
        ImGui::InputScalar("Spatial Filter Levels", ImGuiDataType_U32, &filter.levels, &step);
        ImGui::SetItemTooltip("Times the average is taken, each over the 3 by 3 pixels around the pixel, 1 pixel apart the first time and twice as far apart each time after. "
            "The light reaches 2 to the power of this, minus 1, pixels away.");
        TuningSection::MakeItemResettable("Spatial Filter Levels");
        ImGui::DragFloat("Spatial Filter Max Plane Distance", &filter.maxPlaneDistance, 0.0005f, 0.0f, 1.0f, "%.4f");
        ImGui::SetItemTooltip("A pixel averages in a nearby pixel only if that pixel's surface lies closer than this to the plane of the pixel's surface, "
            "as a fraction of the distance from the camera to the surface. 0 averages in no pixel but the pixel itself.");
        TuningSection::MakeItemResettable("Spatial Filter Max Plane Distance");
        ImGui::SliderFloat("Spatial Filter Min Normal Cosine", &filter.minNormalCosine, 0.0f, 1.0f);
        ImGui::SetItemTooltip("A pixel averages in a nearby pixel only if the cosine between the geometry normals of the two pixels' surfaces "
            "is above this. 1 averages in no pixel but the pixel itself.");
        TuningSection::MakeItemResettable("Spatial Filter Min Normal Cosine");
        ImGui::EndDisabled();
    }

    void ShowSettings(void)
    {
        RayTracedSpecular::Settings& specular = s_Settings;
        ImGui::Checkbox("Ray Traced Specular", &specular.enabled);
        ImGui::SetItemTooltip("Adds the indirect light the specular lobe reflects, from one ray traced from each pixel every frame "
            "or, on rough pixels, from the probe irradiance, while the Indirect of the Dynamic GI Debug panel is Probe. The probes give the diffuse lobe and the points the rays hit. "
            "While Reuse Neighbor Rays is on, each pixel also takes the rays of nearby pixels on the same surface. "
            "Each pixel averages its traced light over the frames that saw the same surface, up to Max Accumulated Frames. "
            "While Spatial Filter is on, each pixel then averages that light with the light of nearby pixels on the same surface.");
        TuningSection::MakeItemResettable("Ray Traced Specular");
        ImGui::BeginDisabled(!specular.enabled);
        const uint32_t step = 1;
        ImGui::SliderFloat("Trace Below Roughness", &specular.traceBelowRoughness, 0.0f, 1.0f);
        ImGui::SetItemTooltip("Pixels up to this roughness take their specular light from the rays alone. "
            "Above it, the specular light blends toward the probe irradiance reflected by the specular lobe.");
        TuningSection::MakeItemResettable("Trace Below Roughness");
        ImGui::SliderFloat("Probe Above Roughness", &specular.probeAboveRoughness, 0.0f, 1.0f);
        ImGui::SetItemTooltip("Pixels from this roughness up, if above Trace Below Roughness, take their specular light from the probe irradiance alone "
            "and trace no rays. It stays at or above Trace Below Roughness.");
        TuningSection::MakeItemResettable("Probe Above Roughness");
        int hitTextureLod = (int)specular.hitTextureLod;
        if (ImGui::Combo("Hit Texture LOD", &hitTextureLod, kHitTextureLodNames, IM_ARRAYSIZE(kHitTextureLodNames)))
            specular.hitTextureLod = (HitTextureLod)hitTextureLod;
        ImGui::SetItemTooltip("Which mip of the material textures a ray reads at the point it hits. Mip0 reads the sharpest mip. "
            "Ray Cone widens a cone from the pixel's footprint at the camera and reads the mip whose texels match the cone's width at the hit point, "
            "given the hit triangle's texel density and the angle the ray hits it at. The cone spreads by the pixel's angle "
            "plus Roughness Cone Angle Scale times the spread of the pixel's specular lobe. The surface is taken as flat.");
        TuningSection::MakeItemResettable("Hit Texture LOD");
        ImGui::BeginDisabled(specular.hitTextureLod != HitTextureLod::kRayCone);
        ImGui::SliderFloat("Roughness Cone Angle Scale", &specular.roughnessConeAngleScale, 0.0f, kMaxRoughnessConeAngleScale);
        ImGui::SetItemTooltip("How much a rough pixel widens the cone of its ray, in standard deviations of its specular lobe in the tangent plane of the reflected direction. "
            "2 bounds about 68% of the lobe. Lower values blur less, as a sampled ray stays inside the lobe. 0 widens the cone by the pixel's angle alone.");
        TuningSection::MakeItemResettable("Roughness Cone Angle Scale");
        ImGui::EndDisabled();
        ImGui::InputScalar("Max Accumulated Frames", ImGuiDataType_U32, &specular.maxAccumulatedFrames, &step);
        ImGui::SetItemTooltip("Most frames whose traced light a pixel averages. Until a pixel has this many, every frame counts the same; "
            "after that, the newest frame counts 1 over this. 1 keeps only the current frame. "
            "A pixel starts over when the surface it sees was not seen in the last frame, "
            "and every pixel starts over after a resize, a scene change, or a frame without Ray Traced Specular.");
        TuningSection::MakeItemResettable("Max Accumulated Frames");
        ImGui::DragFloat("History Max Plane Distance", &specular.historyMaxPlaneDistance, 0.0005f, 0.0f, 1.0f, "%.4f");
        ImGui::SetItemTooltip("A pixel keeps what the last frame saw at a point only if the point lies closer than this to the plane of the pixel's surface, "
            "as a fraction of the distance from the camera to the surface. 0 keeps nothing, so no frames are accumulated.");
        TuningSection::MakeItemResettable("History Max Plane Distance");
        ImGui::SliderFloat("History Min Normal Cosine", &specular.historyMinNormalCosine, 0.0f, 1.0f);
        ImGui::SetItemTooltip("A pixel keeps what the last frame saw at a point only if the cosine between the geometry normals of the point "
            "and of the pixel's surface is above this. 1 keeps nothing, so no frames are accumulated.");
        TuningSection::MakeItemResettable("History Min Normal Cosine");
        ShowSpikeLimitingSettings(specular.spikeLimiting);
        ShowReuseSettings(specular.reuse);
        ShowSpatialFilterSettings(specular.filter);
        ImGui::EndDisabled();
        s_Settings = ClampSettings(specular);
    }

    void SaveSettings(TuningSection::Values& values)
    {
        values["Ray Traced Specular"] = SettingValues::FormatFlag(s_Settings.enabled);
        values["Trace Below Roughness"] = MeasurementConditions::FormatFloat(s_Settings.traceBelowRoughness);
        values["Probe Above Roughness"] = MeasurementConditions::FormatFloat(s_Settings.probeAboveRoughness);
        values["Hit Texture LOD"] = kHitTextureLodNames[(int)s_Settings.hitTextureLod];
        values["Roughness Cone Angle Scale"] = MeasurementConditions::FormatFloat(s_Settings.roughnessConeAngleScale);
        values["Max Accumulated Frames"] = std::to_string(s_Settings.maxAccumulatedFrames);
        values["History Max Plane Distance"] = MeasurementConditions::FormatFloat(s_Settings.historyMaxPlaneDistance);
        values["History Min Normal Cosine"] = MeasurementConditions::FormatFloat(s_Settings.historyMinNormalCosine);
        values["Limit Specular Spikes"] = SettingValues::FormatFlag(s_Settings.spikeLimiting.limit.enabled);
        values["Specular Spike Limit Sigmas"] = MeasurementConditions::FormatFloat(s_Settings.spikeLimiting.limit.sigmas);
        values["Specular Spike Limit Floor"] = MeasurementConditions::FormatFloat(s_Settings.spikeLimiting.limit.floor);
        values["Specular Spike Limit Min Frames"] = std::to_string(s_Settings.spikeLimiting.minFrames);
        values["Reuse Neighbor Rays"] = SettingValues::FormatFlag(s_Settings.reuse.enabled);
        values["Reuse Samples"] = std::to_string(s_Settings.reuse.samples);
        values["Reuse Radius"] = std::to_string(s_Settings.reuse.radius);
        values["Reuse Max Plane Distance"] = MeasurementConditions::FormatFloat(s_Settings.reuse.maxPlaneDistance);
        values["Reuse Min Normal Cosine"] = MeasurementConditions::FormatFloat(s_Settings.reuse.minNormalCosine);
        values["Spatial Filter"] = SettingValues::FormatFlag(s_Settings.filter.enabled);
        values["Spatial Filter Levels"] = std::to_string(s_Settings.filter.levels);
        values["Spatial Filter Max Plane Distance"] = MeasurementConditions::FormatFloat(s_Settings.filter.maxPlaneDistance);
        values["Spatial Filter Min Normal Cosine"] = MeasurementConditions::FormatFloat(s_Settings.filter.minNormalCosine);
    }

    void LoadSettings(const TuningSection::Values& values)
    {
        RayTracedSpecular::Settings specular = s_Settings;
        SettingValues::ReadFlag(values, "Ray Traced Specular", specular.enabled);
        SettingValues::ReadFloat(values, "Trace Below Roughness", specular.traceBelowRoughness);
        SettingValues::ReadFloat(values, "Probe Above Roughness", specular.probeAboveRoughness);
        SettingValues::ReadName(values, "Hit Texture LOD", kHitTextureLodNames, specular.hitTextureLod);
        SettingValues::ReadFloat(values, "Roughness Cone Angle Scale", specular.roughnessConeAngleScale);
        SettingValues::ReadUInt(values, "Max Accumulated Frames", specular.maxAccumulatedFrames);
        SettingValues::ReadFloat(values, "History Max Plane Distance", specular.historyMaxPlaneDistance);
        SettingValues::ReadFloat(values, "History Min Normal Cosine", specular.historyMinNormalCosine);
        SettingValues::ReadFlag(values, "Limit Specular Spikes", specular.spikeLimiting.limit.enabled);
        SettingValues::ReadFloat(values, "Specular Spike Limit Sigmas", specular.spikeLimiting.limit.sigmas);
        SettingValues::ReadFloat(values, "Specular Spike Limit Floor", specular.spikeLimiting.limit.floor);
        SettingValues::ReadUInt(values, "Specular Spike Limit Min Frames", specular.spikeLimiting.minFrames);
        SettingValues::ReadFlag(values, "Reuse Neighbor Rays", specular.reuse.enabled);
        SettingValues::ReadUInt(values, "Reuse Samples", specular.reuse.samples);
        SettingValues::ReadUInt(values, "Reuse Radius", specular.reuse.radius);
        SettingValues::ReadFloat(values, "Reuse Max Plane Distance", specular.reuse.maxPlaneDistance);
        SettingValues::ReadFloat(values, "Reuse Min Normal Cosine", specular.reuse.minNormalCosine);
        SettingValues::ReadFlag(values, "Spatial Filter", specular.filter.enabled);
        SettingValues::ReadUInt(values, "Spatial Filter Levels", specular.filter.levels);
        SettingValues::ReadFloat(values, "Spatial Filter Max Plane Distance", specular.filter.maxPlaneDistance);
        SettingValues::ReadFloat(values, "Spatial Filter Min Normal Cosine", specular.filter.minNormalCosine);
        s_Settings = ClampSettings(specular);
    }

    TuningSection s_Section("Dynamic GI/Specular", ShowSettings, SaveSettings, LoadSettings);
}

const RayTracedSpecular::Settings& RayTracedSpecular::GetSettings(void)
{
    return s_Settings;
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
    const ProbeVolumeList& volumes, const GIFrameInputs& inputs, uint32_t width, uint32_t height)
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
    constants.volumes = volumes;
    constants.traceBelowRoughness = settings.traceBelowRoughness;
    constants.probeAboveRoughness = settings.probeAboveRoughness;
    constants.hitTextureLod = DescribeHitTextureLodConstants(settings, inputs.camera, height);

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
