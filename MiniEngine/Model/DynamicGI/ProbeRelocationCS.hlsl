#include "Model/DynamicGI/ProbeRayHit.hlsli"
#include "Model/DynamicGI/ProbeClassification.hlsli"
#include "Model/DynamicGI/ProbeRelocation.hlsli"
#include "Model/DynamicGI/ProbeVolumeList.hlsli"

cbuffer Constants : register(b0)
{
    uint Iteration;
    SharedProbeRays Rays;
    ProbeVolumeList Volumes;
};

RWTexture2D<float4> ProbesOffset : register(u0);

static const uint kNumPushScales = 100;

struct NearbyFaces
{
    float backFaceRatio;
    float3 closestBackFace;
    float closestFrontFaceDistance;
    float3 closestFrontFaceDirection;
};

NearbyFaces FindNearbyFaces(IrradianceProbeGrid grid, ProbeRays rays, float3 origin)
{
    uint backFaceCount = 0;
    float closestBackFaceDistance = 1e30;
    NearbyFaces faces;
    faces.closestBackFace = 0.0;
    faces.closestFrontFaceDistance = 1e30;
    faces.closestFrontFaceDirection = 0.0;
    for (uint ray = 0; ray < rays.uniformRaysPerProbe; ++ray)
    {
        const float3 direction = GetUniformProbeRayDirection(rays, ray);
        RayHit rayHit;
        float distance;
        if (!TraceProbeRayHit(grid, origin, direction, rayHit, distance))
            continue;
        if (HitsSingleSidedBackFace(rayHit))
        {
            ++backFaceCount;
            if (rayHit.t < closestBackFaceDistance)
            {
                closestBackFaceDistance = rayHit.t;
                faces.closestBackFace = direction * rayHit.t;
            }
        }
        else if (rayHit.t < faces.closestFrontFaceDistance)
        {
            faces.closestFrontFaceDistance = rayHit.t;
            faces.closestFrontFaceDirection = direction;
        }
    }
    faces.backFaceRatio = (float)backFaceCount / rays.uniformRaysPerProbe;
    return faces;
}

bool IsWithinMaxOffset(ProbeRelocation relocation, float3 offset)
{
    return all(abs(offset) < relocation.maxOffset);
}

float4 PushThroughClosestBackFace(ProbeRelocation relocation, float3 offset, float3 closestBackFace)
{
    for (uint step = 0; step < kNumPushScales; ++step)
    {
        const float scale = lerp(relocation.maxPushScale, relocation.minPushScale, (float)step / (kNumPushScales - 1));
        const float3 pushed = offset + closestBackFace * scale;
        if (IsWithinMaxOffset(relocation, pushed))
            return float4(pushed, kProbeRelocationBackFacePush);
    }
    return float4(offset, kProbeRelocationBlocked);
}

float4 KeepAwayFromClosestFrontFace(ProbeVolumeConstants volume, float3 position, float3 offset, NearbyFaces faces)
{
    const float3 away = -faces.closestFrontFaceDirection;
    RayHit rayHit;
    float freeDistance;
    TraceProbeRayHit(volume.grid, position, away, rayHit, freeDistance);
    const float pushDistance = min(volume.relocation.minFrontFaceDistance - faces.closestFrontFaceDistance, (freeDistance - faces.closestFrontFaceDistance) * 0.5);
    const float3 pushed = offset + away * pushDistance;
    if (pushDistance > 0.0 && IsWithinMaxOffset(volume.relocation, pushed))
        return float4(pushed, kProbeRelocationFrontFacePush);
    return float4(offset, kProbeRelocationBlocked);
}

float4 RelocateProbe(ProbeVolumeConstants volume, ProbeRays rays, float3 gridPosition, float3 offset)
{
    const float3 position = gridPosition + offset;
    const NearbyFaces faces = FindNearbyFaces(volume.grid, rays, position);
    if (IsProbeInsideGeometry(volume.weighting.maxBackFaceRatio, faces.backFaceRatio))
        return PushThroughClosestBackFace(volume.relocation, offset, faces.closestBackFace);
    if (faces.closestFrontFaceDistance < volume.relocation.minFrontFaceDistance)
        return KeepAwayFromClosestFrontFace(volume, position, offset, faces);
    return float4(offset, kProbeRelocationNotMoved);
}

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    const uint probe = DTid.x;
    if (probe >= Volumes.probeCount)
        return;

    const ProbeVolumeConstants volume = GetVolumeOfProbe(Volumes, probe);
    if (Iteration >= volume.relocation.iterations)
        return;

    const uint2 texel = uint2(probe, 0);
    const ProbeRays rays = CombineProbeRays(Rays, volume);
    ProbesOffset[texel] = RelocateProbe(volume, rays, GetProbeGridPosition(volume.grid, GetProbeCoordinate(volume.grid, probe)), ProbesOffset[texel].xyz);
}
