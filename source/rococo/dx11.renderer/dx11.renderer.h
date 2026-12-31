#pragma once

#include <rococo.api.h>

#ifndef ROCOCO_DX_API
# define ROCOCO_DX_API ROCOCO_API_IMPORT
#endif

#define WIN32_LEAN_AND_MEAN             // Exclude rarely-used stuff from Windows headers
#include <Rococo.target.h>

#define NOMINMAX
#include <Windows.h>

#include <Rococo.window.h>
#include <rococo.strings.h>
#include <rococo.textures.h>
#include <d3d11.h>
#include "rococo.dx11.api.h"
#include "dx11.debug.names.h"
#include "rococo.renderer.h"
#include "rococo.fonts.h"
#include "rococo.functional.h"
#include "rococo.dds.h"
#include <rococo.renderer.textures.h>
#include <rococo.renderer.snapshots.h>
#include <RAL/RAL.h>

namespace Rococo::RAL
{
	struct IRAL;
	struct IPipeline;
}

namespace Rococo::DX11
{
	ROCOCO_INTERFACE IDX11TextureLoader
	{
		virtual TextureBind LoadAlphaBitmap(cstr resourceName) = 0;
		virtual TextureBind LoadColourBitmap(cstr resourceName) = 0;
		virtual void LoadColourBitmapIntoAddress(cstr resourceName, IColourBitmapLoadEvent& onLoad) = 0;

		// Loads a .dds file into an immutable texture with the format and mips of the file. The bind holds one reference to the texture and one to the shader view
		virtual TextureBind LoadImmutableDDS(cstr resourceName) = 0;
	};

	struct IDX11Shaders;
	struct IDX11WindowBacking;
	struct IDX11TextureManager;

	struct RenderTarget
	{
		ID3D11RenderTargetView* renderTargetView;
		ID3D11DepthStencilView* depthView;
	};

	ROCOCO_INTERFACE IDX11RenderTarget
	{
		virtual RenderTarget GetRenderTarget(ID_TEXTURE depthId, ID_TEXTURE colourBufferId) = 0;
	};

	ROCOCO_INTERFACE IDX11ResourceLoader: Rococo::Graphics::Textures::ICompressedResourceLoader
	{
		virtual IDX11Shaders& DX11Shaders() = 0;
		virtual void LoadTextFile(cstr pingPath, Rococo::Function<void(const fstring& text)> callback) = 0;
		virtual IO::IInstallation& Installation() = 0;
	};

	ROCOCO_INTERFACE IDX11BitmapArray : public Rococo::Graphics::Textures::IBitmapArray
	{
		virtual void Free() = 0;
		virtual void GenMipMaps() = 0;
		virtual void Resize(size_t nElements) = 0;
		virtual int32 Height() const = 0;
		virtual int32 Width() const = 0;
		virtual ID3D11ShaderResourceView* View() = 0;
		virtual DX11::TextureBind& Binding() = 0;
		virtual void SetActiveDC(ID3D11DeviceContext* dc) = 0;
	};

	IDX11BitmapArray* CreateDX11BitmapArray(ID3D11Device& device, ID3D11DeviceContext& activeDC, bool genMipMaps, cstr debugName);
	IDX11BitmapArray* LoadAlphaBitmapArray(ID3D11Device& device, Vec2i span, int32 nElements, Rococo::Graphics::ITextureLoadEnumerator& enumerator, ID3D11DeviceContext& activeDC, bool genMipMaps, cstr debugName);

	ROCOCO_INTERFACE IDX11FontRenderer
	{
		virtual void AddTriangle(const Rococo::Graphics::GuiVertex triangle[3]) = 0;
		virtual void FlushLayer() = 0;
		virtual bool ApplyGuiShader() = 0;
		virtual bool ApplyHQFontsShader() = 0;
	};

