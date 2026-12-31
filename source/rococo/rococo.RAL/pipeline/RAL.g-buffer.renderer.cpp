#include <rococo.types.h>

// #define RAL_PIPELINE_API ROCOCO_API_EXPORT

#include <rococo.renderer.types.h>
#include <rococo.renderer.h>
#include <rococo.time.h>
#include <rococo.visitors.h>
#include <RAL\RAL.h>
#include <RAL\RAL.pipeline.h>
#include <rococo.renderer.textures.h>
#include <rococo.maths.h>
#include <stddef.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::RAL;

static void PrepareShadowDepthDescFromLight(const LightConstantBuffer& light, ShadowRenderData& shadowData)
{
	if (!TryNormalize(light.direction, shadowData.direction))
	{
		Throw(0, "%s: light direction normalization failed", __ROCOCO_FUNCTION__);
	}

	shadowData.direction.w = 0;
	shadowData.eye = Vec4::FromVec3(light.position, 1.0f);
	shadowData.fov = light.fov;

	Matrix4x4 directionToCameraRot = RotateDirectionToNegZ(shadowData.direction);
	Matrix4x4 cameraToDirectionRot = TransposeMatrix(directionToCameraRot);
	shadowData.right = cameraToDirectionRot * Vec4{ 1, 0, 0, 0 };
	shadowData.up = cameraToDirectionRot * Vec4{ 0, 1, 0, 0 };
	shadowData.world = directionToCameraRot * Matrix4x4::Translate(-shadowData.eye);
	shadowData.nearPlane = light.nearPlane;
	shadowData.farPlane = light.farPlane;

	Matrix4x4 cameraToScreen = Matrix4x4::GetRHProjectionMatrix(shadowData.fov, 1.0f, shadowData.nearPlane, shadowData.farPlane);

	shadowData.worldToScreen = cameraToScreen * shadowData.world;

	Time::ticks t = Time::TickCount();
	Time::ticks ticksPerSecond = Time::TickHz();
	Time::ticks oneMinute = ticksPerSecond * 60;
	Time::ticks secondOfMinute = t % oneMinute;

	shadowData.time = Seconds{ (secondOfMinute / (float)ticksPerSecond) * 0.9999f };
}

struct GBuffers : IGBuffers
{
	AutoFree<IRenderTargetSupervisor> ColourBuffer;
	AutoFree<IRenderTargetSupervisor> DepthBuffer;
	AutoFree<IRenderTargetSupervisor> NormalBuffer;
	AutoFree<IRenderTargetSupervisor> PositionBuffer;

	IRenderTarget& GetTarget(size_t index) override
	{
		switch (index)
		{
		case 0:
			return *ColourBuffer;
		case 1:
			return *DepthBuffer;
		case 2:
			return *NormalBuffer;
		case 3:
			return *PositionBuffer;
		default:
			Throw(0, __ROCOCO_FUNCTION__": index %d out of bounds", index);
		}
	}

	size_t NumberOfTargets() const override
	{
		return 4;
	}

	void MatchSpan(Vec2i span)
	{
		for (size_t i = 0; i < NumberOfTargets(); ++i)
		{
			GetTarget(i).MatchSpan(span);
		}
	}
};

// Presents one render target through the IGBuffers interface, so that the texture manager can bind it as the only render target and the render states can bind it to a shader texture unit
struct SingleRenderTarget : IGBuffers
{
	IRenderTarget* target = nullptr;

	IRenderTarget& GetTarget(size_t index) override
	{
		if (index != 0 || target == nullptr)
		{
			Throw(0, __ROCOCO_FUNCTION__ ": index %llu out of bounds", (unsigned long long) index);
		}

		return *target;
	}

	size_t NumberOfTargets() const override
	{
		return 1;
	}
};

static_assert(sizeof(AOConstants) == 528, "AOConstants must match the AOConstants of mplat.types.hlsl, which is 528 bytes");
static_assert(offsetof(AOConstants, tapScale) == 452 && offsetof(AOConstants, tapDepthRelativeError) == 456 && offsetof(AOConstants, rayOrigin) == 464, "AOConstants fields must sit where mplat.types.hlsl packs them");
static_assert(offsetof(FogConstants, density) == 80 && offsetof(FogConstants, gBufferSpan) == 112 && offsetof(FogConstants, stepCount) == 128 && offsetof(FogConstants, frameIndex) == 144 && offsetof(FogConstants, blurIsVertical) == 156, "FogConstants fields must sit where mplat.types.hlsl packs them");
static_assert(sizeof(PostProcessConstants) == 48, "PostProcessConstants must match the PostProcessConstants of mplat.types.hlsl, which is 48 bytes");
static_assert(offsetof(PostProcessConstants, softKnee) == 16 && offsetof(PostProcessConstants, tonemapOperator) == 32, "PostProcessConstants fields must sit where mplat.types.hlsl packs them");
static_assert(offsetof(SceneLightState, lights) == 32 && sizeof(SceneLightConstants) == 64, "SceneLightState fields must sit where mplat.types.hlsl packs them");

struct RAL_G_Buffer_3D_Object_Renderer : IRAL_3D_Object_RendererSupervisor
{
	struct FullScreenQuadVertex
	{
		Vec2 normalizedCoordinates;
		Vec2 uv;
	};

	IRAL& ral;
	IRenderStates& renderStates;
	IRenderPhases& renderPhases;
	IPipeline& pipeline;

	ID_VERTEX_SHADER idObjVS;
	ID_PIXEL_SHADER idObjPS;
	ID_PIXEL_SHADER idObjPS_Shadows;
	ID_PIXEL_SHADER idObjGBufferPS;
	ID_VERTEX_SHADER idObjVS_Shadows;
	ID_VERTEX_SHADER idSkinnedObjVS_Shadows;
	ID_VERTEX_SHADER idPhongObjVS;
	ID_VERTEX_SHADER idPhongObjVS_Shadows;

	// The shadow pass shaders of alpha clipped sections, such as hair cards, which pass the uv on to a pixel shader that discards the texels of the colour map whose alpha is under 0.5.
	// See RAL::RALMeshSection::isAlphaClipped and DrawSections
	ID_VERTEX_SHADER idObjVS_ShadowsClip;
	ID_VERTEX_SHADER idSkinnedObjVS_ShadowsClip;
	ID_PIXEL_SHADER idObjPS_ShadowsClip;
	ID_PIXEL_SHADER idObjPS_ShadowsClipScales;

	// True when the mesh being drawn in the shadow pass has bone weights, so DrawSections picks the skinned or the object shadow vertex shaders for it
	bool isSkinnedShadowMesh = false;
	ID_VERTEX_SHADER idFSQuadVS;
	ID_PIXEL_SHADER idFinalPassPS;
	ID_PIXEL_SHADER idSSAOPS;
	ID_PIXEL_SHADER idSSAOBlurPS;
	ID_PIXEL_SHADER idSSAODepthPS;
	ID_PIXEL_SHADER idBloomPrefilterPS;
	ID_PIXEL_SHADER idBloomDownsamplePS;
	ID_PIXEL_SHADER idBloomUpsamplePS;
	ID_PIXEL_SHADER idTonemapPS;
	ID_PIXEL_SHADER idUpscalePS;

	RenderPhase phase = RenderPhase::None;
	bool builtFirstPass = false;

	AutoFree<IRALConstantDataBuffer> instanceBuffer;
	AutoFree<IRALConstantDataBuffer> depthRenderStateBuffer;
	AutoFree<IRALConstantDataBuffer> lightStateBuffer;
	AutoFree<IRALVertexDataBuffer> fullscreenQuadBuffer;
	AutoFree<IRALConstantDataBuffer> aoStateBuffer;

	ID_TEXTURE shadowBufferId;

	int64 entitiesThisFrame = 0;
	int64 trianglesThisFrame = 0;

	GBuffers G;

	// The SSAO pass writes the compact AO target aoBuffer, at 1/aoSettings.downscale of the G-buffer span: linear depth, octahedral normal and ambient visibility in four 16 bit floats.
	// The blur pass writes the same layout to aoBlurBuffer, of the same span, with the visibility blurred. The blur and the final pass read only these, not the G-buffer, for AO
	AutoFree<IRenderTargetSupervisor> aoBuffer;
	SingleRenderTarget aoTarget;
	AutoFree<IRenderTargetSupervisor> aoBlurBuffer;
	SingleRenderTarget aoBlurTarget;

	// At half resolution the SSAO taps read aoTapDepthBuffer, a 16 bit copy of the linear depth of each AO texel's representative G-buffer pixel, written by g.ssao.depth.ps.
	// At full resolution, or if that shader is missing, they read the G-buffer depth through gDepthView. See RenderSSAOTapDepth
	AutoFree<IRenderTargetSupervisor> aoTapDepthBuffer;
	SingleRenderTarget aoTapDepthTarget;
	SingleRenderTarget gDepthView;

	// The AO target that the final pass reads this frame: aoBlurTarget, or aoTarget if the blur is off or its shader is missing. Null when the final pass does not read AO
	IGBuffers* aoResult = nullptr;

	AmbientOcclusionSettings aoSettings;
	AOConstants aoConstants;
	Vec2i gBufferSpan{ 0, 0 };

	// HDR and bloom. The final pass lights the G-buffer into hdrBuffer, four 16 bit floats at the span of the output, rather than into the 8 bit output, and the light cones and plasma draw into it too.
	// RenderPostProcessing then blooms it: g.bloom.prefilter.ps thresholds it into bloomBuffers[0], at half its span, g.bloom.downsample.ps halves that down the chain, and g.bloom.upsample.ps
	// adds each level back into the level above it. Last g.tonemap.ps adds bloomBuffers[0] to hdrBuffer, tonemaps the sum and writes it to the output targets
	AutoFree<IRenderTargetSupervisor> hdrBuffer;
	SingleRenderTarget hdrTarget;
	AutoFree<IRenderTargetSupervisor> bloomBuffers[Maths::PostProcess::MAX_BLOOM_MIPS];
	SingleRenderTarget bloomTargets[Maths::PostProcess::MAX_BLOOM_MIPS];
	Vec2i bloomSpans[Maths::PostProcess::MAX_BLOOM_MIPS];
	AutoFree<IRALConstantDataBuffer> postStateBuffer;

	// The lights the final pass shades, bound to b10, and the sky lighting and light limit. See UpdateSceneLightBuffer
	AutoFree<IRALConstantDataBuffer> sceneLightStateBuffer;
	SceneLightState sceneLightState;
	LightingSettings lightingSettings;

	PostProcessSettings postSettings;
	PostProcessConstants postConstants;

	// Volumetric fog and light shafts. g.volumetric.ps ray marches the fog into fogBuffer, four 16 bit floats at 1/fogSettings.downscale of the G-buffer span: rgb the light scattered
	// towards the eye and a the transmittance. The final pass upsamples it and applies it to the lit scene, before the bloom. See RenderVolumetricFog
	ID_PIXEL_SHADER idVolumetricPS;
	ID_PIXEL_SHADER idVolumetricBlurPS;
	AutoFree<IRenderTargetSupervisor> fogBuffer;
	SingleRenderTarget fogTarget;
	AutoFree<IRenderTargetSupervisor> fogBlurBuffer;
	SingleRenderTarget fogBlurTarget;
	uint32 fogFrameIndex = 0;
	AutoFree<IRALConstantDataBuffer> fogStateBuffer;
	FogSettings fogSettings;
	FogConstants fogConstants;

	// Post process anti-aliasing, see RenderAntiAliasing. With a mode other than None the tonemap writes aaSourceBuffer, 8 bit colour at the span of the output, rather than the output.
	// FXAA reads it in one pass into the output. SMAA finds its edges into aaEdgesBuffer, the blend weights of the edges into aaWeightsBuffer, then blends it into the output
	ID_PIXEL_SHADER idFXAAPS;
	ID_PIXEL_SHADER idSMAAEdgesPS;
	ID_PIXEL_SHADER idSMAAWeightsPS;
	ID_PIXEL_SHADER idSMAABlendPS;
	AutoFree<IRenderTargetSupervisor> aaSourceBuffer;
	SingleRenderTarget aaSourceTarget;
	AutoFree<IRenderTargetSupervisor> aaEdgesBuffer;
	SingleRenderTarget aaEdgesTarget;
	AutoFree<IRenderTargetSupervisor> aaWeightsBuffer;
	SingleRenderTarget aaWeightsTarget;
	AutoFree<IRALConstantDataBuffer> aaStateBuffer;
	AntiAliasingSettings aaSettings;
	AAConstants aaConstants;

	// The shadow map, its filter in the final pass and the raster bias of the shadow pass. See SetShadows and GetShadowDensity_Box in shadow.api.hlsl
	AutoFree<IRALConstantDataBuffer> shadowStateBuffer;
	ShadowSettings shadowSettings;
	ShadowConstants shadowConstants;
	bool isShadowBiasSet = false;

