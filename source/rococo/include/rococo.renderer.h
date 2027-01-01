// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once
#ifndef ROCOCO_RENDERER_H
# define ROCOCO_RENDERER_H

#include <rococo.SI.h>
#include <rococo.api.h>
#include <rococo.maths.h>
//#include <rococo.io.h>
#include <rococo.meshes.h>
#include <rococo.renderer.types.h>
#include <rococo.cloth.gpu.h>

#ifndef RENDERER_API
# define RENDERER_API ROCOCO_API_IMPORT
#endif

#ifndef ROCOCO_GRAPHICS_API
# define ROCOCO_GRAPHICS_API ROCOCO_API_IMPORT
#endif

namespace Rococo
{
	DECLARE_ROCOCO_INTERFACE IMathsVisitor;
	DECLARE_ROCOCO_INTERFACE IMathsVenue;

	namespace Windows
	{
		DECLARE_ROCOCO_INTERFACE IWindow;
	}

	namespace Imaging
	{
		DECLARE_ROCOCO_INTERFACE IImageLoadEvents;
	}
}

namespace Rococo::RAL
{
	DECLARE_ROCOCO_INTERFACE IRAL;
	DECLARE_ROCOCO_INTERFACE IPipeline;
	DECLARE_ROCOCO_INTERFACE IRenderTarget;
	DECLARE_ROCOCO_INTERFACE IRenderTargetSupervisor;
	DECLARE_ROCOCO_INTERFACE IGBuffers;
	struct RALMeshBuffer;
	struct RALMeshSection;
}

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderTargetSnapshots;
	enum class TextureFormat : uint32;

	namespace Textures
	{
		DECLARE_ROCOCO_INTERFACE ISprite;
	}

	ROCOCO_INTERFACE IWindowEventHandler
	{
		virtual void OnPostResize(bool isFullscreen, Vec2i span) = 0;
	};

	ROCOCO_INTERFACE IMaterialPalette
	{
		virtual bool TryGetMaterial(BodyComponentMatClass name, MaterialVertexData & vd) const = 0;
	};

	// A mapping between interface names and the class names that implement them
	// For example 'refShaderModel' might map to 'ShaderModel16Samples' for high quality soft shadows
	ROCOCO_INTERFACE IShaderOptions
	{
		virtual size_t NumberOfOptions() const = 0;

		// Retrieve the options. Do not cache the pointers, consume them before significant API calls that may change the options
		virtual void GetOption(size_t index, OUT cstr& interfaceName, OUT cstr& className) = 0;
	};

	enum class VertexElementFormat : uint32
	{
		// One 32-bit float
		Float1,

		// Two 32-bit floats
		Float2,

		// Three 32-bit floats
		Float3,

		// Four 32-bit floats
		Float4,

		// 32-bit rgba colour value with four unsigned 8-bit components
		RGBA8U,

		// Four unsigned 16-bit integers, read by shaders as uint4. Used for bone indices
		UInt16x4,

		// Four unsigned 16-bit normalized integers, read by shaders as float4 with each component in the range 0 to 1. Used for bone weights
		UNorm16x4,

		// Three unsigned 32-bit integers, read by shaders as uint3. Used for Phong control-point indices
		UInt32x3
	};

	struct VertexElement
	{
		cstr semanticName;
		uint32 semanticIndex;
		VertexElementFormat format;
		uint32 slot;
	};

	ROCOCO_INTERFACE IShaders
	{
		virtual ID_GEOMETRY_SHADER CreateGeometryShader(cstr pingPath) = 0;
		// Create a vertex shader based on the vertex element description. The terminating element must have SemanticName of null
		virtual ID_VERTEX_SHADER CreateVertexShader(cstr pingPath, const VertexElement* elements) = 0;
		virtual ID_VERTEX_SHADER CreateObjectVertexShader(cstr pingPath) = 0;
		virtual ID_VERTEX_SHADER CreateParticleVertexShader(cstr pingPath) = 0;
		virtual ID_PIXEL_SHADER CreatePixelShader(cstr pingPath) = 0;
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual void UpdatePixelShader(cstr pingPath) = 0;
		virtual void UpdateVertexShader(cstr pingPath) = 0;
		virtual bool UseGeometryShader(ID_GEOMETRY_SHADER gid) = 0;
		virtual bool UseShaders(ID_VERTEX_SHADER vid, ID_PIXEL_SHADER pid) = 0;
	};

	ROCOCO_INTERFACE IMeshes
	{
		virtual void ClearMeshes() = 0;
		virtual ID_SYS_MESH CreateSkyMesh(const SkyVertex* vertices, uint32 nVertices) = 0;
		virtual ID_SYS_MESH CreateTriangleMesh(const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) = 0;
		virtual void DeleteMesh(ID_SYS_MESH id) = 0;
		virtual void GetMeshDesc(char desc[256], ID_SYS_MESH id) = 0;
		virtual void SetShadowCasting(ID_SYS_MESH id, boolean32 isActive) = 0;
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual void UpdateMesh(ID_SYS_MESH id, const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) = 0;
		virtual RAL::RALMeshBuffer& GetBuffer(ID_SYS_MESH id) = 0;

		// Divides a triangle mesh into sections that are drawn with their own pixel shaders and textures. The sections are copied. Only the sections are drawn, so vertices outside them are not.
		// Throws if a section is not a whole number of triangles within the mesh. Zero sections draws the whole mesh again. UpdateMesh and DeleteMesh remove the sections, as the vertices they refer to are gone
		virtual void SetMeshSections(ID_SYS_MESH id, const RAL::RALMeshSection* sections, uint32 nSections) = 0;

		// Rewrites the positions and normals of the vertices of the mesh, keeping their uvs, materials, bone weights and the sections. For a mesh edited every frame, such as a face being sculpted:
		// the first call moves the mesh to a dynamic vertex buffer, with a CPU copy of its vertices, and every call after is a map and a copy rather than a new buffer.
		// nVertices must be the vertex count of the mesh. Throws if it is not, or the mesh has no vertices. UpdateMesh, DeleteMesh and ClearMeshes drop the dynamic buffer and its copy
		virtual void UpdateDynamicPositionsAndNormals(ID_SYS_MESH id, const Vec3* positions, const Vec3* normals, uint32 nVertices) = 0;

		// Attaches static per-vertex Phong tessellation coordinates (vertex stream 1) to the mesh. nVertices must match the mesh vertex count.
		// Passing null or 0 detaches it. UpdateMesh, DeleteMesh and ClearMeshes drop it
		virtual void SetPhongSamples(ID_SYS_MESH id, const PhongSampleVertex* samples, uint32 nVertices) = 0;

		// Uploads per-frame Phong control points to a dynamic structured buffer owned by the mesh, bound to TXUNIT_PHONG_CONTROL_POINTS (t30) in the VS.
		// Reallocates the GPU buffer only when nControlPoints grows. UpdateMesh, DeleteMesh and ClearMeshes drop it
		virtual void UpdatePhongControlPoints(ID_SYS_MESH id, const PhongControlPoint* controlPoints, uint32 nControlPoints) = 0;
	};

	ROCOCO_INTERFACE ICubeTextures
	{
		virtual ID_CUBE_TEXTURE CreateCubeTexture(cstr path, cstr extension) = 0;
		virtual ID_CUBE_TEXTURE CreateSkyboxCubeIdFromMaterialArrayIndices(int32 XMaxFace, int32 XMinFace, int32 YMaxFace, int32 YMinFace, int32 ZMaxFace, int32 ZMinFace) = 0;
	};

	DECLARE_ROCOCO_INTERFACE ITextureManager;
	
	ROCOCO_INTERFACE IRendererMetrics
	{
		virtual void GetGuiMetrics(GuiMetrics & metrics) const = 0;
	};

	ROCOCO_INTERFACE IHQFontResource
	{
		virtual ID_FONT CreateOSFont(Fonts::IArrayFontSet & glyphs, const Fonts::FontSpec & spec) = 0;
		virtual Vec2i EvalSpan(ID_FONT id, const fstring& text) const = 0;

		// Adds the code points of the UTF-8 text that the font lacks to its glyph set, so they render as themselves rather than as the default glyph.
		// Adding glyphs rebuilds the font, which invalidates references from GetFontMetrics, so call it before taking them. A font holds a limited number of glyphs,
		// and code points beyond the limit keep the default glyph
		virtual void EnsureGlyphs(ID_FONT id, const fstring& text) = 0;

		virtual const Fonts::ArrayFontMetrics& GetFontMetrics(ID_FONT idFont) const = 0;
		virtual ID_FONT FindBestSmallerFont(ID_FONT idFont) const = 0;
		virtual ID_FONT FindSmallestFont() const = 0;
		virtual void SetZoomLevel(float zoomLevel) = 0;
	};

	ROCOCO_INTERFACE IGuiResources
	{
		virtual const Fonts::ArrayFontMetrics & GetFontMetrics(ID_FONT idFont) const = 0;
		virtual Textures::IBitmapArrayBuilder& SpriteBuilder() = 0;
		virtual Fonts::IFont& FontMetrics() = 0;
		virtual IHQFontResource& HQFontsResources() = 0;
		virtual void SetCursorBitmap(IdSprite spriteId, Vec2i hotspotOffset) = 0;
		virtual void SetSysCursor(EWindowCursor id) = 0;
		virtual ITextureManager& Textures() = 0;
	};

	struct MaterialTextureArrayBuilderArgs
	{
		IBuffer& buffer;
		cstr name;
	};

	ROCOCO_INTERFACE IMaterialTextureArrayBuilder
	{
		// return the number of material def files in the builder
		virtual size_t Count() const = 0;

		// Return the syspath of the material def file
		virtual cstr GetMaterialDef(size_t index) const = 0;
	};

	ROCOCO_INTERFACE IMaterials
	{
		virtual void GetMaterialArrayMetrics(MaterialArrayMetrics & metrics) const = 0;
		virtual TextureSliceId GetMaterialColourTextureIndex(MaterialId id) const = 0;
		virtual TextureSliceId GetMaterialNormalTextureIndex(MaterialId id) const = 0;
		virtual MaterialId GetMaterialId(cstr name) const = 0;
		virtual cstr GetMaterialTextureName(MaterialId id) const = 0;
		virtual bool IsDefined(MaterialId id) const = 0;
		virtual void LoadMaterialTextureFile(cstr pingPath) = 0;
		virtual void ForEachMaterial(Rococo::Function<void(MaterialId id)> lambda) = 0;
		virtual void ClearMaterials() = 0;
		virtual void CommitMaterials() = 0;
	};

	ROCOCO_INTERFACE IGuiRenderContext // Provides draw calls - do not cache
	{
		virtual void AddTriangle(const GuiVertex triangle[3]) = 0;
		virtual void DrawCustomTexturedMesh(const GuiRect& absRect, ID_TEXTURE id, cstr pixelShader, const GuiVertex* vertices, size_t nCount) = 0;
		virtual void FlushLayer() = 0;
		virtual Vec2i EvalSpan(const Vec2i& pos, Fonts::IDrawTextJob& job, const GuiRect* clipRect = nullptr) = 0;
		virtual Rococo::Graphics::Textures::ISprite* FindSprite(IdSprite id) const = 0;
		virtual void RenderText(const Vec2i& pos, Fonts::IDrawTextJob& job, const GuiRect* clipRect = nullptr) = 0;		
		virtual void SetGuiShader(cstr pixelShader) = 0;
		virtual void SetNormalBitmapRendering() = 0;
		virtual void SetVolatileBitmapRendering(ID_VOLATILE_BITMAP bitmapId) = 0;
		virtual void SetScissorRect(const Rococo::GuiRect& rect) = 0;
		virtual void ClearScissorRect() = 0;
		virtual GuiScale GetGuiScale() const = 0;
		

		// Renders high quality text. To compute span without rendering, pass evaluateSpanOnly as true
		enum EMode { RENDER, EVALUATE_SPAN_ONLY, };
		virtual void RenderHQText(ID_FONT id, Fonts::IHQTextJob& job, EMode mode, const GuiRect& clipRect) = 0;

		virtual IMaterials& Materials() = 0;
		virtual IGuiResources& Resources() = 0;
		virtual IRendererMetrics& Renderer() = 0;
	};

	ROCOCO_INTERFACE IParticles
	{
		virtual void AddFog(const ParticleVertex & p) = 0;
		void virtual AddPlasma(const ParticleVertex& p) = 0;
		void virtual ClearPlasma() = 0;
		void virtual ClearFog() = 0;
	};

	ROCOCO_INTERFACE IParticlesSupervisor: IParticles
	{
		virtual void RenderFogWithAmbient() = 0;
		virtual void RenderFogWithSpotlight() = 0;
		virtual void RenderPlasma() = 0;
		virtual void DrawParticles(const ParticleVertex* particles, size_t nParticles, ID_PIXEL_SHADER psID, ID_VERTEX_SHADER vsID, ID_GEOMETRY_SHADER gsID) = 0;
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IGui3D
	{
		virtual void Add3DGuiTriangles(const VertexTriangle * first, const VertexTriangle * last) = 0;
		virtual void Clear3DGuiTriangles() = 0;
	};

	ROCOCO_INTERFACE IGui3DSupervisor : IGui3D
	{
		virtual void Free() = 0;
		virtual void Render3DGui() = 0;
	};

	ROCOCO_INTERFACE IRenderContext // Provides draw calls - do not cache
	{
		virtual IGui3D & Gui3D() = 0;
		virtual void Draw(ID_SYS_MESH id, const ObjectInstance* instance, uint32 nInstances) = 0;
		virtual IRenderer& Renderer() = 0;

		// Uploads the skinning palette used by subsequent skinned Draw(...) calls, until the next call to SetBonePalette.
		// matrices[i] is the skinning matrix of bone i: the transform from the bind pose model space to the posed model space.
		// The palette is copied to the GPU immediately, so call it directly before the Draw(...) of each skinned entity.
		// An exception is thrown if count exceeds BoneMatrices::BONE_MATRIX_CAPACITY
		virtual void SetBonePalette(const Matrix4x4* matrices, uint32 count) = 0;
	};

	ROCOCO_INTERFACE IUIOverlay
	{
	   virtual void Render(IGuiRenderContext & gc) = 0;
	};

	struct BoneMatrices
	{
		enum { BONE_MATRIX_CAPACITY = 1024 }; // This must match BONE_MATRIX_CAPACITY in mplat.types.hlsl. 1024 matrices fill the 64KB maximum size of a D3D11 constant buffer
		Matrix4x4 bones[BONE_MATRIX_CAPACITY];
	};

#pragma pack(push,4)
	struct LightConstantBuffer
	{
		Matrix4x4 worldToShadowBuffer;
		Vec4 position;
		Vec4 direction;
		Vec4 right;
		Vec4 up;
		RGBA colour = RGBA(1, 1, 1, 1);
		RGBA ambient = RGBA(0, 0, 0, 0);
		float fogConstant;
		float cosHalfFov;
		Radians fov;
		Metres nearPlane;
		Metres farPlane;
		Seconds time; // Can be used for animation 0 - ~59.99, cycles every minute
		float cutoffCosAngle; // Angle beyond which light is severely diminished, 0.5ish to 1.0
		float cutoffPower = 16.0f; // Exponent of cutoff rate. Range 1 to 16 is cool
		float attenuationRate = -0.15f; // Point lights vary as inverse square, so 0.5 ish
		boolean32 hasCone = 0;
		float shadowFudge = 1.0f; // 0 will create sharp but jags in multisampled mode, 1 will antialias jags, and > 1 add some fudge. 1.0 to 3.0 is about right for most light sources
		float OOShadowTxWidth; // 1 over shadow texture width
	};

	// Data associated with a depth-only render phase, such as shadow generation
	struct DepthRenderData 
	{
		Matrix4x4 world;
		Matrix4x4 worldToScreen;
		Vec4 eye;
		Vec4 direction;
		Vec4 right;
		Vec4 up;
		Metres nearPlane;
		Metres farPlane;
		Radians fov;
		Seconds time; // Can be used for animation 0 - ~59.99, cycles every minute
	};

	using ShadowRenderData = DepthRenderData;
#pragma pack(pop)

	ROCOCO_INTERFACE IScene2D
	{
		virtual RGBA GetClearColour() const = 0;
		virtual void OnGuiResize(Vec2i screenSpan) = 0;
		virtual void RenderGui(IGuiRenderContext& grc) = 0;
	};

	// Simple struct giving the light array and the element count
	struct Lights
	{
		// Points to an array of LightConstantBuffer elements. So lightArray[i] is the ith light-constant-buffer
		const LightConstantBuffer* lightArray;

		// The number of elements in the lightArray
		uint32 count;

		// Null, or points to count elements, descs[i] describing lightArray[i]: whether it is enabled, its model, priority and whether it may cast the shadow.
		// When null every light with a non-zero direction is an enabled legacy light that may cast the shadow, of priority -i, so lightArray[0] casts the shadow, as before there were descs
		const LightDesc* descs;
	};

	enum class EShadowCasterFilter
	{
		SkinnedCastersOnly,
		UnskinnedCastersOnly
	};

	ROCOCO_INTERFACE IScene : IScene2D
	{
		virtual void GetCamera(Matrix4x4 & camera, Matrix4x4 & world, Matrix4x4 & proj, Vec4 & eye, Vec4 & viewDir) = 0;
		virtual ID_CUBE_TEXTURE GetEnvironmentMap() const = 0;
		virtual ID_CUBE_TEXTURE GetSkyboxCubeId() const = 0;
		virtual void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) = 0; // Do not change lights from here
		virtual Lights GetLights() const = 0;	// Called prior to the shadow pass. 
		virtual void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, EShadowCasterFilter filter) = 0; // Do not change lights from here
	};

	// The app's side of the dynamic reflection cube, see IRenderer::SetReflectionSource and ReflectionCubeSettings. The renderer asks it where the cube is this frame, then has it draw the objects of each face it renders
	ROCOCO_INTERFACE IReflectionSource
	{
		// Gives the world position the faces are rendered from this frame. Return false to render no faces this frame, in which case shiny surfaces reflect the faces rendered before, if all six have been,
		// or else the sky box's cube. The origin should be clear of the objects the app draws, as a face cannot show an object around its eye. So a cube that reflects the player's face is
		// rendered from in front of the player, not from the player's eye
		virtual bool TryGetReflectionOrigin(OUT Vec3& origin) = 0;

		// Draws the objects seen in a face of the cube, as IScene::RenderObjects draws those of the view. The camera of the face is given, so the app can choose what is visible from it,
		// and the app draws the reflection's own version of its objects, such as the player's whole body, face and all, rather than the first person body. Do not change lights from here
		virtual void RenderReflectionObjects(const ReflectionFaceCamera& face, IRenderContext& rc, EShadowCasterFilter filter) = 0;
	};

	ROCOCO_INTERFACE IGuiRenderContextSupervisor : IGuiRenderContext
	{
		virtual void RenderGui(IScene & scene, const GuiMetrics & metrics) = 0;
	};

	namespace Samplers
	{
		enum class Filter : int32
		{
			Point = 0,
			Linear = 1,
			Anisotropic = 2
		};

		enum class AddressMode : int32
		{
			Border = 0,
			Mirror = 1,
			Wrap = 2,
			Clamp = 3,
			MirrorOnce = 4
		};
	}

	enum class ENVIRONMENTAL_MAP_TYPE
	{
		PROCEDURAL,
		FIXED_CUBE,
		DYNAMIC_CUBE
	};

	struct RenderOutputTargets
	{
		// When rendering to a texture the renderTarget != -1, otherwise we are rendering to the window buffers
		ID_TEXTURE renderTarget;
		ID_TEXTURE depthTarget;
	};

	enum Alignment : int32
	{
		Alignment_None = 0, 	// 0x0
		Alignment_Left = 1, 	// 0x1
		Alignment_Right = 2, 	// 0x2
		Alignment_Bottom = 4, 	// 0x4
		Alignment_Top = 8, 		// 0x8
		Alignment_Mirror = 16, 	// 0x10
		Alignment_Flip = 32, 	// 0x20
		Alignment_Clipped = 64, // 0x40
	};

	ROCOCO_GRAPHICS_API Vec2i GetTopLeftPos(const GuiRect& rect, Vec2i span, int32 alignmentFlags);
	ROCOCO_GRAPHICS_API Vec2 GetTopLeftPos(Vec2 pos, Vec2 span, int32 alignmentFlags);

	struct TextureLoadData
	{
		cstr filename;
		const uint8* pData;
		size_t nBytes;
	};

	ROCOCO_INTERFACE ITextureLoadEnumerator
	{
		virtual void ForEachElement(IEventCallback<TextureLoadData> &callback, bool readData) = 0;
	};

	struct IHQFonts;

	struct ScreenMode
	{
		int DX;
		int DY;
	};

	struct IGPUParticles;

	// Fills the emitter slots of the GPU particle system each frame, before the particles are simulated. See IGPUParticles::SetEmitterSource. Implemented by the particle system of mplat
	ROCOCO_INTERFACE IGPUParticleEmitterSource
	{
		// dt is the seconds of the step about to be simulated
		virtual void UpdateEmitters(float dt, IGPUParticles& particles) = 0;
	};

	// The GPU particle system of the renderer: a pool of particles in structured buffers that compute shaders emit, simulate and kill, through a dead list and two alive lists,
	// and that are drawn as soft camera facing billboards into the HDR target after the light cones and before the bloom, with DrawInstancedIndirect, so the CPU never reads the counts.
	// Alpha blended particles (smoke, dust) are drawn first and additive particles (fire, sparks, spells) after them, unsorted. See particles.api.hlsl and Maths::Particles
	ROCOCO_INTERFACE IGPUParticles
	{
		// Sets the capacity, enable flag and collision depth. Changing the capacity reallocates the buffers and kills every particle. Out of range values are clamped
		virtual void SetSettings(const GPUParticleSettings& settings) = 0;
		[[nodiscard]] virtual GPUParticleSettings GetSettings() const = 0;

		// Sets an emitter slot, 0 to MAX_EMITTERS - 1, and the particles it emits in this frame. Call from IGPUParticleEmitterSource::UpdateEmitters each frame for every emitter.
		// The slot keeps its physics for its particles until it is set again or cleared, so do not reuse a slot until the particles of its last emitter are dead
		virtual void SetEmitter(uint32 slot, const GPUParticleEmitter& emitter) = 0;

		// The slot emits nothing more. Its particles are simulated with its last physics until they die
		virtual void ClearEmitter(uint32 slot) = 0;

		// Sets one of the MAX_FORCE_FIELDS force fields. A radius of 0 turns it off
		virtual void SetForceField(uint32 index, const Maths::Particles::ForceField& field) = 0;

		// Kills every particle at the start of the next frame
		virtual void KillAll() = 0;

		// The source is called each frame to fill the emitter slots. Null for none
		virtual void SetEmitterSource(IGPUParticleEmitterSource* source) = 0;
	};

	// One centreline sample of a braid bundle, uploaded for the fibre vertex shader
	struct HairFibreSample
	{
		Vec3 centre;
		float radiusN;
		Vec3 normal;
		float radiusB;
		Vec3 binormal;
		float pad0;
		Vec3 tangent;
		float pad1;
	};

	// One fibre: bundle index, offset in the bundle ellipse, and per-fibre variation
	struct HairFibreDesc
	{
		uint32 bundle;
		float offsetN;
		float offsetB;
		float seed;
		float variation;
		float shade;
		float fly;
		float pad;
	};

	struct HairFibreDrawParams
	{
		uint32 sampleCount;
		uint32 lengthSegments;
		uint32 fibreCount;
		uint32 bundleCount;
		float ribbonHalfWidth; // Metres, half width of a camera-facing fibre ribbon
		float noiseMetres;
		float twistTurns;
		float flyMetres;
		Vec4 rootColour;
		Vec4 tipColour;
		Vec4 variationColour;
		float strays; // 0 to 1, amount of stray drift and flyaway lift
		float pad0;
		float pad1;
		float pad2;
		uint32 drawStart = 0; // Added to SV_VertexID. D3D11 Draw does not add StartVertexLocation to SV_VertexID, so a range start is passed here
	};

	struct HairFibreDrawStats
	{
		bool shadersTried = false;
		bool shadersReady = false;
		bool visible = false;
		uint32 drawsIssued = 0;
		uint32 verticesDrawn = 0;
		uint32 vertexCount = 0;
		bool rangesCoverAll = true; // False if the last draw's ranges did not add up to vertexCount in a pass, and everything was drawn in one call instead
	};

	// Draws braid fibres expanded on the GPU from uploaded samples and fibre records
	ROCOCO_INTERFACE IHairFibreRenderer
	{
		virtual ~IHairFibreRenderer() = default;
		virtual void Upload(const HairFibreSample* samples, int32 sampleCount, const HairFibreDesc* fibres, int32 fibreCount, const HairFibreDrawParams& params) = 0;
		virtual void SetEye(cr_vec3 viewEye) = 0; // Eye position used to draw braid fibre bundles back to front
		virtual void SetVisible(bool isVisible) = 0;
		virtual void Draw() = 0;
		virtual HairFibreDrawStats DrawStats() const = 0;
		virtual void Free() = 0;
	};

	// Capacity of the contact shadow data passed to IRenderer::BindButtonContactShadows
	enum ButtonContactShadowLimits : uint32
	{
		BUTTON_SHADOW_MAX_BUTTONS = 256,
		BUTTON_SHADOW_MAX_GROUPS = 32,
		// One header, two float4 per group (bounds and range), two float4 per button (centre and radius, normal)
		BUTTON_SHADOW_MAX_FLOAT4 = 1 + 2 * BUTTON_SHADOW_MAX_GROUPS + 2 * BUTTON_SHADOW_MAX_BUTTONS
	};

	ROCOCO_INTERFACE IRenderer : IRendererMetrics
	{
		virtual IGuiResources & GuiResources() = 0;
		virtual IMaterials& Materials() = 0;
		virtual ITextureManager& Textures() = 0;
		virtual IMeshes& Meshes() = 0;
		virtual IShaders& Shaders() = 0;
		virtual IParticles& Particles() = 0;
		// The GPU particle system. Scripts reach it through IParticleSystem, see mplat.entities.particles.cpp
		virtual IGPUParticles& GPUParticles() = 0;
		// Optional GPU compute cloth solver for Tailor::IClothPhysics; returns null when unavailable (e.g. NullRenderer)
		virtual IGPUClothSolver* GPUClothSolver() { return nullptr; }
		// Optional GPU braid fibre drawer. Null when the renderer cannot draw them
		virtual IHairFibreRenderer* HairFibres() { return nullptr; }
		virtual size_t EnumerateScreenModes(Rococo::Function<void(const ScreenMode&)> onMode) = 0;
		virtual void ExpandViewportToEntireSpan(Vec2i span) = 0;
		virtual void CaptureMouse(bool enable) = 0;
		virtual ID_TEXTURE GetWindowDepthBufferId() const = 0;
		virtual IO::IInstallation& Installation() = 0;
		virtual void RenderToBackBufferAndPresent(IScene& scene) = 0;
		// Sets the screen space ambient occlusion of the G-buffer renderer. Out of range values are clamped. See AmbientOcclusionSettings in rococo.renderer.types.h.
		// The shader option "ambientOcclusion" also sets the mode whenever its value changes: (shaders.Set "ambientOcclusion" "Off"), "On" or "Debug", in config_mplat.sxy or any script with the shader options
		virtual void SetAmbientOcclusion(const AmbientOcclusionSettings& settings) = 0;
		[[nodiscard]] virtual AmbientOcclusionSettings GetAmbientOcclusion() = 0;
		// Sets the exposure, bloom and tonemap of the G-buffer renderer, which renders the lit scene to a 16 bit float target. Out of range values are clamped. See PostProcessSettings in rococo.renderer.types.h.
		// Scripts set them through IRendererConfig: SetBloomEnabled, SetBloom, SetExposure and SetTonemap
		virtual void SetPostProcessing(const PostProcessSettings& settings) = 0;
		[[nodiscard]] virtual PostProcessSettings GetPostProcessing() = 0;
		// Sets how much the sky and environment light the scene in the G-buffer renderer, and the most lights it shades. Out of range values are clamped. See LightingSettings in rococo.renderer.types.h.
		// Scripts set them through IRendererConfig: SetSkyLighting and SetLightLimit
		virtual void SetLighting(const LightingSettings& settings) = 0;
		[[nodiscard]] virtual LightingSettings GetLighting() = 0;
		// Sets the volumetric fog and light shafts of the G-buffer renderer. Out of range values are clamped. See FogSettings in rococo.renderer.types.h.
		// Scripts set them through IRendererConfig: SetFogEnabled, SetFogDensity, SetFogScattering, SetFogQuality and SetFogLightIntensity
		virtual void SetFog(const FogSettings& settings) = 0;
		[[nodiscard]] virtual FogSettings GetFog() = 0;
		// Sets the post process anti-aliasing, FXAA or SMAA on the tonemapped colour, before the GUI. Out of range values are clamped. See AntiAliasingSettings in rococo.renderer.types.h.
		// Scripts set it through IRendererConfig: SetAntiAliasing, SetSMAAQuality and SetFXAAQuality
		virtual void SetAntiAliasing(const AntiAliasingSettings& settings) = 0;
		[[nodiscard]] virtual AntiAliasingSettings GetAntiAliasing() = 0;
		// Sets the size of the 3D render targets relative to the output (the back buffer): Full, or Half in each direction. The GUI and overlays are always drawn at the size of the output, and the 3D image
		// is upscaled bilinearly to the output before them. GetGuiMetrics, the cursor position and the span of the window are in output pixels whatever the scale. An out of range scale is taken as Full.
		// The renderer recreates the span dependent targets the next time it renders. Scripts set it through IRendererConfig: SetRenderScale. See RenderScaleSettings in rococo.renderer.types.h
		virtual void SetRenderScale(const RenderScaleSettings& settings) = 0;
		[[nodiscard]] virtual RenderScaleSettings GetRenderScale() = 0;
		// Sets the size of the shadow map, the filter of the shadows and their biases. Out of range values are clamped. See ShadowSettings in rococo.renderer.types.h.
		// Scripts set it through IRendererConfig: SetShadowQuality and SetShadowBias
		virtual void SetShadows(const ShadowSettings& settings) = 0;
		[[nodiscard]] virtual ShadowSettings GetShadows() = 0;
		// Sets the size, update rate and planes of the dynamic reflection cube of the G-buffer renderer, and turns it on or off. Out of range values are clamped. See ReflectionCubeSettings in rococo.renderer.types.h.
		// The cube is rendered only while there is a reflection source, see SetReflectionSource
		virtual void SetReflectionCube(const ReflectionCubeSettings& settings) = 0;
		[[nodiscard]] virtual ReflectionCubeSettings GetReflectionCube() = 0;
		// Sets the look of the fluid surfaces, the mesh sections drawn with FLUID_PIXEL_SHADER: their ripples, Fresnel reflection and the absorption of the light that reaches their beds.
		// Out of range values are clamped. See FluidSettings in rococo.renderer.types.h
		virtual void SetFluid(const FluidSettings& settings) = 0;
		[[nodiscard]] virtual FluidSettings GetFluid() = 0;
		// Sets the app object that places the reflection cube and draws its faces, or null for none, in which case shiny surfaces reflect the sky box's cube. The source must outlive its use, so clear it before freeing it
		virtual void SetReflectionSource(IReflectionSource* source) = 0;
		virtual void SetCursorVisibility(bool isVisible) = 0;
		virtual void SetEnvironmentMap(ID_CUBE_TEXTURE envId) = 0;

		// Switches to fullscreen mode and throws an IException on failure to reset the full screen size
		virtual void SetFullscreenMode(const ScreenMode& mode) = 0;

		virtual void SetSampler(uint32 index, Samplers::Filter, Samplers::AddressMode u, Samplers::AddressMode v, Samplers::AddressMode w, const RGBA& borderColour) = 0;
		virtual void SetSpecialAmbientShader(ID_SYS_MESH id, cstr vs, cstr ps, bool alphaBlending) = 0;
		virtual void SetSpecialSpotlightShader(ID_SYS_MESH id, cstr vs, cstr ps, bool alphaBlending) = 0;
		virtual void ShowWindowVenue(IMathsVisitor& visitor) = 0;
		virtual void ShowBorderlessFullscreenWindow() = 0;
		virtual void ShowBorderedFullscreenWindow() = 0;
		virtual void SwitchToWindowMode() = 0;
		virtual IMathsVenue* TextureVenue() = 0;
		virtual Windows::IWindow& CurrentWindow() = 0;
		virtual IMathsVenue* Venue() = 0;
		virtual bool IsFullscreen() = 0;
		virtual void SwitchToFullscreen() = 0;
		virtual void RegisterSubsystem(ISubsystemMonitor& monitor, ID_SUBSYSTEM platformId) = 0;

		// Copies render targets, such as the G-buffer, shadow map and bloom chain, into images that a debugger can show. See rococo.renderer.snapshots.h
		[[nodiscard]] virtual IRenderTargetSnapshots& Snapshots() = 0;

		// Uploads and binds button contact shadow data to the pixel shaders for the garments drawn next. count is the number of float4 values; 0 unbinds it
		virtual void BindButtonContactShadows(const Vec4* data, uint32 count) { UNUSED(data) UNUSED(count) }
		// Binds the previously uploaded contact shadow data again, for the next pass over the same scene
		virtual void RebindButtonContactShadows() {}
	};

	struct GlyphCallbackArgs
	{
		GuiRect rect;
		int32 index;
	};

	ROCOCO_GRAPHICS_API void DrawTriangleFacingLeft(IGuiRenderContext& grc, const GuiRect& container, RGBAb colour);
	ROCOCO_GRAPHICS_API void DrawTriangleFacingRight(IGuiRenderContext& grc, const GuiRect& container, RGBAb colour);
	ROCOCO_GRAPHICS_API void DrawTriangleFacingUp(IGuiRenderContext& grc, const GuiRect& container, RGBAb colour);
	ROCOCO_GRAPHICS_API void DrawTriangleFacingDown(IGuiRenderContext& grc, const GuiRect& container, RGBAb colour);

	ROCOCO_GRAPHICS_API Vec2i GetScreenCentre(const GuiMetrics& metrics);
	ROCOCO_GRAPHICS_API Vec2i RenderHorizontalCentredText(IGuiRenderContext& gr, cstr txt, RGBAb colour, int fontSize, const Vec2i& topMiddle);
	ROCOCO_GRAPHICS_API Vec2i RenderVerticalCentredTextWithCallback(IGuiRenderContext& gr, int32 cursorPos, IEventCallback<GlyphCallbackArgs>& cb, cstr txt, RGBAb colour, int fontSize, const Vec2i& topMiddle, const GuiRect& clipRect);
	ROCOCO_GRAPHICS_API Vec2i RenderVerticalCentredText(IGuiRenderContext& grc, cstr text, RGBAb colour, int fontSize, const Vec2i& middleLeft, const GuiRect* clipRect = nullptr);
	ROCOCO_GRAPHICS_API Vec2i RenderTopLeftAlignedText(IGuiRenderContext& grc, cstr text, RGBAb colour, int fontSize, const Vec2i& topLeft);
	ROCOCO_GRAPHICS_API Vec2i RenderTopRightAlignedText(IGuiRenderContext& grc, cstr text, RGBAb colour, int fontSize, const Vec2i& topRight);
	ROCOCO_GRAPHICS_API Vec2i RenderRightAlignedText(IGuiRenderContext& grc, cstr text, RGBAb colour, int fontSize, const GuiRect& rect);
	ROCOCO_GRAPHICS_API void EvalTextSpan(IGuiRenderContext& g, const fstring& text, int32 fontIndex, Vec2& pixelSpan);
	ROCOCO_GRAPHICS_API void DrawRectangle(IGuiRenderContext& grc, const GuiRect& grect, RGBAb diag, RGBAb backdiag);
	ROCOCO_GRAPHICS_API void DrawRoundedRectangle(IGuiRenderContext& grc, const GuiRect& rect, RGBAb colour, int cornerRadius);
	ROCOCO_GRAPHICS_API void DrawRoundedEdge(IGuiRenderContext& grc, const GuiRect& rect, RGBAb colour, int cornerRadius);
	ROCOCO_GRAPHICS_API void DrawBorderAround(IGuiRenderContext& grc, const GuiRect& rect, const Vec2i& width, RGBAb bottomLeftColour, RGBAb topRightColour);
	ROCOCO_GRAPHICS_API void DrawLine(IGuiRenderContext& grc, int pixelthickness, Vec2i start, Vec2i end, RGBAb colour);
	ROCOCO_GRAPHICS_API void RenderCentred(IGuiRenderContext& grc, ID_FONT fontId, const GuiRect& rect, cstr text, RGBAb colour);

	struct GlyphContext
	{
		GuiRect outputRect;
		uint32 unicode;
		int32 byteOffset = 0; // Offset of the first byte of the code point in the UTF-8 text, so a caret held as a byte offset can be matched to its glyph
	};

	// Renders null terminated UTF-8 text. The glyph callback receives one event per code point
	ROCOCO_GRAPHICS_API GuiRect RenderHQText(const GuiRect& clipRect, int32 alignment, IGuiRenderContext& grc, ID_FONT fontId, cstr text, RGBAb colour, Vec2i spacing, IEventCallback<GlyphContext>* glyphCallback = nullptr, int dxShift = 0);

	// Renders the [text.length] bytes of UTF-8 text, which need not be null terminated. The glyph callback receives one event per code point
	ROCOCO_GRAPHICS_API GuiRect RenderHQText(const GuiRect& clipRect, int32 alignment, IGuiRenderContext& grc, ID_FONT fontId, const fstring& text, RGBAb colour, Vec2i spacing, IEventCallback<GlyphContext>* glyphCallback = nullptr, int dxShift = 0);
	ROCOCO_GRAPHICS_API Vec2 RenderHQText_LeftAligned_VCentre(IGuiRenderContext& grc, ID_FONT fontId, const GuiRect& rect, cstr text, RGBAb colour);
	ROCOCO_GRAPHICS_API Vec2 RenderHQText_CentreAligned(IGuiRenderContext& grc, ID_FONT fontId, const GuiRect& rect, cstr text, RGBAb colour);
	ROCOCO_GRAPHICS_API Vec2 RenderHQText_LeftAligned_VCentre_WithCaret(IGuiRenderContext& grc, ID_FONT fontId, const GuiRect& rect, cstr text, RGBAb colour, int caretPos);
	ROCOCO_GRAPHICS_API Vec2 RenderHQParagraph(IGuiRenderContext& grc, ID_FONT fontId, const GuiRect& rect, cstr text, RGBAb colour);
	
	struct alignas(16) StackSpaceGraphics
	{
		char opaque[256];
	};

	ROCOCO_GRAPHICS_API Fonts::IDrawTextJob& CreateHorizontalCentredText(StackSpaceGraphics& ss, int fontIndex, cstr text, RGBAb _colour);
	ROCOCO_GRAPHICS_API Fonts::IDrawTextJob& CreateLeftAlignedText(StackSpaceGraphics& ss, const GuiRect& targetRect, int retzone, int hypzone, int fontHeight, int fontIndex, cstr text, RGBAb colour);
	ROCOCO_GRAPHICS_API float GetAspectRatio(const IRenderer& renderer);
	ROCOCO_GRAPHICS_API void DrawClippedText(IGuiRenderContext& g, const Rococo::GuiRectf& rect, int32 alignmentFlags, const fstring& text, int32 fontIndex, RGBAb colour, const Rococo::GuiRectf& clipRect);
	ROCOCO_GRAPHICS_API void DrawTextWithCaret(IGuiRenderContext& g, const Rococo::GuiRectf& rect, int32 alignmentFlags, const fstring& text, int32 fontIndex, RGBAb colour, const Rococo::GuiRectf& clipRect, int32 caretPos);
	ROCOCO_GRAPHICS_API void DrawLeftAligned(IGuiRenderContext& g, const Rococo::GuiRectf& rect, const fstring& text, int32 fontIndex, int32 fontHeight, RGBAb colour, float32 softRightEdge, float32 hardRightEdge);
	ROCOCO_GRAPHICS_API void DrawText(IGuiRenderContext& g, const GuiRectf& rect, int32 alignmentFlags, const fstring& text, int32 fontIndex, RGBAb colour);
	ROCOCO_GRAPHICS_API void DrawTexture(IGuiRenderContext& grc, ID_TEXTURE id, const GuiRect& absRect);
	ROCOCO_MISC_UTILS_API void RenderBitmap_ShrinkAndPreserveAspectRatio(IGuiRenderContext& rc, MaterialId id, const GuiRect& absRect);
	ROCOCO_MISC_UTILS_API void StretchBitmap(IGuiRenderContext& rc, const Textures::ISprite& sprite, const GuiRect& absRect);
	ROCOCO_MISC_UTILS_API void StretchBitmap(IGuiRenderContext& rc, ID_VOLATILE_BITMAP bitmapId, const GuiRect& absRect);
	ROCOCO_MISC_UTILS_API void DrawSprite(const Vec2i& topLeft, const Textures::ISprite& sprite, IGuiRenderContext& gc);
	ROCOCO_MISC_UTILS_API void DrawSpriteCentred(const GuiRect& rect, const Textures::ISprite& sprite, IGuiRenderContext& gc);
}// Rococo::Graphics

namespace Rococo
{
	struct KeyboardEventEx;

	ROCOCO_INTERFACE IApp
	{
		virtual void Free() = 0;
		virtual void OnCreate() = 0;
		virtual auto OnFrameUpdated(const IUltraClock& clock)->uint32 = 0; // returns number of ms to sleep per frame as hint
		virtual void OnKeyboardEvent(const KeyboardEventEx& k) = 0;
		virtual void OnMouseEvent(const MouseEvent& me) = 0;
	};
}

#endif