	ROCOCO_INTERFACE IDX11HQFontResource : public Rococo::Graphics::IHQFontResource
	{
		virtual void Free() = 0;		
		virtual void RenderHQText(ID_FONT id, Rococo::Graphics::Fonts::IHQTextJob& job, Rococo::Graphics::IGuiRenderContext::EMode mode, ID3D11DeviceContext& dc, const GuiRect& clipRect) = 0;
	};

	IDX11HQFontResource* CreateDX11HQFonts(IDX11FontRenderer& renderer, ID3D11Device& device, ID3D11DeviceContext& dc);

	ROCOCO_INTERFACE IDX11CubeTextures
	{
		virtual ID_CUBE_TEXTURE CreateCubeTexture(IDX11TextureLoader& textureLoader, cstr path, cstr extension) = 0;
		virtual void Free() = 0;
		virtual ID3D11ShaderResourceView* GetShaderView(ID_CUBE_TEXTURE id) = 0;
		virtual ID_CUBE_TEXTURE CreateCubeTextureFromMaterialArray(int32 XMaxFace, int32 XMinFace, int32 YMaxFace, int32 YMinFace, int32 ZMaxFace, int32 ZMinFace, IDX11BitmapArray& materialArray) = 0;

		// Gives a cube texture and its shader view an id. The cube textures own both from then on, and release them when freed, or by ReleaseCubeTexture
		virtual ID_CUBE_TEXTURE AddCubeTexture(ID3D11Texture2D* texture, ID3D11ShaderResourceView* shaderView) = 0;

		// Releases the texture and shader view of a cube texture. The id then has no shader view. Ids that are not of a cube texture are ignored
		virtual void ReleaseCubeTexture(ID_CUBE_TEXTURE id) = 0;
	};

	IDX11CubeTextures* CreateCubeTextureManager(ID3D11Device& device, ID3D11DeviceContext& dc);

	ROCOCO_INTERFACE IDX11Gui: public Rococo::Graphics::IGuiRenderContextSupervisor
	{
		virtual bool ApplyGuiShader() = 0;
		virtual bool ApplyHQFontsShader() = 0;
		virtual bool ApplyGuiShader(ID_PIXEL_SHADER idGuiOverrideShader) = 0;
		virtual void AssignShaderResourcesToDC(Graphics::MaterialId id) = 0;
		virtual void DrawCursor(const Rococo::Graphics::GuiMetrics& metrics) = 0;
		virtual void DrawCustomTexturedMesh(const GuiRect& absRect, ID_TEXTURE id, cstr pixelShaderPingPath, const Rococo::Graphics::GuiVertex* vertices, size_t nCount) = 0;
		virtual void DrawGlyph(cr_vec2 uvTopLeft, cr_vec2 uvBottomRight, cr_vec2 posTopLeft, cr_vec2 posBottomRight, Rococo::Graphics::Fonts::FontColour fcolour) = 0;
		virtual void Free() = 0;	
		virtual void RenderText(const Vec2i& pos, Rococo::Graphics::Fonts::IDrawTextJob& job, const GuiRect* clipRect) = 0;
		virtual void SetCursorBitmap(Rococo::Graphics::IdSprite spriteId, Vec2i hotspotOffset) = 0;
		virtual void SetSysCursor(Rococo::Graphics::EWindowCursor id) = 0;
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual void RegisterSubsystem(ISubsystemMonitor& monitor, ID_SUBSYSTEM parentId) = 0;

		virtual Rococo::Graphics::Fonts::IFont& FontMetrics() = 0;
		virtual IDX11FontRenderer& FontRenderer() = 0;
		virtual Rococo::Graphics::IGuiResources& Resources() = 0;
		virtual Rococo::Graphics::Textures::IBitmapArrayBuilder& SpriteBuilder() = 0;
		virtual ID3D11ShaderResourceView* SpriteView() = 0;

	};

	D3D11_TEXTURE_ADDRESS_MODE From(Rococo::Graphics::Samplers::AddressMode mode);