	// True from the moment the final pass lights the G-buffer into hdrBuffer until RenderPostProcessing tonemaps it into the output targets. False when the final pass wrote the output directly
	bool isHDRFrame = false;

	// The span of hdrBuffer, which is the span of the 3D targets of the frame, sceneSpan. The bloom chain, the anti-aliasing and the tonemap all work at this span
	Vec2i hdrSpan{ 0, 0 };

	// The 3D render scale, see ERenderScale and Maths::RenderScale. A frame is scaled when the scale is not Full and the frame can be: see IsRenderScaleActive. In a scaled frame every 3D target,
	// from the G-buffer to the bloom chain and the anti-aliasing, has the span sceneSpan, which is the output span divided by the scale. The output is only written by the last pass, g.upscale.ps, which stretches
	// the tonemapped and anti-aliased 3D image, kept in sceneColourBuffer, bilinearly over the whole output, and the GUI that follows is drawn at the span of the output, unscaled.
	// In an unscaled frame sceneSpan is outputSpan and none of this is used
	RenderScaleSettings renderScaleSettings;
	bool isScaledFrame = false;
	Vec2i outputSpan{ 0, 0 };
	Vec2i sceneSpan{ 0, 0 };

	// The depth buffer the 3D passes of the frame test against and write: that of the output targets, or in a scaled frame sceneDepthId, a depth target of the span sceneSpan, which the depth
	// of the output cannot stand in for as it is the wrong span. sceneDepthSpan is its span, 1 x 1 while it is not in use, so that it holds no memory until the scale is turned on
	ID_TEXTURE frameDepthTarget;
	ID_TEXTURE sceneDepthId;
	Vec2i sceneDepthSpan{ 0, 0 };

	// The tonemapped 3D image of a scaled frame, 8 bit colour of the span sceneSpan, which g.upscale.ps reads
	AutoFree<IRenderTargetSupervisor> sceneColourBuffer;
	SingleRenderTarget sceneColourTarget;

	// True for the renderer of the faces of the reflection cube, see CreateRAL_3D_Object_Reflection_Renderer. It renders no shadow map, AO or fog, and its final pass writes straight to the output target
	bool isReflectionRenderer = false;

	// The cube the final pass reflects, in place of the sky box's cube, which the sky box still shows. Invalid for the sky box's cube. See SetReflectionMap
	ID_CUBE_TEXTURE reflectionMapId;

	// The cube the sky box bound to tx_cubeMap this frame, which the final pass reflects if there is no reflection map
	ID_CUBE_TEXTURE skyCubeId;

	// The forward pass of fluid surfaces, see FluidSettings and RenderFluidForward. When it is on for the frame, the G-buffer pass records the sections drawn with FLUID_PIXEL_SHADER, rather
	// than drawing them, and after the final pass has lit the scene into hdrBuffer, g.copy.ps copies it into fluidSceneBuffer, then the recorded sections are drawn into hdrBuffer with
	// FLUID_FORWARD_PIXEL_SHADER, reading the copy and the G-buffer depth, which is that of the scene behind the fluid
	struct FluidDraw
	{
		RALMeshBuffer* mesh;
		ObjectInstance instance;
		int32 sectionIndex;		// -1 for a mesh with no sections, drawn whole
	};

	ID_PIXEL_SHADER idFluidGBufferPS;
	ID_PIXEL_SHADER idFluidForwardPS;
	ID_PIXEL_SHADER idCopyPS;
	AutoFree<IRenderTargetSupervisor> fluidSceneBuffer;
	SingleRenderTarget fluidSceneTarget;
	std::vector<FluidDraw> fluidDraws;
	bool isFluidForwardFrame = false;
	size_t fluidDrawsLastFrame = 0;

	RAL_G_Buffer_3D_Object_Renderer(IRAL& _ral, IRenderStates& _renderStates, IRenderPhases& _phases, IPipeline& _pipeline) : ral(_ral), renderStates(_renderStates), renderPhases(_phases), pipeline(_pipeline)
	{

		idObjVS = ral.Shaders().CreateObjectVertexShader("!shaders/compiled/object.vs");
		idObjPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.object.ps");
		idObjGBufferPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.object.ps");
		idObjVS_Shadows = ral.Shaders().CreateObjectVertexShader("!shaders/compiled/shadow.vs");
		idObjPS_Shadows = ral.Shaders().CreatePixelShader("!shaders/compiled/shadow.ps");
		idObjVS_ShadowsClip = ral.Shaders().CreateObjectVertexShader("!shaders/compiled/shadow.clip.vs");
		idObjPS_ShadowsClip = ral.Shaders().CreatePixelShader("!shaders/compiled/shadow.clip.ps");
		idObjPS_ShadowsClipScales = ral.Shaders().CreatePixelShader("!shaders/compiled/shadow.clip.scales.ps");
		idFinalPassPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.final_pass.ps");
		idSSAOPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.ssao.ps");
		idSSAOBlurPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.ssao.blur.ps");
		idSSAODepthPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.ssao.depth.ps");

		/*
		struct VertexElement
		{
			cstr semanticName;
			uint32 semanticIndex;
			VertexElementFormat format;
			uint32 slot;
		};
		*/
		
		VertexElement fullQuadVertexDesc[] = 
		{
			{ "position", 0, VertexElementFormat::Float2, 0 },
			{ "texcoord", 0, VertexElementFormat::Float2, 0 },
			{ nullptr, 0, VertexElementFormat::Float1, 0 }
		};
		idFSQuadVS = ral.Shaders().CreateVertexShader("!shaders/compiled/g.fullscreen_quad.vs", fullQuadVertexDesc);

		VertexElement skinnedVertexElements[] =
		{
			VertexElement { "position",		0, VertexElementFormat::Float3, 0 },
			VertexElement { "normal",		0, VertexElementFormat::Float3, 0 },
			VertexElement { "texcoord",		0, VertexElementFormat::Float2, 0 },
			VertexElement { "color",		0, VertexElementFormat::RGBA8U, 0 },
			VertexElement { "texcoord",		1, VertexElementFormat::Float2, 0 },
			VertexElement { "blendindices",	0, VertexElementFormat::UInt16x4, 1 },
			VertexElement { "blendweight",	0, VertexElementFormat::UNorm16x4, 1 },
			VertexElement { nullptr,		0 ,VertexElementFormat::Float3, 0  }
		};

		idSkinnedObjVS_Shadows = ral.Shaders().CreateVertexShader("!shaders/compiled/skinned.shadow.vs", skinnedVertexElements);
		idSkinnedObjVS_ShadowsClip = ral.Shaders().CreateVertexShader("!shaders/compiled/skinned.shadow.clip.vs", skinnedVertexElements);

		VertexElement phongVertexElements[] =
		{
			VertexElement { "position",		0, VertexElementFormat::Float3, 0 },
			VertexElement { "normal",		0, VertexElementFormat::Float3, 0 },
			VertexElement { "texcoord",		0, VertexElementFormat::Float2, 0 },
			VertexElement { "color",		0, VertexElementFormat::RGBA8U, 0 },
			VertexElement { "texcoord",		1, VertexElementFormat::Float3, 0 },
			VertexElement { "blendindices",	0, VertexElementFormat::UInt32x3, 1 },
			VertexElement { "texcoord",		2, VertexElementFormat::Float3, 1 },
			VertexElement { nullptr,		0, VertexElementFormat::Float3, 0 }
		};
		idPhongObjVS = ral.Shaders().CreateVertexShader("!shaders/compiled/phong.vs", phongVertexElements);
		idPhongObjVS_Shadows = ral.Shaders().CreateVertexShader("!shaders/compiled/phong.shadow.vs", phongVertexElements);

		instanceBuffer = ral.CreateConstantBuffer(sizeof ObjectInstance, 1);
		depthRenderStateBuffer = ral.CreateConstantBuffer(sizeof DepthRenderData, 1);
		lightStateBuffer = ral.CreateConstantBuffer(sizeof LightConstantBuffer, 1);

		fullscreenQuadBuffer = ral.CreateDynamicVertexBuffer(sizeof FullScreenQuadVertex, 6);

		FullScreenQuadVertex fullscreenQuadGeometry[] =
		{
			{{-1.0f, -1.0f}, { 0.0f, 1.0f}},
			{{ 1.0f, -1.0f}, { 1.0f, 1.0f}},
			{{-1.0f,  1.0f}, { 0.0f, 0.0f}},
			{{-1.0f,  1.0f}, { 0.0f, 0.0f}},
			{{ 1.0f, -1.0f}, { 1.0f, 1.0f}},
			{{ 1.0f,  1.0f}, { 1.0f, 0.0f}},
		};

		static_assert(sizeof fullscreenQuadGeometry == sizeof FullScreenQuadVertex * 6);

		fullscreenQuadBuffer->CopyDataToBuffer(fullscreenQuadGeometry, sizeof fullscreenQuadGeometry);


		// SetShadows, below, resizes it to ShadowSettings::mapSize
		shadowBufferId = ral.RALTextures().CreateDepthTarget("ShadowBuffer", 2048, 2048);

		shadowStateBuffer = ral.CreateConstantBuffer(sizeof ShadowConstants, 1);
		shadowConstants = ShadowConstants{};
		SetShadows(ShadowSettings());

		G.ColourBuffer = ral.RALTextures().CreateDynamicRenderTarget("G.ColourBuffer");
		G.DepthBuffer = ral.RALTextures().CreateDynamicDepthTarget("G.DepthBuffer");
		G.NormalBuffer = ral.RALTextures().CreateDynamicNormalTarget("G.NormalBuffer");
		G.PositionBuffer = ral.RALTextures().CreateDynamicVec4Target("G.PositionBuffer");

		aoBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.AmbientOcclusion");
		aoTarget.target = aoBuffer;

		aoBlurBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.AmbientOcclusion.Blurred");
		aoBlurTarget.target = aoBlurBuffer;

		aoTapDepthBuffer = ral.RALTextures().CreateDynamicHalfFloatTarget("G.AmbientOcclusion.TapDepth");
		aoTapDepthTarget.target = aoTapDepthBuffer;

		gDepthView.target = G.DepthBuffer;

		aoStateBuffer = ral.CreateConstantBuffer(sizeof AOConstants, 1);

		aoConstants = AOConstants{};
		SetRotationTile();
		SetAmbientOcclusion(AmbientOcclusionSettings());

		idBloomPrefilterPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.bloom.prefilter.ps");
		idBloomDownsamplePS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.bloom.downsample.ps");
		idBloomUpsamplePS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.bloom.upsample.ps");
		idTonemapPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.tonemap.ps");
		idUpscalePS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.upscale.ps");

		// The scaled frame targets are created when a scaled frame first gives them a span, so they cost nothing at the Full scale
		sceneColourBuffer = ral.RALTextures().CreateDynamicRenderTarget("G.Scene.Scaled");
		sceneColourTarget.target = sceneColourBuffer;

		hdrBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.HDR");
		hdrTarget.target = hdrBuffer;

		// The fluid forward pass. Its target is created when MatchSpan first gives it a span, so it costs nothing in scenes without fluid
		idFluidGBufferPS = ral.Shaders().CreatePixelShader(FLUID_PIXEL_SHADER);
		idFluidForwardPS = ral.Shaders().CreatePixelShader(FLUID_FORWARD_PIXEL_SHADER);
		idCopyPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.copy.ps");
		fluidSceneBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.Fluid.Scene");
		fluidSceneTarget.target = fluidSceneBuffer;

		static const cstr bloomBufferNames[] = { "G.Bloom.0", "G.Bloom.1", "G.Bloom.2", "G.Bloom.3", "G.Bloom.4", "G.Bloom.5", "G.Bloom.6", "G.Bloom.7" };
		static_assert(sizeof bloomBufferNames / sizeof bloomBufferNames[0] == Maths::PostProcess::MAX_BLOOM_MIPS, "There must be a name for each bloom level");

		for (uint32 i = 0; i < Maths::PostProcess::MAX_BLOOM_MIPS; i++)
		{
			// The targets are created when MatchSpan first gives them a span, so the levels beyond PostProcessSettings::bloomMipCount cost nothing
			bloomBuffers[i] = ral.RALTextures().CreateDynamicHalfVec4Target(bloomBufferNames[i]);
			bloomTargets[i].target = bloomBuffers[i];
			bloomSpans[i] = Vec2i{ 0, 0 };
		}

		postStateBuffer = ral.CreateConstantBuffer(sizeof PostProcessConstants, 1);

		postConstants = PostProcessConstants{};
		SetPostProcessing(PostProcessSettings());

		sceneLightStateBuffer = ral.CreateConstantBuffer(sizeof SceneLightState, 1);
		memset(&sceneLightState, 0, sizeof sceneLightState);
		SetLighting(LightingSettings());

		idVolumetricPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.volumetric.ps");
		idVolumetricBlurPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.volumetric.blur.ps");

		// The fog target is created when MatchSpan first gives it a span, so it costs nothing until the fog is enabled
		fogBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.Fog");
		fogTarget.target = fogBuffer;

		// The blur writes the fog blurred along x here, and back along y into fogBuffer
		fogBlurBuffer = ral.RALTextures().CreateDynamicHalfVec4Target("G.Fog.Blurred");
		fogBlurTarget.target = fogBlurBuffer;

		fogStateBuffer = ral.CreateConstantBuffer(sizeof FogConstants, 1);
		fogConstants = FogConstants{};
		SetFog(FogSettings());

		idFXAAPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.aa.fxaa.ps");
		idSMAAEdgesPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.aa.smaa.edges.ps");
		idSMAAWeightsPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.aa.smaa.weights.ps");
		idSMAABlendPS = ral.Shaders().CreatePixelShader("!shaders/compiled/g.aa.smaa.blend.ps");

		// The anti-aliasing targets are created when MatchSpan first gives them a span, so they cost nothing until a mode needs them. The edges and weights are only used by SMAA
		aaSourceBuffer = ral.RALTextures().CreateDynamicRenderTarget("G.AA.Source");
		aaSourceTarget.target = aaSourceBuffer;
		aaEdgesBuffer = ral.RALTextures().CreateDynamicRenderTarget("G.AA.Edges");
		aaEdgesTarget.target = aaEdgesBuffer;
		aaWeightsBuffer = ral.RALTextures().CreateDynamicRenderTarget("G.AA.Weights");
		aaWeightsTarget.target = aaWeightsBuffer;

		aaStateBuffer = ral.CreateConstantBuffer(sizeof AAConstants, 1);
		aaConstants = AAConstants{};
		SetAntiAliasing(AntiAliasingSettings());
	}

