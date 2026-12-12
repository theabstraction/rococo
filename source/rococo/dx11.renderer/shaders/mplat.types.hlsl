#ifndef MPLAT_TYPES_HLSL
#define MPLAT_TYPES_HLSL

#pragma pack_matrix(row_major)

#ifdef _DEBUG
# pragma enable_d3d11_debug_symbols
#endif

static const float3 WORLD_UP = float3(0, 0, 1);

// Gloss is how smooth a surface is. It sets how sharp the highlight and the reflection of the environment are, but not how strong they are.
// The strength comes from the reflectance at normal incidence, F0, through the Fresnel term, so all surfaces reflect more at grazing angles.
// Dielectrics, which is everything but bare metal: stone, brick, wood, plastic, glass and skin, have an F0 of about 0.04, so they reflect 4% of the light head on.
// Metals reflect much more, tinted by their colour. The G-buffer carries a metalness, see GBufferOutput, which mixes F0 from DIELECTRIC_F0 to the albedo
static const float DIELECTRIC_F0 = 0.04f;

static const float PI = 3.14159265f;

// Vertex stream 1 of skinned meshes. Matches Rococo::Graphics::BoneWeights, which is 16 bytes:
// four uint16 bone indices (R16G16B16A16_UINT) then four uint16 weights (R16G16B16A16_UNORM).
// The weights of unused influences are zero.
struct BoneWeights_4Bones
{
	uint4 indices : BLENDINDICES0;
	float4 weights : BLENDWEIGHT0;
};

struct AmbientData
{
	float4 localLight;
	float fogConstant; // light = e(Rk). Where R is distance. k = -0.2218 gives modulation of 1/256 at 25 metres, reducing full brightness to dark
	float a;
	float b;
	float c;
	float4 eye;
};

struct GuiScale
{
	float OOScreenWidth;
	float OOScreenHeight;
	float OOFontWidth;
	float OOSpriteWidth;
};

// Matches Rococo::Graphics::FluidConstants in rococo.renderer.types.h. Written by Maths::Fluid::GetConstants. Read by gbuffer/g.fluid.ps and gbuffer/g.fluid.forward.ps
struct FluidConstants
{
	float4 coarseRipples;	// xy scroll in noise cells per second, z noise cells per metre, w slope
	float4 fineRipples;		// as coarseRipples
	float4 surface;			// x fresnelPower, y fresnelF0, z gloss, w absorption per metre
	float4 path;			// x refraction, y the ratio of refractive indices of air and fluid, z the least cosine of a refracted ray, w unused
	float4 forward;			// The forward pass: x the mip of the reflection, y the refraction offset, z the most refraction offset, w the specular power
	float4 highlights;		// The forward pass: x the specular strength, yzw unused
};

struct GlobalState
{
	float4x4 worldToScreenMatrix;
	float4x4 worldToCameraMatrix;
	float4x4 cameraToScreenMatrix;
	GuiScale guiScale;
	float4 eye;
	float4 viewDir;
	float4 aspect;
	float4 time;			// x seconds since the pipeline started, wrapped to [0, 3600), yzw unused
	FluidConstants fluid;	// See FluidSettings in rococo.renderer.types.h
};

struct ObjectInstance
{
	float4x4 modelToWorldMatrix;
	float3 scale;	// scales the model position along each model axis before the model matrix, see IBody.SetScale. Positive. Skinned objects ignore it
	float emissive; // The G-buffer object shaders write it to the w of the position target, and g.final_pass.ps adds albedo * emissive to the lit colour
	float4 highlightColour;
	float transparency; // 0 opaque to 1 not drawn: the fraction of the pixels of the instance that ClipScreenDoor discards, see mplat.api.hlsl
	float3 reserved;
};

struct ObjectVertex
{
	float3 modelPosition : POSITION;
	float3 modelNormal : NORMAL;
	float2 uv: TEXCOORD0;
	float4 colour: COLOR0;
	float3 colourNormalAndGloss  : TEXCOORD1;
};

