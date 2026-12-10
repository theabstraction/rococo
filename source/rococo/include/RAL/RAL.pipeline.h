#pragma once

#include <rococo.types.h>

#ifndef RAL_PIPELINE_API
# define RAL_PIPELINE_API
#endif

namespace Rococo
{
	struct ID_CUBE_TEXTURE;
	struct IMathsVisitor;
}

namespace Rococo::Graphics
{
	struct DepthRenderData;
	struct VertexElement;
	struct VertexTriangle;
	struct IGui3D;
	struct IGui3DSupervisor;
	struct IParticles;
	struct IParticlesSupervisor;
	struct GuiMetrics;
	struct IScene;
	struct IGuiRenderContextSupervisor;
	struct LightConstantBuffer;
	struct RenderOutputTargets;
	struct AmbientOcclusionSettings;
	struct PostProcessSettings;
	struct LightingSettings;
	struct FogSettings;
	struct AntiAliasingSettings;
	struct RenderScaleSettings;
	struct ShadowSettings;
	struct ReflectionCubeSettings;
	struct IReflectionSource;
	struct FluidSettings;
	enum class ENVIRONMENTAL_MAP_TYPE;

	namespace Samplers
	{
		enum class Filter : int32;
		enum class AddressMode : int32;
	}
}

namespace Rococo::RAL
{
	struct IRAL;
	struct RALMeshBuffer;

	enum class PrimitiveTopology : uint32;

	enum class RenderPhase: uint32
	{
		None,
		DetermineShadowVolumes,
		DetermineSpotlight,
		DetermineAmbient
	};

	ROCOCO_INTERFACE IRenderStates
	{
		virtual void AssignGBufferToPS(IGBuffers& g, int startSlot) = 0;
		virtual void AssignGuiShaderResources() = 0;
		virtual void ClearGBuffers(IGBuffers& G) = 0;
		virtual void DisableBlend() = 0;
		virtual void DisableWritesOnDepthState() = 0;

		virtual void ReleaseGBufferFromPS(IGBuffers& g, int startSlot) = 0;
		virtual void ResetSamplersToDefaults() = 0;

		virtual void SetAndClearCurrentRenderBuffers(const RGBA& clearColour, const Rococo::Graphics::RenderOutputTargets& targets) = 0;
		virtual void SetDrawTopology(PrimitiveTopology topology) = 0;
		virtual void SetSamplerDefaults(uint32 index, Rococo::Graphics::Samplers::Filter filter, Rococo::Graphics::Samplers::AddressMode u, Rococo::Graphics::Samplers::AddressMode v, Rococo::Graphics::Samplers::AddressMode w, const RGBA& borderColour) = 0;
		virtual void SetShaderTexture(uint32 textureUnitIndex, Rococo::ID_CUBE_TEXTURE cubeId) = 0;

		virtual void TargetShadowBuffer(ID_TEXTURE id) = 0;

		// Clears the depth and stencil of the depth target to 1 and 0. The target is not bound by the call. Throws if the id is not a depth target
		virtual void ClearDepthTarget(ID_TEXTURE depthTargetId) = 0;

		// Sets the raster depth bias of the shadow pass, see TargetShadowBuffer: constant, in units of the depth precision, slope scaled, and the largest bias, in depth units
		virtual void SetShadowRasterBias(int32 depthBias, float slopeScaledBias, float depthBiasClamp) = 0;

		virtual void UseAdditiveBlend() = 0;
		virtual void UseAlphaBlend() = 0;
		virtual void UseAlphaAdditiveBlend() = 0;
		virtual void UseObjectRasterizer() = 0;

		// Sets the rasterizer of objects with back face culling (false), as UseObjectRasterizer does, or without it (true), for two sided mesh sections. Unlike UseObjectRasterizer the depth stencil state is left as it is
		virtual void UseTwoSidedObjectRasterizer(bool isTwoSided) = 0;

		// Sets the rasterizer of the shadow pass, with the raster bias of SetShadowRasterBias, culling as TargetShadowBuffer does (false) or not culling (true), for two sided alpha clipped mesh sections such as hair cards
		virtual void UseTwoSidedShadowRasterizer(bool isTwoSided) = 0;
		virtual void UseObjectDepthState() = 0;
		virtual void UseParticleRasterizer() = 0;
		virtual void UsePlasmaBlend() = 0;
		virtual void UseSkyRasterizer() = 0;
		virtual void UseSpriteRasterizer() = 0;

		virtual Rococo::Graphics::IGuiRenderContextSupervisor& Gui() = 0;
	};

