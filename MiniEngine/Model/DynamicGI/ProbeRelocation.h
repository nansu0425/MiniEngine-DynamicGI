#pragma once

#include "Core/pch.h"

namespace ProbeRelocation
{
    struct Settings
    {
        bool enabled = true;
        uint32_t iterations = 5;
        float maxOffset = 0.5f;
        float maxPushScale = 1.99f;
        float minPushScale = 1.0f;
        float minFrontFaceDistance = 0.1f;

        bool operator==(const Settings&) const = default;
    };

    __declspec(align(16)) struct Constants
    {
        uint32_t iterations;
        float maxOffset;
        float maxPushScale;
        float minPushScale;
        float minFrontFaceDistance;
    };

    inline Constants DescribeConstants(const Settings& settings, float shortestProbeSpacing)
    {
        return {
            .iterations = settings.enabled ? settings.iterations : 0u,
            .maxOffset = settings.maxOffset * shortestProbeSpacing,
            .maxPushScale = settings.maxPushScale,
            .minPushScale = settings.minPushScale,
            .minFrontFaceDistance = settings.minFrontFaceDistance * shortestProbeSpacing,
        };
    }

    enum class Result : uint32_t { kNotMoved, kBackFacePush, kFrontFacePush, kBlocked, kCount };

    inline const char* GetResultName(Result result)
    {
        const char* names[] = { "Not Moved", "Back Face Push", "Front Face Push", "Blocked" };
        return names[(uint32_t)result];
    }
}