	void Free() override
	{
		delete this;
	}

	// This is the entry point for 3D rendering using this class as the G-buffer renderer
	// targets.renderTarget of -1 indicates we are rendering to the window directly, and not to a texture
	void Render3DObjects(IScene& scene, const RenderOutputTargets& targets, IRAL_Skybox& skybox) override
	{
		trianglesThisFrame = 0;
		entitiesThisFrame = 0;

		renderStates.UseObjectRasterizer();
		
		builtFirstPass = false;

		Vec2i outSpan = ral.RALTextures().GetTextureSpan(targets.renderTarget ? targets.renderTarget : ral.GetWindowDepthBufferId());
		
		if (outSpan.x <= 0 || outSpan.y <= 0)
		{
			return;
		}

		// Decided before anything is sized: every 3D target of the frame, and every viewport, takes its span from span, which is the span of the output unless the frame is scaled
		outputSpan = outSpan;
		isScaledFrame = IsRenderScaleActive();
		sceneSpan = isScaledFrame ? Maths::RenderScale::GetSceneSpan(outSpan, renderScaleSettings.scale) : outSpan;
		Vec2i span = sceneSpan;

		frameDepthTarget = PrepareFrameDepthTarget(targets, span);

		G.MatchSpan(span);

		Lights lights = scene.GetLights();

		// The lights are culled to the view and ranked, see SelectSceneLights. The first casts the shadow if hasShadowCaster is true. All of them are shaded by the final pass
		uint32 lightOrder[MAX_SCENE_LIGHTS];
		bool hasShadowCaster = false;
		uint32 nLights = SelectSceneLights(scene, lights, lightOrder, hasShadowCaster);

		// The faces of the reflection cube are lit without shadows. A shadow map for each face would cost a shadow pass a face
		hasShadowCaster = hasShadowCaster && !isReflectionRenderer;

		if (nLights > 0)
		{
			const LightConstantBuffer& primary = lights.lightArray[lightOrder[0]];

			ShadowRenderData shadows;
			PrepareShadowDepthDescFromLight(primary, shadows);

			if (hasShadowCaster)
			{
				RenderToShadowBuffer(shadows, scene);
			}

			UpdateLightBuffer(shadows, ComposePrimaryLight(lights, lightOrder[0]));
		}
		else
		{
			UpdateLightBufferWithoutLights();
		}

		UpdateSceneLightBuffer(lights, lightOrder, nLights, hasShadowCaster);

		// Decided before the G-buffer pass, which leaves the fluid out of the G-buffer if the forward pass is to draw it
		fluidDraws.clear();
		isFluidForwardFrame = IsFluidForwardPassAvailable(targets);
			
		ral.RALTextures().SetRenderTarget(G, frameDepthTarget);
		ral.ExpandViewportToEntireSpan(span);

		renderStates.ClearGBuffers(G);

		skybox.DrawSkyBox(scene);
		skyCubeId = scene.GetSkyboxCubeId();

		renderStates.UseObjectDepthState();

		renderStates.DisableBlend();

		ral.RALTextures().AssignToPS(TXUNIT_SHADOW, shadowBufferId);

		// The filter of the shadow map for the final pass, b13
		shadowStateBuffer->CopyDataToBuffer(&shadowConstants, sizeof shadowConstants);
		shadowStateBuffer->AssignToPS(CBUFFER_INDEX_SHADOWS);
		ral.RALTextures().AssignMaterialsToPS();

		AssignLightStateBufferToShaders();

		RenderToGBuffers(scene);

		gBufferSpan = span;

		aoResult = nullptr;

		if (IsAmbientOcclusionActive())
		{
			UpdateAOStateBuffer(Maths::AmbientOcclusion::GetTargetSpan(span, aoSettings.downscale));

			if (TryUpdateDepthRayBasis(scene))
			{
				RenderSSAO();
			}
			else
			{
				// The camera has no perspective, so world positions cannot be rebuilt from the linear depth
				DisableAOForThisFrame();
			}
		}
		else
		{
			UpdateAOStateBuffer(Vec2i{ 0, 0 });
		}

		// The fog reads the G-buffer depth, the shadow map, the light of b1 and the scene lights of b10, all of which are ready now. The final pass reads the result
		RenderVolumetricFog(scene);

		RenderGBuffersToScreen(targets);
	}

	// True if this frame is rendered at the 3D render scale of the settings rather than at the span of the output. It needs the main view, a scale other than Full, the tonemap that
	// stretches the 3D image, and the upscale. Anything else, such as the faces of the reflection cube, whose spans are their own, or the AO debug view, which the lighting pass
	// writes straight to the output, is rendered at the full span
	[[nodiscard]] bool IsRenderScaleActive()
	{
		if (isReflectionRenderer || renderScaleSettings.scale == ERenderScale::Full || aoSettings.mode == EAmbientOcclusionMode::Debug)
		{
			return false;
		}

		return ral.Shaders().UseShaders(idFSQuadVS, idTonemapPS) && ral.Shaders().UseShaders(idFSQuadVS, idUpscalePS) && ral.Shaders().UseShaders(idFSQuadVS, idFinalPassPS);
	}

	// Returns the depth target of the 3D passes of the frame, and clears it for a scaled frame. An unscaled frame uses the depth target of the output, which the pipeline has cleared. A scaled frame uses sceneDepthId,
	// which is created the first time one is needed and resized when the span changes. After a scaled frame the first unscaled frame shrinks it and the scaled colour target to 1 x 1, to give back their memory
	[[nodiscard]] ID_TEXTURE PrepareFrameDepthTarget(const RenderOutputTargets& targets, Vec2i span)
	{
		if (!isScaledFrame)
		{
			if (sceneDepthId && (sceneDepthSpan.x != 1 || sceneDepthSpan.y != 1))
			{
				ral.RALTextures().ResizeDepthTarget(sceneDepthId, 1, 1);
				sceneDepthSpan = Vec2i{ 1, 1 };
				sceneColourBuffer->MatchSpan(Vec2i{ 1, 1 });
			}

			return targets.depthTarget;
		}

		if (!sceneDepthId)
		{
			sceneDepthId = ral.RALTextures().CreateDepthTarget("G.SceneDepth", span.x, span.y);
			sceneDepthSpan = span;
		}
		else if (sceneDepthSpan.x != span.x || sceneDepthSpan.y != span.y)
		{
			ral.RALTextures().ResizeDepthTarget(sceneDepthId, span.x, span.y);
			sceneDepthSpan = span;
		}

		renderStates.ClearDepthTarget(sceneDepthId);
		return sceneDepthId;
	}

	// Render the scene from the POV of the light-source into the depth-shadow-buffer
	void RenderToShadowBuffer(ShadowRenderData& shadowRenderData, IScene& scene)
	{
		renderStates.TargetShadowBuffer(shadowBufferId);

		ral.Shaders().UseShaders(idSkinnedObjVS_Shadows, idObjPS_Shadows);

		UpdateDepthRenderData(shadowRenderData);

		phase = RenderPhase::DetermineShadowVolumes;

		// The scene will callback with the Draw(...) method of this class for each skinned shadow casters, such as a viking warrior
		scene.RenderShadowPass(shadowRenderData, ral.RenderContext(), EShadowCasterFilter::SkinnedCastersOnly);

		ral.Shaders().UseShaders(idObjVS_Shadows, idObjPS_Shadows);

		UpdateDepthRenderData(shadowRenderData);

		// The scene will callback with the Draw(...) method of this class for each non-skinned shadow casters such as a viking helment
		scene.RenderShadowPass(shadowRenderData, ral.RenderContext(), EShadowCasterFilter::UnskinnedCastersOnly);

		// We now have populated the shadow buffer, which allows our remaining render calls to determine whether a pixel vertex is in shadow
	}

	void RenderToGBuffers(IScene& scene)
	{
		phase = RenderPhase::DetermineAmbient;
		renderPhases.RenderToGBuffers(scene);
		phase = RenderPhase::None;
	}

	// Draws the fullscreen quad with the shaders, render targets, viewport and shader resources that the caller has set. The quad writes no depth.
	// An additive quad adds its colour to the render target, as the bloom upsamples do, otherwise it replaces it
	void DrawFullscreenQuad(bool isAdditive = false)
	{
		ral.ClearBoundVertexBufferArray();
		ral.BindVertexBuffer(fullscreenQuadBuffer, sizeof FullScreenQuadVertex, 0);
		ral.CommitBoundVertexBuffers();
		renderStates.SetDrawTopology(PrimitiveTopology::TRIANGLELIST);
		renderStates.UseSkyRasterizer();
		renderStates.DisableWritesOnDepthState();

		if (isAdditive)
		{
			renderStates.UseAdditiveBlend();
		}
		else
		{
			renderStates.DisableBlend();
		}

		ral.Draw(6, 0);
	}

	[[nodiscard]] bool IsAmbientOcclusionActive() const
	{
		return aoSettings.mode != EAmbientOcclusionMode::Off && !isReflectionRenderer;
	}

	// Copies the AO constants to b8 for the AO passes and g.final_pass.ps. When AO is off the final pass sees isEnabled = 0, so it does not read tx_AO
	void UpdateAOStateBuffer(Vec2i aoSpan)
	{
		Vec2 texelSize = Maths::AmbientOcclusion::GetTexelSize(aoSpan);
		aoConstants.texelSize = texelSize;
		aoConstants.targetSpan = Vec2{ (float)aoSpan.x, (float)aoSpan.y };
		aoConstants.gBufferSpan = Vec2{ (float)gBufferSpan.x, (float)gBufferSpan.y };
		aoConstants.downscale = (uint32)aoSettings.downscale;
		aoConstants.isEnabled = IsAmbientOcclusionActive() ? 1 : 0;
		aoConstants.isDebugView = aoSettings.mode == EAmbientOcclusionMode::Debug ? 1 : 0;

		aoStateBuffer->CopyDataToBuffer(&aoConstants, sizeof aoConstants);
		aoStateBuffer->AssignToPS(CBUFFER_INDEX_AO);
	}

	// Copies the basis that rebuilds world positions from linear depth into the AO constants, from the camera of the scene, which RALPipeline::UpdateGlobalState also used
	// for the global state of this frame. Returns false if the camera has no perspective. UpdateAOStateBuffer must have been called this frame, as this copies the constants again
	[[nodiscard]] bool TryUpdateDepthRayBasis(IScene& scene)
	{
		Matrix4x4 worldToScreen, worldToCamera, cameraToScreen;
		Vec4 eye, viewDir;
		scene.GetCamera(worldToScreen, worldToCamera, cameraToScreen, eye, viewDir);

		Maths::AmbientOcclusion::DepthRayBasis basis;
		if (!Maths::AmbientOcclusion::TryGetDepthRayBasis(worldToScreen, basis))
		{
			return false;
		}

		aoConstants.rayOrigin = Vec4::FromVec3(basis.origin, 0.0f);
		aoConstants.rayCentre = Vec4::FromVec3(basis.centre, 0.0f);
		aoConstants.rayDX = Vec4::FromVec3(basis.dx, 0.0f);
		aoConstants.rayDY = Vec4::FromVec3(basis.dy, 0.0f);

		aoStateBuffer->CopyDataToBuffer(&aoConstants, sizeof aoConstants);
		return true;
	}