struct BaseVertexData
{
	float2 uv;
	float fontBlend; // 0 -> normal triangle, 1 -> modulate with font texture
};

struct SpriteVertexData
{
	float saturation; // 1.0 -> use colour, 0.0 -> use bitmap texture
	float spriteIndex; // Indexes the texture in the sprite array.
	float matIndex; // Indexes the texture in the material array
	float spriteToMatLerpFactor; // 0 -> use spriteIndex, 1 -> use matIndex, lerping in between
};

struct FillerPixelVertex
{
    float4 position : SV_POSITION0;
};

struct GuiVertexOpaque
{
    float2 pos : POSITION;
    float3 base : TEXCOORD0;
    float4 sd : TEXCOORD1;
    float4 colour : COLOR;
};

struct GuiVertex
{
	float2 pos : POSITION;
	BaseVertexData base : TEXCOORD0;
	SpriteVertexData sd: TEXCOORD1;
	float4 colour: COLOR;
};

struct GuiPixelVertex
{
	float4 position;
	BaseVertexData base;
	SpriteVertexData sd;
	float4 colour;
};

struct GuiPixelVertexOpaque
{
	float4 position			: SV_POSITION;
	float3 base				: TEXCOORD0;
	float4 sd				: TEXCOORD1;
	float4 colour			: COLOR;
};

struct ObjectPixelVertex
{
	float4 position : SV_POSITION0;
	float3 uv_and_gloss: TEXCOORD;
	float3 worldPosition: TEXCOORD1;
	float3 worldNormal : NORMAL;
	float4 shadowPos: TEXCOORD3;
	float4 cameraSpacePosition: TEXCOORD4;
	float2 textureIndices: TEXCOORD5; // ColourIndex = x then NormalIndex = y
	float4 colour: COLOR0;
};

struct GPixelSpec
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

struct LandPixelVertex
{
	float4 position : SV_POSITION0;
	float3 uv_and_gloss: TEXCOORD;
	float4 normal : TEXCOORD1;
    float2 textureIndices : TEXCOORD5;
};

struct LandVertex
{
	float4 position : SV_POSITION0;
	float3 uv_and_gloss: TEXCOORD;
	float4 normal : TEXCOORD1;
	float2 textureIndices: TEXCOORD5;
};

struct ParticleVertex
{
	float3 position : POSITION;
	float4 colour: COLOR;
	float4 geometry: TEXCOORD;
};

// Used in landscape.ps
struct Sunlight
{
	float4 direction;
};

struct Light
{
	float4x4 worldToShadowBufferMatrix;
	float4 position;
	float4 direction;
	float4 right;
	float4 up;
	float4 colour;
	float4 ambient;
	float fogConstant;
	float cosHalfFov;
	float fov;
	float nearPlane;
	float farPlane;
	float time; // Can be used for animation 0 - ~59.99, cycles every minute
	float cutoffCosAngle; // What angle to trigger cutoff of light
	float cutoffPower; // Exponent of cutoff rate. Range 1 to 64 is cool
	float attenuationRate; // Point lights vary as inverse square, so 0.5 ish
    int hasCone;
    float shadowFudge; // in multisample mode, 0 = jagged but sharp, 0 to 1 = antialiased soft shadows, 1+ is even softer fudgier shadows, >>> 1 penumbra
    float OOShadowTxWidth;
};

struct DepthRenderDesc
{
	float4x4 worldToCamera;
	float4x4 worldToScreen;
	float4 eye;
	float4 direction;
	float4 right;
	float4 up;
	float nearPlane;
	float farPlane;
	float fov; // radians
	float time;
	float4 randoms;
};

struct TextureDescState
{
	float width;
	float height;
	float inverseWidth;
	float inverseHeight;
	float redActive;
	float greenActive;
	float blueActive;
	float alphaActive;
};

// b registers are mapped by CBUFFER_INDEX in dx11.renderer.cpp
cbuffer GlobalState: register(b0)
{
	GlobalState global;
}

