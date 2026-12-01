#pragma once

#include "Model/DynamicGI/GIFrameInputs.h"
#include "Model/DynamicGI/GIProfiling.h"
#include "Model/DynamicGI/ProbeLighting.h"
#include "Model/DynamicGI/SpikeLimit.h"
#include "Model/Raytracing/HitTextureLod.h"

class ColorBuffer;
class ComputeContext;

namespace RayTracedSpecular
{
    struct SpikeLimiting
    {
        SpikeLimit::Settings limit;
        uint32_t minFrames = 4;
    };

    struct NeighborRayReuse
    {
        bool enabled = true;
        uint32_t samples = 8;
        uint32_t radius = 4;
        float maxPlaneDistance = 0.01f;
        float minNormalCosine = 0.9f;
    };

    struct SpatialFilter
    {
        bool enabled = true;
        uint32_t levels = 4;
        float maxPlaneDistance = 0.01f;
        float minNormalCosine = 0.9f;
    };

    struct Settings
    {
        bool enabled = false;
        float traceBelowRoughness = 0.4f;
        float probeAboveRoughness = 0.6f;
        HitTextureLod hitTextureLod = HitTextureLod::kRayCone;
        float roughnessConeAngleScale = 0.25f;
        uint32_t maxAccumulatedFrames = 16;
        float historyMaxPlaneDistance = 0.01f;
        float historyMinNormalCosine = 0.9f;
        SpikeLimiting spikeLimiting;
        NeighborRayReuse reuse;
        SpatialFilter filter;
    };

    const uint32_t kNumHistories = 2;

    void Initialize(void);
    void Shutdown(void);

    const Settings& GetSettings(void);

    void Reset(void);
    uint32_t GetHistoryClears(void);

    void Trace(ComputeContext& context, const Settings& settings, const ProbeLighting::Probes& probes, const ProbeVolumeList& volumes,
        const GIFrameInputs& inputs, uint32_t width, uint32_t height);
    void Resolve(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height);
    void Accumulate(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height);
    void Filter(ComputeContext& context, const Settings& settings, const GIFrameInputs& inputs, uint32_t width, uint32_t height);

    ColorBuffer& GetDemodulatedTracedRadiance(void);

    ColorBuffer& GetDemodulatedSpecularRadiance(void);
    ColorBuffer& GetSpecularRaySamples(void);
    ColorBuffer& GetSpecularRayDirections(void);
    ColorBuffer& GetAccumulatedDemodulatedSpecularRadiance(void);
    ColorBuffer& GetFilteredDemodulatedSpecularRadiance(void);
    ColorBuffer& GetPartlyFilteredDemodulatedSpecularRadiance(void);
    ColorBuffer& GetDemodulatedRadianceHistory(uint32_t index);
    ColorBuffer& GetSquaredLuminanceHistory(uint32_t index);
    ColorBuffer& GetGeometryHistory(uint32_t index);

    void ListResources(std::vector<GIProfiling::Resource>& resources);
    void DescribeWorkload(GIProfiling::Workload& workload);
}