	// Tells the final pass not to read tx_AO this frame, as no AO target holds anything useful
	void DisableAOForThisFrame()
	{
		aoResult = nullptr;
		aoConstants.isEnabled = 0;
		aoConstants.isDebugView = 0;
		aoStateBuffer->CopyDataToBuffer(&aoConstants, sizeof aoConstants);
	}

	// Renders the ambient occlusion of the G-buffer into the AO target, then blurs it into the blurred AO target, and sets aoResult to the target the final pass reads.
	// Assumes the G-buffer has been rendered and that tx_AO is not bound, which RenderGBuffersToScreen ensures
	void RenderSSAO()
	{
		Vec2i aoSpan = Maths::AmbientOcclusion::GetTargetSpan(gBufferSpan, aoSettings.downscale);

		IGBuffers& tapDepth = RenderSSAOTapDepth(aoSpan);

		if (!ral.Shaders().UseShaders(idFSQuadVS, idSSAOPS))
		{
			DisableAOForThisFrame();
			return;
		}

		aoBuffer->MatchSpan(aoSpan);

		// Binding the AO target replaces the G-buffer and tap depth render targets, so they can then be read as shader resources without a read/write hazard. No depth buffer is bound, so there is no depth test
		ral.RALTextures().SetRenderTarget(aoTarget, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(aoSpan);

		renderStates.AssignGBufferToPS(G, TXUNIT_GBUFFER_START);
		renderStates.AssignGBufferToPS(tapDepth, TXUNIT_AO_TAP_DEPTH);
		DrawFullscreenQuad();
		renderStates.ReleaseGBufferFromPS(tapDepth, TXUNIT_AO_TAP_DEPTH);
		renderStates.ReleaseGBufferFromPS(G, TXUNIT_GBUFFER_START);

		aoResult = &aoTarget;

		if (aoSettings.isBlurEnabled)
		{
			RenderSSAOBlur(aoSpan);
		}
	}

	// At half resolution, copies the linear depth of each AO texel's representative G-buffer pixel into the 16 bit tap depth target with g.ssao.depth.ps, and returns that target.
	// At full resolution, or if the shader is missing, returns the G-buffer depth instead, which the taps then read as m3 did. Either way it sets the tap constants of g.ssao.ps,
	// ao.tapScale and ao.tapDepthRelativeError, to match, and copies the constants to b8
	[[nodiscard]] IGBuffers& RenderSSAOTapDepth(Vec2i aoSpan)
	{
		IGBuffers* tapDepth = &gDepthView;
		aoConstants.tapScale = 1.0f;
		aoConstants.tapDepthRelativeError = 0.0f;

		if (aoSettings.downscale > 1 && ral.Shaders().UseShaders(idFSQuadVS, idSSAODepthPS))
		{
			aoTapDepthBuffer->MatchSpan(aoSpan);

			ral.RALTextures().SetRenderTarget(aoTapDepthTarget, ID_TEXTURE::Invalid());
			ral.ExpandViewportToEntireSpan(aoSpan);

			// g.ssao.depth.ps reads only the depth target of the G-buffer, but the G-buffer is bound as a block, as the other passes do
			renderStates.AssignGBufferToPS(G, TXUNIT_GBUFFER_START);
			DrawFullscreenQuad();
			renderStates.ReleaseGBufferFromPS(G, TXUNIT_GBUFFER_START);

			tapDepth = &aoTapDepthTarget;
			aoConstants.tapScale = (float)aoSettings.downscale;
			aoConstants.tapDepthRelativeError = Maths::AmbientOcclusion::HALF_FLOAT_RELATIVE_ERROR;
		}

		aoStateBuffer->CopyDataToBuffer(&aoConstants, sizeof aoConstants);
		return *tapDepth;
	}

	// Blurs the compact AO target, read from tx_AO, into the blurred compact target with g.ssao.blur.ps, which reads nothing else. If the shader is missing the final pass reads the unblurred target
	void RenderSSAOBlur(Vec2i aoSpan)
	{
		if (!ral.Shaders().UseShaders(idFSQuadVS, idSSAOBlurPS))
		{
			return;
		}

		aoBlurBuffer->MatchSpan(aoSpan);

		// Binding the blurred target replaces the raw AO target as the render target, so the raw AO can be read from tx_AO
		ral.RALTextures().SetRenderTarget(aoBlurTarget, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(aoSpan);

		renderStates.AssignGBufferToPS(aoTarget, TXUNIT_AO);
		DrawFullscreenQuad();
		renderStates.ReleaseGBufferFromPS(aoTarget, TXUNIT_AO);

		aoResult = &aoBlurTarget;
	}

	// Lights the G-buffer, applying the AO target to the ambient term when AO is active. The light goes to hdrBuffer, for RenderPostProcessing to bloom and tonemap into the output targets.
	// It goes straight to the output targets, as it did before there was an HDR target, if the tonemap shader is missing or AO is in its debug view, which must show the raw visibility
	void RenderGBuffersToScreen(const RenderOutputTargets& targets)
	{
		isHDRFrame = false;

		// The light goes to hdrBuffer at the span of the 3D targets. An unscaled frame has the span of the output, as it always did
		Vec2i span = isScaledFrame ? sceneSpan : ral.RALTextures().GetRenderTargetSpan(targets.renderTarget);

		// The reflection renderer writes the unexposed light straight into the face of the cube, which is four 16 bit floats, so the main view's final pass reflects light as its HDR target holds it
		bool isHDR = !isReflectionRenderer && span.x > 0 && span.y > 0 && aoConstants.isDebugView == 0 && ral.Shaders().UseShaders(idFSQuadVS, idTonemapPS);

		if (!ral.Shaders().UseShaders(idFSQuadVS, idFinalPassPS))
		{
			return;
		}

		ral.ExpandViewportToEntireSpan(span);

		if (isHDR)
		{
			// The depth target of the 3D passes stays bound, so that the light cones and plasma that follow are depth tested against the scene as they were when they drew to the output
			hdrBuffer->MatchSpan(span);
			ral.RALTextures().SetRenderTarget(hdrTarget, frameDepthTarget);
			hdrSpan = span;
			isHDRFrame = true;
		}
		else
		{
			ral.RALTextures().SetRenderTarget(targets.depthTarget, targets.renderTarget);
		}

		if (aoConstants.isEnabled != 0 && aoResult == nullptr)
		{
			// Should not happen, but the final pass must not read an AO target that was not written this frame
			DisableAOForThisFrame();
		}

		IGBuffers* readAO = aoConstants.isEnabled != 0 ? aoResult : nullptr;

		sceneLightStateBuffer->AssignToPS(CBUFFER_INDEX_SCENE_LIGHTS);

		renderStates.AssignGBufferToPS(G, TXUNIT_GBUFFER_START);

		if (readAO)
		{
			renderStates.AssignGBufferToPS(*readAO, TXUNIT_AO);
		}

		bool readFog = fogConstants.isEnabled != 0;

		if (readFog)
		{
			renderStates.AssignGBufferToPS(fogTarget, TXUNIT_FOG);
		}

		// The sky box bound its cube to tx_cubeMap, which the final pass reflects. It reflects the reflection cube instead, if there is one
		if (reflectionMapId)
		{
			ral.SetEnvironmentMap(reflectionMapId);
		}

		DrawFullscreenQuad();

		// Unbind the reflection cube, so that its faces can be render targets again next frame. The sky box's cube goes back, as the sky box left it
		if (reflectionMapId)
		{
			ral.SetEnvironmentMap(skyCubeId);
		}

		// Unbind tx_Fog, so that the fog target can be a render target again next frame
		if (readFog)
		{
			renderStates.ReleaseGBufferFromPS(fogTarget, TXUNIT_FOG);
		}

		// Unbind tx_AO, so that the AO targets can be render targets again next frame
		if (readAO)
		{
			renderStates.ReleaseGBufferFromPS(*readAO, TXUNIT_AO);
		}

		renderStates.ReleaseGBufferFromPS(G, TXUNIT_GBUFFER_START);

		fluidDrawsLastFrame = fluidDraws.size();

		if (isHDRFrame)
		{
			RenderFluidForward();
		}

		fluidDraws.clear();
	}

	// True if the main view's fluid is to be drawn by the forward pass this frame: it is enabled, this is not the reflection renderer, and the final pass will light the scene into hdrBuffer,
	// as RenderGBuffersToScreen decides, with the shaders of the pass valid. Otherwise the fluid is drawn in the G-buffer with FLUID_PIXEL_SHADER
	[[nodiscard]] bool IsFluidForwardPassAvailable(const RenderOutputTargets& targets)
	{
		if (isReflectionRenderer || !pipeline.GetFluid().isForwardPassEnabled || aoSettings.mode == EAmbientOcclusionMode::Debug)
		{
			return false;
		}

		Vec2i span = ral.RALTextures().GetRenderTargetSpan(targets.renderTarget);
		if (span.x <= 0 || span.y <= 0)
		{
			return false;
		}

		return ral.Shaders().UseShaders(idFSQuadVS, idTonemapPS) && ral.Shaders().UseShaders(idFSQuadVS, idFinalPassPS) && ral.Shaders().UseShaders(idFSQuadVS, idCopyPS)
			&& ral.Shaders().UseShaders(idObjVS, idFluidForwardPS);
	}

	// Records a fluid section, or a fluid mesh with no sections, for the forward pass, if the section's or mesh's shader is FLUID_PIXEL_SHADER and the pass is on this frame.
	// Returns true if it was recorded, in which case the G-buffer pass does not draw it
	[[nodiscard]] bool TryDeferFluid(RALMeshBuffer& m, ID_PIXEL_SHADER psAmbient, const ObjectInstance& instance, int32 sectionIndex)
	{
		if (!isFluidForwardFrame || phase != RenderPhase::DetermineAmbient || psAmbient != idFluidGBufferPS || !idFluidGBufferPS)
		{
			return false;
		}

		fluidDraws.push_back(FluidDraw{ &m, instance, sectionIndex });
		return true;
	}

	// The forward pass of fluid surfaces, see FluidSettings and gbuffer/g.fluid.forward.ps.hlsl. Copies the lit scene in hdrBuffer into fluidSceneBuffer, then draws the fluid recorded by
	// the G-buffer pass into hdrBuffer, depth tested against the scene, reading the copy at t19, the G-buffer at t9 to t12, the fog at t21 and the environment at t2.
	// Leaves hdrBuffer and the output depth target bound, as the final pass left them, with every texture it read unbound
	void RenderFluidForward()
	{
		if (fluidDraws.empty())
		{
			return;
		}

		// Binding the copy as the only render target unbinds hdrBuffer, so it can be read
		fluidSceneBuffer->MatchSpan(hdrSpan);
		ral.RALTextures().SetRenderTarget(fluidSceneTarget, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(hdrSpan);

		bool isCopied = ral.Shaders().UseShaders(idFSQuadVS, idCopyPS);
		if (isCopied)
		{
			renderStates.AssignGBufferToPS(hdrTarget, TXUNIT_POST_SOURCE);
			DrawFullscreenQuad();
			renderStates.ReleaseGBufferFromPS(hdrTarget, TXUNIT_POST_SOURCE);
		}

		// Binding hdrBuffer again unbinds the copy as a render target, so it can be read
		ral.RALTextures().SetRenderTarget(hdrTarget, frameDepthTarget);
		ral.ExpandViewportToEntireSpan(hdrSpan);

		if (!isCopied)
		{
			return;
		}

		renderStates.AssignGBufferToPS(fluidSceneTarget, TXUNIT_POST_SOURCE);
		renderStates.AssignGBufferToPS(G, TXUNIT_GBUFFER_START);

		bool readFog = fogConstants.isEnabled != 0;
		if (readFog)
		{
			renderStates.AssignGBufferToPS(fogTarget, TXUNIT_FOG);
		}

		sceneLightStateBuffer->AssignToPS(CBUFFER_INDEX_SCENE_LIGHTS);

		if (reflectionMapId)
		{
			ral.SetEnvironmentMap(reflectionMapId);
		}

		renderStates.UseObjectRasterizer();
		renderStates.UseObjectDepthState();
		renderStates.DisableBlend();

		for (const FluidDraw& d : fluidDraws)
		{
			RALMeshBuffer& m = *d.mesh;
			if (!m.vertexBuffer || !ral.Shaders().UseShaders(m.vsAmbientShader ? m.vsAmbientShader : idObjVS, idFluidForwardPS))
			{
				continue;
			}

			renderStates.SetDrawTopology(m.topology);

			ral.ClearBoundVertexBufferArray();
			ral.BindVertexBuffer(m.vertexBuffer, sizeof ObjectVertex, 0);
			ral.CommitBoundVertexBuffers();

			instanceBuffer->CopyDataToBuffer(&d.instance, sizeof(ObjectInstance));
			instanceBuffer->AssignToVS(CBUFFER_INDEX_INSTANCE_BUFFER);
			instanceBuffer->AssignToPS(CBUFFER_INDEX_INSTANCE_BUFFER);

			if (d.sectionIndex < 0)
			{
				ral.Draw(m.numberOfVertices, 0);
				trianglesThisFrame += m.numberOfVertices / 3;
			}
			else if ((uint32)d.sectionIndex < m.numberOfSections)
			{
				const RALMeshSection& s = m.sections[d.sectionIndex];
				ral.Draw(s.vertexCount, s.firstVertex);
				trianglesThisFrame += s.vertexCount / 3;
			}
		}

		// Unbind what was read, so that the reflection cube, the copy, the G-buffer and the fog target can be render targets again
		if (reflectionMapId)
		{
			ral.SetEnvironmentMap(skyCubeId);
		}

		if (readFog)
		{
			renderStates.ReleaseGBufferFromPS(fogTarget, TXUNIT_FOG);
		}

		renderStates.ReleaseGBufferFromPS(G, TXUNIT_GBUFFER_START);
		renderStates.ReleaseGBufferFromPS(fluidSceneTarget, TXUNIT_POST_SOURCE);
	}

	[[nodiscard]] bool IsFogActive() const
	{
		// The AO debug view shows the raw ambient visibility, which the fog would hide
		return fogSettings.isEnabled && aoSettings.mode != EAmbientOcclusionMode::Debug && !isReflectionRenderer;
	}

	// Copies the fog constants to b11 for g.volumetric.ps and g.final_pass.ps. When isEnabled is false the final pass does not read tx_Fog
	void UpdateFogStateBuffer(bool isEnabled, Vec2i fogSpan)
	{
		fogConstants.gBufferSpan = Vec2{ (float)gBufferSpan.x, (float)gBufferSpan.y };
		fogConstants.fogSpan = Vec2{ (float)fogSpan.x, (float)fogSpan.y };
		fogConstants.isEnabled = isEnabled ? 1 : 0;

		fogStateBuffer->CopyDataToBuffer(&fogConstants, sizeof fogConstants);
		fogStateBuffer->AssignToPS(CBUFFER_INDEX_FOG);
	}

	// Ray marches the volumetric fog into the fog target, see g.volumetric.ps.hlsl, if it is enabled. Leaves the fog constants of b11 saying whether the final pass should read the target.
	// Assumes the G-buffer, the shadow map, b1 and b10 hold this frame's scene, and that tx_Fog is not bound, which RenderGBuffersToScreen ensures
	void RenderVolumetricFog(IScene& scene)
	{
		if (!IsFogActive())
		{
			UpdateFogStateBuffer(false, Vec2i{ 0, 0 });
			return;
		}

		Matrix4x4 worldToScreen, worldToCamera, cameraToScreen;
		Vec4 eye, viewDir;
		scene.GetCamera(worldToScreen, worldToCamera, cameraToScreen, eye, viewDir);

		// The fog keeps its own copy of the basis, as that of the AO constants is only set when AO is on
		Maths::AmbientOcclusion::DepthRayBasis basis;
		if (!Maths::AmbientOcclusion::TryGetDepthRayBasis(worldToScreen, basis))
		{
			// The camera has no perspective, so the rays cannot be rebuilt from the linear depth
			UpdateFogStateBuffer(false, Vec2i{ 0, 0 });
			return;
		}

		fogConstants.rayOrigin = Vec4::FromVec3(basis.origin, 0.0f);
		fogConstants.rayCentre = Vec4::FromVec3(basis.centre, 0.0f);
		fogConstants.rayDX = Vec4::FromVec3(basis.dx, 0.0f);
		fogConstants.rayDY = Vec4::FromVec3(basis.dy, 0.0f);

		Vec2i fogSpan = Maths::AmbientOcclusion::GetTargetSpan(gBufferSpan, fogSettings.downscale);

		if (fogSpan.x <= 0 || fogSpan.y <= 0 || !ral.Shaders().UseShaders(idFSQuadVS, idVolumetricPS))
		{
			UpdateFogStateBuffer(false, Vec2i{ 0, 0 });
			return;
		}

		// The dither counts frames, for isNoiseAnimated. The blur passes set blurIsVertical themselves
		fogConstants.frameIndex = fogFrameIndex++;
		fogConstants.blurIsVertical = 0;

		UpdateFogStateBuffer(true, fogSpan);

		fogBuffer->MatchSpan(fogSpan);

		// Binding the fog target replaces the G-buffer render targets, so the G-buffer can then be read as a shader resource. No depth buffer is bound, so there is no depth test
		ral.RALTextures().SetRenderTarget(fogTarget, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(fogSpan);

		renderStates.AssignGBufferToPS(G, TXUNIT_GBUFFER_START);
		DrawFullscreenQuad();

		if (fogSettings.isBlurEnabled)
		{
			RenderVolumetricFogBlur(fogSpan);
		}

		renderStates.ReleaseGBufferFromPS(G, TXUNIT_GBUFFER_START);
	}

	// Blurs the fog target with g.volumetric.blur.ps, along x into the blur target, then along y back into the fog target, so the final pass reads fogTarget either way. The G-buffer stays bound for the depths.
	// If the shader is missing the fog is left unblurred
	void RenderVolumetricFogBlur(Vec2i fogSpan)
	{
		if (!ral.Shaders().UseShaders(idFSQuadVS, idVolumetricBlurPS))
		{
			return;
		}

		fogBlurBuffer->MatchSpan(fogSpan);

		for (uint32 pass = 0; pass < 2; pass++)
		{
			IGBuffers& source = pass == 0 ? static_cast<IGBuffers&>(fogTarget) : static_cast<IGBuffers&>(fogBlurTarget);
			IGBuffers& destination = pass == 0 ? static_cast<IGBuffers&>(fogBlurTarget) : static_cast<IGBuffers&>(fogTarget);

			fogConstants.blurIsVertical = pass;
			fogStateBuffer->CopyDataToBuffer(&fogConstants, sizeof fogConstants);

			// Binding the destination replaces the source as the render target, so the source can be read from tx_Fog
			ral.RALTextures().SetRenderTarget(destination, ID_TEXTURE::Invalid());
			ral.ExpandViewportToEntireSpan(fogSpan);

			renderStates.AssignGBufferToPS(source, TXUNIT_FOG);
			DrawFullscreenQuad();
			renderStates.ReleaseGBufferFromPS(source, TXUNIT_FOG);
		}
	}

	void SetFog(const FogSettings& settings) override
	{
		// Clamp rather than throw, so that a slider or script can sweep the values freely
		FogSettings s = settings;
		s.density = clamp(s.density, 0.0f, 10.0f);
		s.heightFalloff = clamp(s.heightFalloff, 0.0f, 10.0f);
		s.baseHeight = clamp(s.baseHeight, -100000.0f, 100000.0f);
		s.scattering.red = clamp(s.scattering.red, 0.0f, 16.0f);
		s.scattering.green = clamp(s.scattering.green, 0.0f, 16.0f);
		s.scattering.blue = clamp(s.scattering.blue, 0.0f, 16.0f);
		s.scattering.alpha = 1.0f;
		s.anisotropy = clamp(s.anisotropy, -0.95f, 0.95f);
		s.stepCount = clamp(s.stepCount, 4, 64);
		s.maxDistance = clamp(s.maxDistance, 1.0f, 1000.0f);
		s.downscale = clamp(s.downscale, 1, 4);
		s.mainLightIntensity = clamp(s.mainLightIntensity, 0.0f, 64.0f);
		s.otherLightIntensity = clamp(s.otherLightIntensity, 0.0f, 64.0f);
		s.ambientIntensity = clamp(s.ambientIntensity, 0.0f, 64.0f);
		s.maxLights = clamp(s.maxLights, 1, (int32)MAX_SCENE_LIGHTS);
		s.blurRadius = clamp(s.blurRadius, 1, 3);

		fogSettings = s;

		fogConstants.scattering = Vec4{ s.scattering.red, s.scattering.green, s.scattering.blue, s.anisotropy };
		fogConstants.density = s.density;
		fogConstants.heightFalloff = s.heightFalloff;
		fogConstants.baseHeight = s.baseHeight;
		fogConstants.maxDistance = s.maxDistance;
		fogConstants.mainLightIntensity = s.mainLightIntensity;
		fogConstants.otherLightIntensity = s.otherLightIntensity;
		fogConstants.ambientIntensity = s.ambientIntensity;
		fogConstants.depthTolerance = 0.1f;
		fogConstants.stepCount = (uint32)s.stepCount;
		fogConstants.downscale = (uint32)s.downscale;
		fogConstants.maxLights = (uint32)s.maxLights;
		fogConstants.blurRadius = (uint32)s.blurRadius;
		fogConstants.isNoiseAnimated = s.isNoiseAnimated ? 1 : 0;
	}

	FogSettings GetFog() const override
	{
		return fogSettings;
	}

	void SetAntiAliasing(const AntiAliasingSettings& settings) override
	{
		AntiAliasingSettings s = settings;

		switch (s.mode)
		{
		case EAntiAliasingMode::None:
		case EAntiAliasingMode::FXAA:
		case EAntiAliasingMode::SMAA:
			break;
		default:
			s.mode = EAntiAliasingMode::None;
		}

		// Clamp rather than throw, so that a slider or script can sweep the values freely
		s.smaaEdgeThreshold = clamp(s.smaaEdgeThreshold, 0.02f, 0.5f);
		s.smaaLocalContrastFactor = clamp(s.smaaLocalContrastFactor, 0.0f, 8.0f);
		s.smaaMaxSearchSteps = clamp(s.smaaMaxSearchSteps, 1, 64); // 64 is AA_MAX_SEARCH_STEPS of g.aa.smaa.weights.ps
		s.fxaaSubpixel = clamp(s.fxaaSubpixel, 0.0f, 1.0f);
		s.fxaaEdgeThreshold = clamp(s.fxaaEdgeThreshold, 0.063f, 0.333f);
		s.fxaaEdgeThresholdMin = clamp(s.fxaaEdgeThresholdMin, 0.0f, 0.1f);

		aaSettings = s;

		aaConstants.smaaEdgeThreshold = s.smaaEdgeThreshold;
		aaConstants.smaaLocalContrastFactor = s.smaaLocalContrastFactor;
		aaConstants.smaaMaxSearchSteps = (uint32)s.smaaMaxSearchSteps;
		aaConstants.mode = (uint32)s.mode;
		aaConstants.fxaaSubpixel = s.fxaaSubpixel;
		aaConstants.fxaaEdgeThreshold = s.fxaaEdgeThreshold;
		aaConstants.fxaaEdgeThresholdMin = s.fxaaEdgeThresholdMin;
	}

	AntiAliasingSettings GetAntiAliasing() const override
	{
		return aaSettings;
	}

	void SetRenderScale(const RenderScaleSettings& settings) override
	{
		// An out of range scale is taken as Full, so that a script cannot leave the renderer with a span it cannot compute
		renderScaleSettings.scale = Maths::RenderScale::GetValidScale(settings.scale);
	}

	RenderScaleSettings GetRenderScale() const override
	{
		return renderScaleSettings;
	}

	void SetShadows(const ShadowSettings& settings) override
	{
		// Clamp rather than throw, so that a slider or script can sweep the values freely
		ShadowSettings s = settings;
		s.mapSize = Maths::Shadows::GetShadowMapSize(s.mapSize);
		s.filterRadius = clamp(s.filterRadius, 0, (int32)Maths::Shadows::MAX_SHADOW_FILTER_RADIUS);
		s.normalOffset = clamp(s.normalOffset, 0.0f, 8.0f);
		s.depthBias = clamp(s.depthBias, 0, 100000);
		s.slopeScaledBias = clamp(s.slopeScaledBias, 0.0f, 16.0f);
		s.depthBiasClamp = clamp(s.depthBiasClamp, 0.0f, 0.1f);

		Vec2i span = ral.RALTextures().GetTextureSpan(shadowBufferId);
		if (span.x != s.mapSize || span.y != s.mapSize)
		{
			// The map is drawn afresh each frame, so nothing is lost. UpdateLightBuffer reads the new span for OOShadowTxWidth
			ral.RALTextures().ResizeDepthTarget(shadowBufferId, s.mapSize, s.mapSize);
		}

		if (s.depthBias != shadowSettings.depthBias || s.slopeScaledBias != shadowSettings.slopeScaledBias || s.depthBiasClamp != shadowSettings.depthBiasClamp || !isShadowBiasSet)
		{
			renderStates.SetShadowRasterBias(s.depthBias, s.slopeScaledBias, s.depthBiasClamp);
			isShadowBiasSet = true;
		}

		shadowSettings = s;

		shadowConstants.filterRadius = (uint32)s.filterRadius;
		shadowConstants.normalOffset = s.normalOffset;
		shadowConstants.mapSize = (float)s.mapSize;
		shadowConstants.padding = 0.0f;
	}

	ShadowSettings GetShadows() const override
	{
		return shadowSettings;
	}

	IGBuffers* GetSceneGBuffers() override
	{
		return &G;
	}

	// Copies the 4x4 tile of kernel rotations into the AO constants, two rotations to each Vec4
	void SetRotationTile()
	{
		using namespace Maths::AmbientOcclusion;

		Vec2 rotations[ROTATION_TILE_SIZE];
		GenerateRotationTile(rotations, ROTATION_TILE_SIZE);

		for (uint32 i = 0; i < ROTATION_TILE_SIZE / 2; i++)
		{
			const Vec2& a = rotations[2 * i];
			const Vec2& b = rotations[2 * i + 1];
			aoConstants.rotationTile[i] = Vec4{ a.x, a.y, b.x, b.y };
		}
	}

	void SetAmbientOcclusion(const AmbientOcclusionSettings& settings) override
	{
		AmbientOcclusionSettings s = settings;

		switch (s.mode)
		{
		case EAmbientOcclusionMode::Off:
		case EAmbientOcclusionMode::On:
		case EAmbientOcclusionMode::Debug:
			break;
		default:
			s.mode = EAmbientOcclusionMode::On;
		}

		// Clamp rather than throw, so that a slider or script can sweep the values freely
		s.radius = clamp(s.radius, 0.01f, 100.0f);
		s.intensity = clamp(s.intensity, 0.0f, 4.0f);
		s.bias = clamp(s.bias, 0.0f, s.radius);
		s.maxDistance = clamp(s.maxDistance, 0.1f, 60000.0f); // The compact AO target stores depth as a 16 bit float, whose largest value is 65504
		s.sampleCount = clamp(s.sampleCount, 1, (int32)Maths::AmbientOcclusion::MAX_KERNEL_SAMPLES);
		s.downscale = clamp(s.downscale, 1, 2);
		s.blurPlaneTolerance = clamp(s.blurPlaneTolerance, 0.001f, 1.0f);
		s.blurNormalPower = clamp(s.blurNormalPower, 0.0f, 64.0f);
		s.slopeBiasScale = clamp(s.slopeBiasScale, 0.0f, 8.0f);

		if (s.sampleCount != aoSettings.sampleCount || aoConstants.sampleCount == 0)
		{
			// Regenerate the kernel, as a kernel for n samples spreads its directions and lengths over n
			Maths::AmbientOcclusion::GenerateHemisphereKernel(aoConstants.kernel, (uint32)s.sampleCount);
		}

		aoSettings = s;

		aoConstants.radius = s.radius;
		aoConstants.intensity = s.intensity;
		aoConstants.bias = s.bias;
		aoConstants.maxDistance = s.maxDistance;
		aoConstants.sampleCount = (uint32)s.sampleCount;
		aoConstants.downscale = (uint32)s.downscale;
		aoConstants.blurPlaneTolerance = s.blurPlaneTolerance;
		aoConstants.blurNormalPower = s.blurNormalPower;
		aoConstants.slopeBiasScale = s.slopeBiasScale;
	}

	AmbientOcclusionSettings GetAmbientOcclusion() const override
	{
		return aoSettings;
	}

	void SetPostProcessing(const PostProcessSettings& settings) override
	{
		PostProcessSettings s = settings;

		switch (s.tonemap)
		{
		case ETonemapOperator::ACESFitted:
		case ETonemapOperator::Clamp:
			break;
		default:
			s.tonemap = ETonemapOperator::ACESFitted;
		}

		// Clamp rather than throw, so that a slider or script can sweep the values freely
		s.exposure = clamp(s.exposure, 1.0f / 64.0f, 64.0f);
		s.bloomStrength = clamp(s.bloomStrength, 0.0f, 8.0f);
		s.bloomThreshold = clamp(s.bloomThreshold, 0.0f, 64.0f);
		s.bloomSoftKnee = clamp(s.bloomSoftKnee, 0.0f, 1.0f);
		s.bloomRadius = clamp(s.bloomRadius, 0.25f, 4.0f);
		s.bloomMipCount = clamp(s.bloomMipCount, 1, (int32)Maths::PostProcess::MAX_BLOOM_MIPS);

		postSettings = s;

		postConstants.exposure = s.exposure;
		postConstants.threshold = s.bloomThreshold;
		postConstants.softKnee = s.bloomSoftKnee;
		postConstants.upsampleRadius = s.bloomRadius;
		postConstants.tonemapOperator = (uint32)s.tonemap;
	}

	PostProcessSettings GetPostProcessing() const override
	{
		return postSettings;
	}

	// Copies the post process constants to b9 for the bloom and tonemap passes. sourceSpan is the span of the texture the next pass reads from tx_PostSource, or for the tonemap,
	// the span of the top bloom level. bloomLevels is the number of bloom levels summed into the top level, or 0 if the tonemap must not read tx_PostBloom
	void UpdatePostStateBuffer(Vec2i sourceSpan, uint32 bloomLevels)
	{
		postConstants.sourceTexelSize = Maths::AmbientOcclusion::GetTexelSize(sourceSpan);
		postConstants.isBloomEnabled = bloomLevels > 0 ? 1 : 0;
		postConstants.bloomScale = bloomLevels > 0 ? postSettings.bloomStrength / (float)bloomLevels : 0.0f;

		postStateBuffer->CopyDataToBuffer(&postConstants, sizeof postConstants);
		postStateBuffer->AssignToPS(CBUFFER_INDEX_POST_PROCESS);
	}

	// Draws the fullscreen quad with the shaders bound by the caller into dest, reading source from tx_PostSource. Additive passes add to what dest holds, the others replace it
	void RenderPostPass(SingleRenderTarget& dest, Vec2i destSpan, SingleRenderTarget& source, Vec2i sourceSpan, bool isAdditive)
	{
		dest.target->MatchSpan(destSpan);

		// Binding dest first unbinds source as a render target, if it was one, so it can be read without a read/write hazard. No depth buffer is bound, so there is no depth test
		ral.RALTextures().SetRenderTarget(dest, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(destSpan);

		UpdatePostStateBuffer(sourceSpan, 0);

		renderStates.AssignGBufferToPS(source, TXUNIT_POST_SOURCE);
		DrawFullscreenQuad(isAdditive);
		renderStates.ReleaseGBufferFromPS(source, TXUNIT_POST_SOURCE);
	}

	// Renders the bloom chain from hdrBuffer and returns the number of levels summed into bloomBuffers[0], which is 0 if bloom is off or its first shader is missing
	[[nodiscard]] uint32 RenderBloom()
	{
		using namespace Maths::PostProcess;

		if (!postSettings.isBloomEnabled || postSettings.bloomStrength <= 0.0f)
		{
			return 0;
		}

		uint32 nLevels = GetBloomMipSpans(hdrSpan, (uint32)postSettings.bloomMipCount, bloomSpans, MAX_BLOOM_MIPS);
		if (nLevels == 0)
		{
			return 0;
		}

		if (!ral.Shaders().UseShaders(idFSQuadVS, idBloomPrefilterPS))
		{
			return 0;
		}

		RenderPostPass(bloomTargets[0], bloomSpans[0], hdrTarget, hdrSpan, false);

		for (uint32 i = 1; i < nLevels; i++)
		{
			if (!ral.Shaders().UseShaders(idFSQuadVS, idBloomDownsamplePS))
			{
				// Bloom with the levels that were written
				nLevels = i;
				break;
			}

			RenderPostPass(bloomTargets[i], bloomSpans[i], bloomTargets[i - 1], bloomSpans[i - 1], false);
		}

		if (nLevels == 1)
		{
			return 1;
		}

		if (!ral.Shaders().UseShaders(idFSQuadVS, idBloomUpsamplePS))
		{
			// Only the top level reaches the tonemap
			return 1;
		}

		for (uint32 i = nLevels - 1; i > 0; i--)
		{
			RenderPostPass(bloomTargets[i - 1], bloomSpans[i - 1], bloomTargets[i], bloomSpans[i], true);
		}

		return nLevels;
	}

	// The anti-aliasing mode this frame can run: the mode of the settings, if its shaders are valid, else None, so a missing shader leaves the tonemap writing the output directly
	[[nodiscard]] EAntiAliasingMode GetActiveAntiAliasingMode()
	{
		switch (aaSettings.mode)
		{
		case EAntiAliasingMode::FXAA:
			return ral.Shaders().UseShaders(idFSQuadVS, idFXAAPS) ? EAntiAliasingMode::FXAA : EAntiAliasingMode::None;
		case EAntiAliasingMode::SMAA:
			{
				bool isValid = ral.Shaders().UseShaders(idFSQuadVS, idSMAAEdgesPS) && ral.Shaders().UseShaders(idFSQuadVS, idSMAAWeightsPS) && ral.Shaders().UseShaders(idFSQuadVS, idSMAABlendPS);
				return isValid ? EAntiAliasingMode::SMAA : EAntiAliasingMode::None;
			}
		default:
			return EAntiAliasingMode::None;
		}
	}

	// Draws one anti-aliasing pass, with the given pixel shader and the fullscreen quad, into dest, reading source from the given texture unit. dest is bound first, so that source,
	// written by the previous pass, is no longer a render target when it is read. No depth buffer is bound
	void RenderAntiAliasingPass(ID_PIXEL_SHADER idPS, SingleRenderTarget& dest, SingleRenderTarget& source, int sourceUnit)
	{
		ral.RALTextures().SetRenderTarget(dest, ID_TEXTURE::Invalid());
		ral.ExpandViewportToEntireSpan(hdrSpan);

		if (ral.Shaders().UseShaders(idFSQuadVS, idPS))
		{
			renderStates.AssignGBufferToPS(source, sourceUnit);
			DrawFullscreenQuad();
			renderStates.ReleaseGBufferFromPS(source, sourceUnit);
		}
	}

	// Binds the target that the last 3D post process pass writes: the output with its depth buffer, or in a scaled frame sceneColourBuffer, which has no depth and which RenderUpscale then stretches over the output
	void BindTonemapDestination(const RenderOutputTargets& targets)
	{
		if (isScaledFrame)
		{
			sceneColourBuffer->MatchSpan(hdrSpan);
			ral.RALTextures().SetRenderTarget(sceneColourTarget, ID_TEXTURE::Invalid());
		}
		else
		{
			ral.RALTextures().SetRenderTarget(targets.depthTarget, targets.renderTarget);
		}
	}

	// Stretches the tonemapped and anti-aliased 3D image of a scaled frame, in sceneColourBuffer, over the whole output with bilinear filtering, and leaves the output bound with a viewport of its full span,
	// as the GUI, overlays and text that follow expect. They are drawn at the span of the output and never pass through this
	void RenderUpscale(const RenderOutputTargets& targets)
	{
		// Binding the output unbinds sceneColourBuffer as a render target, so it can be read
		ral.RALTextures().SetRenderTarget(targets.depthTarget, targets.renderTarget);
		ral.ExpandViewportToEntireSpan(outputSpan);

		// IsRenderScaleActive has checked that the shaders are valid
		if (ral.Shaders().UseShaders(idFSQuadVS, idUpscalePS))
		{
			UpdatePostStateBuffer(hdrSpan, 0);
			renderStates.AssignGBufferToPS(sceneColourTarget, TXUNIT_POST_SOURCE);
			DrawFullscreenQuad();
			renderStates.ReleaseGBufferFromPS(sceneColourTarget, TXUNIT_POST_SOURCE);
		}
	}

	// Anti-aliases the tonemapped colour in aaSourceTarget into the output targets, with the given mode, FXAA or SMAA, and leaves the output targets bound with a viewport of their span.
	// In a scaled frame the destination is instead sceneColourBuffer, at the scene span: the anti-aliasing works on the pixels that were rendered, before the upscale stretches them.
	// The GUI, overlays and text are drawn after this, so they are not blurred
	void RenderAntiAliasing(EAntiAliasingMode mode, const RenderOutputTargets& targets)
	{
		aaConstants.texelSize = Maths::AmbientOcclusion::GetTexelSize(hdrSpan);
		aaConstants.span = Vec2{ (float)hdrSpan.x, (float)hdrSpan.y };
		aaConstants.mode = (uint32)mode;
		aaStateBuffer->CopyDataToBuffer(&aaConstants, sizeof aaConstants);
		aaStateBuffer->AssignToPS(CBUFFER_INDEX_ANTI_ALIASING);

		if (mode == EAntiAliasingMode::SMAA)
		{
			aaEdgesBuffer->MatchSpan(hdrSpan);
			aaWeightsBuffer->MatchSpan(hdrSpan);

			// Pass 1, the edges, reads the colour. Pass 2, the blend weights, reads the edges
			RenderAntiAliasingPass(idSMAAEdgesPS, aaEdgesTarget, aaSourceTarget, TXUNIT_AA_SOURCE);
			RenderAntiAliasingPass(idSMAAWeightsPS, aaWeightsTarget, aaEdgesTarget, TXUNIT_AA_EDGES);
		}

		// The last pass writes the output, which is bound with its depth buffer as the GUI expects, or in a scaled frame the scaled colour target. The fullscreen quad does not test or write depth
		BindTonemapDestination(targets);
		ral.ExpandViewportToEntireSpan(hdrSpan);

		bool isSMAA = mode == EAntiAliasingMode::SMAA;

		if (ral.Shaders().UseShaders(idFSQuadVS, isSMAA ? idSMAABlendPS : idFXAAPS))
		{
			renderStates.AssignGBufferToPS(aaSourceTarget, TXUNIT_AA_SOURCE);

			if (isSMAA)
			{
				renderStates.AssignGBufferToPS(aaWeightsTarget, TXUNIT_AA_WEIGHTS);
			}

			DrawFullscreenQuad();

			// Unbind the anti-aliasing targets, so that they can be render targets again next frame
			if (isSMAA)
			{
				renderStates.ReleaseGBufferFromPS(aaWeightsTarget, TXUNIT_AA_WEIGHTS);
			}

			renderStates.ReleaseGBufferFromPS(aaSourceTarget, TXUNIT_AA_SOURCE);
		}
	}

	// If the final pass lit the G-buffer into hdrBuffer this frame, blooms it, then tonemaps it into the output targets, or when anti-aliasing is on, into aaSourceBuffer, which RenderAntiAliasing
	// then anti-aliases into the output targets. Leaves the output targets bound, with a viewport of their span and the GUI resources
	// and default samplers bound, as the GUI that follows expects. If the final pass wrote the output directly this does nothing
	void RenderPostProcessing(const RenderOutputTargets& targets) override
	{
		if (!isHDRFrame)
		{
			return;
		}

		isHDRFrame = false;

		// The light cones and plasma may have changed the samplers. The post process passes read through postSampler, s9
		renderStates.ResetSamplersToDefaults();

		uint32 bloomLevels = RenderBloom();

		EAntiAliasingMode aaMode = GetActiveAntiAliasingMode();

		if (aaMode != EAntiAliasingMode::None)
		{
			// The tonemap writes the 8 bit intermediate target, of the same format as the output, which the anti-aliasing reads. No depth buffer is bound
			aaSourceBuffer->MatchSpan(hdrSpan);
			ral.RALTextures().SetRenderTarget(aaSourceTarget, ID_TEXTURE::Invalid());
		}
		else
		{
			BindTonemapDestination(targets);
		}

		ral.ExpandViewportToEntireSpan(hdrSpan);

		// RenderGBuffersToScreen only renders to hdrBuffer if this shader is valid
		if (ral.Shaders().UseShaders(idFSQuadVS, idTonemapPS))
		{
			UpdatePostStateBuffer(bloomLevels > 0 ? bloomSpans[0] : hdrSpan, bloomLevels);

			renderStates.AssignGBufferToPS(hdrTarget, TXUNIT_POST_SOURCE);

			if (bloomLevels > 0)
			{
				renderStates.AssignGBufferToPS(bloomTargets[0], TXUNIT_POST_BLOOM);
			}

			DrawFullscreenQuad();

			// Unbind the HDR and bloom targets, so that they can be render targets again next frame
			if (bloomLevels > 0)
			{
				renderStates.ReleaseGBufferFromPS(bloomTargets[0], TXUNIT_POST_BLOOM);
			}

			renderStates.ReleaseGBufferFromPS(hdrTarget, TXUNIT_POST_SOURCE);
		}

		if (aaMode != EAntiAliasingMode::None)
		{
			RenderAntiAliasing(aaMode, targets);
		}

		if (isScaledFrame)
		{
			RenderUpscale(targets);
		}

		renderStates.AssignGuiShaderResources();
		renderStates.ResetSamplersToDefaults();
	}

	void AssignLightStateBufferToShaders()
	{
		lightStateBuffer->AssignToGS(CBUFFER_INDEX_CURRENT_SPOTLIGHT);
		lightStateBuffer->AssignToPS(CBUFFER_INDEX_CURRENT_SPOTLIGHT);
		lightStateBuffer->AssignToVS(CBUFFER_INDEX_CURRENT_SPOTLIGHT);
	}

	void UpdateDepthRenderData(const DepthRenderData& data)
	{
		depthRenderStateBuffer->CopyDataToBuffer(&data, sizeof data);
		depthRenderStateBuffer->AssignToVS(CBUFFER_INDEX_DEPTH_RENDER_DESC);
		depthRenderStateBuffer->AssignToPS(CBUFFER_INDEX_DEPTH_RENDER_DESC);
	}

	void UpdateLightBuffer(const ShadowRenderData& shadows, const LightConstantBuffer& lightSubset)
	{
		LightConstantBuffer light = lightSubset;

		light.time = 0.0_seconds;
		light.right = shadows.right;
		light.up = shadows.up;
		light.worldToShadowBuffer = shadows.worldToScreen;

		Vec2i shadowSpan = ral.RALTextures().GetTextureSpan(shadowBufferId);
		light.OOShadowTxWidth = shadowSpan.x > 0 ? (1.0f / shadowSpan.x) : 1.0f;

		lightStateBuffer->CopyDataToBuffer(&light, sizeof light);
	}

	// The desc of light i, for scenes that give no descs: an enabled legacy light that may cast the shadow, of priority -i, so the first light casts the shadow as it did before there were descs
	[[nodiscard]] static LightDesc GetLightDesc(const Lights& lights, uint32 i)
	{
		if (lights.descs)
		{
			return lights.descs[i];
		}

		LightDesc desc;
		desc.model = ELightModel::Legacy;
		desc.isEnabled = 1;
		desc.castsShadows = 1;
		desc.priority = -(int32)i;
		return desc;
	}

	// Puts the indices of the lights the final pass shades this frame into order[], at most lightingSettings.maxLights, and returns how many. Lights that are disabled, have no direction
	// or, for cone lights, light nothing in the view frustum are skipped. order[0] casts the shadow if hasShadowCaster is true. See Maths::Lighting::SelectLights
	[[nodiscard]] uint32 SelectSceneLights(IScene& scene, const Lights& lights, uint32 order[MAX_SCENE_LIGHTS], OUT bool& hasShadowCaster)
	{
		using namespace Maths::Lighting;

		hasShadowCaster = false;

		if (lights.lightArray == nullptr || lights.count == 0)
		{
			return 0;
		}

		uint32 nCandidates = lights.count < (uint32)MAX_SCENE_LIGHTS ? lights.count : (uint32)MAX_SCENE_LIGHTS;

		Matrix4x4 worldToScreen, worldToCamera, cameraToScreen;
		Vec4 eye, viewDir;
		scene.GetCamera(worldToScreen, worldToCamera, cameraToScreen, eye, viewDir);

		Vec4 frustum[6];
		GetFrustumPlanes(worldToScreen, frustum);

		LightCandidate candidates[MAX_SCENE_LIGHTS];

		for (uint32 i = 0; i < nCandidates; i++)
		{
			const LightConstantBuffer& light = lights.lightArray[i];
			LightDesc desc = GetLightDesc(lights, i);

			Vec3 position = light.position;
			Vec3 direction = light.direction;

			bool isVisible = desc.isEnabled && LengthSq(direction) > 0;

			if (isVisible && desc.model == ELightModel::Cone)
			{
				Sphere bounds = GetSpotlightBoundingSphere(position, direction, desc.range, desc.outerAngle);
				isVisible = !IsSphereOutsideFrustum(frustum, bounds);
			}

			candidates[i].position = position;
			candidates[i].priority = desc.priority;
			candidates[i].castsShadows = desc.castsShadows ? 1 : 0;
			candidates[i].isVisible = isVisible ? 1 : 0;
		}

		Vec3 eyePosition = eye;
		return SelectLights(candidates, nCandidates, eyePosition, (uint32)lightingSettings.maxLights, order, MAX_SCENE_LIGHTS, OUT hasShadowCaster);
	}

	// The light of b1, which gives the shadow and the fog, ambient light and specular of the forward shaders: the primary light. A cone light has no ambient light or fog of its own,
	// so it takes them from the first enabled legacy light, if there is one, which in a scene set up with ISceneBuilder::SetLight is the main light
	[[nodiscard]] static LightConstantBuffer ComposePrimaryLight(const Lights& lights, uint32 primaryIndex)
	{
		LightConstantBuffer light = lights.lightArray[primaryIndex];

		if (GetLightDesc(lights, primaryIndex).model == ELightModel::Legacy)
		{
			return light;
		}

		light.ambient = RGBA(0, 0, 0, 0);
		light.fogConstant = 0;

		uint32 n = lights.count < (uint32)MAX_SCENE_LIGHTS ? lights.count : (uint32)MAX_SCENE_LIGHTS;
		for (uint32 i = 0; i < n; i++)
		{
			LightDesc desc = GetLightDesc(lights, i);
			if (desc.isEnabled && desc.model == ELightModel::Legacy && LengthSq(lights.lightArray[i].direction) > 0)
			{
				light.ambient = lights.lightArray[i].ambient;
				light.fogConstant = lights.lightArray[i].fogConstant;
				break;
			}
		}

		return light;
	}

	// With no lights b1 holds a black light without fog, so nothing is lit from a stale light
	void UpdateLightBufferWithoutLights()
	{
		LightConstantBuffer light;
		memset(&light, 0, sizeof light);
		light.direction = Vec4{ 0, 0, -1.0f, 0 };
		light.worldToShadowBuffer = Matrix4x4::Identity();
		light.shadowFudge = 1.0f;

		Vec2i shadowSpan = ral.RALTextures().GetTextureSpan(shadowBufferId);
		light.OOShadowTxWidth = shadowSpan.x > 0 ? (1.0f / shadowSpan.x) : 1.0f;

		lightStateBuffer->CopyDataToBuffer(&light, sizeof light);
	}

	// Copies the lights of order[0] to order[nLights - 1] and the sky lighting to b10 for the final pass
	void UpdateSceneLightBuffer(const Lights& lights, const uint32* order, uint32 nLights, bool hasShadowCaster)
	{
		sceneLightState.lightCount = nLights;
		sceneLightState.hasShadowCaster = (hasShadowCaster && nLights > 0) ? 1 : 0;
		sceneLightState.skyScale = lightingSettings.skyScale;
		sceneLightState.ambientScale = lightingSettings.ambientScale;
		sceneLightState.reflectionScale = lightingSettings.reflectionScale;
		sceneLightState.hairSheenStrength = lightingSettings.hairSheenStrength;
		sceneLightState.hairSheenShift = lightingSettings.hairSheenShift;
		sceneLightState.hairSheenExponent = lightingSettings.hairSheenExponent;

		for (uint32 k = 0; k < nLights; k++)
		{
			uint32 i = order[k];
			const LightConstantBuffer& light = lights.lightArray[i];
			LightDesc desc = GetLightDesc(lights, i);

			SceneLightConstants& s = sceneLightState.lights[k];

			bool isCone = desc.model == ELightModel::Cone;
			s.position = Vec4{ light.position.x, light.position.y, light.position.z, isCone ? desc.range : 0.0f };
			s.direction = Vec4{ light.direction.x, light.direction.y, light.direction.z, (float)(int32)desc.model };
			s.colour = Vec4{ light.colour.red, light.colour.green, light.colour.blue, desc.fogIntensity };

			if (isCone)
			{
				s.cone = Vec4{ desc.cosInner, desc.cosOuter, desc.attenuation, 0.0f };
			}
			else
			{
				s.cone = Vec4{ light.cutoffCosAngle, light.cutoffPower, light.attenuationRate, 0.0f };
			}
		}

		// The final pass reads only lights[0] to lights[lightCount - 1]
		sceneLightStateBuffer->CopyDataToBuffer(&sceneLightState, sizeof sceneLightState);
		sceneLightStateBuffer->AssignToPS(CBUFFER_INDEX_SCENE_LIGHTS);
	}

	void SetLighting(const LightingSettings& settings) override
	{
		// Clamp rather than throw, so that a slider or script can sweep the values freely
		LightingSettings s = settings;
		s.skyScale = clamp(s.skyScale, 0.0f, 16.0f);
		s.ambientScale = clamp(s.ambientScale, 0.0f, 16.0f);
		s.reflectionScale = clamp(s.reflectionScale, 0.0f, 16.0f);
		s.maxLights = clamp(s.maxLights, 1, (int32)MAX_SCENE_LIGHTS);
		s.hairSheenStrength = clamp(s.hairSheenStrength, 0.0f, 16.0f);
		s.hairSheenShift = clamp(s.hairSheenShift, -1.0f, 1.0f);
		s.hairSheenExponent = clamp(s.hairSheenExponent, 1.0f, 1000.0f);
		lightingSettings = s;
	}

	LightingSettings GetLighting() const override
	{
		return lightingSettings;
	}

	void Draw(RALMeshBuffer& m, const ObjectInstance* instances, uint32 nInstances)
	{
		if (!m.vertexBuffer)
			return;

		if (phase == RenderPhase::DetermineShadowVolumes && m.disableShadowCasting)
			return;

		entitiesThisFrame += (int64)nInstances;

		// The scene draws every dynamic entity in the skinned shadow pass and every static one in the unskinned pass, but a dynamic entity need not be skinned:
		// the weapons of the Animatrix weapons stage are rigid meshes added as dynamic objects. Such a mesh has no bone weights, and drawn with the skinned
		// shadow vertex shader it would read the bone weights of the skinned mesh drawn before it, from the vertex buffer left bound in slot 1, and the bone
		// palette of that mesh, so its shadow would be moved by another model's bones. So the shadow pass chooses the shaders by the mesh, as the ambient pass does
		bool isPhongMesh = m.phongSamplesBuffer != nullptr && m.phongControlSRV != nullptr;
		ID_VERTEX_SHADER defaultVS = isPhongMesh ? idPhongObjVS : idObjVS;

		if (phase == RenderPhase::DetermineShadowVolumes)
		{
			if (isPhongMesh)
			{
				isSkinnedShadowMesh = false;
				ral.Shaders().UseShaders(idPhongObjVS_Shadows, idObjPS_Shadows);
			}
			else
			{
				isSkinnedShadowMesh = m.weightsBuffer != nullptr;
				ral.Shaders().UseShaders(isSkinnedShadowMesh ? idSkinnedObjVS_Shadows : idObjVS_Shadows, idObjPS_Shadows);
			}
		}

		switch (phase)
		{
		case RenderPhase::DetermineAmbient:
			ral.Shaders().UseShaders(m.vsAmbientShader ? m.vsAmbientShader : defaultVS, m.psAmbientShader ? m.psAmbientShader : idObjPS);
			break;
		case RenderPhase::DetermineSpotlight:
			ral.Shaders().UseShaders(m.vsSpotlightShader ? m.vsSpotlightShader : defaultVS, m.psSpotlightShader ? m.psSpotlightShader : idObjPS);
			break;
		default:
			// Assume that the caller context has already set the shaders
			break;
		}

		if (m.alphaBlending)
		{
			renderStates.UseAlphaAdditiveBlend();
			renderStates.DisableWritesOnDepthState();
		}

		renderStates.SetDrawTopology(m.topology);

		ral.ClearBoundVertexBufferArray();
		ral.BindVertexBuffer(m.vertexBuffer, sizeof ObjectVertex, 0);

		if (isPhongMesh)
		{
			ral.BindVertexBuffer(m.phongSamplesBuffer, sizeof PhongSampleVertex, 0);
			ral.BindVSPhongControlBuffer(m.phongControlSRV);
		}
		else if (m.weightsBuffer)
		{
			ral.BindVertexBuffer(m.weightsBuffer, sizeof BoneWeights, 0);
		}

		ral.CommitBoundVertexBuffers();

		for (uint32 i = 0; i < nInstances; i++)
		{
			// dc.DrawInstances crashed the debugger, replace with single instance render call for now
			instanceBuffer->CopyDataToBuffer(instances + i, sizeof(ObjectInstance));
			instanceBuffer->AssignToVS(CBUFFER_INDEX_INSTANCE_BUFFER);
			// The G-buffer pixel shaders read the emissive of the instance
			instanceBuffer->AssignToPS(CBUFFER_INDEX_INSTANCE_BUFFER);

			if (m.numberOfSections == 0)
			{
				if (TryDeferFluid(m, m.psAmbientShader, instances[i], -1))
				{
					continue;
				}

				ral.Draw(m.numberOfVertices, 0);
				trianglesThisFrame += m.numberOfVertices / 3;
			}
			else
			{
				DrawSections(m, instances[i]);
			}
		}

		if (isPhongMesh)
		{
			ral.BindVSPhongControlBuffer(nullptr);
		}

		if (m.alphaBlending)
		{
			if (builtFirstPass)
			{
				renderStates.UseAdditiveBlend();
				renderStates.DisableWritesOnDepthState();
			}
			else
			{
				renderStates.DisableBlend();
				builtFirstPass = true;
			}
		}
	}

	// Draws the sections of a mesh that are not hidden. In the ambient phase each section has its own pixel shader and textures, which is how dolls are textured.
	// In the other phases the shaders set by the caller are kept, as they do not sample the section textures. Fluid sections are left to the forward pass if it is on, see TryDeferFluid
	// Two sided sections, such as hair cards, are drawn without back face culling in the ambient phase, which draws to the G-buffer with the object rasterizer, see RAL::RALMeshSection::isTwoSided.
	// In the shadow phase alpha clipped sections with a colour map are drawn with the clip shadow shaders and their colour map, so they cast the shadow of what the G-buffer shows, and without culling if they are
	// two sided too. Other sections keep the shaders and the culling of the shadow pass
	void DrawSections(RALMeshBuffer& m, const ObjectInstance& instance)
	{
		ID_VERTEX_SHADER vsAmbient = m.vsAmbientShader ? m.vsAmbientShader : idObjVS;
		ID_PIXEL_SHADER psAmbient = m.psAmbientShader ? m.psAmbientShader : idObjPS;

		for (uint32 j = 0; j < m.numberOfSections; j++)
		{
			const RALMeshSection& s = m.sections[j];
			if (s.isHidden || s.vertexCount == 0)
			{
				continue;
			}

			if (TryDeferFluid(m, s.psAmbientShader, instance, (int32)j))
			{
				continue;
			}

			if (phase == RenderPhase::DetermineAmbient)
			{
				// A section shader that failed to load falls back to the shader of the mesh. The fallback does not sample the section textures
				if (!s.psAmbientShader || !ral.Shaders().UseShaders(vsAmbient, s.psAmbientShader))
				{
					ral.Shaders().UseShaders(vsAmbient, psAmbient);
				}

				if (s.colour) ral.RALTextures().AssignToPS(TXUNIT_DOLL_COLOUR, s.colour);
				if (s.normal) ral.RALTextures().AssignToPS(TXUNIT_DOLL_NORMAL, s.normal);
				if (s.srmf) ral.RALTextures().AssignToPS(TXUNIT_DOLL_SRMF, s.srmf);
				if (s.hairTangent) ral.RALTextures().AssignToPS(TXUNIT_DOLL_HAIR_TANGENT, s.hairTangent);
				if (s.hairPalette) ral.RALTextures().AssignToPS(TXUNIT_DOLL_HAIR_PALETTE, s.hairPalette);
			}

			bool drawBackFaces = s.isTwoSided && phase == RenderPhase::DetermineAmbient;
			if (drawBackFaces)
			{
				renderStates.UseTwoSidedObjectRasterizer(true);
			}

			bool clipShadow = s.isAlphaClipped && s.colour && phase == RenderPhase::DetermineShadowVolumes;
			bool scaleShadow = clipShadow && (bool)s.hairPalette;
			bool castBackFaces = clipShadow && s.isTwoSided;
			if (clipShadow)
			{
				ral.Shaders().UseShaders(isSkinnedShadowMesh ? idSkinnedObjVS_ShadowsClip : idObjVS_ShadowsClip, scaleShadow ? idObjPS_ShadowsClipScales : idObjPS_ShadowsClip);
				ral.RALTextures().AssignToPS(TXUNIT_DOLL_COLOUR, s.colour);

				if (castBackFaces)
				{
					renderStates.UseTwoSidedShadowRasterizer(true);
				}
			}

			ral.Draw(s.vertexCount, s.firstVertex);
			trianglesThisFrame += s.vertexCount / 3;

			if (drawBackFaces)
			{
				renderStates.UseTwoSidedObjectRasterizer(false);
			}

			if (clipShadow)
			{
				ral.Shaders().UseShaders(isSkinnedShadowMesh ? idSkinnedObjVS_Shadows : idObjVS_Shadows, idObjPS_Shadows);

				if (castBackFaces)
				{
					renderStates.UseTwoSidedShadowRasterizer(false);
				}
			}
		}
	}

	void SetReflectionMap(ID_CUBE_TEXTURE cubeId) override
	{
		reflectionMapId = cubeId;
	}

	void SetAccumulativeBlending()
	{
		if (builtFirstPass)
		{
			renderStates.UseAdditiveBlend();
			renderStates.DisableWritesOnDepthState();
		}
		else
		{
			renderStates.DisableBlend();
			builtFirstPass = true;
		}
	}

	void ShowVenue(IMathsVisitor& visitor) override
	{
		visitor.ShowString("Geometry this frame", "%lld triangles. %lld entities", trianglesThisFrame, entitiesThisFrame);
		visitor.ShowString("Post processing", "exposure %g. %s tonemap. Bloom %s: strength %g, threshold %g, soft knee %g, radius %g, %d levels", postSettings.exposure, postSettings.tonemap == ETonemapOperator::Clamp ? "Clamp" : "ACES", postSettings.isBloomEnabled ? "on" : "off", postSettings.bloomStrength, postSettings.bloomThreshold, postSettings.bloomSoftKnee, postSettings.bloomRadius, postSettings.bloomMipCount);
		cstr aaModeName = aaSettings.mode == EAntiAliasingMode::SMAA ? "SMAA" : (aaSettings.mode == EAntiAliasingMode::FXAA ? "FXAA" : "None");
		visitor.ShowString("Anti-aliasing", "%s. SMAA: edge threshold %g, local contrast %g, %d search steps. FXAA: sub-pixel %g, edge threshold %g, minimum %g", aaModeName, aaSettings.smaaEdgeThreshold, aaSettings.smaaLocalContrastFactor, aaSettings.smaaMaxSearchSteps, aaSettings.fxaaSubpixel, aaSettings.fxaaEdgeThreshold, aaSettings.fxaaEdgeThresholdMin);
		visitor.ShowString("Render scale", "%s. 3D targets %d x %d. Output %d x %d%s", renderScaleSettings.scale == ERenderScale::Half ? "Half" : "Full", sceneSpan.x, sceneSpan.y, outputSpan.x, outputSpan.y, isScaledFrame ? " (scaled)" : "");
		visitor.ShowString("Fluid", "%s. %llu fluid draw(s) in the forward pass last frame", pipeline.GetFluid().isForwardPassEnabled ? "Forward pass" : "G-buffer", (unsigned long long) fluidDrawsLastFrame);
		visitor.ShowString("Shadows", "%d x %d map. Filter radius %d (%d x %d texels). Normal offset %g texels. Raster bias %d, slope scaled %g, clamp %g", shadowSettings.mapSize, shadowSettings.mapSize, shadowSettings.filterRadius, 2 * shadowSettings.filterRadius + 1, 2 * shadowSettings.filterRadius + 1, shadowSettings.normalOffset, shadowSettings.depthBias, shadowSettings.slopeScaledBias, shadowSettings.depthBiasClamp);
	}
};

namespace Rococo::RAL
{
	RAL_PIPELINE_API IRAL_3D_Object_RendererSupervisor* CreateRAL_3D_Object_G_Buffer_Renderer(IRAL& ral, IRenderStates& renderStates, IRenderPhases& phases, IPipeline& pipeline)
	{
		return new RAL_G_Buffer_3D_Object_Renderer(ral, renderStates, phases, pipeline);
	}

	RAL_PIPELINE_API IRAL_3D_Object_RendererSupervisor* CreateRAL_3D_Object_Reflection_Renderer(IRAL& ral, IRenderStates& renderStates, IRenderPhases& phases, IPipeline& pipeline)
	{
		auto* renderer = new RAL_G_Buffer_3D_Object_Renderer(ral, renderStates, phases, pipeline);
		renderer->isReflectionRenderer = true;

		// It renders no shadows, so its shadow map is the smallest there is
		ShadowSettings noShadows;
		noShadows.mapSize = Maths::Shadows::MIN_SHADOW_MAP_SIZE;
		renderer->SetShadows(noShadows);

		AmbientOcclusionSettings noAO;
		noAO.mode = EAmbientOcclusionMode::Off;
		renderer->SetAmbientOcclusion(noAO);
		return renderer;
	}
}