cbuffer Spotlight: register(b1)
{
	Light light;
};

cbuffer AmbienceState: register(b2)
{
	AmbientData ambience;
}

cbuffer DepthRenderDesc : register(b3)
{
	DepthRenderDesc drd;
}

cbuffer InstanceState: register(b4)
{
	ObjectInstance instance;
}

cbuffer textureState : register(b5)
{
	TextureDescState state;
}

// Used in landscape.ps
cbuffer SunlightState : register(b6)
{
	Sunlight sunlight;
};

// This must match BoneMatrices::BONE_MATRIX_CAPACITY in rococo.renderer.h
// 1024 matrices is 64KB, the largest constant buffer in D3D11.
#define BONE_MATRIX_CAPACITY 1024

// The skinning palette of the entity being drawn. Matrix i takes a bind pose model space position to the posed model space position.
cbuffer BoneMatricesState: register(b7)
{
	float4x4 boneMatrices[BONE_MATRIX_CAPACITY];
};

// This must match Maths::AmbientOcclusion::MAX_KERNEL_SAMPLES in rococo.maths.h
#define AO_MAX_KERNEL_SAMPLES 16

// The per pixel rotation of the SSAO kernel repeats in tiles of AO_ROTATION_TILE_WIDTH x AO_ROTATION_TILE_WIDTH pixels of the AO target. This must match Maths::AmbientOcclusion::ROTATION_TILE_WIDTH
#define AO_ROTATION_TILE_WIDTH 4
#define AO_ROTATION_TILE_SIZE (AO_ROTATION_TILE_WIDTH * AO_ROTATION_TILE_WIDTH)

// Matches Rococo::Graphics::AOConstants in rococo.renderer.types.h. Read by g.ssao.ps, g.ssao.blur.ps and g.final_pass.ps
struct AOConstants
{
	float4 kernel[AO_MAX_KERNEL_SAMPLES]; // xyz = tangent space offset as a fraction of the radius, +z along the normal
	float radius;		// world units of the sampling hemisphere
	float intensity;	// 1 is the computed occlusion
	float bias;			// world units a surface must be in front of a sample to occlude it
	float maxDistance;	// view depth beyond which AO fades out
	float2 texelSize;	// uv span of one AO texel
	float2 targetSpan;	// pixel span of the AO target
	uint sampleCount;
	uint isEnabled;		// when 0 the final pass does not read tx_AO
	uint isDebugView;	// when non-zero the final pass outputs AO as greyscale
	uint downscale;		// the AO target is 1/downscale of the G-buffer span, 1 or 2
	float4 rotationTile[AO_ROTATION_TILE_SIZE / 2]; // xy = (cos, sin) of the kernel rotation of tile cell 2i, zw = cell 2i + 1. Cells run row by row
	float2 gBufferSpan;	// pixel span of the G-buffer
	float blurPlaneTolerance;	// bilateral blur and upsample: distance from the plane of the centre, as a fraction of its depth, that gives a weight of exp(-1)
	float blurNormalPower;	// bilateral blur and upsample: power of the dot product of the normals. 0 turns the normal test off
	float slopeBiasScale;	// multiplies the depth change per G-buffer pixel at the centre, which is added to the bias
	float tapScale;		// G-buffer pixels per texel of tx_AOTapDepth on each axis, 1 or ao.downscale
	float tapDepthRelativeError;	// rounding of tx_AOTapDepth relative to depth, 1/1024 for 16 bit floats, 0 for the G-buffer depth
	float padding1;
	float4 rayOrigin;	// world position at linear depth d and NDC (x, y) = rayOrigin + d * (rayCentre + x * rayDX + y * rayDY). See ReconstructWorldPosition in g.api.hlsl
	float4 rayCentre;
	float4 rayDX;
	float4 rayDY;
};

cbuffer AOState : register(b8)
{
	AOConstants ao;
};

