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
