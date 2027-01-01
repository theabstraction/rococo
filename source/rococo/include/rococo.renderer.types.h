// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.types.h>
#include <rococo.graphics.types.h>
#include <rococo.maths.h>

namespace Rococo::Graphics
{
	struct LightConstantBuffer;
	struct TextureDesc;
	struct ITextureLoadEnumerator;

	namespace Textures
	{
		struct IBitmapArrayBuilder;
		struct IMipMappedTextureArray;
		struct IMipMappedTextureArraySupervisor;
	}

	enum CBUFFER_INDEX
	{
		CBUFFER_INDEX_GLOBAL_STATE = 0,
		CBUFFER_INDEX_CURRENT_SPOTLIGHT = 1,
		CBUFFER_INDEX_AMBIENT_LIGHT = 2,
		CBUFFER_INDEX_DEPTH_RENDER_DESC = 3,
		CBUFFER_INDEX_INSTANCE_BUFFER = 4,
		CBUFFER_INDEX_SELECT_TEXTURE_DESC = 5,
		CBUFFER_INDEX_SUNLIGHT = 6,
		CBUFFER_INDEX_BONE_MATRICES = 7,
		CBUFFER_INDEX_AO = 8,
		CBUFFER_INDEX_POST_PROCESS = 9,
		CBUFFER_INDEX_SCENE_LIGHTS = 10,
		CBUFFER_INDEX_FOG = 11,
		CBUFFER_INDEX_ANTI_ALIASING = 12,
		CBUFFER_INDEX_SHADOWS = 13,
		CBUFFER_INDEX_COUNT = 14             // Number of constant-buffer slots. D3D11 allows only b0 to b13, so a new slot cannot be added beyond this
	};

	// Sampler slots beyond those that share the index of a TXUNIT. The value must match the sNN register in mplat.types.hlsl
	enum SAMPLER_INDEX
	{
		// Linear filtering, clamped to the edge. Used by the bloom and tonemap passes, see postSampler in mplat.types.hlsl
		SAMPLER_INDEX_POST_PROCESS = 9
	};

	enum TXUNIT // The enum values must match the tXXX registers specified in mplat.api.hlsl
	{
		TXUNIT_FONT = 0,
		TXUNIT_SHADOW = 1,
		TXUNIT_ENV_MAP = 2,
		TXUNIT_SELECT = 3,
		TXUNIT_MATERIALS_COLOUR = 4,
		TXUNIT_SPRITES = 5,
		TXUNIT_GENERIC_TXARRAY = 6,
		TXUNIT_NOISE_PERMUTATION = 7,
		TXUNIT_NOISE_GRADIENT_LOOKUP = 8,
		TXUNIT_GBUFFER_START = 9,
		TXUNIT_MATERIALS_NORMAL = 13,

		// The textures of the doll section being drawn. Dolls have their own texture units, separate from the material arrays, and each map is a plain 2D texture with its own span and format
		TXUNIT_DOLL_COLOUR = 14,
		TXUNIT_DOLL_NORMAL = 15,
		TXUNIT_DOLL_SRMF = 16,

		// The screen space ambient occlusion target, written by g.ssao.ps and read by g.final_pass.ps. 1 is unoccluded, 0 fully occluded
		TXUNIT_AO = 17,

		// The linear depth that the SSAO taps of g.ssao.ps read: the half resolution copy written by g.ssao.depth.ps, or the G-buffer depth at full resolution
		TXUNIT_AO_TAP_DEPTH = 18,

		// The input of a post processing pass: the HDR scene for the bloom bright pass and the tonemap, the level above for a bloom downsample, the level below for an upsample
		TXUNIT_POST_SOURCE = 19,

		// The bloom read by the tonemap pass: the top level of the bloom chain, after the upsamples
		TXUNIT_POST_BLOOM = 20,

		// The volumetric fog, written by g.volumetric.ps at 1/downscale of the G-buffer span and read by g.final_pass.ps: rgb the light scattered towards the eye, a the transmittance
		TXUNIT_FOG = 21,

		// The anti-aliasing passes: the tonemapped colour, the SMAA edges and the SMAA blend weights. See AAConstants
		TXUNIT_AA_SOURCE = 22,
		TXUNIT_AA_EDGES = 23,
		TXUNIT_AA_WEIGHTS = 24,

		// The draw list of the GPU particles, bound to the vertex shader particles.vs as a structured buffer of GPUParticleDraw. See particles.api.hlsl
		TXUNIT_PARTICLE_DRAW_LIST = 25,

		// The ORM maps of the materials, a texture array: R = ambient occlusion, G = roughness, B = metallic, all linear (glTF packing). See SampleMaterialOrm in mplat.api.hlsl
		TXUNIT_MATERIALS_ORM = 26,

		// A buffer of floats indexed by colour slice: the ORM slice of the material + 1, or 0 if the material has no ORM map. Unbound (reads 0) when no material has one
		TXUNIT_MATERIALS_ORM_SLOTS = 27,

		// The strand direction map of a hair section of a doll, linear RGB, read by the hair variants of the doll pixel shaders. See IDollHouse.SetSectionHairShading and hair.api.hlsl
		TXUNIT_DOLL_HAIR_TANGENT = 28,

		// The palette of an Animatrix generated hair section: root, tip and variation colours as sRGB bytes in texels 0, 1 and 2, read by doll.g.cns.clip.hair.scales.ps. See RAL::RALMeshSection::hairPalette
		TXUNIT_DOLL_HAIR_PALETTE = 29,

		// Per-frame Phong tessellation control points (positions, smooth normals, shading normals) bound as a structured buffer SRV to the vertex shader
		TXUNIT_PHONG_CONTROL_POINTS = 30,

		// The centreline samples and frames of the Braid Editor bundles, bound as a structured buffer to the vertex shader hair.fibres.vs
		TXUNIT_HAIR_FIBRE_SAMPLES = 31,