	// IPipeline orders rendering calls to properly format the video output
	ROCOCO_INTERFACE IPipeline
	{
		virtual void AssignGlobalStateBufferToShaders() = 0;
		virtual void DrawViaObjectRenderer(RALMeshBuffer& m, const Rococo::Graphics::ObjectInstance* instances, uint32 nInstances) = 0;
		virtual void RenderLayers(const Rococo::Graphics::GuiMetrics& metrics, Rococo::Graphics::IScene& scene) = 0;
		virtual void SetBonePalette(const Rococo::Matrix4x4* matrices, uint32 count) = 0;

		// Sets the screen space ambient occlusion of the object renderer. Out of range values are clamped
		virtual void SetAmbientOcclusion(const Rococo::Graphics::AmbientOcclusionSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::AmbientOcclusionSettings GetAmbientOcclusion() const = 0;

		// Sets the exposure, bloom and tonemap of the object renderer. Out of range values are clamped
		virtual void SetPostProcessing(const Rococo::Graphics::PostProcessSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::PostProcessSettings GetPostProcessing() const = 0;

		// Sets the sky and environment lighting and the light limit of the object renderer. Out of range values are clamped
		virtual void SetLighting(const Rococo::Graphics::LightingSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::LightingSettings GetLighting() const = 0;

		// Sets the volumetric fog of the object renderer. Out of range values are clamped
		virtual void SetFog(const Rococo::Graphics::FogSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::FogSettings GetFog() const = 0;

		// Sets the post process anti-aliasing. Out of range values are clamped
		virtual void SetAntiAliasing(const Rococo::Graphics::AntiAliasingSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::AntiAliasingSettings GetAntiAliasing() const = 0;

		// Sets the scale of the 3D render targets relative to the output. The GUI stays at the span of the output. An out of range scale is taken as Full
		virtual void SetRenderScale(const Rococo::Graphics::RenderScaleSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::RenderScaleSettings GetRenderScale() const = 0;

		// Sets the shadow map size, filter and biases. Out of range values are clamped
		virtual void SetShadows(const Rococo::Graphics::ShadowSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::ShadowSettings GetShadows() const = 0;

		// Sets the dynamic reflection cube. Out of range values are clamped. See ReflectionCubeSettings in rococo.renderer.types.h
		virtual void SetReflectionCube(const Rococo::Graphics::ReflectionCubeSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::ReflectionCubeSettings GetReflectionCube() const = 0;

		// Sets the look of the fluid surfaces drawn with FLUID_PIXEL_SHADER. Out of range values are clamped. See FluidSettings in rococo.renderer.types.h
		virtual void SetFluid(const Rococo::Graphics::FluidSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::FluidSettings GetFluid() const = 0;

		// Sets the app object that places the reflection cube and draws its faces, or null for none. See IRenderer::SetReflectionSource
		virtual void SetReflectionSource(Rococo::Graphics::IReflectionSource* source) = 0;

		virtual Rococo::Graphics::IGui3D& Gui3D() = 0;
		virtual Rococo::Graphics::IParticles& Particles() = 0;
	};

	ROCOCO_INTERFACE IRAL_LightCones
	{
		virtual void DrawLightCones(Rococo::Graphics::IScene & scene) = 0;
		virtual void Free() = 0;
	};

	RAL_PIPELINE_API IRAL_LightCones* CreateLightCones(IRAL& ral, IRenderStates& renderStates, IPipeline& pipeline);

	ROCOCO_INTERFACE IPipelineSupervisor : IPipeline
	{
		virtual void Free() = 0;
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual void RegisterSubsystem(ISubsystemMonitor& monitor, ID_SUBSYSTEM parentId) = 0;
	};

	RAL_PIPELINE_API IPipelineSupervisor* CreatePipeline(IRenderStates& renderStates, IRAL& ral);

	RAL_PIPELINE_API Rococo::Graphics::IParticlesSupervisor* CreateParticleSystem(IRAL& ral, IRenderStates& renderStates);

	RAL_PIPELINE_API const Rococo::Graphics::VertexElement* GetObjectVertexElements();

	ROCOCO_INTERFACE IRAL_Skybox
	{
		virtual void Free() = 0;
		virtual void DrawSkyBox(Rococo::Graphics::IScene& scene) = 0;
	};

	RAL_PIPELINE_API IRAL_Skybox* CreateRALSkybox(IRAL& ral, IRenderStates& renderStates);
	RAL_PIPELINE_API Rococo::Graphics::IGui3DSupervisor* CreateGui3D(IRAL& ral, IRenderStates& renderStates, IPipeline& pipeline);

	ROCOCO_INTERFACE IRenderPhases
	{
		virtual void RenderAmbientPhase(Rococo::Graphics::IScene& scene, const Rococo::Graphics::LightConstantBuffer & ambientLight) = 0;
		virtual void RenderToGBuffers(Rococo::Graphics::IScene& scene) = 0;
		virtual void RenderSpotlightPhase(Rococo::Graphics::IScene& scene) = 0;
	};

	ROCOCO_INTERFACE IRAL_3D_Object_Renderer
	{
		// Invoked by the pipeline for every object in the scene. This may be called multiple times per scene render, as some renderers
		// require multiple phases - shadows, ambient and spotlight calculations may be sepearate phases, for example.
		// This call will be in the callstack of the Render3DObjects method below
		virtual void Draw(RALMeshBuffer& m, const Rococo::Graphics::ObjectInstance* instances, uint32 nInstances) = 0;

		// This is the entry point each frame for rendering. The scene will be queried a number of time for each object in the scene.
		// The objects are individually rendered with the Draw method, with the implementation adjusting render state appropriate for the 
		// rendering phase.
		virtual void Render3DObjects(Rococo::Graphics::IScene& scene, const  Rococo::Graphics::RenderOutputTargets& targets, IRAL_Skybox& skybox) = 0;

		// Invoked by a visitor to expose some internal data to instrumentation
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;

		// Sets the screen space ambient occlusion. Out of range values are clamped. Renderers without AO ignore the settings
		virtual void SetAmbientOcclusion(const Rococo::Graphics::AmbientOcclusionSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::AmbientOcclusionSettings GetAmbientOcclusion() const = 0;

		// Sets the exposure, bloom and tonemap. Out of range values are clamped. Renderers without an HDR target ignore the settings
		virtual void SetPostProcessing(const Rococo::Graphics::PostProcessSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::PostProcessSettings GetPostProcessing() const = 0;

		// Sets how much the sky and environment light the scene, and the most lights shaded in a frame. Out of range values are clamped. Renderers with one light ignore the light limit
		virtual void SetLighting(const Rococo::Graphics::LightingSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::LightingSettings GetLighting() const = 0;

		// Sets the volumetric fog of the object renderer. Out of range values are clamped
		virtual void SetFog(const Rococo::Graphics::FogSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::FogSettings GetFog() const = 0;

		// Sets the post process anti-aliasing. Out of range values are clamped
		virtual void SetAntiAliasing(const Rococo::Graphics::AntiAliasingSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::AntiAliasingSettings GetAntiAliasing() const = 0;

		// Sets the scale of the 3D render targets relative to the output. The GUI stays at the span of the output. An out of range scale is taken as Full
		virtual void SetRenderScale(const Rococo::Graphics::RenderScaleSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::RenderScaleSettings GetRenderScale() const = 0;

		// Sets the shadow map size, filter and biases. Out of range values are clamped
		virtual void SetShadows(const Rococo::Graphics::ShadowSettings& settings) = 0;
		[[nodiscard]] virtual Rococo::Graphics::ShadowSettings GetShadows() const = 0;

		// Called by the pipeline after Render3DObjects and the other 3D layers drawn into the scene (light cones, plasma) and before the GUI. Renderers with an HDR target run the bloom chain
		// and tonemap the scene into the output targets here, then leave the output targets bound with a full span viewport. Renderers that drew straight to the output do nothing
		virtual void RenderPostProcessing(const Rococo::Graphics::RenderOutputTargets& targets) = 0;

		// The G-buffer of the last Render3DObjects (colour, linear depth, normal and position), which layers drawn after it read, as the GPU particles do. Null if the renderer has none
		[[nodiscard]] virtual IGBuffers* GetSceneGBuffers() = 0;

		// Sets the cube that the final pass reflects in place of the sky box's cube, which the sky box still shows, or an invalid id for the sky box's cube. See the reflection cube of RAL.pipeline.cpp
		virtual void SetReflectionMap(Rococo::ID_CUBE_TEXTURE cubeId) = 0;
	};

	ROCOCO_INTERFACE IRAL_3D_Object_RendererSupervisor: IRAL_3D_Object_Renderer
	{
		virtual void Free() = 0;
	};

	RAL_PIPELINE_API IRAL_3D_Object_RendererSupervisor* CreateRAL_3D_Object_G_Buffer_Renderer(IRAL& ral, IRenderStates& renderStates, IRenderPhases& phases, IPipeline& pipeline);

	// The G-buffer renderer of the faces of the reflection cube. It renders no shadow map, ambient occlusion, fog, bloom or anti-aliasing, and its final pass writes the lit colour, unexposed, straight into
	// the output render target, which for the reflection cube is a face of four 16 bit floats. So what a face holds is what the main view's HDR target holds before its exposure and tonemap
	RAL_PIPELINE_API IRAL_3D_Object_RendererSupervisor* CreateRAL_3D_Object_Reflection_Renderer(IRAL& ral, IRenderStates& renderStates, IRenderPhases& phases, IPipeline& pipeline);

	ROCOCO_INTERFACE IRAL_BoneStateBuffer
	{
		// Copies the palette into the bone constant buffer and binds it to the vertex shader stage. The upload happens immediately, so the next draw call sees the new palette.
		virtual void SetBonePalette(const Rococo::Matrix4x4* matrices, uint32 count) = 0;
	};

	ROCOCO_INTERFACE IRAL_BoneStateBufferSupervisor : IRAL_BoneStateBuffer
	{
		virtual void Free() = 0;
	};

	RAL_PIPELINE_API IRAL_BoneStateBufferSupervisor* CreateRALBoneStateBuffer(IRAL& ral, IRenderStates& renderStates);
}