// Matches Rococo::Graphics::PostProcessConstants in rococo.renderer.types.h. Read by g.bloom.prefilter.ps, g.bloom.downsample.ps, g.bloom.upsample.ps and g.tonemap.ps
struct PostProcessConstants
{
	float2 sourceTexelSize;	// uv span of one texel of tx_PostSource
	float exposure;			// multiplies the HDR colour before the bright pass and the tonemap
	float threshold;		// exposed brightness, by the brightest channel, above which a colour blooms
	float softKnee;			// 0 to 1, widens the threshold into a quadratic ramp
	float bloomScale;		// bloom strength divided by the number of bloom levels
	float upsampleRadius;	// reach of the tent upsample in texels of tx_PostSource
	uint isBloomEnabled;	// when 0 g.tonemap.ps does not read tx_PostBloom
	uint tonemapOperator;	// 0 ACES fitted, 1 clamp. See ETonemapOperator
	uint3 padding;
};

cbuffer PostProcessState : register(b9)
{
	PostProcessConstants post;
};

// This must match MAX_SCENE_LIGHTS in rococo.renderer.types.h
#define MAX_SCENE_LIGHTS 32

// How a scene light is shaded. Matches ELightModel in rococo.renderer.types.h
#define LIGHT_MODEL_LEGACY 0
#define LIGHT_MODEL_CONE 1

// Matches Rococo::Graphics::SceneLightConstants in rococo.renderer.types.h
struct SceneLight
{
	float4 position;	// xyz world position, w the range of a cone light
	float4 direction;	// xyz unit axis, w the light model
	float4 colour;		// rgb the colour times the intensity, w the scale of its light in the volumetric fog
	float4 cone;		// Cone lights: cosInner, cosOuter, attenuation. Legacy lights: cutoffCosAngle, cutoffPower, attenuationRate
};

// Matches Rococo::Graphics::SceneLightState in rococo.renderer.types.h. Read by g.final_pass.ps. sceneLights[0] is the light of b1, which casts the shadow when hasShadowCaster is non-zero
cbuffer SceneLightState : register(b10)
{
	uint sceneLightCount;
	uint hasShadowCaster;
	float skyScale;			// multiplies the sky
	float ambientScale;		// multiplies the ambient term
	float reflectionScale;	// multiplies the reflection of the environment
	float3 hairSheen;		// the sheen of hair pixels: x = strength, y = shift, z = exponent. See GetHairSheen in hair.api.hlsl
	SceneLight sceneLights[MAX_SCENE_LIGHTS];
};

// Matches Rococo::Graphics::FogConstants in rococo.renderer.types.h. Written by RAL_G_Buffer_3D_Object_Renderer::UpdateFogStateBuffer. Read by g.volumetric.ps and g.final_pass.ps
struct FogConstants
{
	float4 rayOrigin;	// The world position at linear depth d and NDC (x, y) is rayOrigin + d * (rayCentre + x * rayDX + y * rayDY)
	float4 rayCentre;
	float4 rayDX;
	float4 rayDY;
	float4 scattering;	// rgb the colour the fog scatters, w the anisotropy g of the Henyey-Greenstein phase

	float density;		// extinction per world unit at baseHeight
	float heightFalloff;	// the density falls by exp(-heightFalloff * (z - baseHeight))
	float baseHeight;
	float maxDistance;	// world units

	float mainLightIntensity;	// scales sceneLights[0], the shadow caster, if there is one
	float otherLightIntensity;	// scales the other scene lights
	float ambientIntensity;		// scales the ambient light the fog scatters
	float depthTolerance;		// the upsample weighs a fog texel by exp(-|depth difference| / (depthTolerance * depth))

	float2 gBufferSpan;
	float2 fogSpan;

	uint stepCount;
	uint isEnabled;		// When 0 g.final_pass.ps does not read tx_Fog
	uint downscale;		// The fog target is 1/downscale of the G-buffer span
	uint maxLights;

	uint frameIndex;	// the dither of the march changes with it when isNoiseAnimated
	uint isNoiseAnimated;
	uint blurRadius;	// taps to each side of the centre, g.volumetric.blur.ps
	uint blurIsVertical;	// 0 blurs along x, 1 along y
};