	ID3D11SamplerState* GetSampler(ID3D11Device& device, Rococo::Graphics::Samplers::Filter filter, Rococo::Graphics::Samplers::AddressMode u, Rococo::Graphics::Samplers::AddressMode v, Rococo::Graphics::Samplers::AddressMode w, const RGBA& borderColour);

	void GetTextureDesc(Rococo::Graphics::TextureDesc& desc, ID3D11Texture2D& texture);
	void ShowVenueForDevice(IMathsVisitor& visitor, ID3D11Device& device);
	TextureBind CreateDepthTarget(ID3D11Device& device, int32 width, int32 height, cstr debugName);
	TextureBind CreateRenderTarget(ID3D11Device& device, int32 width, int32 height, Rococo::Graphics::TextureFormat format, cstr debugName);

	bool PrepareDepthRenderFromLight(const Rococo::Graphics::LightConstantBuffer& light, Rococo::Graphics::DepthRenderData& drd);

	ROCOCO_INTERFACE IDX11Materials: Rococo::Graphics::IMaterials
	{
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual IDX11BitmapArray& GetTextureColourArrayForMaterial(Graphics::MaterialId id) = 0;
		virtual IDX11BitmapArray& GetTextureNormalArrayForMaterial(Graphics::MaterialId id) = 0;

		// The texture array of the materials' ORM maps (R = ambient occlusion, G = roughness, B = metallic, linear), bound to TXUNIT_MATERIALS_ORM. Null if no material has an ORM map
		[[nodiscard]] virtual ID3D11ShaderResourceView* OrmArrayView() = 0;

		// The lookup from colour slice to ORM slice + 1, 0 for a material without an ORM map, bound to TXUNIT_MATERIALS_ORM_SLOTS. Null if no material has an ORM map,
		// in which case the shaders read 0 from the unbound slot and use no ORM map
		[[nodiscard]] virtual ID3D11ShaderResourceView* OrmLookupView() = 0;
	};

	ROCOCO_INTERFACE IDX11MaterialsSupervisor : IDX11Materials
	{
		virtual void Free() = 0;
	};

	IDX11MaterialsSupervisor* CreateMaterials(IO::IInstallation& installation, ID3D11Device& device, ID3D11DeviceContext& dc);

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

	class TextureLoader : public IDX11TextureLoader
	{
		IO::IInstallation& installation;
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		IExpandingBuffer& scratchBuffer;
		AutoFree<IDDSLoaderSupervisor> ddsLoader;

	public:
		TextureLoader(IO::IInstallation& installation, ID3D11Device& device, ID3D11DeviceContext& _dc, IExpandingBuffer& _scratchBuffer);
		TextureBind LoadAlphaBitmap(cstr resourceName);
		TextureBind LoadColourBitmap(cstr resourceName);
		TextureBind LoadDDSColourBitmap(cstr resourceName);
		TextureBind LoadImmutableDDS(cstr resourceName);
		ID3D11Texture2D* LoadColourBitmapDirect(cstr resourceName);
		void LoadColourBitmapIntoAddress(cstr resourceName, IColourBitmapLoadEvent& onLoad);
	};