		// The per-fibre offsets and variation of the Braid Editor, bound as a structured buffer to the vertex shader hair.fibres.vs
		TXUNIT_HAIR_FIBRE_DESCS = 32,

		// One HairFibreDrawParams record for the Braid Editor fibres, read by hair.fibres.vs and hair.fibres.ps. A structured buffer because every constant-buffer slot is in use
		TXUNIT_HAIR_FIBRE_PARAMS = 33,

		// Current-frame button centres, radii and normals, grouped by character and garment, for the contact shadows in the garment pixel shaders
		TXUNIT_BUTTON_CONTACT_SHADOWS = 34,

		TXUNIT_COUNT = 35                    // Number of texture unit slots reserved up to the last TXUNIT
	};

	namespace Fonts
	{
		struct FontSpec;
		struct IDrawTextJob;
		struct IHQTextJob;
		struct IFont;
		struct ArrayFontMetrics;
		struct IArrayFontSet;
	}

#pragma pack(push,1)
	struct BaseVertexData
	{
		Vec2 uv;
		float fontBlend; // 0 -> normal triangle, 1 -> modulate with font texture
	};

	struct SpriteVertexData
	{
		float lerpBitmapToColour; // 1.0 -> use colour, 0.0 -> use bitmap texture
		float textureIndex; // When used in sprite calls, this indexes the texture in the texture array.
		float matIndex; // index the texture in the material array
		float textureToMatLerpFactor; // 0 -> use textureIndex, 1 -> use matIndex, lerping in between
	};

	struct GuiVertex
	{
		Vec2 pos;
		BaseVertexData vd; // 3 floats
		SpriteVertexData sd; // 4 floats
		RGBAb colour;
	};

	struct MaterialVertexData
	{
		RGBAb colour;
		TextureSliceId txColourId;
		TextureSliceId txNormalId;
		float gloss = 0;

		// A flat coloured material with no textures. A default TextureSliceId is slice 0, which is the first material of the material array, so a vertex that sets only a colour is still
		// given that material's normal map (bumping the surface by whatever the map holds, stretched over the uv of the mesh) and its ORM map (its metalness and occlusion). A negative
		// slice means 'none' to GetBumpedWorldNormal and SampleMaterialOrm in mplat.api.hlsl. The colour alpha is the blend of the material texture over the colour, so it is 0
		static MaterialVertexData Untextured(RGBAb flatColour, float gloss)
		{
			MaterialVertexData material;
			material.colour = RGBAb(flatColour.red, flatColour.green, flatColour.blue, 0);
			material.txColourId = TextureSliceId(-1);
			material.txNormalId = TextureSliceId(-1);
			material.gloss = gloss;
			return material;
		}
	};
	static_assert(sizeof(MaterialVertexData) == 16);

