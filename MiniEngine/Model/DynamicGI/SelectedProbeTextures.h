#pragma once

#include "Model/DynamicGI/GIProfiling.h"

#include <cstdint>
#include <optional>

class ColorBuffer;
class ComputeContext;

namespace SelectedProbeTextures
{
    void Initialize(void);
    void Shutdown(void);

    void Update(ComputeContext& context, ColorBuffer& probesGuide, std::optional<uint32_t> probe);

    ColorBuffer& GetGuide(void);

    void ListResources(std::vector<GIProfiling::Resource>& resources);
}
