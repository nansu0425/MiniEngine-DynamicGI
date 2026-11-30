#pragma once

#include "Core/pch.h"

namespace SpikeLimit
{
    struct Settings
    {
        bool enabled = true;
        float sigmas = 4.0f;
        float floor = 0.01f;
    };

    constexpr float kMinSigmas = 2.0f;
    constexpr float kMaxSigmas = 16.0f;

    inline Settings ClampSettings(Settings settings)
    {
        settings.sigmas = std::max(kMinSigmas, std::min(settings.sigmas, kMaxSigmas));
        settings.floor = std::max(0.0f, settings.floor);
        return settings;
    }

    __declspec(align(16)) struct Constants
    {
        float sigmas;
        float floor;
    };

    inline Constants DescribeConstants(const Settings& settings, bool keepsHistory)
    {
        return {
            .sigmas = settings.enabled && keepsHistory ? settings.sigmas : 0.0f,
            .floor = settings.floor,
        };
    }
}