cbuffer FogState : register(b11)
{
	FogConstants fog;
};

// Matches Rococo::Graphics::AAConstants in rococo.renderer.types.h. Written by RAL_G_Buffer_3D_Object_Renderer::RenderAntiAliasing. Read by g.aa.*.ps
struct AAConstants
{
	float2 texelSize;	// 1 / span
	float2 span;		// the span of the output, and of the intermediate targets of the anti-aliasing

	float smaaEdgeThreshold;
	float smaaLocalContrastFactor;
	uint smaaMaxSearchSteps;
	uint mode;			// EAntiAliasingMode: 0 none, 1 FXAA, 2 SMAA

	float fxaaSubpixel;
	float fxaaEdgeThreshold;
	float fxaaEdgeThresholdMin;
	uint aaPadding;
};

cbuffer AAState : register(b12)
{
	AAConstants aa;
};

// Matches Rococo::Graphics::ShadowConstants in rococo.renderer.types.h. Written by RAL_G_Buffer_3D_Object_Renderer::SetShadows. Read by GetShadowDensity_Box in shadow.api.hlsl
struct ShadowConstants
{
	uint filterRadius;		// 0 to 3. The box filter of the final pass is 2 x filterRadius + 1 texels on a side
	float normalOffset;		// Receivers are pushed along their normal by this many shadow texels at grazing light
	float mapSize;			// Texels on a side of the shadow map
	float shadowPadding;
};

cbuffer ShadowState : register(b13)
{
	ShadowConstants shadow;
};

SamplerState fontSampler: register(s0);
// s1 is the shadow comparison sampler, declared as shadowCmpSampler in shadow.api.hlsl
SamplerState envSampler: register(s2);
SamplerState selectSampler: register(s3);
SamplerState matSampler: register(s4);
SamplerState spriteSampler: register(s5);
SamplerState glyphSampler: register(s6);
SamplerState noisePermutationSampler : register(s7);
SamplerState noiseGradientSampler : register(s8);
SamplerState postSampler : register(s9); // Linear, clamped to the edge. See SAMPLER_INDEX_POST_PROCESS
SamplerState normalSampler : register(s13);

Texture2D tx_FontSprite: register(t0);
Texture2D tx_ShadowMap: register(t1);
TextureCube tx_cubeMap: register(t2);
Texture2D tx_SelectedTexture : register(t3);
Texture2DArray tx_materials: register(t4);
Texture2DArray tx_BitmapSprite: register(t5);
Texture2DArray tx_GlyphArray: register(t6);
//Texture1D tx_noisePermutationArray : register(t7);
//Texture1D tx_noiseGradientArray : register(t8);
Texture2D tx_noisePermutationArray2D : register(t7);
Texture1D tx_noisePermGradSampler : register(t8);

Texture2D tx_GBuffer_Colour : register(t9);
Texture2D tx_GBuffer_Depth : register(t10);
Texture2D tx_GBuffer_Normal : register(t11);
Texture2D tx_GBuffer_Position : register(t12);
Texture2DArray tx_normals : register(t13);

// The maps of the doll section being drawn, see TXUNIT_DOLL_* in rococo.renderer.types.h and doll.g.api.hlsl. Dolls have their own texture units, not slices of the material arrays,
// so each map keeps its own span and format. Colour maps are sampled with matSampler and normal maps with normalSampler, as material maps are.
Texture2D tx_dollColour : register(t14);
Texture2D tx_dollNormal : register(t15);
Texture2D tx_dollSRMF : register(t16);

// The strand direction map of a hair section, see TXUNIT_DOLL_HAIR_TANGENT and DOLL_HAIR_TANGENT in doll.g.api.hlsl: RGB = the tangent space direction of the strands * 0.5 + 0.5, linear. Sampled with matSampler
Texture2D tx_dollHairTangent : register(t28);