	ROCOCO_INTERFACE IDX11Renderer : Rococo::Graphics::IRenderer
	{
		virtual ID3D11RenderTargetView* BackBuffer() = 0;
		virtual void OnWindowResized(IDX11WindowBacking& window, Vec2i span) = 0;
		virtual void SetWindowBacking(IDX11WindowBacking* windowBacking) = 0;
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IDX11SpecialResources
	{
		virtual ID3D11RenderTargetView * BackBuffer() = 0;
	};

	ROCOCO_INTERFACE IDX11TextureManager: Rococo::Graphics::ITextureManager
	{
		virtual void Free() = 0;
		virtual ID3D11ShaderResourceView* GetShaderView(ID_CUBE_TEXTURE id) = 0;

		// Returns the texture bound to the given id. If out of bounds, throws an exception
		[[nodiscard]] virtual TextureBind& GetTexture(ID_TEXTURE id) = 0;

		[[nodiscard]] virtual IDX11TextureLoader& Loader() = 0;
		[[nodiscard]] virtual IDX11Materials& Materials() = 0;
		[[nodiscard]] virtual IDX11CubeTextures& DX11CubeTextures() = 0;
		[[nodiscard]] virtual ID3D11Texture2D* GetVolatileBitmap(ID_VOLATILE_BITMAP id) = 0;

		// Calls back with the name and texture of each render and depth target that has a texture: the dynamic targets, such as those of the G-buffer, and the named targets, such as the shadow map. The textures are valid during the callback only
		virtual void ForEachSnapshotSource(Rococo::Function<void(cstr name, ID3D11Texture2D& texture)> onSource) = 0;

		// Makes a texture of the 8 bit colour pixels the image of the volatile bitmap with the given name, replacing any image it had, and returns the bitmap. Begin the name with #, so that it is not taken for a file
		virtual ID_VOLATILE_BITMAP SetVolatileBitmapPixels(cstr name, const RGBAb* pixels, Vec2i span) = 0;
	};

	IDX11TextureManager* CreateTextureManager(IO::IInstallation& installation, ID3D11Device& device, ID3D11DeviceContext& dc, IDX11SpecialResources& specialResources);

	ROCOCO_INTERFACE IDX11SnapshotsSupervisor : Rococo::Graphics::IRenderTargetSnapshots
	{
		virtual void Free() = 0;
	};

	// The render target snapshots of the DX11 renderer, see dx11.snapshots.cpp
	IDX11SnapshotsSupervisor* CreateSnapshots(ID3D11Device& device, ID3D11DeviceContext& dc, IDX11TextureManager& textures);

	ROCOCO_INTERFACE IDX11Meshes: public Rococo::Graphics::IMeshes
	{
		virtual void Free() = 0;
	};

	IDX11Meshes* CreateMeshManager(ID3D11Device& device, ID3D11DeviceContext& dc);

	ROCOCO_INTERFACE IDX11Shaders : Rococo::Graphics::IShaders
	{
		virtual ID_VERTEX_SHADER CreateVertexShader(cstr pingPath, const D3D11_INPUT_ELEMENT_DESC* vertexDesc, UINT nElements) = 0;
		virtual void Free() = 0;
	};

	IDX11Shaders* CreateShaderManager(IO::IInstallation& installation, Rococo::Graphics::IShaderOptions& shaderOptions, ID3D11Device& device, ID3D11DeviceContext& dc);

	ROCOCO_INTERFACE IDX11Pipeline
	{
		virtual void Free() = 0;
		virtual void RegisterSubsystem(ISubsystemMonitor& monitor, ID_SUBSYSTEM parentId) = 0;
		virtual void SetSamplerDefaults(uint32 index, Rococo::Graphics::Samplers::Filter filter, Rococo::Graphics::Samplers::AddressMode u, Rococo::Graphics::Samplers::AddressMode v, Rococo::Graphics::Samplers::AddressMode w, const RGBA& borderColour) = 0;
		virtual void SetBonePalette(const Matrix4x4* matrices, uint32 count) = 0;
		virtual void ShowVenue(IMathsVisitor& visitor) = 0;
		virtual Rococo::Graphics::IGuiResources& GuiResources() = 0;
		virtual Rococo::Graphics::IGui3D& Gui3D() = 0;
		virtual RAL::IPipeline& RALPipeline() = 0;
	};

	struct RenderBundle
	{
		IO::IInstallation& installation;
		Rococo::Graphics::IRendererMetrics& metrics;
		IDX11ResourceLoader& resourceLoader;
		IDX11Shaders& shaders;
		IDX11TextureManager& textures;
		IDX11Meshes& meshes;
		IDX11Renderer& renderer;
		Rococo::Graphics::IRenderContext& rc;
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		IDX11ResourceLoader& loader;
		Rococo::RAL::IRAL& RAL;
	};

	// The GPU particle system, see dx11.gpu.particles.cpp
	ROCOCO_INTERFACE IDX11GPUParticles : Rococo::Graphics::IGPUParticles
	{
		// Emits, simulates and draws the particles into the bound render target, with the bound depth buffer. G gives the G-buffer for soft particles and collisions, or null if there is none.
		// worldToScreen is the matrix of the global state
		virtual void Render(RAL::IGBuffers* G, const Matrix4x4& worldToScreen) = 0;
		virtual void Free() = 0;
	};

	IDX11GPUParticles* CreateGPUParticles(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation);

	// The GPU compute cloth solver, see dx11.gpu.cloth.cpp
	ROCOCO_INTERFACE IDX11GPUClothSolver : Rococo::Graphics::IGPUClothSolver
	{
		virtual void Free() = 0;
	};

	IDX11GPUClothSolver* CreateGPUClothSolver(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation);

	Rococo::Graphics::IHairFibreRenderer* CreateHairFibreRenderer(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation);

	IDX11Gui* CreateDX11Gui(RenderBundle& bundle);
	IDX11Pipeline* CreateDX11Pipeline(RenderBundle& bundle);

	ROCOCO_INTERFACE IDX11WindowBacking
	{
		virtual ID3D11RenderTargetView* BackBufferView() = 0;
		virtual ID_TEXTURE DepthBufferId() const = 0;
		virtual IDXGIOutput* GetOutput() = 0;
		virtual void Free() = 0;
		virtual bool IsFullscreen() = 0;
		virtual void Present() = 0;	
		virtual void ResetOutputBuffersForWindow() = 0;
		virtual Vec2i Span() const = 0;

		// Switches to fullscreen mode and throws an IException on failure to reset the full screen size
		virtual void SetFullscreenMode(const Rococo::Graphics::ScreenMode& mode) = 0;

		virtual void SwitchToFullscreen() = 0;
		virtual void SwitchToWindowMode() = 0;
		virtual Windows::IWindow& Window() = 0;
	};

	IDX11WindowBacking* CreateDX11WindowBacking(Rococo::Graphics::IWindowEventHandler& eventHandler, ID3D11Device& device, ID3D11DeviceContext& dc, HWND hWnd, IDXGIFactory& factory, IDX11TextureManager& textures);

	ROCOCO_DX_API void ReportMemoryStatus();

	ROCOCO_INTERFACE IDX11IRALVertexDataBuffer : RAL::IRALVertexDataBuffer
	{
		virtual ID3D11Buffer* RawBuffer() = 0;
	};

	ROCOCO_INTERFACE IDX11IRALConstantDataBuffer : RAL::IRALConstantDataBuffer
	{
		virtual ID3D11Buffer* RawBuffer() = 0;
	};

	cstr ToString(D3D11_COMPARISON_FUNC f);
	void Reflect(Reflection::IReflectionVisitor& v, cstr section, ID3D11RasterizerState& state);
	void Reflect(Reflection::IReflectionVisitor& v, cstr section, ID3D11BlendState& state);
	void Reflect(Reflection::IReflectionVisitor& v, cstr section, ID3D11DepthStencilState& state);

	void PreparePixDebugger();
} // Rococo::DX11

namespace Rococo::Memory
{
	IAllocator& GetDX11Allocator();
}

namespace Rococo::RAL
{
	ROCOCO_INTERFACE ISysRenderTarget
	{
		virtual ID3D11RenderTargetView * GetView() = 0;
	};

	ROCOCO_INTERFACE ISysShaderView
	{
		virtual ID3D11ShaderResourceView * GetShaderView() = 0;
	};
}