	struct ObjectVertex
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
		MaterialVertexData material;
	};

	// The skinning data of one vertex: up to four bone influences. It is bound as the second vertex stream of skinned meshes.
	// Layout, 16 bytes: four uint16 bone indices (DXGI R16G16B16A16_UINT) followed by four uint16 weights (DXGI R16G16B16A16_UNORM).
	// Indices are 16 bit because a character has several hundred bones, which does not fit in 8 bits. The index is into the palette given to IRenderContext::SetBonePalette.
	// Weights are unorm16, which is exact for 16 bit source weights and is the same 16 bytes per vertex as the previous two bone, four float layout.
	// The weights of a skinned vertex should add to 65535. An unused influence has weight 0, and any valid index.
	struct BoneWeights
	{
		enum { MAX_BONES_PER_VERTEX = 4 };
		uint16 index[MAX_BONES_PER_VERTEX];
		uint16 weight[MAX_BONES_PER_VERTEX];
	};

	static_assert(sizeof(BoneWeights) == 16, "BoneWeights must match the 16 byte vertex stream layout in the skinned vertex shaders");

	// One control point of a GPU Phong-tessellated mesh, uploaded per frame to a dynamic structured buffer (TXUNIT_PHONG_CONTROL_POINTS, t30).
	// Matches PhongControlPoint in phong.api.hlsl (48 bytes, 16-byte aligned fields).
	struct PhongControlPoint
	{
		Vec3 position;
		float pad0;
		Vec3 smoothNormal;
		float pad1;
		Vec3 shadingNormal;
		float pad2;
	};
	static_assert(sizeof(PhongControlPoint) == 48, "PhongControlPoint must match the 48 byte HLSL StructuredBuffer layout");

	// Static per-vertex tessellation coordinates bound as vertex stream 1 of a GPU Phong-tessellated mesh.
	// Stream 0 remains ObjectVertex (carrying bind-pose positions for bounds, UVs, materials and painted colours).
	// Matches PhongSampleInput in phong.api.hlsl (24 bytes: R32G32B32_UINT blendindices0 + R32G32B32_FLOAT texcoord2).
	struct PhongSampleVertex
	{
		uint32 i0;
		uint32 i1;
		uint32 i2;
		float u;
		float v;
		float faceSign; // +1 front face, -1 back face, 0 degenerate/culled
	};
	static_assert(sizeof(PhongSampleVertex) == 24, "PhongSampleVertex must match the 24 byte vertex stream layout in the Phong vertex shaders");

	struct ParticleVertex
	{
		Vec3 worldPosition;
		RGBAb colour;
		Vec4 geometry;
	};

	struct SkyVertex
	{
		Vec3 position;
	};

	typedef cstr BodyComponentMatClass;

	struct VertexTriangle
	{
		ObjectVertex a;
		ObjectVertex b;
		ObjectVertex c;
	};

	struct GuiTriangle
	{
		GuiVertex a;
		GuiVertex b;
		GuiVertex c;
	};

	struct GuiQuad
	{
		GuiVertex topLeft;
		GuiVertex topRight;
		GuiVertex bottomLeft;
		GuiVertex bottomRight;
	};

	struct IRendererMetrics;

	namespace Textures
	{
		DECLARE_ROCOCO_INTERFACE ISprite;
		DECLARE_ROCOCO_INTERFACE IBitmapArrayBuilder;
	}

	struct MaterialArrayMetrics
	{
		int32 Width;
		int32 NumberOfElements;
	};

	enum EWindowCursor
	{
		EWindowCursor_Default = 0,
		EWindowCursor_HDrag,
		EWindowCursor_VDrag,
		EWindowCursor_HandDrag,
		EWindowCursor_BottomRightDrag
	};

	struct GuiMetrics
	{
		Vec2i cursorPosition;
		Vec2i screenSpan;
		int64 frameIndex;
	};

	struct ObjectInstance
	{
		Matrix4x4 orientation;
		Vec3 scale;
		float emissive;		// The G-buffer renderer adds albedo * emissive to the lit colour, so a value well above 1 glows and blooms. 0 for objects that do not emit light. See IBody.SetEmissive
		RGBA highlightColour;
		float transparency;	// 0 opaque to 1 not drawn. The G-buffer object and doll pixel shaders discard this fraction of the pixels of the instance in a 4x4 ordered dither (screen door transparency), so what is behind shows through. See IBody.SetTransparency and ClipScreenDoor in mplat.api.hlsl
		float reserved[3];	// Pads the instance to a multiple of 16 bytes, as a constant buffer needs. 0
	};

	struct GuiScale
	{
		float OOScreenWidth;
		float OOScreenHeight;
		float OOFontWidth;
		float OOSpriteWidth;
	};

	// The ping path of the G-buffer pixel shader of fluid surfaces, compiled from gbuffer/g.fluid.ps.hlsl. An app draws a fluid surface by giving the triangles of the surface a mesh section
	// whose psAmbientShader is this shader, see IMeshes::SetMeshSections. The vertices of the section carry the fluid of each surface: the colour rgb is the colour of the fluid seen
	// at depth, the colour alpha its turbidity, 0 clear to 1, which scales FluidSettings::absorption, the gloss the depth of the fluid in metres beneath the surface, and the material
	// and uvs those of the bed of the fluid, seen through the surface
	constexpr cstr FLUID_PIXEL_SHADER = "!shaders/compiled/g.fluid.ps";

	// The pixel shader of the forward pass of fluid surfaces, compiled from gbuffer/g.fluid.forward.ps.hlsl. The G-buffer renderer draws the sections whose psAmbientShader is FLUID_PIXEL_SHADER
	// with it, after the final pass, when FluidSettings::isForwardPassEnabled is true. Apps do not set it on sections
	constexpr cstr FLUID_FORWARD_PIXEL_SHADER = "!shaders/compiled/g.fluid.forward.ps";

	// The look of fluid surfaces drawn with FLUID_PIXEL_SHADER, see IRenderer::SetFluid. Both paths ripple the normal with two layers of scrolling noise.
	// The forward pass, FLUID_FORWARD_PIXEL_SHADER, is the main view's: the fluid is left out of the G-buffer and drawn after the final pass has lit the scene into the HDR target. It shows the lit scene
	// behind the surface, shifted by the ripples, absorbs it by Beer-Lambert over the thickness of fluid the view ray crosses, mixes in the fluid's lit colour, then adds the reflection of the
	// environment by the Fresnel term and sharp highlights of the scene lights. The faces of the reflection cube, and every view when isForwardPassEnabled is false, draw the fluid opaque in
	// the G-buffer instead: the bed's material, dimmed to the fluid's colour, with the final pass reflecting the environment by the fluid's Fresnel term. Out of range values are clamped,
	// see Maths::Fluid::ClampSettings
	struct FluidSettings
	{
		float rippleScale = 1.5f;		// 0.05 to 50. Ripples per metre of the coarse layer
		float rippleDetail = 2.7f;		// 1 to 16. The fine layer has rippleDetail times the ripples per metre of the coarse layer
		float rippleSpeed = 0.15f;		// 0 to 10 metres per second. The coarse layer scrolls at this speed, the fine layer at 0.7 of it
		float rippleDirectionDegrees = 30.0f; // The direction the coarse layer scrolls, anticlockwise from the world's X axis. The fine layer scrolls 100 degrees anticlockwise of it
		float rippleStrength = 0.35f;	// 0 to 4. The slope of the coarse ripples. The fine layer has half the slope. 0 is a flat mirror
		float fresnelPower = 5.0f;		// 1 to 16. F = F0 + (1 - F0) (1 - N.V)^fresnelPower. 5 is Schlick's approximation
		float fresnelF0 = 0.02f;		// 0 to 1. The reflectance looking straight down. 0.02 is water
		float absorption = 1.5f;		// 0 to 100 per metre. The light from the bed that crosses the fluid is exp(-absorption x turbidity x path length)
		float refraction = 0.05f;		// 0 to 1. The shift of the bed's uvs per metre of the refracted ray's horizontal travel to the bed
		float gloss = 0.95f;			// 0 to 1. The gloss of the reflection in the G-buffer path, 1 mirror sharp
		bool isForwardPassEnabled = true;	// The main view draws fluid in the forward pass. False draws it in the G-buffer, as the reflection cube's faces always do
		float reflectionRoughness = 0.35f;	// 0 to 1. The mip of the environment cube the forward pass reflects, 0 the sharpest. 1 is the first mip down
		float refractionOffset = 0.04f;	// 0 to 0.5. The forward pass shifts the scene behind the surface by this fraction of the screen per unit of ripple tilt, at a metre of fluid or more
		float maxRefractionOffset = 0.05f;	// 0 to 0.25. The forward pass's shift, on each axis, is clamped to this fraction of the screen
		float specularPower = 800.0f;	// 16 to 4096. The Blinn-Phong exponent of the highlights of the scene lights in the forward pass
		float specularStrength = 1.0f;	// 0 to 10. Scales the forward pass's highlights, which are energy normalised and times the Fresnel term
	};

	// The constants of the fluid shader, in GlobalState, see FluidConstants in mplat.types.hlsl and Maths::Fluid::GetConstants. Each ripple layer's noise is sampled at
	// worldXY * z + xy * time, and its slope scaled by w
	struct FluidConstants
	{
		Vec4 coarseRipples;	// xy scroll in noise cells per second, z noise cells per metre, w slope
		Vec4 fineRipples;	// as coarseRipples
		Vec4 surface;		// x fresnelPower, y fresnelF0, z gloss, w absorption per metre
		Vec4 path;			// x refraction, y the ratio of refractive indices of air and fluid, z the least cosine of a refracted ray, which bounds its path length, w unused
		Vec4 forward;		// The forward pass: x the mip of the reflection, y the refraction offset, z the most refraction offset, w the specular power
		Vec4 highlights;	// The forward pass: x the specular strength, yzw unused
	};

	static_assert(sizeof(FluidConstants) == 96, "FluidConstants must match FluidConstants of mplat.types.hlsl");

	struct GlobalState
	{
		Matrix4x4 worldMatrixAndProj;
		Matrix4x4 worldMatrix;
		Matrix4x4 projMatrix;
		GuiScale guiScale;
		Vec4 eye;
		Vec4 viewDir;
		Vec4 aspect;
		Vec4 time;				// x seconds since the pipeline started, wrapped to [0, 3600), yzw unused
		FluidConstants fluid;	// See FluidSettings
		// TODO - delete this line: float OOShadowTxWidth;
	};

	static_assert(sizeof(GlobalState) == 368, "GlobalState must match GlobalState of mplat.types.hlsl");

	struct AmbientData
	{
		RGBA localLight;
		float fogConstant = -0.2218f; // light = e(Rk). Where R is distance. k = -0.2218 gives modulation of 1/256 at 25 metres, reducing full brightness to dark
		float a = 0;
		float b = 0;
		float c = 0;
	};

	// The constants of the SSAO pass and of the final pass that applies it. Bound to b8, see AOConstants in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct AOConstants
	{
		// xyz = the tangent space offset of each kernel sample as a fraction of the radius, +z along the normal. w = 0. See Maths::AmbientOcclusion::GenerateHemisphereKernel
		Vec4 kernel[Maths::AmbientOcclusion::MAX_KERNEL_SAMPLES];

		float radius;		// World units (metres) of the sampling hemisphere
		float intensity;	// 0 gives no occlusion, 1 the computed occlusion, above 1 exaggerates it
		float bias;			// World units. A sample counts as occluded only if the surface is at least this much in front of it, which stops flat surfaces occluding themselves
		float maxDistance;	// View depth in world units beyond which AO fades out

		Vec2 texelSize;		// The uv span of one texel of the AO target
		Vec2 targetSpan;	// The pixel span of the AO target

		uint32 sampleCount;	// 1 to MAX_KERNEL_SAMPLES
		uint32 isEnabled;	// Non-zero if the final pass multiplies AO into the ambient term. When zero tx_AO is not read
		uint32 isDebugView;	// Non-zero if the final pass outputs the AO as greyscale rather than the lit scene
		uint32 downscale;	// The AO target is 1/downscale of the G-buffer span, 1 or 2

		// xy = (cos, sin) of the kernel rotation of tile cell 2i, zw = that of cell 2i + 1. Cells run row by row. See Maths::AmbientOcclusion::GenerateRotationTile
		Vec4 rotationTile[Maths::AmbientOcclusion::ROTATION_TILE_SIZE / 2];

		Vec2 gBufferSpan;			// The pixel span of the G-buffer
		float blurPlaneTolerance;	// See AmbientOcclusionSettings
		float blurNormalPower;		// See AmbientOcclusionSettings

		float slopeBiasScale;		// See AmbientOcclusionSettings
		float tapScale;				// G-buffer pixels per texel of the tap depth target on each axis: 1 when the taps read the G-buffer depth, else the downscale
		float tapDepthRelativeError;	// The rounding of the tap depth target relative to depth: Maths::AmbientOcclusion::HALF_FLOAT_RELATIVE_ERROR for 16 bit floats, 0 for the G-buffer depth
		float padding1;

		// xyz of each: the world position at linear depth d and NDC (x, y) is rayOrigin + d * (rayCentre + x * rayDX + y * rayDY). w = 0. See Maths::AmbientOcclusion::TryGetDepthRayBasis
		Vec4 rayOrigin;
		Vec4 rayCentre;
		Vec4 rayDX;
		Vec4 rayDY;
	};
