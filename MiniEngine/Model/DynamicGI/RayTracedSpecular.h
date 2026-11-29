#pragma once

#include "Model/DynamicGI/GIFrameInputs.h"
#include "Model/DynamicGI/GIProfiling.h"
#include "Model/DynamicGI/ProbeLighting.h"

class ColorBuffer;
class ComputeContext;

namespace RayTracedSpecular
{
    struct Settings
    {
        bool enabled = false;
        uint32_t samplesPerFrame = 1;
        float traceBelowRoughness = 0.4f;
        float probeAboveRoughness = 0.6f;
    };

    void Initialize(void);
    void Shutdown(void);

    void Trace(ComputeContext& context, const Settings& settings, const ProbeLighting::Probes& probes, const ProbeWeighting::Settings& weighting,
        const GIFrameInputs& inputs, uint32_t width, uint32_t height);

    ColorBuffer& GetDemodulatedSpecularRadiance(void);

    void ListResources(std::vector<GIProfiling::Resource>& resources);
    void DescribeWorkload(GIProfiling::Workload& workload);
}
