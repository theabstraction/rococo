#pragma once

#include <rococo.graphics.types.h>
#include <rococo.renderer.formats.h>

namespace Rococo::Imaging
{
	DECLARE_ROCOCO_INTERFACE IImageLoadEvents;
}

namespace Rococo::RAL
{
	DECLARE_ROCOCO_INTERFACE IGBuffers;
	DECLARE_ROCOCO_INTERFACE IRenderTargetSupervisor;
}

namespace Rococo::Graphics::Textures
{
	DECLARE_ROCOCO_INTERFACE IMipMappedTextureArraySupervisor;
}

namespace Rococo
{
	DECLARE_ROCOCO_INTERFACE IMathsVisitor;
}

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE ITextureLoadEnumerator;
	DECLARE_ROCOCO_INTERFACE ICubeTextures;
	
	struct TextureArrayCreationFlags
	{
		boolean32 allowMipMapGeneration : 1;
		boolean32 allowCPUread : 1;
	};

	struct TextureDesc
	{
		uint32 width;
		uint32 height;
		TextureFormat format;
	};

	// A cube texture whose faces are render targets, see ITextureManager::CreateCubeRenderTarget. Each face has its own id, so it can be the renderTarget of RenderOutputTargets,
	// and depth is a depth target of the span of a face, for drawing into the faces
	struct CubeRenderTarget
	{
		ID_CUBE_TEXTURE cube;
		ID_TEXTURE faces[6];
		ID_TEXTURE depth;
		int32 faceSpan = 0;
		bool hasMips = false;
	};

	ROCOCO_INTERFACE ITextureManager
	{
		// Creates a cube texture of four 16 bit floats per texel, faceSpan texels on a side, whose faces are render targets, with a full mip chain if hasMips, and a depth target of the span of a face.
		// The faces are in the order of D3D11 cube maps, +X, -X, +Y, -Y, +Z and -Z. The cube can be bound as an environment map. Throws if faceSpan is not 1 to 4096, or the device fails
		virtual CubeRenderTarget CreateCubeRenderTarget(cstr name, int32 faceSpan, bool hasMips) = 0;

		// Releases the textures of a cube render target. Its ids then refer to nothing, and bind nothing
		virtual void ReleaseCubeRenderTarget(const CubeRenderTarget& target) = 0;

		// Fills mips 1 and on of a cube render target made with mips from its mip 0. Throws if the cube is not one
		virtual void GenerateCubeMips(const CubeRenderTarget& target) = 0;

		virtual void AssignToPS(uint32 unitId, ID_TEXTURE texture) = 0;
		virtual void AssignMaterialsToPS() = 0;
		virtual void SetRenderTarget(ID_TEXTURE depthTarget, ID_TEXTURE renderTarget) = 0;
		virtual void SetRenderTarget(RAL::IGBuffers& g, ID_TEXTURE depthTarget) = 0;

		virtual ID_TEXTURE CreateDepthTarget(cstr targetName, int32 width, int32 height) = 0;

		// Replaces the texture of a depth target made by CreateDepthTarget with one of the given span, keeping its id. Its contents are lost. Throws if the id is not a depth target
		virtual void ResizeDepthTarget(ID_TEXTURE id, int32 width, int32 height) = 0;
		virtual ID_TEXTURE CreateRenderTarget(cstr renderTargetName, int32 width, int32 height, TextureFormat format) = 0;

		virtual RAL::IRenderTargetSupervisor* CreateDynamicRenderTarget(cstr name) = 0;
		virtual RAL::IRenderTargetSupervisor* CreateDynamicDepthTarget(cstr name) = 0;
		virtual RAL::IRenderTargetSupervisor* CreateDynamicNormalTarget(cstr name) = 0;
		virtual RAL::IRenderTargetSupervisor* CreateDynamicVec4Target(cstr name) = 0;

		// Creates a render target of four 16 bit floats per texel, sized by MatchSpan. The G-buffer renderer packs depth, normal and ambient occlusion into one for the AO passes
		virtual RAL::IRenderTargetSupervisor* CreateDynamicHalfVec4Target(cstr name) = 0;

		// Creates a render target of one 16 bit float per texel, sized by MatchSpan. The G-buffer renderer copies the linear depth into one at half resolution for the SSAO taps
		virtual RAL::IRenderTargetSupervisor* CreateDynamicHalfFloatTarget(cstr name) = 0;

		virtual ID_VOLATILE_BITMAP CreateVolatileBitmap(cstr pingPath) = 0;
		virtual void Free() = 0;
		virtual ID_TEXTURE LoadAlphaTextureArray(cstr uniqueName, Vec2i span, int32 nElements, ITextureLoadEnumerator& enumerator) = 0;
		virtual ID_TEXTURE FindTexture(cstr name) const = 0;

		// Loads a .dds file into an immutable 2D texture with the format and mip levels of the file, or returns the texture already loaded for the same ping path.
		// The texture lives as long as the texture manager, and can be bound with AssignToPS. Throws if the file cannot be loaded
		[[nodiscard]] virtual ID_TEXTURE LoadDDSTexture(cstr pingPath) = 0;

		// Creates a 2D RGBA8 texture of width x height with mipCount mip levels (sRGB or linear), filled from mipPixels[0..mipCount-1].
		// Update its contents in place with UpdateRGBATexture and free its GPU resources with ReleaseTexture
		[[nodiscard]] virtual ID_TEXTURE CreateRGBATexture(cstr name, uint32 width, uint32 height, uint32 mipCount, bool sRGB, const RGBAb* const* mipPixels) = 0;
		virtual void UpdateRGBATexture(ID_TEXTURE id, uint32 mipCount, const RGBAb* const* mipPixels) = 0;

		// Creates a 2D R8G8_UNORM texture of width x height with mipCount mip levels, filled from mipPixels[0..mipCount-1], two bytes per texel, R then G.
		// Update its contents in place with UpdateRG8Texture and free its GPU resources with ReleaseTexture
		[[nodiscard]] virtual ID_TEXTURE CreateRG8Texture(cstr name, uint32 width, uint32 height, uint32 mipCount, const uint8* const* mipPixels) = 0;
		virtual void UpdateRG8Texture(ID_TEXTURE id, uint32 mipCount, const uint8* const* mipPixels) = 0;
		// Creates a 2D GPU-writable texture (SRV + UAV, and RTV + full mip chain if withMips) for compute shader generation. Free with ReleaseTexture
		[[nodiscard]] virtual ID_TEXTURE CreateComputeTexture(cstr name, uint32 width, uint32 height, TextureFormat format, bool withMips) = 0;

		// Runs a compiled DirectCompute shader (e.g. "!shaders/compiled/hair.braid.cs") with optional constant buffer bytes (up to 4096 bytes),
		// binding outTextures[0..outTextureCount-1] as UAVs u0..uN-1 and dispatching (groupsX, groupsY, groupsZ) thread groups.
		// Unbinds UAVs and compute state on return. Returns false if the compiled shader could not be loaded
		virtual bool DispatchComputeToTextures(cstr shaderPingPath, const void* constantData, uint32 constantBytes, const ID_TEXTURE* outTextures, uint32 outTextureCount, uint32 groupsX, uint32 groupsY, uint32 groupsZ) = 0;

		// Generates mips 1..N on the GPU for a 2D texture created with CreateComputeTexture(..., withMips = true)
		virtual void GenerateTextureMips(ID_TEXTURE id) = 0;

		virtual void ReleaseTexture(ID_TEXTURE id) = 0;
		virtual ICubeTextures& CubeTextures() = 0;
		virtual void SetGenericTextureArray(ID_TEXTURE id) = 0;
		virtual void ShowTextureVenue(IMathsVisitor& visitor) = 0;
		virtual int64 Size() const = 0;
		virtual bool TryGetTextureDesc(TextureDesc& desc, ID_TEXTURE id) const = 0;
		virtual Vec2i GetRenderTargetSpan(ID_TEXTURE id) const = 0;
		virtual Vec2i GetTextureSpan(ID_TEXTURE id) const = 0;

		virtual void CompressJPeg(const RGBAb* data, Vec2i span, cstr filename, int quality) const = 0;
		virtual void CompressTiff(const RGBAb* data, Vec2i span, cstr filename) const = 0;

		// Forward on the jpeg decompression function from the lib-jpeg lib
		virtual bool DecompressJPeg(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const = 0;

		// Forward on the tiff decompression function from the lib-tiff lib
		virtual bool DecompressTiff(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const = 0;

		virtual Textures::IMipMappedTextureArraySupervisor* DefineRGBATextureArray(uint32 numberOfElements, uint32 span, TextureArrayCreationFlags flags) = 0;

		// Registers an RGBA texture array made by DefineRGBATextureArray, so that SetGenericTextureArray can bind it to the generic texture array slot (t6), which a mesh pixel shader can sample.
		// The caller keeps ownership of the array and must unregister it before freeing it. Registering a name again gives the id it already has
		virtual ID_TEXTURE RegisterGenericTextureArray(cstr uniqueName, Textures::IMipMappedTextureArray& array) = 0;

		// Writes the full size top mip level of one element of an RGBA texture array made by DefineRGBATextureArray. pixels holds span x span texels
		virtual void WriteRGBATextureArrayTopLevel(Textures::IMipMappedTextureArray& array, uint32 index, const RGBAb* pixels) = 0;

		// Removes a registration made by RegisterGenericTextureArray. The array itself is not freed
		virtual void UnregisterGenericTextureArray(ID_TEXTURE id) = 0;
	};
}