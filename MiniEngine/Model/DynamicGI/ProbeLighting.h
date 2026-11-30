#pragma once

#include "Core/Math/BoundingBox.h"
#include "Model/DynamicGI/GIFrameInputs.h"
#include "Model/DynamicGI/GIProfiling.h"
#include "Model/DynamicGI/ProbeRelocation.h"
#include "Model/DynamicGI/ProbeVolumeList.h"
#include "Model/DynamicGI/ProbeWeighting.h"
#include "Model/DynamicGI/SpikeLimit.h"
#include "Model/Renderer/IrradianceProbeGrid.h"

#include <span>
#include <vector>

class ColorBuffer;
class ComputeContext;

namespace ProbeLighting
{
    constexpr uint32_t kMaxProbeCount = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;

    struct Settings
    {
        Math::Vector3 probeSpacing = Math::Vector3(1.0f, 1.0f, 1.0f);
        uint32_t uniformRaysPerProbe = 64;
        uint32_t guidedRaysPerProbe = 0;
        uint32_t emissiveSamplesPerProbe = 0;
        float hysteresis = 0.95f;
        SpikeLimit::Settings spikeLimit;
        bool randomRayRotation = true;
        float distanceSharpness = 1.0f;
        float backFaceDistanceScale = 0.2f;
        ProbeWeighting::Settings weighting;
        ProbeRelocation::Settings relocation;
    };

    struct Volume
    {
        Math::AxisAlignedBox bounds;
        Settings settings;
    };

    struct RayCounts
    {
        uint32_t uniformRaysPerProbe;
        uint32_t guidedRaysPerProbe;
    };

    inline uint32_t GetRaysPerProbe(const RayCounts& counts)
    {
        return counts.uniformRaysPerProbe + counts.guidedRaysPerProbe;
    }

    struct Probes
    {
        const ProbeVolumeList& volumes;
        ColorBuffer& irradiance;
        ColorBuffer& distance;
        ColorBuffer& texelDistance;
        ColorBuffer& backFaceRatio;
        ColorBuffer& offset;
        uint32_t distanceTexelsPerSide;
        ColorBuffer& guide;
        ColorBuffer& weightedRayDirections;
        ColorBuffer& raySamples;
        ColorBuffer& emissiveSamples;
    };

    struct Progress
    {
        uint32_t updates;
        uint32_t resets;
    };

    void Initialize(void);
    void Shutdown(void);

    IrradianceProbeGrid DescribeGrid(const Volume& volume);
    std::vector<IrradianceProbeGrid> DescribeGrids(std::span<const Volume> volumes);
    uint32_t CountProbes(std::span<const Volume> volumes);
    ProbeVolumeList DescribeVolumes(std::span<const Volume> volumes);

    void Reset(void);
    Progress GetProgress(void);

    void Update(ComputeContext& context, std::span<const Volume> volumes, const GIFrameInputs& inputs);
    void EstimateScreenIrradiance(ComputeContext& context, const ProbeVolumeList& volumes, const GIFrameInputs& inputs, uint32_t width, uint32_t height);

    Probes GetProbes(void);
    RayCounts GetRayCountsOfProbe(uint32_t probe);
    ColorBuffer& GetScreenIrradiance(void);

    void ListResources(std::vector<GIProfiling::Resource>& resources);
    void DescribeWorkload(GIProfiling::Workload& workload);
}
