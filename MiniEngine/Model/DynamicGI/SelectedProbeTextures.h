#pragma once

#include "Model/DynamicGI/GIProfiling.h"
#include "Model/DynamicGI/ProbeLighting.h"

#include <cstdint>
#include <optional>

class ColorBuffer;
class ComputeContext;

namespace SelectedProbeTextures
{
    void Initialize(void);
    void Shutdown(void);

    void Update(ComputeContext& context, const ProbeLighting::Probes& probes, std::optional<uint32_t> probe);

    ColorBuffer& GetGuide(void);
    ColorBuffer& GetIrradiance(void);

    void ListResources(std::vector<GIProfiling::Resource>& resources);
}