// The compact AO target, see TXUNIT_AO: x = linear depth of the texel, 0 if it has no surface, yz = octahedral code of its AO surface normal, w = ambient visibility, 1 unoccluded.
// g.ssao.blur.ps reads the raw target of g.ssao.ps here, and g.final_pass.ps the blurred target, only when ao.isEnabled is non-zero
Texture2D tx_AO : register(t17);

// The linear depth read by the SSAO taps of g.ssao.ps, see TXUNIT_AO_TAP_DEPTH: at half resolution the 16 bit copy written by g.ssao.depth.ps, x = the depth of the texel's
// representative G-buffer pixel, 0 where there is no surface. At full resolution the G-buffer depth itself. ao.tapScale gives which
Texture2D tx_AOTapDepth : register(t18);

// The input of a post processing pass, see TXUNIT_POST_SOURCE: the HDR scene for g.bloom.prefilter.ps and g.tonemap.ps, the bloom level above for g.bloom.downsample.ps, the level below for g.bloom.upsample.ps
Texture2D tx_PostSource : register(t19);

// The top level of the bloom chain, read by g.tonemap.ps when post.isBloomEnabled is non-zero. See TXUNIT_POST_BLOOM
Texture2D tx_PostBloom : register(t20);

// The volumetric fog, see TXUNIT_FOG, at 1/fog.downscale of the G-buffer span: rgb the light the fog scatters towards the eye, a the transmittance from the eye to the surface.
// Written by g.volumetric.ps and read by g.final_pass.ps only when fog.isEnabled is non-zero
Texture2D tx_Fog : register(t21);

// The anti-aliasing passes, see TXUNIT_AA_*: the tonemapped 8 bit colour, the edges of g.aa.smaa.edges.ps (x = an edge on the left of the pixel, y = an edge above it)
// and the blend weights of g.aa.smaa.weights.ps (see g.aa.api.hlsl)
Texture2D tx_AASource : register(t22);
Texture2D tx_AAEdges : register(t23);
Texture2D tx_AAWeights : register(t24);

// The ORM maps of the materials, see TXUNIT_MATERIALS_ORM: R = ambient occlusion (1 unoccluded), G = roughness, B = metallic, all linear (glTF packing).
// Sampled with matSampler at the slice that tx_materialOrmSlots gives for the colour slice of the material. See SampleMaterialOrm in mplat.api.hlsl
Texture2DArray tx_materialOrm : register(t26);

// Indexed by colour slice: the ORM slice of the material + 1, or 0 if the material has no ORM map. See TXUNIT_MATERIALS_ORM_SLOTS.
// When no material has an ORM map the slot is unbound, and loads from it return 0, so every material reads as having none
Buffer<float> tx_materialOrmSlots : register(t27);

float3 ComputeEyeToWorldDirection(ObjectPixelVertex p)
{
    return normalize(p.worldPosition.xyz - global.eye.xyz);
}

float3 ComputeEyeToWorldDirectionG(GPixelSpec p, float3 worldPosition)
{
    return normalize(worldPosition - global.eye.xyz);
}

// colour.xyz = albedo, colour.w = gloss. normal.xyz = the world normal, bumped, normal.w = metalness, 0 for dielectrics and 1 for bare metal. Shaders without a metalness write 0.
// g.fluid.ps writes -(0.5 + 0.5 F) to normal.w, F the Fresnel term of the fluid, see Maths::Fluid::EncodeFresnel. The normal target is SNORM, so w is -1 to 1
// depth.x = the linear view depth. depth.y = the occlusion of the material, 1 - the ambient occlusion of its ORM map, which darkens only the ambient light in g.final_pass.ps.
// It is stored as occlusion rather than visibility so that the 0 that shaders without an ORM map write, and the 0 of the clear value (1,0,0,1), both mean unoccluded.
// The depth target is two 32 bit floats (R32G32_FLOAT) for this. z and w are not stored
struct GBufferOutput
{
    float4 colour : SV_TARGET0;
    float4 depth : SV_TARGET1;
    float4 normal : SV_TARGET2;
	float4 position: SV_TARGET3;
};

#endif