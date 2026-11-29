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
		CBUFFER_INDEX_BONE_MATRICES = 7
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
		TXUNIT_MATERIALS_NORMAL = 13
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

	// Converts a weight in the range [0,1] to unorm16. Out of range values are clamped.
	[[nodiscard]] inline uint16 WeightToUnorm16(float weight)
	{
		float clamped = weight < 0.0f ? 0.0f : (weight > 1.0f ? 1.0f : weight);
		return (uint16)(clamped * 65535.0f + 0.5f);
	}

	// Gives the two bone blend result = (1 - weight1) * bone0 + weight1 * bone1
	[[nodiscard]] inline BoneWeights MakeTwoBoneWeights(uint16 bone0, uint16 bone1, float weight1)
	{
		uint16 w1 = WeightToUnorm16(weight1);
		BoneWeights w = { { bone0, bone1, 0, 0 }, { (uint16)(65535 - w1), w1, 0, 0 } };
		return w;
	}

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
#pragma pack(pop)
}