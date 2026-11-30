#ifndef __IRRADIANCE_PROBES_HLSLI__
#define __IRRADIANCE_PROBES_HLSLI__

static const uint kProbeIrradianceTexelsPerSide = 8;
static const uint kProbeTileBorderTexels = 1;

struct IrradianceProbeGrid
{
    float3 origin;
    float3 spacing;
    uint3 counts;
    uint firstProbe;
};

float2 EncodeOctahedral(float3 direction)
{
    const float3 onOctahedron = direction / (abs(direction.x) + abs(direction.y) + abs(direction.z));
    float2 folded = onOctahedron.xy;
    if (onOctahedron.z < 0.0)
        folded = (1.0 - abs(onOctahedron.yx)) * select(onOctahedron.xy >= 0.0, float2(1.0, 1.0), float2(-1.0, -1.0));
    return folded * 0.5 + 0.5;
}

float3 DecodeOctahedral(float2 coordinate)
{
    const float2 folded = coordinate * 2.0 - 1.0;
    float3 direction = float3(folded, 1.0 - abs(folded.x) - abs(folded.y));
    if (direction.z < 0.0)
        direction.xy = (1.0 - abs(direction.yx)) * select(direction.xy >= 0.0, float2(1.0, 1.0), float2(-1.0, -1.0));
    return normalize(direction);
}

float GetShortestProbeSpacing(IrradianceProbeGrid grid)
{
    return min(grid.spacing.x, min(grid.spacing.y, grid.spacing.z));
}

uint GetProbeCount(IrradianceProbeGrid grid)
{
    return grid.counts.x * grid.counts.y * grid.counts.z;
}

uint3 GetProbeCoordinate(IrradianceProbeGrid grid, uint probe)
{
    const uint probeInGrid = probe - grid.firstProbe;
    return uint3(probeInGrid % grid.counts.x, (probeInGrid / grid.counts.x) % grid.counts.y, probeInGrid / (grid.counts.x * grid.counts.y));
}

uint GetProbeIndex(IrradianceProbeGrid grid, uint3 coordinate)
{
    return grid.firstProbe + coordinate.x + (coordinate.y + coordinate.z * grid.counts.y) * grid.counts.x;
}

float3 GetProbeGridPosition(IrradianceProbeGrid grid, uint3 coordinate)
{
    return grid.origin + float3(coordinate) * grid.spacing;
}

uint GetProbeTileSize(uint texelsPerSide)
{
    return texelsPerSide + 2 * kProbeTileBorderTexels;
}

uint2 GetProbeTileOrigin(uint atlasWidth, uint texelsPerSide, uint probe)
{
    const uint tileSize = GetProbeTileSize(texelsPerSide);
    const uint tilesPerRow = atlasWidth / tileSize;
    return uint2(probe % tilesPerRow, probe / tilesPerRow) * tileSize;
}

uint2 GetProbeAtlasTexel(uint atlasWidth, uint texelsPerSide, uint probe, uint2 probeTexel)
{
    return GetProbeTileOrigin(atlasWidth, texelsPerSide, probe) + kProbeTileBorderTexels + probeTexel;
}

float3 GetProbeTexelDirection(uint texelsPerSide, uint2 probeTexel)
{
    return DecodeOctahedral((float2(probeTexel) + 0.5) / texelsPerSide);
}

float2 GetProbeAtlasUV(uint2 atlasSize, uint texelsPerSide, uint probe, float3 direction)
{
    const float2 texel = float2(GetProbeTileOrigin(atlasSize.x, texelsPerSide, probe)) + kProbeTileBorderTexels +
        EncodeOctahedral(direction) * texelsPerSide;
    return texel / float2(atlasSize);
}

float3 SampleProbeIrradiance(Texture2D<float4> atlas, SamplerState linearClamp, IrradianceProbeGrid grid, uint3 coordinate, float3 direction)
{
    uint2 atlasSize;
    atlas.GetDimensions(atlasSize.x, atlasSize.y);
    const float2 uv = GetProbeAtlasUV(atlasSize, kProbeIrradianceTexelsPerSide, GetProbeIndex(grid, coordinate), direction);
    return atlas.SampleLevel(linearClamp, uv, 0.0).rgb;
}

static const uint kNumProbeCorners = 8;

struct IrradianceProbeCorner
{
    uint3 coordinate;
    float trilinearWeight;
};

IrradianceProbeCorner GetIrradianceProbeCorner(IrradianceProbeGrid grid, float3 position, uint corner)
{
    const float3 local = (position - grid.origin) / grid.spacing;
    const int3 baseCoordinate = clamp(int3(floor(local)), 0, int3(grid.counts) - 2);
    const float3 alpha = saturate(local - float3(baseCoordinate));
    const uint3 offset = uint3(corner & 1, (corner >> 1) & 1, corner >> 2);
    const float3 axisWeights = select(offset != 0, alpha, 1.0 - alpha);

    IrradianceProbeCorner probe;
    probe.coordinate = uint3(baseCoordinate) + offset;
    probe.trilinearWeight = axisWeights.x * axisWeights.y * axisWeights.z;
    return probe;
}

float3 SampleIrradianceProbes(Texture2D<float4> atlas, SamplerState linearClamp, IrradianceProbeGrid grid, float3 position, float3 direction)
{
    float3 irradiance = 0.0;
    [unroll]
    for (uint corner = 0; corner < kNumProbeCorners; ++corner)
    {
        const IrradianceProbeCorner probe = GetIrradianceProbeCorner(grid, position, corner);
        irradiance += probe.trilinearWeight * SampleProbeIrradiance(atlas, linearClamp, grid, probe.coordinate, direction);
    }
    return irradiance;
}

#endif
