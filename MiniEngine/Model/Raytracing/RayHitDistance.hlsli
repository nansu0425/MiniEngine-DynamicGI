#ifndef __RAY_HIT_DISTANCE_HLSLI__
#define __RAY_HIT_DISTANCE_HLSLI__

static const float kRayMissDistance = 1e30;

bool HitsAnything(float hitDistance)
{
    return hitDistance < kRayMissDistance;
}

#endif