#pragma pack(pop)

	enum class EAmbientOcclusionMode : int32
	{
		On = 0,
		Off,
		Debug
	};

	// Settings of the screen space ambient occlusion of the G-buffer renderer. See IRenderer::SetAmbientOcclusion
	struct AmbientOcclusionSettings
	{
		EAmbientOcclusionMode mode = EAmbientOcclusionMode::On;
		float radius = 0.5f;		// World units (metres) of the sampling hemisphere
		float intensity = 1.0f;		// 0 to about 2. 1 is the computed occlusion
		float bias = 0.025f;		// World units. Raise it if flat surfaces show speckled self-occlusion
		float maxDistance = 50.0f;	// View depth in world units beyond which AO fades out. At most 60000, as the compact AO target stores depth as a 16 bit float
		int32 sampleCount = 8;		// 1 to Maths::AmbientOcclusion::MAX_KERNEL_SAMPLES (16). The 4x4 blur averages 16 kernel rotations, so 8 samples give 128 directions per blurred texel
		int32 downscale = 2;		// 1 runs the SSAO pass at full resolution, 2 at half resolution with a depth aware upsample in the final pass
		bool isBlurEnabled = true;	// Runs the 4x4 bilateral blur of the AO target, which removes the noise of the per pixel kernel rotation
		float blurPlaneTolerance = 0.02f;	// Blur and upsample: a sample this far from the plane of the centre, as a fraction of the centre depth, gets weight exp(-1). Lower keeps edges sharper
		float blurNormalPower = 4.0f;	// Blur and upsample: power of the dot product of the normals. Higher keeps creases sharper. 0 turns the normal test off
		float slopeBiasScale = 1.0f;	// Adds this multiple of the depth change per pixel at the centre to the bias, which stops floors seen at grazing angles occluding themselves
	};

	// How g.tonemap.ps maps the exposed HDR colour to the 8 bit output
	enum class ETonemapOperator : int32
	{
		ACESFitted = 0,	// Narkowicz's fit of the ACES filmic curve, see Maths::PostProcess::ToneMapACESFitted. Highlights roll off rather than clip
		Clamp = 1		// Clamps to [0,1], as the renderer did before it had an HDR target. Useful to compare
	};

	// Settings of the HDR post processing of the G-buffer renderer: exposure, bloom and tonemap. See IRenderer::SetPostProcessing.
	// The lit scene is rendered to a 16 bit float target, then the bloom chain runs on it, and the tonemap pass writes the result to the output
	struct PostProcessSettings
	{
		bool isBloomEnabled = true;		// When false the bloom passes are skipped entirely. The exposure and tonemap still apply
		float exposure = 1.0f;			// Multiplies the HDR colour before the bloom bright pass and the tonemap. 1/64 to 64
		ETonemapOperator tonemap = ETonemapOperator::ACESFitted;
		float bloomStrength = 0.5f;		// 0 to 8. How much of the blurred bright part is added back. 0 adds none, but still runs the passes if bloom is enabled
		float bloomThreshold = 1.0f;	// 0 to 64. The exposed brightness, by the brightest channel, above which a colour blooms. 1 is the brightest an 8 bit display shows
		float bloomSoftKnee = 0.5f;		// 0 to 1. Widens the threshold into a smooth ramp from threshold * (1 - softKnee) to threshold * (1 + softKnee). 0 is a hard cut
		float bloomRadius = 1.0f;		// 0.25 to 4. The reach of each tent upsample, in texels of the smaller level. Larger is softer and wider
		int32 bloomMipCount = 6;		// 1 to Maths::PostProcess::MAX_BLOOM_MIPS. Each level halves the span, so more levels give a wider glow. Fewer are used if the window is small
	};

	// The constants of the bloom and tonemap passes. Bound to b9, see PostProcessConstants in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct PostProcessConstants
	{
		Vec2 sourceTexelSize;	// The uv span of one texel of the texture the pass reads from tx_PostSource
		float exposure;			// See PostProcessSettings
		float threshold;		// See PostProcessSettings

		float softKnee;			// See PostProcessSettings
		float bloomScale;		// bloomStrength / the number of bloom levels used this frame, as each level adds its own blur to the top level
		float upsampleRadius;	// See PostProcessSettings::bloomRadius
		uint32 isBloomEnabled;	// When zero the tonemap pass does not read tx_PostBloom

		uint32 tonemapOperator;	// ETonemapOperator
		uint32 padding[3];
	};

	static_assert(sizeof(PostProcessConstants) == 48, "PostProcessConstants must match PostProcessConstants of mplat.types.hlsl, which is 48 bytes");

	// The shadow map of the shadow caster, sceneLights[0], and how the final pass filters it. Out of range values are clamped. See IRenderer::SetShadows
	struct ShadowSettings
	{
		int32 mapSize = 2048;			// Texels on a side, 256 to 8192, rounded down to a multiple of 256. The map is 32 bit float depth. Bigger is sharper and costs mapSize squared x 4 bytes
		int32 filterRadius = 2;			// 0 to 3. The final pass averages a box of 2 x filterRadius + 1 texels on a side, with bilinear ends, so edges ramp evenly with no ghost copies. 0 is one hardware 2x2 comparison
		float normalOffset = 1.5f;		// 0 to 8. Receivers are pushed along their normal by this many shadow texels at grazing light, none when lit head on, to keep a surface from shadowing itself
		int32 depthBias = 64;			// 0 to 100000. The constant raster depth bias of the shadow pass, in units of the precision of the 32 bit depth near the caster's depth
		float slopeScaledBias = 1.5f;	// 0 to 16. The raster depth bias that grows with the slope of the caster's triangles, as seen from the light
		float depthBiasClamp = 0.001f;	// 0 to 0.1. The largest raster depth bias, in shadow map depth units (0 at the near plane, 1 at the far plane)
	};

	// The constants of the shadow filter of the final pass, bound to b13. See ShadowConstants in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct ShadowConstants
	{
		uint32 filterRadius;
		float normalOffset;
		float mapSize;
		float padding;
	};

	static_assert(sizeof(ShadowConstants) == 16, "ShadowConstants must match ShadowConstants of mplat.types.hlsl, which is 16 bytes");

	// Settings of the dynamic reflection cube of the G-buffer renderer. See IRenderer::SetReflectionCube. A low resolution cube map is rendered from the origin given by the app's
	// IReflectionSource, a few faces a frame, and the final pass reflects it in place of the sky box's cube, so shiny surfaces reflect the world and the app's own objects, such as the player.
	// Each face is a G-buffer pass of what the app draws for it, the sky box and a final pass, with no shadows, ambient occlusion, fog, bloom or anti-aliasing. Out of range values are clamped,
	// see Maths::ReflectionCube::ClampSettings
	struct ReflectionCubeSettings
	{
		bool isEnabled = false;			// When false no faces are rendered and the final pass reflects the sky box's cube
		int32 faceSpan = 64;			// Texels on a side of each face, 16 to 256, rounded down to a power of two. Each texel is four 16 bit floats, so the 64 texel cube is 192 KB, 256 KB with its mips
		int32 facesPerFrame = 1;		// 1 to 6 faces rendered in each frame that updates the cube. 6 renders the whole cube at once
		int32 framesPerUpdate = 1;		// 1 to 60. The cube is updated every framesPerUpdate frames. With 1 face per frame and 1 frame per update every face is redrawn every 6 frames
		float nearPlane = 0.05f;		// 0.01 to 10 metres
		float farPlane = 100.0f;		// nearPlane + 1 to 10000 metres
		bool isMipChainEnabled = true;	// Generates the mips of the cube after each update, which the final pass samples for rough surfaces. Without them every gloss reflects a sharp image
	};

	// The camera of one face of the reflection cube, see Maths::ReflectionCube::GetFaceCamera. Face indices are those of D3D11 cube maps, 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z and 5 -Z,
	// in the cube space of SampleEnvironment in mplat.api.hlsl, whose Y and Z axes are the world's Z and Y axes. So face 2 looks up the world's Z axis and face 4 along the world's Y axis
	struct ReflectionFaceCamera
	{
		Matrix4x4 worldToCamera;
		Matrix4x4 cameraToScreen;
		Matrix4x4 worldToScreen;
		Vec3 eye;
		Vec3 forward;	// The world direction of the centre of the face
		int32 faceIndex;
		float nearPlane;
		float farPlane;
	};

	// The most lights a scene holds and the G-buffer renderer shades in one frame. This must match MAX_SCENE_LIGHTS in mplat.types.hlsl
	enum { MAX_SCENE_LIGHTS = 32 };

	// How the G-buffer renderer shades a light
	enum class ELightModel : int32
	{
		// The light of ISceneBuilder::SetLight: the cutoff angle and power, and attenuation rate of the LightSpec, with unlimited range. It is never culled
		Legacy = 0,

		// The light of ISceneBuilder::SetSpotlight: a cone with an inner and outer angle and a range, see Maths::Lighting. An outer angle of 180 degrees is a point light
		Cone = 1
	};

	// What the renderer needs to know of a light beyond its LightConstantBuffer: whether to shade it, how, and whether it may cast the shadow. See Lights
	struct LightDesc
	{
		ELightModel model = ELightModel::Legacy;
		boolean32 isEnabled = 0;
		boolean32 castsShadows = 0;	// The light may be the one light that casts the shadow
		int32 priority = 0;			// The shadow caster is the visible light of the highest priority that casts shadows, ties going to the nearest to the eye. See Maths::Lighting::SelectLights
		float range = 0;			// Cone lights: distance at which the light falls to 0
		float cosInner = 1.0f;		// Cone lights: cosine of the inner half angle, within which the light is full
		float cosOuter = 0.0f;		// Cone lights: cosine of the outer half angle, beyond which there is no light
		float attenuation = 0;		// Cone lights: the k of 1 / (1 + k d^2) with distance d
		Degrees outerAngle{ 90.0f };// Cone lights: the outer half angle, which sets the bounds and the shadow frustum
		float fogIntensity = 1.0f;	// Scales the light of this light in the volumetric fog. 0 gives it no shaft or visible cone
	};

	// How much the sky and the environment light the scene in the G-buffer renderer, and how many lights it shades. See IRenderer::SetLighting.
	// A night scene, lit only by its lights, has all three scales 0
	struct LightingSettings
	{
		float skyScale = 1.0f;			// 0 to 16. Multiplies the skybox colour where no geometry was drawn. 0 gives a black sky
		float ambientScale = 1.0f;		// 0 to 16. Multiplies the ambient term of the lights
		float reflectionScale = 1.0f;	// 0 to 16. Multiplies the reflection of the environment map
		int32 maxLights = MAX_SCENE_LIGHTS; // 1 to MAX_SCENE_LIGHTS. The most lights shaded in a frame, the shadow caster included. The lowest ranked visible lights are dropped first

		// The anisotropic sheen of hair pixels, the doll sections with hair shading (IDollHouse.SetSectionHairShading), which replaces their round specular highlight. See GetHairSheen in hair.api.hlsl
		float hairSheenStrength = 0.2f;	// 0 to 16. Scales both lobes of the sheen. 0 turns it off
		float hairSheenShift = 0.08f;	// -1 to 1. Tilts the strand tangent along the normal: the white lobe moves towards the root, the hair coloured lobe the other way by 1.5 x this
		float hairSheenExponent = 80.0f;// 1 to 1000. The sharpness of the white lobe. The hair coloured lobe is four times as broad
	};

	// One light as the final pass of the G-buffer renderer shades it. See SceneLight in mplat.types.hlsl
	struct SceneLightConstants
	{
		Vec4 position;	// xyz world position, w the range of a cone light
		Vec4 direction;	// xyz unit axis, w the ELightModel
		Vec4 colour;	// rgb the colour times the intensity, w LightDesc::fogIntensity
		Vec4 cone;		// Cone lights: cosInner, cosOuter, attenuation, 0. Legacy lights: cutoffCosAngle, cutoffPower, attenuationRate, 0
	};

	// The lights of the final pass of the G-buffer renderer. Bound to b10, see SceneLightState in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct SceneLightState
	{
		uint32 lightCount;		// lights[0] to lights[lightCount - 1] are shaded
		uint32 hasShadowCaster;	// When non-zero lights[0] casts the shadow of the shadow map, otherwise nothing does
		float skyScale;			// See LightingSettings
		float ambientScale;		// See LightingSettings

		float reflectionScale;	// See LightingSettings
		float hairSheenStrength;// See LightingSettings
		float hairSheenShift;	// See LightingSettings
		float hairSheenExponent;// See LightingSettings

		SceneLightConstants lights[MAX_SCENE_LIGHTS];
	};

	static_assert(sizeof(SceneLightConstants) == 64, "SceneLightConstants must match SceneLight of mplat.types.hlsl, which is 64 bytes");
	static_assert(sizeof(SceneLightState) == 32 + 64 * MAX_SCENE_LIGHTS, "SceneLightState must match SceneLightState of mplat.types.hlsl");

	// Settings of the volumetric fog and light shafts of the G-buffer renderer. See IRenderer::SetFog. A ray march through height fog, at 1/downscale of the G-buffer span, gathers the light
	// of the scene lights scattered towards the eye, the shadow caster through the shadow map, so its light falls in shafts, and the others without shadows. The final pass upsamples it and
	// adds it to the lit scene, dimming what is behind the fog, before the bloom and tonemap. Out of range values are clamped
	struct FogSettings
	{
		bool isEnabled = false;			// When false the fog pass is skipped and the final pass reads no fog
		float density = 0.04f;			// 0 to 10. The extinction per world unit at baseHeight. 0.04 dims light to 67% over 10 units
		float heightFalloff = 0.25f;	// 0 to 10. The density falls by exp(-heightFalloff * (z - baseHeight)) with height z. 0 is uniform fog
		float baseHeight = 0.0f;		// The height of the given density, in world units
		RGBA scattering = RGBA(1.0f, 1.0f, 1.0f, 1.0f); // 0 to 16 per channel. The colour of the light the fog scatters, as a fraction of what it absorbs and scatters. The alpha is unused
		float anisotropy = 0.3f;		// -0.95 to 0.95. The g of the Henyey-Greenstein phase function. Above 0 the fog glows most looking towards a light
		int32 stepCount = 24;			// 4 to 64. Samples along each ray. Fewer is cheaper and noisier
		float maxDistance = 40.0f;		// 1 to 1000. The ray march stops here, or at the surface if that is nearer. The sky counts as this far
		int32 downscale = 2;			// 1 to 4. The fog target is 1/downscale of the G-buffer span on each axis
		float mainLightIntensity = 1.0f;	// 0 to 64. Scales the light of the shadow caster, the shafts
		float otherLightIntensity = 1.0f;	// 0 to 64. Scales the light of the other scene lights, the visible cones
		float ambientIntensity = 1.0f;	// 0 to 64. Scales the ambient light the fog scatters. The ambient scale of LightingSettings applies too, so at night there is none
		int32 maxLights = 8;			// 1 to MAX_SCENE_LIGHTS. The fog gathers the light of the first maxLights of the lights the final pass shades, the shadow caster first
		bool isBlurEnabled = true;		// Blurs the fog target before the upsample, along x then along y, each tap weighted by how near its depth is to the centre's, so fog does not bleed across silhouettes. Hides the dither of the march
		int32 blurRadius = 2;			// 1 to 3. Taps to each side of the centre of the blur, in texels of the fog target. 2 is 5 taps along each axis
		bool isNoiseAnimated = false;	// The dither of the march changes from frame to frame, repeating every 64 frames. The eye averages it over time, but with no temporal filter of the fog it shimmers, so it is off by default
	};

	// The constants of the volumetric fog pass and the fog upsample of the final pass. Bound to b11, see FogConstants in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct FogConstants
	{
		Vec4 rayOrigin;		// The world position at linear depth d and NDC (x, y) is rayOrigin + d * (rayCentre + x * rayDX + y * rayDY), see Maths::AmbientOcclusion::TryGetDepthRayBasis
		Vec4 rayCentre;
		Vec4 rayDX;
		Vec4 rayDY;

		Vec4 scattering;	// rgb FogSettings::scattering, w FogSettings::anisotropy

		float density;		// See FogSettings
		float heightFalloff;
		float baseHeight;
		float maxDistance;

		float mainLightIntensity;
		float otherLightIntensity;
		float ambientIntensity;
		float depthTolerance;	// The upsample weighs a fog texel down by exp(-|depth difference| / (depthTolerance * depth))

		Vec2 gBufferSpan;	// Pixel span of the G-buffer
		Vec2 fogSpan;		// Pixel span of the fog target

		uint32 stepCount;
		uint32 isEnabled;	// When 0 the final pass does not read tx_Fog
		uint32 downscale;
		uint32 maxLights;

		uint32 frameIndex;	// Counts frames, for the dither of the march when isNoiseAnimated
		uint32 isNoiseAnimated;
		uint32 blurRadius;	// Taps to each side of the centre of g.volumetric.blur.ps
		uint32 blurIsVertical;	// 0 blurs along x, 1 along y
	};

	static_assert(sizeof(FogConstants) == 160, "FogConstants must match FogConstants of mplat.types.hlsl, which is 160 bytes");

	// The size of the 3D render targets (the G-buffer, ambient occlusion, fog, HDR, bloom and the 3D depth buffer) relative to the output, the back buffer, in each direction.
	// The GUI and overlays always draw at the size of the output. See IRenderer::SetRenderScale and Maths::RenderScale in rococo.maths.h. More fractions can be added as values,
	// with a divisor in Maths::RenderScale::GetDivisor
	enum class ERenderScale : int32
	{
		Full = 0,	// The 3D render targets have the span of the output
		Half = 1	// The 3D render targets have half the span of the output in each direction, rounded up, a quarter of the pixels. The tonemapped 3D image is upscaled bilinearly to the output before the GUI
	};

	// The settings of the 3D render scale. An out of range scale is taken as Full. Changing the scale makes the renderer recreate its span dependent targets the next time it renders
	struct RenderScaleSettings
	{
		ERenderScale scale = ERenderScale::Full;
	};

	// The post process anti-aliasing of the G-buffer renderer, run on the tonemapped colour before the GUI is drawn. See IRenderer::SetAntiAliasing
	enum class EAntiAliasingMode : int32
	{
		None = 0,	// The tonemap writes the output directly
		FXAA = 1,	// One pass in the style of FXAA 3.11 (quality): finds the edge through the pixel by luma, searches along it for its ends and reads across it by the fraction the ends give
		SMAA = 2	// Three passes in the style of SMAA 1x: luma edges with local contrast adaptation, morphological blend weights from searches along the edges, and a neighbourhood blend
	};

	// Settings of the anti-aliasing. Out of range values are clamped. With a mode other than None the tonemap writes an 8 bit intermediate target, which the anti-aliasing reads
	struct AntiAliasingSettings
	{
		EAntiAliasingMode mode = EAntiAliasingMode::None;
		float smaaEdgeThreshold = 0.1f;			// 0.02 to 0.5. The luma step that makes an edge. SMAA's high preset is 0.1, ultra 0.05. Lower finds fainter edges
		float smaaLocalContrastFactor = 2.0f;	// 0 to 8. An edge is dropped if a step beside it is more than this many times bigger. 0 turns this off
		int32 smaaMaxSearchSteps = 16;			// 1 to 64. How many pixels each way the blend weight pass follows an edge to find its ends. Longer edges are treated as this long
		float fxaaSubpixel = 0.75f;				// 0 to 1. FXAA's sub-pixel smoothing of single pixel detail. 0 is sharpest, 1 softest
		float fxaaEdgeThreshold = 0.166f;		// 0.063 to 0.333. The luma range, as a fraction of the brightest luma, that FXAA treats as an edge. Lower is slower and softer
		float fxaaEdgeThresholdMin = 0.0833f;	// 0 to 0.1. The luma range under which FXAA leaves dark areas alone
	};

	// The constants of the anti-aliasing passes. Bound to b12, see AAConstants in mplat.types.hlsl. The size must be a multiple of 16 bytes
	struct AAConstants
	{
		Vec2 texelSize;		// 1 / the span of the targets, all of which have the span of the output
		Vec2 span;

		float smaaEdgeThreshold;
		float smaaLocalContrastFactor;
		uint32 smaaMaxSearchSteps;
		uint32 mode;			// EAntiAliasingMode

		float fxaaSubpixel;
		float fxaaEdgeThreshold;
		float fxaaEdgeThresholdMin;
		uint32 padding;
	};

	static_assert(sizeof(AAConstants) == 48, "AAConstants must match AAConstants of mplat.types.hlsl, which is 48 bytes");

	// One emitter slot of the GPU particle system, 480 bytes, an element of the emitter constant buffer of particles.emit.cs and particles.simulate.cs. HLSL twin: struct GPUEmitter in
	// particles.api.hlsl. Positions are world space. See IGPUParticles::SetEmitter
	struct GPUParticleEmitter
	{
		Maths::Particles::ParticlePhysics physics;

		Vec3 spawnCentre;		// The centre of the spawn region
		float spawnRadius;		// Particles start uniformly within a ball of this radius about the centre, plus the box below
		Vec3 spawnExtent;		// Half extents of a box about the centre, added to the ball
		uint32 emitFirst;		// Set by the renderer: the first thread of the emit dispatch that emits for this emitter

		Vec3 direction;			// Unit axis of the emission cone
		float cosHalfAngle;		// Cosine of the half angle of the cone: 1 a jet, 0 a hemisphere, -1 a sphere burst
		Vec3 velocityJitter;	// Plus a uniform velocity in -jitter to +jitter on each axis
		uint32 emitCount;		// Particles emitted this frame

		float minSpeed;			// m/s along the cone direction
		float maxSpeed;
		float minLifeSpan;		// Seconds
		float maxLifeSpan;

		float minStartSize;		// Half widths of the billboard, metres
		float maxStartSize;
		float minEndSize;
		float maxEndSize;

		float minSpin;			// Radians per second
		float maxSpin;
		float initialHeat;		// See ParticlePhysics::buoyancy
		float attractorSpawnBlend; // 0 to 1. How far the start velocity is turned towards the attractor offset, as the CPU candle flame did with 0.3

		float softDistance;		// Metres. The depth over which the particles fade out as they meet the scene. 0 gives hard edges
		float emissive;			// Multiplies the colour of the spectrum
		uint32 numberOfKeys;	// Keys of the spectrum in use, 0 to MAX_SPECTRUM_KEYS
		uint32 seed;			// Varies the random numbers of the emitter

		Maths::Particles::SpectrumKey keys[Maths::Particles::MAX_SPECTRUM_KEYS];
	};

	static_assert(sizeof(GPUParticleEmitter) == 480, "GPUParticleEmitter must match GPUEmitter of particles.api.hlsl, which is 480 bytes");

	// The per frame constants of the compute shaders of the GPU particle system. HLSL twin: cbuffer ParticleFrame in particles.api.hlsl
	struct GPUParticleFrame
	{
		Matrix4x4 worldToScreen;	// For collisions with the G-buffer

		float time;					// Seconds of simulation
		float dt;					// Seconds of this step
		uint32 capacity;
		uint32 totalEmit;			// Threads of the emit dispatch: the sum of emitCount over the emitters

		uint32 numberOfEmitters;
		uint32 numberOfFields;
		uint32 frameSeed;
		uint32 hasDepth;			// 1 if the G-buffer depth, normal and position targets are bound to the compute shaders and the particle pixel shader

		Vec2 span;					// Of the G-buffer
		float depthThickness;		// Metres. A particle collides with the G-buffer only when it is at most this far behind the surface, as the G-buffer has no back faces
		float padding;

		Maths::Particles::ForceField fields[Maths::Particles::MAX_FORCE_FIELDS];
	};

	static_assert(sizeof(GPUParticleFrame) == 496, "GPUParticleFrame must match ParticleFrame of particles.api.hlsl");

	// What the GPU particle system draws, see IGPUParticles
	struct GPUParticleSettings
	{
		int32 capacity = Maths::Particles::DEFAULT_PARTICLE_CAPACITY;	// Clamped and rounded by Maths::Particles::GetParticleCapacity
		boolean32 isEnabled = 1;		// When 0 nothing is simulated or drawn, and the particle buffers are kept
		float depthThickness = 0.25f;	// See GPUParticleFrame::depthThickness
	};
}