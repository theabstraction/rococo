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
		CBUFFER_INDEX_AO = 8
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
		TXUNIT_AO_TAP_DEPTH = 18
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
		float unused;
		RGBA highlightColour;
	};

	struct GuiScale
	{
		float OOScreenWidth;
		float OOScreenHeight;
		float OOFontWidth;
		float OOSpriteWidth;
	};

	struct GlobalState
	{
		Matrix4x4 worldMatrixAndProj;
		Matrix4x4 worldMatrix;
		Matrix4x4 projMatrix;
		GuiScale guiScale;
		Vec4 eye;
		Vec4 viewDir;
		Vec4 aspect;
		// TODO - delete this line: float OOShadowTxWidth;
	};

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
}