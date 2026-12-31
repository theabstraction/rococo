#pragma once

#include <rococo.renderer.types.h>

namespace Rococo
{
	struct ID_SYS_MESH;
	struct ID_CUBE_TEXTURE;
}

namespace Rococo::Graphics
{
	struct IMeshes;
	struct IRenderContext;
	struct IShaders;
	struct ITextureManager;
}

namespace Rococo::RAL
{
	ROCOCO_INTERFACE IRALDataBuffer
	{
		virtual void CopyDataToBuffer(const void* data, size_t sizeofData) = 0;
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IRALVertexDataBuffer : IRALDataBuffer
	{
	};

	ROCOCO_INTERFACE IRALConstantDataBuffer : IRALDataBuffer
	{
		virtual void AssignToGS(int32 constantBufferIndex) = 0;
		virtual void AssignToPS(int32 constantBufferIndex) = 0;
		virtual void AssignToVS(int32 constantBufferIndex) = 0;
	};

	// N.B when RAL is implemented by DX11, the numertical cast of PrimitiveTopology values match D3D_PRIMITIVE_TOPOLOGY exactly
	enum class PrimitiveTopology: uint32
	{
		UNDEFINED = 0,
		POINTLIST = 1,
		LINELIST = 2,
		LINESTRIP = 3,
		TRIANGLELIST = 4,
		TRIANGLESTRIP = 5,
		LINELIST_ADJ = 10,
		LINESTRIP_ADJ = 11,
		TRIANGLELIST_ADJ = 12,
		TRIANGLESTRIP_ADJ = 13,
		_1_CONTROL_POINT_PATCHLIST = 33,
		_2_CONTROL_POINT_PATCHLIST = 34,
		_3_CONTROL_POINT_PATCHLIST = 35,
		_4_CONTROL_POINT_PATCHLIST = 36,
		_5_CONTROL_POINT_PATCHLIST = 37,
		_6_CONTROL_POINT_PATCHLIST = 38,
		_7_CONTROL_POINT_PATCHLIST = 39,
		_8_CONTROL_POINT_PATCHLIST = 40,
		_9_CONTROL_POINT_PATCHLIST = 41,
		_10_CONTROL_POINT_PATCHLIST = 42,
		_11_CONTROL_POINT_PATCHLIST = 43,
		_12_CONTROL_POINT_PATCHLIST = 44,
		_13_CONTROL_POINT_PATCHLIST = 45,
		_14_CONTROL_POINT_PATCHLIST = 46,
		_15_CONTROL_POINT_PATCHLIST = 47,
		_16_CONTROL_POINT_PATCHLIST = 48,
		_17_CONTROL_POINT_PATCHLIST = 49,
		_18_CONTROL_POINT_PATCHLIST = 50,
		_19_CONTROL_POINT_PATCHLIST = 51,
		_20_CONTROL_POINT_PATCHLIST = 52,
		_21_CONTROL_POINT_PATCHLIST = 53,
		_22_CONTROL_POINT_PATCHLIST = 54,
		_23_CONTROL_POINT_PATCHLIST = 55,
		_24_CONTROL_POINT_PATCHLIST = 56,
		_25_CONTROL_POINT_PATCHLIST = 57,
		_26_CONTROL_POINT_PATCHLIST = 58,
		_27_CONTROL_POINT_PATCHLIST = 59,
		_28_CONTROL_POINT_PATCHLIST = 60,
		_29_CONTROL_POINT_PATCHLIST = 61,
		_30_CONTROL_POINT_PATCHLIST = 62,
		_31_CONTROL_POINT_PATCHLIST = 63,
		_32_CONTROL_POINT_PATCHLIST = 64
	};

	// A contiguous run of the vertices of a triangle mesh that is drawn with its own pixel shader and textures, such as the eyes in the face of a doll. See IMeshes::SetMeshSections
	struct RALMeshSection
	{
		uint32 firstVertex;
		uint32 vertexCount;

		// The pixel shader of the ambient phase. If invalid, the mesh's ambient pixel shader is used
		ID_PIXEL_SHADER psAmbientShader;

		// The textures assigned to TXUNIT_DOLL_COLOUR, TXUNIT_DOLL_NORMAL and TXUNIT_DOLL_SRMF in the ambient phase. Invalid ids are not assigned, so the pixel shader should not sample them
		ID_TEXTURE colour;
		ID_TEXTURE normal;
		ID_TEXTURE srmf;

		// The strand direction map of a hair section, assigned to TXUNIT_DOLL_HAIR_TANGENT in the ambient phase, for the hair variants of the doll pixel shaders. Invalid for other sections
		ID_TEXTURE hairTangent;

		// The palette of an Animatrix generated hair section, assigned to TXUNIT_DOLL_HAIR_PALETTE. When set, the section's colour map is R8G8_UNORM colour scales, and the shadow pass clips it with shadow.clip.scales.ps
		ID_TEXTURE hairPalette;

		// A hidden section is not drawn in any phase
		bool isHidden;

		// A two sided section is drawn without back face culling in the G-buffer phase, so cards such as hair are seen from both sides. The doll pixel shaders turn the normal of a back face to the viewer.
		// The shadow phase culls as it does for the rest of the mesh, unless the section is also alpha clipped, when it casts from both sides, as cards do
		bool isTwoSided;

		// An alpha clipped section, such as hair cards or eyelashes, discards the texels of its colour map whose alpha is under 0.5 in the G-buffer phase, see DOLL_ALPHA_CLIP in doll.g.api.hlsl.
		// If it has a colour map it does the same in the shadow phase, with shadow.clip.ps, so it casts the shadow of what is drawn and not of solid cards
		bool isAlphaClipped;
	};

	struct RALMeshBuffer
	{
		IRALVertexDataBuffer* vertexBuffer;
		IRALVertexDataBuffer* weightsBuffer;
		uint32 numberOfVertices;
		PrimitiveTopology topology;
		ID_PIXEL_SHADER psSpotlightShader;
		ID_PIXEL_SHADER psAmbientShader;
		ID_VERTEX_SHADER vsSpotlightShader;
		ID_VERTEX_SHADER vsAmbientShader;
		bool alphaBlending;
		bool disableShadowCasting;

		// If numberOfSections is zero the mesh is drawn as a whole. Otherwise only the sections are drawn, each with its own pixel shader and textures. The array is owned by the mesh manager
		const RALMeshSection* sections = nullptr;
		uint32 numberOfSections = 0;

		// GPU Phong tessellation stream 1 (PhongSampleVertex) and per-frame control-point structured buffer SRV (bound to TXUNIT_PHONG_CONTROL_POINTS)
		IRALVertexDataBuffer* phongSamplesBuffer = nullptr;
		struct ISysShaderView* phongControlSRV = nullptr;
	};

	DECLARE_ROCOCO_INTERFACE ISysRenderTarget;
	DECLARE_ROCOCO_INTERFACE ISysShaderView;

	ROCOCO_INTERFACE IRenderTarget
	{
		virtual ISysRenderTarget& SysRenderTarget() = 0;
		virtual ISysShaderView& SysShaderView() = 0;
		virtual void MatchSpan(Vec2i span) = 0;
	};

	ROCOCO_INTERFACE IGBuffers
	{
		virtual IRenderTarget& GetTarget(size_t index) = 0;
		virtual size_t NumberOfTargets() const = 0;
	};

	ROCOCO_INTERFACE IRenderTargetSupervisor: IRenderTarget
	{
		virtual void Free() = 0;
	};

	// [R]enderer [A]bstraction [L]ayer, provided to the RAL pipeline implementation 
	ROCOCO_INTERFACE IRAL
	{
		virtual IRALConstantDataBuffer* CreateConstantBuffer(size_t sizeofStruct, size_t nElements) = 0;
		virtual IRALVertexDataBuffer* CreateDynamicVertexBuffer(size_t sizeofStruct, size_t nElements) = 0;
		virtual void ClearBoundVertexBufferArray() = 0;
		virtual void BindVertexBuffer(ID_SYS_MESH meshId, size_t sizeofVertex, uint32 offset) = 0;
		virtual void BindVertexBuffer(IRALVertexDataBuffer* vertexBuffer, size_t sizeofVertex, uint32 offset) = 0;
		virtual void CommitBoundVertexBuffers() = 0;
		virtual void BindVSPhongControlBuffer(ISysShaderView* controlSRV) = 0;
		virtual void Draw(uint32 nVertices, uint32 startPosition) = 0;
		virtual ID_TEXTURE GetWindowDepthBufferId() const = 0;
		virtual void SetEnvironmentMap(ID_CUBE_TEXTURE txId) = 0;
		virtual void ExpandViewportToEntireSpan(Vec2i span) = 0;
		virtual Rococo::Graphics::IMeshes& Meshes() = 0;
		virtual Rococo::Graphics::IShaders& Shaders() = 0;
		virtual Rococo::Graphics::ITextureManager& RALTextures() = 0;
		virtual Rococo::Graphics::IRenderContext& RenderContext() = 0;

		// Sets the specified texture to be the render target, then executes the pixel shader for (0,0) to (1,1), filling in the texture with the output from the shader
		virtual void Fill(ID_TEXTURE renderTargetId, ID_PIXEL_SHADER pixelShaderId) = 0;

		// Emits, simulates and draws the GPU particles into the bound render and depth targets, after the caller has set the depth test without writes and a rasterizer without culling.
		// G is the G-buffer of the frame, read for soft particles and collisions, or null for none. worldToScreen is GlobalState::worldMatrixAndProj. See IGPUParticles in rococo.renderer.h
		virtual void RenderGPUParticles(IGBuffers* G, const Matrix4x4& worldToScreen) = 0;
	};

	ID_TEXTURE GeneratePermuationTexture(IRAL& ral);
	ID_TEXTURE GenerateGradientTexture(IRAL& ral);
}