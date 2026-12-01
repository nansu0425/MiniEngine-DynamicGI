//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
// Developed by Minigraph
//
// Author:   James Stanard
//

#pragma once

#include "Core/Graphics/Resource/GpuBuffer.h"
#include "Core/Math/VectorMath.h"
#include "Core/Camera/Camera.h"
#include "Core/Graphics/Command/CommandContext.h"
#include "Core/Graphics/Resource/UploadBuffer.h"
#include "Core/Graphics/Texture/TextureManager.h"
#include "Model/Renderer/IrradianceProbeGrid.h"
#include <cstdint>
#include <vector>

#include <d3d12.h>

class GraphicsPSO;
class RootSignature;
class DescriptorHeap;
class ColorBuffer;
class ShadowCamera;
class ShadowBuffer;
class RaytracingScene;
struct GlobalConstants;
struct SceneLights;
struct Mesh;
struct Joint;

namespace Renderer
{
    using namespace Math;

    extern std::vector<GraphicsPSO> sm_PSOs;
    extern RootSignature m_RootSig;
    extern DescriptorHeap s_TextureHeap;
    extern DescriptorHeap s_SamplerHeap;
    extern DescriptorHandle m_CommonTextures;

    enum RootBindings
    {
        kMeshConstants,
        kMaterialConstants,
        kMaterialSRVs,
        kMaterialSamplers,
        kCommonSRVs,
        kCommonCBV,
        kSkinMatrices,

        kNumRootBindings
    };

    void Initialize(void);
    void Shutdown(void);

    uint8_t GetPSO(uint16_t psoFlags);
    void SetIBLTextures(TextureRef diffuseIBL, TextureRef specularIBL);
    void SetIBLBias(float LODBias);
    void SetIBLIntensity(float intensity);
    void UpdateGlobalDescriptors(void);
    // ShadeOpaqueSurfaces와 TransparentPS가 pixel의 radiance에 더하는 간접광의 반사 (t18)를 정한다. radiance는 render target과 같은 크기이고, pixel마다 그 pixel이
    // 보는 면이 camera 쪽으로 반사하는 radiance (cd/m²)를 rgb에 담는다. nullptr이면 더하지 않는다.
    // ShadeOpaqueSurfaces 전에 부르고, radiance는 pixel shader와 non-pixel shader resource 상태로 둔다.
    void SetIndirectRadiance(const ColorBuffer* radiance);
    void SetProbesIndirectIrradiance(const ColorBuffer* irradiance, const IrradianceProbeGrid& grid);
    void SetScreenIndirectIrradiance(const ColorBuffer* irradiance);
    struct IndirectSpecular
    {
        const ColorBuffer* demodulatedTracedRadiance = nullptr;
        float traceBelowRoughness = 0.0f;
        float probeAboveRoughness = 0.0f;
    };
    void SetIndirectSpecular(const IndirectSpecular& specular);
    void SetImageBasedLighting(const ColorBuffer* occlusion);
    enum class ShadingOutput { kLit, kIndirectIrradiance, kIndirectRadiance, kIndirectSpecularRadiance };
    void SetShadingOutput(ShadingOutput output);
    void ShadeOpaqueSurfaces(ComputeContext& context, const Math::BaseCamera& camera, const GlobalConstants& globals, const RaytracingScene& scene,
        ColorBuffer& sceneColor);
    // 불투명한 면을 다 그린 뒤, 아무 면도 그리지 않은 scene color의 pixel에 camera에서 바로 보이는 sky의 radiance (cd/m²)를 쓴다.
    // raster는 sky로 surface를 비추지 않으므로 이것이 raster가 sky를 쓰는 전부다.
    void DrawSkyBackground(GraphicsContext& gfxContext, const D3D12_VIEWPORT& viewport, const D3D12_RECT& scissor, const SceneLights& lights);

    class MeshSorter
    {
    public:
		enum BatchType { kDefault, kShadows };
        enum DrawPass { kOpaque, kTransparent, kNumPasses };

		MeshSorter(BatchType type)
		{
			m_BatchType = type;
			m_Camera = nullptr;
			m_Viewport = {};
			m_Scissor = {};
			m_NumRTVs = 0;
			m_DSV = nullptr;
			m_SortObjects.clear();
			m_SortKeys.clear();
			std::memset(m_PassCounts, 0, sizeof(m_PassCounts));
			m_CurrentPass = kOpaque;
			m_CurrentDraw = 0;
		}

		void SetCamera( const BaseCamera& camera ) { m_Camera = &camera; }
		void SetViewport( const D3D12_VIEWPORT& viewport ) { m_Viewport = viewport; }
		void SetScissor( const D3D12_RECT& scissor ) { m_Scissor = scissor; }
		void AddRenderTarget( ColorBuffer& RTV )
		{ 
			ASSERT(m_NumRTVs < 8);
			m_RTV[m_NumRTVs++] = &RTV;
		}
		void SetDepthStencilTarget( DepthBuffer& DSV ) { m_DSV = &DSV; }

        const Frustum& GetWorldFrustum() const { return m_Camera->GetWorldSpaceFrustum(); }
        const Frustum& GetViewFrustum() const { return m_Camera->GetViewSpaceFrustum(); }
        const Matrix4& GetViewMatrix() const { return m_Camera->GetViewMatrix(); }

        void AddMesh( const Mesh& mesh, float distance,
            D3D12_GPU_VIRTUAL_ADDRESS meshCBV,
            D3D12_GPU_VIRTUAL_ADDRESS materialCBV,
            D3D12_GPU_VIRTUAL_ADDRESS bufferPtr,
            const Joint* skeleton = nullptr);

        void Sort();

        void RenderMeshes(DrawPass pass, GraphicsContext& context, GlobalConstants& globals);

    private:

        struct SortKey
        {
            union
            {
                uint64_t value;
                struct
                {
                    uint64_t objectIdx : 16;
                    uint64_t psoIdx : 12;
                    uint64_t key : 32;
                    uint64_t passID : 4;
                };
            };
        };

        struct SortObject
        {
            const Mesh* mesh;
            const Joint* skeleton;
            D3D12_GPU_VIRTUAL_ADDRESS meshCBV;
            D3D12_GPU_VIRTUAL_ADDRESS materialCBV;
            D3D12_GPU_VIRTUAL_ADDRESS bufferPtr;
        };

        std::vector<SortObject> m_SortObjects;
        std::vector<uint64_t> m_SortKeys;
		BatchType m_BatchType;
        uint32_t m_PassCounts[kNumPasses];
        DrawPass m_CurrentPass;
        uint32_t m_CurrentDraw;

		const BaseCamera* m_Camera;
		D3D12_VIEWPORT m_Viewport;
		D3D12_RECT m_Scissor;
		uint32_t m_NumRTVs;
		ColorBuffer* m_RTV[8];
		DepthBuffer* m_DSV;
	};

} // namespace Renderer