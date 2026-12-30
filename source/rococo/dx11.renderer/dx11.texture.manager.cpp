#include "dx11.renderer.h"
#include "rococo.io.h"
#include "rococo.os.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include "dx11buffers.inl"
#include "rococo.hashtable.h"
#include <algorithm>
#include <string>
#include "rococo.imaging.h"

using namespace Rococo::DX11;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

struct TextureItem
{
	ID_TEXTURE id;
	std::string name;

	bool operator < (const TextureItem& other)
	{
		return name < other.name;
	}
};

enum class EComponentType
{
	UNORM_8BITS, // 8 bits per component, interpreted as 0.0 to 1.0
};

struct MipMappedTextureArray : Textures::IMipMappedTextureArraySupervisor
{
	ID3D11Device& device;
	ID3D11DeviceContext* activeDC;
	uint32 span;
	uint32 numberOfMipLevels;
	uint32 numberOfElements;
	TextureBind tb;
	TextureBind tbExportTexture;
	DXGI_FORMAT format;
	TextureArrayCreationFlags flags;

	MipMappedTextureArray(ID3D11Device& _device, ID3D11DeviceContext& dc, EComponentType componentType, uint32 numberOfComponents, uint32 _span, uint32 _numberOfElements, TextureArrayCreationFlags _flags):
		device(_device), span(_span), numberOfElements(_numberOfElements), numberOfMipLevels(0), format(DXGI_FORMAT::DXGI_FORMAT_UNKNOWN), activeDC(&dc), flags(_flags)
	{
		if (_span == 0)
		{
			Throw(0, "MipMappedTextureArray: Zero span");
		}

		if (_numberOfElements > D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION)
		{
			Throw(0, "%s: DirectX11 has a limit of %u elements per array. %u were requested", __ROCOCO_FUNCTION__, D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION, numberOfElements);
		}

		uint32 q = span;
		while (q > 1)
		{
			q = q >> 1;
			numberOfMipLevels++;
		}

		uint32 requiredSpan = 1 << numberOfMipLevels;
		if (requiredSpan != span)
		{
			Throw(0, "MipMappedTextureArray: Bad span (%u). Try %u.", span, requiredSpan);
		}

		if (componentType != EComponentType::UNORM_8BITS)
		{
			Throw(0, "MipMappedTextureArray: Unknown component type");
		}

		cstr formatName = "unknown";

		switch(numberOfComponents)
		{
		case 0:
			Throw(0, "MipMappedTextureArray: zero components");
			break;
		case 1:
			format = DXGI_FORMAT_R8_UNORM;
			formatName = "R8";
			break;
		case 2:
			Throw(0, "MipMappedTextureArray: two components specified, but not yet implemented for the Rococo DirectX11 renderer");
			break;
		case 3:
			Throw(0, "MipMappedTextureArray: three components specified, but DirectX 11 does not support 3 components at 8-bits per component");
			break;
		case 4:
			format = DXGI_FORMAT_R8G8B8A8_UNORM;
			formatName = "RGBAb";
			break;
		default:
			Throw(0, "MipMappedTextureArray: %u components specified, but DirectX 11 only supports 1 or 4 channels at 8-bits per channel", numberOfComponents);
			break;
		}

		UINT bindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (flags.allowMipMapGeneration)
		{
			bindFlags |= D3D11_BIND_RENDER_TARGET;
		}

		D3D11_TEXTURE2D_DESC textureArrayDesc;
		textureArrayDesc.Width = span;
		textureArrayDesc.Height = span;
		textureArrayDesc.MipLevels = 0;
		textureArrayDesc.ArraySize = (UINT)numberOfElements;
		textureArrayDesc.Format = format;
		textureArrayDesc.SampleDesc.Count = 1;
		textureArrayDesc.SampleDesc.Quality = 0;
		textureArrayDesc.Usage = D3D11_USAGE_DEFAULT;
		textureArrayDesc.BindFlags = bindFlags;
		textureArrayDesc.CPUAccessFlags = 0;
		textureArrayDesc.MiscFlags = flags.allowMipMapGeneration ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
		
		try
		{
			VALIDATEDX11(device.CreateTexture2D(&textureArrayDesc, nullptr, &tb.texture));
			tb.texture->GetDesc(&tb.desc);

			char arrayName[128];
			SafeFormat(arrayName, "MipMappedTextureArray %s %ux%u x %u", formatName, span, span, numberOfElements);
			NameDX11Object(tb.texture, arrayName);
		}
		catch (IException& ex)
		{
			Throw(ex.ErrorCode(), "DirectX11 refuses to allow a MipMappedTextureArray(%s) to have span %u x %u and have %u elements.", formatName, span, span, numberOfElements);
		}

		if (!flags.allowCPUread)
		{
			return;
		}

		// To export textures that are mip mapped we need to first mip map the texture then copy the resource to a texture with CPU read enabled.
		// We cannot directly export the mip mapped texture, because it is shader bound, which prohibits CPU reads.

		D3D11_TEXTURE2D_DESC textureForExport;
		textureForExport.Width = span;
		textureForExport.Height = span;
		textureForExport.MipLevels = 0;
		textureForExport.ArraySize = 1;
		textureForExport.Format = format;
		textureForExport.SampleDesc.Count = 1;
		textureForExport.SampleDesc.Quality = 0;
		textureForExport.Usage = D3D11_USAGE_STAGING;
		textureForExport.BindFlags = 0;
		textureForExport.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		textureForExport.MiscFlags = 0;

		try
		{
			VALIDATEDX11(device.CreateTexture2D(&textureForExport, nullptr, &tbExportTexture.texture));
			tbExportTexture.texture->GetDesc(&tbExportTexture.desc);

			char exportName[128];
			SafeFormat(exportName, "MipMappedTextureArray %s %ux%u export staging", formatName, span, span);
			NameDX11Object(tbExportTexture.texture, exportName);
		}
		catch (IException& ex)
		{
			tb.texture->Release();
			Throw(ex.ErrorCode(), "DirectX11 refuses to allow the mip-map export texture (%s) to have span %u x %u", formatName, span, span);
		}
	}

	~MipMappedTextureArray()
	{
		if (tb.texture) tb.texture->Release();
		if (tb.shaderView) tb.shaderView->Release();
		if (tb.renderView) tb.renderView->Release();
		if (tbExportTexture.texture) tbExportTexture.texture->Release();
	}

	void GenerateMipMappedSubLevels(uint32 index, uint32 mipMapLevel) override
	{
		if (!activeDC)
		{
			Throw(0, "%s: no activeDC", __ROCOCO_FUNCTION__);
		}

		if (index >= numberOfElements)
		{
			Throw(0, "%s: index %u >= numberOfElements %u", __ROCOCO_FUNCTION__, index, numberOfElements);
		}

		if (mipMapLevel > numberOfMipLevels)
		{
			Throw(0, "%s: mipMapLevel %u >= numberOfMipLevels %u", __ROCOCO_FUNCTION__, mipMapLevel, numberOfMipLevels);
		}

		int mipSlice = numberOfMipLevels - mipMapLevel - 1;

		AutoRelease<ID3D11ShaderResourceView> pShaderResourceView = nullptr;
		D3D11_SHADER_RESOURCE_VIEW_DESC desc;
		desc.Format = format;
		desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
		desc.Texture2DArray.ArraySize = 1;
		desc.Texture2DArray.FirstArraySlice = index;
		desc.Texture2DArray.MipLevels = (UINT)-1;
		desc.Texture2DArray.MostDetailedMip = mipSlice;

		// This view is transient, it is released when the function returns, so it is not named
		HRESULT hr = device.CreateShaderResourceView(tb.texture, &desc, &pShaderResourceView);
		if FAILED(hr)
		{
			Throw(hr, "%s failed to create shader view", __ROCOCO_FUNCTION__);
		}

		activeDC->GenerateMips(pShaderResourceView);
	}

	uint32 TexelSpan() const override
	{
		return span;
	}

	uint32 NumberOfElements() const override
	{
		return numberOfElements;
	}

	uint32 NumberOfMipLevels() const override
	{
		return numberOfMipLevels;
	}

	bool ReadSubImage(uint32 index, uint32 mipMapLevel, uint32 bytesPerTexel, uint8* mipMapLevelDataDestination) override
	{
		if (!flags.allowCPUread)
		{
			Throw(0, "The texture array was not set to allow CPU read.");
		}

		if (!activeDC)
		{
			Throw(0, "%s: no active DC", __ROCOCO_FUNCTION__);
		}

		if (index >= numberOfElements)
		{
			Throw(0, "%s: index %u >= numberOfElements %u", __ROCOCO_FUNCTION__, index, numberOfElements);
		}

		if (mipMapLevel > numberOfMipLevels)
		{
			Throw(0, "%s: mipMapLevel %u >= numberOfMipLevels %u", __ROCOCO_FUNCTION__, mipMapLevel, numberOfMipLevels);
		}

		if (format != DXGI_FORMAT_R8G8B8A8_UNORM)
		{
			Throw(0, "%s: format is not RGBA but image passed was RGBA", __ROCOCO_FUNCTION__);
		}

		uint32 levelSpan = 1 << mipMapLevel;
		UINT lineLength = levelSpan * bytesPerTexel;

		UINT mipSlice = numberOfMipLevels - mipMapLevel - 1;

		UINT exportSubresourceIndex = D3D11CalcSubresource(mipSlice, 0, numberOfMipLevels);
		UINT arraySubresourceIndex = D3D11CalcSubresource(mipSlice, index, numberOfMipLevels);

		// To read the array we first copy to the export texture that has CPU read enabled.
		// We cannot read the array directly to CPU, because CPU read is prohibited with shader bound textures.

		activeDC->CopySubresourceRegion(tbExportTexture.texture, exportSubresourceIndex, 0, 0, 0, tb.texture, arraySubresourceIndex, nullptr);
	
		bool blockingCall = true;

		if (!tb.texture) return false;

		D3D11_MAPPED_SUBRESOURCE m = { 0 };
		HRESULT hr = activeDC->Map(tbExportTexture.texture, exportSubresourceIndex, D3D11_MAP_READ, blockingCall ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
		if FAILED(hr)
		{
			Throw(hr, "%s: Mapping from GPU to CPU failed", __ROCOCO_FUNCTION__);
		}

		const uint8* readPtr = (const uint8*) m.pData;
		uint8* writePtr = mipMapLevelDataDestination;

		if (readPtr != nullptr)
		{
			for (uint32 row = 0; row < levelSpan; row++)
			{
				memcpy(writePtr, readPtr, lineLength);
				readPtr += m.RowPitch;
				writePtr += sizeof(RGBAb) * levelSpan;
			}
		}

		activeDC->Unmap(tbExportTexture.texture, exportSubresourceIndex);
		return true;
	}	


	void WriteSubImage(uint32 index, uint32 mipMapLevel, const RGBAb* pixels, const GuiRect& targetLocation) override
	{
		if (!tb.texture)
		{
			Throw(0, "%s: no tb.texture", __ROCOCO_FUNCTION__);
		}

		if (!activeDC)
		{
			Throw(0, "%s: no active DC", __ROCOCO_FUNCTION__);
		}

		if (index >= numberOfElements)
		{
			Throw(0, "%s: index %u >= numberOfElements %u", __ROCOCO_FUNCTION__, index, numberOfElements);
		}

		if (mipMapLevel > numberOfMipLevels)
		{
			Throw(0, "%s: mipMapLevel %u >= numberOfMipLevels %u", __ROCOCO_FUNCTION__, mipMapLevel, numberOfMipLevels);
		}

		if (format != DXGI_FORMAT_R8G8B8A8_UNORM)
		{
			Throw(0, "%s: format is not RGBA but image passed was RGBA", __ROCOCO_FUNCTION__);
		}

		UINT mipSlice = numberOfMipLevels - mipMapLevel - 1;

		UINT subresourceIndex = D3D11CalcSubresource(mipSlice, (UINT)index, tb.desc.MipLevels);
		Vec2i targetSpan = Span(targetLocation);
		D3D11_BOX box;
		box.left = targetLocation.left;
		box.right = targetLocation.right;
		box.back = 1;
		box.front = 0;
		box.top = targetLocation.top;
		box.bottom = targetLocation.bottom;

		uint32 levelSpan = 1 << mipMapLevel;

		if (box.left > levelSpan || box.right > levelSpan)
		{
			Throw(0, "%s: bad box [left=%u, right=%u]. Level span: %u", __ROCOCO_FUNCTION__, box.left, box.right, levelSpan);
		}

		if (box.bottom > levelSpan || box.top > levelSpan)
		{
			Throw(0, "%s: bad box [bottom=%u, top=%u]. Level span: %u", __ROCOCO_FUNCTION__, box.bottom, box.top, levelSpan);
		}

		UINT srcDepth = Sq(levelSpan) * sizeof(RGBAb);
		activeDC->UpdateSubresource(tb.texture, subresourceIndex, &box, pixels, levelSpan * sizeof(RGBAb), srcDepth);
	}

	void WriteSubImage(uint32 index, uint32 mipMapLevel, const uint8* alphaTexels, const GuiRect& targetLocation) override
	{
		if (!activeDC)
		{
			Throw(0, "%s: no active DC", __ROCOCO_FUNCTION__);
		}

		if (index >= numberOfElements)
		{
			Throw(0, "%s: index %u >= numberOfElements %u", __ROCOCO_FUNCTION__, index, mipMapLevel);
		}

		if (mipMapLevel > numberOfMipLevels)
		{
			Throw(0, "%s: mipMapLevel %u >= numberOfMipLevels %u", __ROCOCO_FUNCTION__, mipMapLevel, numberOfMipLevels);
		}

		if (format != DXGI_FORMAT_R8_UNORM)
		{
			Throw(0, "%s: format is not an 8-bit UNORM alpha map but image passed was an 8-bit alpha map", __ROCOCO_FUNCTION__);
		}

		UINT mipSlice = numberOfMipLevels - mipMapLevel - 1;

		UINT subresourceIndex = D3D11CalcSubresource(mipSlice, (UINT)index, numberOfMipLevels);
		Vec2i targetSpan = Span(targetLocation);
		D3D11_BOX box;
		box.left = targetLocation.left;
		box.right = targetLocation.right;
		box.back = 1;
		box.front = 0;
		box.top = targetLocation.top;
		box.bottom = targetLocation.bottom;

		uint32 levelSpan = 1 << mipMapLevel;

		if (box.left > levelSpan || box.right > levelSpan)
		{
			Throw(0, "%s: bad box [left=%u, right=%u]. Level span: %u", __ROCOCO_FUNCTION__, box.left, box.right, levelSpan);
		}

		if (box.bottom > levelSpan || box.top > levelSpan)
		{
			Throw(0, "%s: bad box [bottom=%u, top=%u]. Level span: %u", __ROCOCO_FUNCTION__, box.bottom, box.top, levelSpan);
		}

		UINT srcDepth = Sq(levelSpan) * sizeof(RGBAb);
		if (tb.texture) activeDC->UpdateSubresource(tb.texture, subresourceIndex, &box, alphaTexels, levelSpan * sizeof(uint8), srcDepth);
	}

	// The shader view of the whole array, made on first use, for binding it as a generic texture array
	ID3D11ShaderResourceView* ShaderView()
	{
		if (!tb.shaderView && tb.texture)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC desc = {};
			desc.Format = format;
			desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
			desc.Texture2DArray.MostDetailedMip = 0;
			desc.Texture2DArray.MipLevels = (UINT)-1;
			desc.Texture2DArray.FirstArraySlice = 0;
			desc.Texture2DArray.ArraySize = numberOfElements;
			VALIDATEDX11(device.CreateShaderResourceView(tb.texture, &desc, &tb.shaderView));
		}
		return tb.shaderView;
	}

	// Writes the largest mip level, D3D slice 0, of one element. WriteSubImage numbers levels from the smallest, and cannot address the largest
	void WriteTopLevel(uint32 index, const RGBAb* pixels)
	{
		if (!tb.texture || !activeDC)
		{
			Throw(0, "%s: no texture or no active DC", __ROCOCO_FUNCTION__);
		}
		if (index >= numberOfElements)
		{
			Throw(0, "%s: index %u >= numberOfElements %u", __ROCOCO_FUNCTION__, index, numberOfElements);
		}
		if (format != DXGI_FORMAT_R8G8B8A8_UNORM)
		{
			Throw(0, "%s: format is not RGBA", __ROCOCO_FUNCTION__);
		}
		UINT subresourceIndex = D3D11CalcSubresource(0, (UINT)index, tb.desc.MipLevels);
		activeDC->UpdateSubresource(tb.texture, subresourceIndex, nullptr, pixels, span * sizeof(RGBAb), span * span * sizeof(RGBAb));
	}

	void Free() override
	{
		delete this;
	}
};

struct VolatileTextureItem
{
	ID3D11Texture2D* tx2D = nullptr;
	HString pingPath;
	int32 lastError = 0;
};

struct DX11RenderTarget;

// The dynamic render targets that exist, so that render target snapshots can find them by name. The texture manager owns it, and the targets remove themselves from it when freed,
// unless the texture manager went first, in which case it cleared their pointers to it
struct DynamicTargetRegistry
{
	std::vector<DX11RenderTarget*> targets;
};

struct DX11RenderTarget : RAL::IRenderTargetSupervisor, RAL::ISysRenderTarget, RAL::ISysShaderView
{
	HString name;
	DynamicTargetRegistry* registry = nullptr;
	ID3D11RenderTargetView* view = nullptr;
	ID3D11ShaderResourceView* shaderView = nullptr;
	ID3D11Texture2D* texture2D = nullptr;
	IDX11TextureManager& textures;
	ID3D11Device& device;
	UINT width = 0;
	UINT height = 0;
	DXGI_FORMAT format;
	
	DX11RenderTarget(DXGI_FORMAT _format, cstr _name, IDX11TextureManager& _textures, ID3D11Device& _device): format(_format), name(_name), textures(_textures), device(_device)
	{

	}

	~DX11RenderTarget()
	{
		if (registry)
		{
			auto& targets = registry->targets;
			targets.erase(std::remove(targets.begin(), targets.end(), this), targets.end());
		}

		if (view) view->Release();
		view = nullptr;

		if (texture2D) texture2D->Release();
		texture2D = nullptr;

		if (shaderView) shaderView->Release();
		shaderView = nullptr;
	}

	void Free() override
	{
		delete this;
	}

	void MatchSpan(Vec2i span) override
	{
		if (span.x <= 0 || span.y <= 0)
		{
			return;
		}
			
		if (texture2D != nullptr && (width == (UINT) span.x && height == (UINT) span.y))
		{
			return;
		}

		width = span.x;
		height = span.y;

		if (view) view->Release();
		view = nullptr;

		if (texture2D) texture2D->Release();	
		texture2D = nullptr;

		if (shaderView) shaderView->Release();
		shaderView = nullptr;

		D3D11_TEXTURE2D_DESC desc;
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; 
		desc.CPUAccessFlags = 0;
		desc.MiscFlags = 0;
		VALIDATEDX11(device.CreateTexture2D(&desc, NULL, &texture2D));
		NameDX11Object(texture2D, name);

		D3D11_RENDER_TARGET_VIEW_DESC rtdesc;
		rtdesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		rtdesc.Texture1D.MipSlice = 0;
		rtdesc.Format = format;
		VALIDATEDX11(device.CreateRenderTargetView(texture2D, &rtdesc, &view));
		NameDX11Object(view, name, "rtv");

		D3D11_SHADER_RESOURCE_VIEW_DESC shaderDesc;
		shaderDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		shaderDesc.Texture2D.MipLevels = 1;
		shaderDesc.Texture2D.MostDetailedMip = 0;
		shaderDesc.Format = format;
		VALIDATEDX11(device.CreateShaderResourceView(texture2D, &shaderDesc, &shaderView));
		NameDX11Object(shaderView, name, "srv");
	}

	RAL::ISysRenderTarget& SysRenderTarget() override
	{
		return *this;
	}

	ID3D11RenderTargetView* GetView() override
	{
		return view;
	}

	ID3D11ShaderResourceView* GetShaderView() override
	{
		return shaderView;
	}

	RAL::ISysShaderView& SysShaderView() override
	{
		return *this;
	}
};

RAL::IRenderTargetSupervisor* CreateDynamicRenderTargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	return new DX11RenderTarget(DXGI_FORMAT_R8G8B8A8_UNORM, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicDepthTargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	// The G-buffer depth target. x = the linear view depth, which needs the full 32 bits. y = the occlusion of the material's ORM map (1 - its AO), which g.final_pass.ps
	// applies to the ambient light. No other G-buffer target had a free channel: colour.w is the gloss, normal.w the metalness and position.w the emission. See GBufferOutput
	return new DX11RenderTarget(DXGI_FORMAT_R32G32_FLOAT, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicNormalTargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	// 16 bits per component. With 8 bits (R8G8B8A8_SNORM) the stored normals step by 1/127, so smooth curved surfaces, such as the skin of a doll,
	// show stepped contours in the specular highlight and in the environment map reflection, which doubles the angle of the step
	return new DX11RenderTarget(DXGI_FORMAT_R16G16B16A16_SNORM, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicVec4TargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	return new DX11RenderTarget(DXGI_FORMAT_R32G32B32A32_FLOAT, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicOcclusionTargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	// Ambient occlusion is a visibility from 0 to 1 that is multiplied into the ambient light, so 8 bits are plenty
	return new DX11RenderTarget(DXGI_FORMAT_R8_UNORM, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicHalfVec4TargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	// 16 bit floats keep a relative precision of 1/2048, ample for the linear depth and octahedral normal of the compact AO target, at half the bandwidth of 32 bit floats
	return new DX11RenderTarget(DXGI_FORMAT_R16G16B16A16_FLOAT, name, textures, device);
}

RAL::IRenderTargetSupervisor* CreateDynamicHalfFloatTargetObject(cstr name, IDX11TextureManager& textures, ID3D11Device& device)
{
	// The tap depth of the SSAO pass: 2 bytes per texel rather than 4 halves the footprint of the scattered tap reads, and the rounding, within 1/1024 of the depth,
	// is added to the tap bias. See g.ssao.depth.ps.hlsl
	return new DX11RenderTarget(DXGI_FORMAT_R16_FLOAT, name, textures, device);
}

struct DX11TextureManager : IDX11TextureManager, ICubeTextures
{
	IO::IInstallation& installation;
	ID3D11Device& device;
	ID3D11DeviceContext& dc;
	IDX11SpecialResources& specialResources;
	stringmap<ID3D11ComputeShader*> computeShaders;
	AutoRelease<ID3D11Buffer> computeConstantBuffer;
	uint32 computeConstantBufferBytes = 0;
	AutoFree<IExpandingBuffer> loadBuffer;
	DX11::TextureLoader textureLoader;
	std::vector<DX11::TextureBind> textures;
	stringmap<ID_TEXTURE> mapNameToTexture;
	stringmap<ID_TEXTURE> nameToGenericTextureId;
	stringmap<ID_VOLATILE_BITMAP> nameToVolatileBitmap;
	std::vector<VolatileTextureItem> idToVolatileBitmapSpec;
	std::vector<TextureItem> orderedTextureList;
	AutoFree<IDX11CubeTextures> cubeTextures;
	std::unordered_map<ID_TEXTURE, IDX11BitmapArray*, ID_TEXTURE> genericTextureArray;
	AutoFree<IDX11MaterialsSupervisor> materials;
	TextureBind backBuffer;
	DynamicTargetRegistry dynamicTargets;

	DX11TextureManager(IO::IInstallation& _installation, ID3D11Device& _device, ID3D11DeviceContext& _dc, IDX11SpecialResources& _specialResources):
		installation(_installation),
		device(_device),
		dc(_dc),
		specialResources(_specialResources),
		loadBuffer(CreateExpandingBuffer(256_kilobytes)),
		textureLoader(installation, device, dc, *loadBuffer),
		cubeTextures(CreateCubeTextureManager(device, dc)),
		materials(CreateMaterials(installation, device, dc))
	{

	}

	RAL::IRenderTargetSupervisor* RegisterDynamicTarget(RAL::IRenderTargetSupervisor* target)
	{
		// The CreateDynamic...Object functions of this file all make a DX11RenderTarget
		auto* dx11Target = static_cast<DX11RenderTarget*>(target);
		dx11Target->registry = &dynamicTargets;
		dynamicTargets.targets.push_back(dx11Target);
		return target;
	}

	void ForEachSnapshotSource(Rococo::Function<void(cstr name, ID3D11Texture2D& texture)> onSource) override
	{
		for (auto* target : dynamicTargets.targets)
		{
			if (target->texture2D)
			{
				onSource(target->name.c_str(), *target->texture2D);
			}
		}

		for (auto& i : mapNameToTexture)
		{
			size_t index = i.second.value - 1;
			if (index >= textures.size())
			{
				continue;
			}

			auto& t = textures[index];
			if (t.texture && (t.renderView || t.depthView))
			{
				onSource((cstr) i.first, *t.texture);
			}
		}
	}

	ID_VOLATILE_BITMAP SetVolatileBitmapPixels(cstr name, const RGBAb* pixels, Vec2i span) override
	{
		if (name == nullptr || name[0] != '#')
		{
			Throw(0, "%s: the name must begin with #", __ROCOCO_FUNCTION__);
		}

		if (pixels == nullptr || span.x <= 0 || span.y <= 0)
		{
			Throw(0, "%s(%s): no pixels, or a span of %d x %d", __ROCOCO_FUNCTION__, name, span.x, span.y);
		}

		D3D11_TEXTURE2D_DESC desc;
		desc.Width = (UINT)span.x;
		desc.Height = (UINT)span.y;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		desc.CPUAccessFlags = 0;
		desc.MiscFlags = 0;

		D3D11_SUBRESOURCE_DATA data;
		data.pSysMem = pixels;
		data.SysMemPitch = (UINT)(span.x * sizeof(RGBAb));
		data.SysMemSlicePitch = 0;

		ID3D11Texture2D* tx2D = nullptr;
		VALIDATEDX11(device.CreateTexture2D(&desc, &data, &tx2D));
		NameDX11Object(tx2D, name);

		ID_VOLATILE_BITMAP id = CreateVolatileBitmap(name);
		auto& item = idToVolatileBitmapSpec[id.value];
		if (item.tx2D)
		{
			item.tx2D->Release();
		}

		item.tx2D = tx2D;
		item.lastError = 0;
		return id;
	}

	RAL::IRenderTargetSupervisor* CreateDynamicRenderTarget(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicRenderTargetObject(name, *this, device));
	}

	RAL::IRenderTargetSupervisor* CreateDynamicDepthTarget(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicDepthTargetObject(name, *this, device));
	}

	RAL::IRenderTargetSupervisor* CreateDynamicNormalTarget(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicNormalTargetObject(name, *this, device));
	}

	RAL::IRenderTargetSupervisor* CreateDynamicVec4Target(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicVec4TargetObject(name, *this, device));
	}

	RAL::IRenderTargetSupervisor* CreateDynamicHalfVec4Target(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicHalfVec4TargetObject(name, *this, device));
	}

	RAL::IRenderTargetSupervisor* CreateDynamicHalfFloatTarget(cstr name) override
	{
		return RegisterDynamicTarget(CreateDynamicHalfFloatTargetObject(name, *this, device));
	}

	Textures::IMipMappedTextureArraySupervisor* DefineRGBATextureArray(uint32 numberOfElements, uint32 span, TextureArrayCreationFlags flags)
	{
		try
		{
			return new MipMappedTextureArray(device, dc, EComponentType::UNORM_8BITS, 4, span, numberOfElements, flags);
		}
		catch (std::exception& stdEx)
		{
			Throw(0, "%s: %s\nError allocating %u elements of span %u x %u", __ROCOCO_FUNCTION__, stdEx.what(), numberOfElements, span, span);
		}
	}

	IDX11Materials& Materials() override
	{
		return *materials;
	}

	ICubeTextures& CubeTextures() override
	{
		return *this;
	}

	IDX11CubeTextures& DX11CubeTextures() override
	{
		return *cubeTextures;
	}

	ID_CUBE_TEXTURE CreateCubeTexture(cstr path, cstr extension) override
	{
		return cubeTextures->CreateCubeTexture(textureLoader, path, extension);
	}

	ID3D11ShaderResourceView* GetShaderView(ID_CUBE_TEXTURE id) override
	{
		return cubeTextures->GetShaderView(id);
	}

	CubeRenderTarget CreateCubeRenderTarget(cstr name, int32 faceSpan, bool hasMips) override
	{
		if (faceSpan < 1 || faceSpan > 4096)
		{
			Throw(0, "%s(%s): faceSpan %d. It must be 1 to 4096", __ROCOCO_FUNCTION__, name, faceSpan);
		}

		D3D11_TEXTURE2D_DESC desc = { 0 };
		desc.Width = (UINT)faceSpan;
		desc.Height = (UINT)faceSpan;
		desc.MipLevels = hasMips ? 0 : 1;
		desc.ArraySize = 6;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
		desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | (hasMips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0);

		AutoRelease<ID3D11Texture2D> cube;
		VALIDATEDX11(device.CreateTexture2D(&desc, nullptr, &cube));
		NameDX11Object(cube, name);

		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc;
		ZeroMemory(&viewDesc, sizeof(viewDesc));
		viewDesc.Format = desc.Format;
		viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
		viewDesc.TextureCube.MostDetailedMip = 0;
		viewDesc.TextureCube.MipLevels = (UINT)-1;

		AutoRelease<ID3D11ShaderResourceView> cubeView;
		VALIDATEDX11(device.CreateShaderResourceView(cube, &viewDesc, &cubeView));
		NameDX11Object(cubeView, name, "srv");

		CubeRenderTarget target;
		target.faceSpan = faceSpan;
		target.hasMips = hasMips;

		for (UINT face = 0; face < 6; face++)
		{
			D3D11_RENDER_TARGET_VIEW_DESC faceDesc;
			ZeroMemory(&faceDesc, sizeof(faceDesc));
			faceDesc.Format = desc.Format;
			faceDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
			faceDesc.Texture2DArray.MipSlice = 0;
			faceDesc.Texture2DArray.FirstArraySlice = face;
			faceDesc.Texture2DArray.ArraySize = 1;

			ID3D11RenderTargetView* faceView = nullptr;
			VALIDATEDX11(device.CreateRenderTargetView(cube, &faceDesc, &faceView));

			char faceName[160];
			SafeFormat(faceName, "%s.face%u", name, face);
			NameDX11Object(faceView, faceName, "rtv");

			// Each face holds a reference to the cube, which the destructor and ReleaseCubeRenderTarget release
			TextureBind tb;
			tb.texture = cube;
			tb.texture->AddRef();
			tb.renderView = faceView;
			cube->GetDesc(&tb.desc);
			textures.push_back(tb);
			target.faces[face] = ID_TEXTURE(textures.size());
		}

		char depthName[160];
		SafeFormat(depthName, "%s.depth", name);
		textures.push_back(DX11::CreateDepthTarget(device, faceSpan, faceSpan, depthName));
		target.depth = ID_TEXTURE(textures.size());

		cube->AddRef();
		cubeView->AddRef();
		target.cube = cubeTextures->AddCubeTexture(cube.Detach(), cubeView.Detach());
		return target;
	}

	void ReleaseTextureBind(ID_TEXTURE id)
	{
		size_t index = id.value - 1;
		if (index >= textures.size())
		{
			return;
		}

		auto& t = textures[index];
		if (t.texture) t.texture->Release();
		if (t.shaderView) t.shaderView->Release();
		if (t.renderView) t.renderView->Release();
		if (t.depthView) t.depthView->Release();
		if (t.uav) t.uav->Release();
		t.texture = nullptr;
		t.shaderView = nullptr;
		t.renderView = nullptr;
		t.depthView = nullptr;
		t.uav = nullptr;
	}

	void ReleaseCubeRenderTarget(const CubeRenderTarget& target) override
	{
		for (auto face : target.faces)
		{
			ReleaseTextureBind(face);
		}

		ReleaseTextureBind(target.depth);
		cubeTextures->ReleaseCubeTexture(target.cube);
	}

	void GenerateCubeMips(const CubeRenderTarget& target) override
	{
		auto* view = cubeTextures->GetShaderView(target.cube);
		if (!view || !target.hasMips)
		{
			Throw(0, "%s: the cube is not a cube render target with mips", __ROCOCO_FUNCTION__);
		}

		dc.GenerateMips(view);
	}

	ID_CUBE_TEXTURE CreateSkyboxCubeIdFromMaterialArrayIndices(int32 XMaxFace, int32 XMinFace, int32 YMaxFace, int32 YMinFace, int32 ZMaxFace, int32 ZMinFace) override
	{
		return cubeTextures->CreateCubeTextureFromMaterialArray(XMaxFace, XMinFace, YMaxFace, YMinFace, ZMaxFace, ZMinFace, materials->GetTextureColourArrayForMaterial( MaterialId { 1 }));
	}

	void CompressJPeg(const RGBAb* data, Vec2i span, cstr filename, int quality) const override
	{
		Imaging::CompressJPeg(data, span, filename, quality);
	}

	void CompressTiff(const RGBAb* data, Vec2i span, cstr filename) const override
	{
		Imaging::CompressTiff(data, span, filename);
	}

	bool DecompressJPeg(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const
	{
		bool decompressed = Imaging::DecompressJPeg(loadEvents, sourceBuffer, dataLengthBytes);
		return decompressed;
	}

	bool DecompressTiff(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const
	{
		bool decompressed = Imaging::DecompressTiff(loadEvents, sourceBuffer, dataLengthBytes);
		return decompressed;
	}

	int64 Size() const override
	{
		return (int64) textures.size() + genericTextureArray.size();
	}

	virtual ~DX11TextureManager()
	{
		// Targets freed after the texture manager must not touch its registry
		for (auto* target : dynamicTargets.targets)
		{
			target->registry = nullptr;
		}

		for (auto& t : textures)
		{
			if (t.texture) t.texture->Release();
			if (t.shaderView) t.shaderView->Release();
			if (t.renderView) t.renderView->Release();
			if (t.depthView) t.depthView->Release();
			if (t.uav) t.uav->Release();
		}

		for (auto& cs : computeShaders)
		{
			if (cs.second) cs.second->Release();
		}
		computeShaders.clear();

		for (auto& t : genericTextureArray)
		{
			t.second->Free();
		}

		for (auto& t : idToVolatileBitmapSpec)
		{
			if (t.tx2D) t.tx2D->Release();
		}
	}
		
	void Free() override
	{
		delete this;
	}

	ID_TEXTURE LoadAlphaTextureArray(cstr uniqueName, Vec2i span, int32 nElements, ITextureLoadEnumerator& enumerator) override
	{
		auto i = nameToGenericTextureId.find(uniqueName);
		if (i != nameToGenericTextureId.end()) return i->second;

		IDX11BitmapArray* array = DX11::LoadAlphaBitmapArray(device, span, nElements, enumerator, dc, false, uniqueName);

		auto id = ID_TEXTURE{ (size_t)array | 0x8000000000000000LL };
		nameToGenericTextureId[uniqueName] = id;
		genericTextureArray[id] = array;
		return id;
	}

	void SetGenericTextureArray(ID_TEXTURE id) override
	{
		auto i = genericTextureArray.find(id);
		if (i != genericTextureArray.end())
		{
			ID3D11ShaderResourceView* gtaViews[1] = { i->second->View() };
			dc.PSSetShaderResources(TXUNIT_GENERIC_TXARRAY, 1, gtaViews);
		}
		else
		{
			auto r = registeredRGBAArrays.find(id);
			if (r != registeredRGBAArrays.end() && r->second)
			{
				ID3D11ShaderResourceView* gtaViews[1] = { r->second->ShaderView() };
				dc.PSSetShaderResources(TXUNIT_GENERIC_TXARRAY, 1, gtaViews);
			}
		}
	}

	// Registered RGBA arrays, see RegisterGenericTextureArray. The arrays belong to their callers
	stringmap<ID_TEXTURE> nameToRegisteredRGBAId;
	std::unordered_map<ID_TEXTURE, MipMappedTextureArray*, ID_TEXTURE> registeredRGBAArrays;
	uint64 nextRegisteredRGBAId = 1;

	ID_TEXTURE RegisterGenericTextureArray(cstr uniqueName, Textures::IMipMappedTextureArray& array) override
	{
		auto existing = nameToRegisteredRGBAId.find(uniqueName);
		if (existing != nameToRegisteredRGBAId.end())
		{
			registeredRGBAArrays[existing->second] = static_cast<MipMappedTextureArray*>(&array);
			return existing->second;
		}
		// The top bit marks generic arrays, the next bit marks registered RGBA arrays, so the ids never meet those of LoadAlphaTextureArray
		auto id = ID_TEXTURE{ (size_t)(nextRegisteredRGBAId++) | 0xC000000000000000LL };
		nameToRegisteredRGBAId[uniqueName] = id;
		registeredRGBAArrays[id] = static_cast<MipMappedTextureArray*>(&array);
		return id;
	}

	void WriteRGBATextureArrayTopLevel(Textures::IMipMappedTextureArray& array, uint32 index, const RGBAb* pixels) override
	{
		static_cast<MipMappedTextureArray*>(&array)->WriteTopLevel(index, pixels);
	}

	void UnregisterGenericTextureArray(ID_TEXTURE id) override
	{
		auto i = registeredRGBAArrays.find(id);
		if (i != registeredRGBAArrays.end())
		{
			registeredRGBAArrays.erase(i);
		}
		for (auto n = nameToRegisteredRGBAId.begin(); n != nameToRegisteredRGBAId.end(); ++n)
		{
			if (n->second == id)
			{
				nameToRegisteredRGBAId.erase(n);
				break;
			}
		}
	}

	IDX11TextureLoader& Loader() override
	{
		return textureLoader;
	}

	void AssignToPS(uint32 unitId, ID_TEXTURE texture) override
	{
		auto& tb =  GetTexture(texture);
		if (tb.shaderView)
		{
			dc.PSSetShaderResources(unitId, 1, &tb.shaderView);
		}
	}

	void AssignMaterialsToPS() override
	{
		MaterialId id{ 1 };
		if (materials->IsDefined(id))
		{
			auto* cview = materials->GetTextureColourArrayForMaterial(id).View();
			dc.PSSetShaderResources(TXUNIT_MATERIALS_COLOUR, 1, &cview);

			auto* nview = materials->GetTextureNormalArrayForMaterial(id).View();
			dc.PSSetShaderResources(TXUNIT_MATERIALS_NORMAL, 1, &nview);

			// Both are null when no material has an ORM map. Binding null clears any views of an earlier material set, and the shaders then read slot 0, no ORM map
			ID3D11ShaderResourceView* ormViews[2] = { materials->OrmArrayView(), materials->OrmLookupView() };
			static_assert(TXUNIT_MATERIALS_ORM_SLOTS == TXUNIT_MATERIALS_ORM + 1, "The ORM array and its lookup are bound together");
			dc.PSSetShaderResources(TXUNIT_MATERIALS_ORM, 2, ormViews);
		}
	}

	void SetRenderTarget(ID_TEXTURE depthTarget, ID_TEXTURE renderTarget) override
	{
		auto depth = GetTextureNoThrow(depthTarget);
		auto colour = GetTextureNoThrow(renderTarget);
		if (colour.renderView)
		{
			dc.OMSetRenderTargets(1, &colour.renderView, depth.depthView);
		}
		else
		{
			auto* colourView = specialResources.BackBuffer();
			dc.OMSetRenderTargets(1, &colourView, depth.depthView);
		}
	}

	void SetRenderTarget(RAL::IGBuffers& g, ID_TEXTURE depthTarget) override
	{
		size_t nGBuffers = g.NumberOfTargets();

		ID3D11RenderTargetView** views = (ID3D11RenderTargetView**)alloca(sizeof(ID3D11RenderTargetView*) * nGBuffers);

		for (size_t i = 0; i < nGBuffers; i++)
		{
			views[i] = g.GetTarget(i).SysRenderTarget().GetView();
			if (views[i] == nullptr)
			{
				Throw(0, "no ID3D11RenderTargetView for GBuffer[%d] %s", i);
			}
		}

		auto depth = GetTextureNoThrow(depthTarget);

		dc.OMSetRenderTargets((UINT) nGBuffers, views, depth.depthView);
	}

	ID_TEXTURE CreateDepthTarget(cstr targetName, int32 width, int32 height) override
	{
		TextureBind tb = DX11::CreateDepthTarget(device, width, height, targetName);
		textures.push_back(tb);
		ID_TEXTURE id = ID_TEXTURE{ textures.size() };
		char name[32];
		SafeFormat(name, "%s_%llu", targetName, id.value);
		mapNameToTexture[targetName] = id;
		return id;
	}

	void ResizeDepthTarget(ID_TEXTURE id, int32 width, int32 height) override
	{
		TextureBind& t = GetTexture(id);

		if (!t.depthView)
		{
			Throw(0, "%s: texture %llu is not a depth target", __ROCOCO_FUNCTION__, id.value);
		}

		// Create first, so that the old texture survives if creation throws. The device context keeps any views of the old texture that are bound until they are replaced
		// Keep the name the target was created with, so that it can be recognized in a live object report. Resizes are rare, so a search is fine
		cstr depthName = "ResizedDepthTarget";
		for (auto& i : mapNameToTexture)
		{
			if (i.second == id)
			{
				depthName = (cstr)i.first;
				break;
			}
		}

		TextureBind replacement = DX11::CreateDepthTarget(device, width, height, depthName);

		t.depthView->Release();

		if (t.shaderView)
		{
			t.shaderView->Release();
		}

		if (t.renderView)
		{
			t.renderView->Release();
		}

		if (t.texture)
		{
			t.texture->Release();
		}

		t = replacement;
	}

	ID_VOLATILE_BITMAP CreateVolatileBitmap(cstr pingPath) override
	{
		auto i = nameToVolatileBitmap.find(pingPath);
		if (i == nameToVolatileBitmap.end())
		{
			VolatileTextureItem item;
			item.pingPath = pingPath;

			ID_VOLATILE_BITMAP id(idToVolatileBitmapSpec.size());
			idToVolatileBitmapSpec.push_back(item);

			i = nameToVolatileBitmap.insert(pingPath, id).first;
		}

		return i->second;
	}

	ID3D11Texture2D* GetVolatileBitmap(ID_VOLATILE_BITMAP id) override
	{
		if (id.value >= idToVolatileBitmapSpec.size())
		{
			return nullptr;
		}

		auto& item = idToVolatileBitmapSpec[id.value];

		if (item.tx2D)
		{
			return item.tx2D;		
		}

		if (item.lastError)
		{
			return nullptr;
		}

		try
		{
			item.tx2D = textureLoader.LoadColourBitmapDirect(item.pingPath);
			return item.tx2D;
		}
		catch (IException& ex)
		{
			item.lastError = ex.ErrorCode();
			if (item.lastError == 0)
			{
				item.lastError = E_FAIL;
			}

			return nullptr;
		}
	}

	bool DecacheVolatileBitmap(ID_VOLATILE_BITMAP id)
	{
		if (id.value < idToVolatileBitmapSpec.size())
		{
			auto& item = idToVolatileBitmapSpec[id.value];
			if (item.tx2D)
			{
				item.tx2D->Release();
				item.tx2D = nullptr;
				return true;
			}
		}

		return false;
	}

	ID_TEXTURE CreateRenderTarget(cstr renderTargetName, int32 width, int32 height, TextureFormat format) override
	{
		TextureBind tb = DX11::CreateRenderTarget(device, width, height, format, renderTargetName);
		textures.push_back(tb);
		auto id = ID_TEXTURE(textures.size());
		char name[32];
		SafeFormat(name, "%s_%llu", renderTargetName, id.value);
		mapNameToTexture[name] = id;
		return id;
	}

	ID_TEXTURE LoadDDSTexture(cstr pingPath) override
	{
		if (pingPath == nullptr || *pingPath == 0)
		{
			Throw(0, "%s: blank ping path", __ROCOCO_FUNCTION__);
		}

		auto i = mapNameToTexture.find(pingPath);
		if (i != mapNameToTexture.end())
		{
			return i->second;
		}

		TextureBind tb = textureLoader.LoadImmutableDDS(pingPath);
		textures.push_back(tb);

		ID_TEXTURE id = ID_TEXTURE{ textures.size() };
		mapNameToTexture[pingPath] = id;

		// The texture venue lists the textures in name order, and builds the list when it is empty
		orderedTextureList.clear();

		return id;
	}

	ID_TEXTURE CreateRGBATexture(cstr name, uint32 width, uint32 height, uint32 mipCount, bool sRGB, const RGBAb* const* mipPixels) override
	{
		if (width == 0 || height == 0 || mipCount == 0 || mipPixels == nullptr)
		{
			Throw(E_INVALIDARG, "%s: invalid texture arguments (%ux%u, %u mips)", __ROCOCO_FUNCTION__, width, height, mipCount);
		}

		D3D11_TEXTURE2D_DESC desc = { 0 };
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = mipCount;
		desc.ArraySize = 1;
		desc.Format = sRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		std::vector<D3D11_SUBRESOURCE_DATA> init(mipCount);
		uint32 mw = width;
		uint32 mh = height;
		for (uint32 m = 0; m < mipCount; m++)
		{
			if (!mipPixels[m])
			{
				Throw(E_INVALIDARG, "%s: null pixel data for mip %u", __ROCOCO_FUNCTION__, m);
			}
			init[m].pSysMem = mipPixels[m];
			init[m].SysMemPitch = mw * 4;
			init[m].SysMemSlicePitch = mw * mh * 4;
			mw = mw > 1 ? (mw >> 1) : 1;
			mh = mh > 1 ? (mh >> 1) : 1;
		}

		ID3D11Texture2D* tex = nullptr;
		VALIDATEDX11(device.CreateTexture2D(&desc, init.data(), &tex));

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = desc.Format;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MostDetailedMip = 0;
		srvDesc.Texture2D.MipLevels = mipCount;

		ID3D11ShaderResourceView* srv = nullptr;
		HRESULT hr = device.CreateShaderResourceView(tex, &srvDesc, &srv);
		if (FAILED(hr))
		{
			tex->Release();
			Throw(hr, "%s: CreateShaderResourceView failed for %s", __ROCOCO_FUNCTION__, name ? name : "");
		}

		if (name && *name)
		{
			NameDX11Object(tex, name);
			NameDX11Object(srv, name, "srv");
		}

		TextureBind tb{ desc, tex, srv, nullptr, nullptr };
		textures.push_back(tb);
		return ID_TEXTURE{ textures.size() };
	}

	void UpdateRGBATexture(ID_TEXTURE id, uint32 mipCount, const RGBAb* const* mipPixels) override
	{
		size_t index = id.value - 1;
		if (!id || index >= textures.size() || !mipPixels) return;
		auto& t = textures[index];
		if (!t.texture) return;

		uint32 levels = mipCount < t.desc.MipLevels ? mipCount : t.desc.MipLevels;
		uint32 mw = t.desc.Width;
		for (uint32 m = 0; m < levels; m++)
		{
			if (mipPixels[m])
			{
				dc.UpdateSubresource(t.texture, m, nullptr, mipPixels[m], mw * 4, 0);
			}
			mw = mw > 1 ? (mw >> 1) : 1;
		}
	}

	ID_TEXTURE CreateRG8Texture(cstr name, uint32 width, uint32 height, uint32 mipCount, const uint8* const* mipPixels) override
	{
		if (width == 0 || height == 0 || mipCount == 0 || mipPixels == nullptr)
		{
			Throw(E_INVALIDARG, "%s: invalid texture arguments (%ux%u, %u mips)", __ROCOCO_FUNCTION__, width, height, mipCount);
		}

		D3D11_TEXTURE2D_DESC desc = { 0 };
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = mipCount;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		std::vector<D3D11_SUBRESOURCE_DATA> init(mipCount);
		uint32 mw = width;
		uint32 mh = height;
		for (uint32 m = 0; m < mipCount; m++)
		{
			if (!mipPixels[m])
			{
				Throw(E_INVALIDARG, "%s: null pixel data for mip %u", __ROCOCO_FUNCTION__, m);
			}
			init[m].pSysMem = mipPixels[m];
			init[m].SysMemPitch = mw * 2;
			init[m].SysMemSlicePitch = mw * mh * 2;
			mw = mw > 1 ? (mw >> 1) : 1;
			mh = mh > 1 ? (mh >> 1) : 1;
		}

		ID3D11Texture2D* tex = nullptr;
		VALIDATEDX11(device.CreateTexture2D(&desc, init.data(), &tex));

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = desc.Format;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MostDetailedMip = 0;
		srvDesc.Texture2D.MipLevels = mipCount;

		ID3D11ShaderResourceView* srv = nullptr;
		HRESULT hr = device.CreateShaderResourceView(tex, &srvDesc, &srv);
		if (FAILED(hr))
		{
			tex->Release();
			Throw(hr, "%s: CreateShaderResourceView failed for %s", __ROCOCO_FUNCTION__, name ? name : "");
		}

		if (name && *name)
		{
			NameDX11Object(tex, name);
			NameDX11Object(srv, name, "srv");
		}

		TextureBind tb{ desc, tex, srv, nullptr, nullptr };
		textures.push_back(tb);
		return ID_TEXTURE{ textures.size() };
	}

	void UpdateRG8Texture(ID_TEXTURE id, uint32 mipCount, const uint8* const* mipPixels) override
	{
		size_t index = id.value - 1;
		if (!id || index >= textures.size() || !mipPixels) return;
		auto& t = textures[index];
		if (!t.texture) return;

		uint32 levels = mipCount < t.desc.MipLevels ? mipCount : t.desc.MipLevels;
		uint32 mw = t.desc.Width;
		for (uint32 m = 0; m < levels; m++)
		{
			if (mipPixels[m])
			{
				dc.UpdateSubresource(t.texture, m, nullptr, mipPixels[m], mw * 2, 0);
			}
			mw = mw > 1 ? (mw >> 1) : 1;
		}
	}

	ID_TEXTURE CreateComputeTexture(cstr name, uint32 width, uint32 height, TextureFormat format, bool withMips) override
	{
		if (width == 0 || height == 0)
		{
			Throw(E_INVALIDARG, "%s: invalid texture span (%ux%u)", __ROCOCO_FUNCTION__, width, height);
		}

		DXGI_FORMAT dxgiFormat = DXGI_FORMAT_UNKNOWN;
		switch (format)
		{
		case TextureFormat::F_RGBA_32_BIT: dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM; break;
		case TextureFormat::F_RG8_UNORM:   dxgiFormat = DXGI_FORMAT_R8G8_UNORM; break;
		default:
			Throw(E_INVALIDARG, "%s: unsupported compute texture format %u", __ROCOCO_FUNCTION__, (uint32)format);
		}

		D3D11_TEXTURE2D_DESC desc = { 0 };
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = withMips ? 0u : 1u;
		desc.ArraySize = 1;
		desc.Format = dxgiFormat;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | (withMips ? D3D11_BIND_RENDER_TARGET : 0u);
		desc.MiscFlags = withMips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0u;

		ID3D11Texture2D* tex = nullptr;
		VALIDATEDX11(device.CreateTexture2D(&desc, nullptr, &tex));

		D3D11_TEXTURE2D_DESC createdDesc = { 0 };
		tex->GetDesc(&createdDesc);

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = dxgiFormat;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MostDetailedMip = 0;
		srvDesc.Texture2D.MipLevels = (UINT)-1;

		ID3D11ShaderResourceView* srv = nullptr;
		HRESULT hr = device.CreateShaderResourceView(tex, &srvDesc, &srv);
		if (FAILED(hr))
		{
			tex->Release();
			Throw(hr, "%s: CreateShaderResourceView failed for %s", __ROCOCO_FUNCTION__, name ? name : "");
		}

		D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
		uavDesc.Format = dxgiFormat;
		uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		uavDesc.Texture2D.MipSlice = 0;

		ID3D11UnorderedAccessView* uav = nullptr;
		hr = device.CreateUnorderedAccessView(tex, &uavDesc, &uav);
		if (FAILED(hr))
		{
			srv->Release();
			tex->Release();
			Throw(hr, "%s: CreateUnorderedAccessView failed for %s", __ROCOCO_FUNCTION__, name ? name : "");
		}

		if (name && *name)
		{
			NameDX11Object(tex, name);
			NameDX11Object(srv, name, "srv");
			NameDX11Object(uav, name, "uav");
		}

		TextureBind tb{ createdDesc, tex, srv, nullptr, nullptr, uav };
		textures.push_back(tb);
		return ID_TEXTURE{ textures.size() };
	}

	bool DispatchComputeToTextures(cstr shaderPingPath, const void* constantData, uint32 constantBytes, const ID_TEXTURE* outTextures, uint32 outTextureCount, uint32 groupsX, uint32 groupsY, uint32 groupsZ) override
	{
		if (!shaderPingPath || !*shaderPingPath || !outTextures || outTextureCount == 0 || outTextureCount > 8 || groupsX == 0 || groupsY == 0 || groupsZ == 0)
		{
			return false;
		}

		ID3D11ComputeShader* cs = nullptr;
		auto found = computeShaders.find(shaderPingPath);
		if (found != computeShaders.end())
		{
			cs = found->second;
		}
		else
		{
			try
			{
				installation.LoadResource(shaderPingPath, *loadBuffer, 16_megabytes);
				if (loadBuffer->Length() == 0) return false;
				VALIDATEDX11(device.CreateComputeShader(loadBuffer->GetData(), loadBuffer->Length(), nullptr, &cs));
				NameDX11Object(cs, shaderPingPath);
				computeShaders[shaderPingPath] = cs;
			}
			catch (IException& ex)
			{
				// Most likely the compiled shader is missing, as the shader compiler has not yet run on it. It is not remembered as missing, so a later call tries again
				OS::PrintDebug("%s: %s: %s\n", __ROCOCO_FUNCTION__, shaderPingPath, ex.Message());
				return false;
			}
		}

		if (!cs) return false;

		ID3D11UnorderedAccessView* uavs[8] = {};
		for (uint32 i = 0; i < outTextureCount; i++)
		{
			size_t index = outTextures[i].value - 1;
			if (!outTextures[i] || index >= textures.size() || !textures[index].uav)
			{
				return false;
			}
			uavs[i] = textures[index].uav;
		}

		ID3D11Buffer* cb = nullptr;
		if (constantData && constantBytes > 0)
		{
			const uint32 padded = (constantBytes + 15u) & ~15u;
			if (padded > 4096u) return false;
			if (!computeConstantBuffer || padded > computeConstantBufferBytes)
			{
				D3D11_BUFFER_DESC cbDesc = {};
				cbDesc.ByteWidth = padded;
				cbDesc.Usage = D3D11_USAGE_DEFAULT;
				cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
				computeConstantBuffer = nullptr;
				VALIDATEDX11(device.CreateBuffer(&cbDesc, nullptr, &computeConstantBuffer));
				NameDX11Object(computeConstantBuffer, "DX11TextureManager.computeCB");
				computeConstantBufferBytes = padded;
			}
			uint8 staging[4096] = {};
			memcpy(staging, constantData, constantBytes);
			dc.UpdateSubresource(computeConstantBuffer, 0, nullptr, staging, 0, 0);
			cb = computeConstantBuffer;
		}

		// Binding a texture as a UAV makes D3D11 unbind any shader resource view of it. The other pixel shader textures are left alone, as this may be called while the GUI is drawn
		dc.CSSetShader(cs, nullptr, 0);
		if (cb) dc.CSSetConstantBuffers(0, 1, &cb);
		dc.CSSetUnorderedAccessViews(0, outTextureCount, uavs, nullptr);
		dc.Dispatch(groupsX, groupsY, groupsZ);

		ID3D11UnorderedAccessView* nullUavs[8] = {};
		ID3D11Buffer* nullCb = nullptr;
		dc.CSSetUnorderedAccessViews(0, outTextureCount, nullUavs, nullptr);
		if (cb) dc.CSSetConstantBuffers(0, 1, &nullCb);
		dc.CSSetShader(nullptr, nullptr, 0);
		return true;
	}

	void GenerateTextureMips(ID_TEXTURE id) override
	{
		size_t index = id.value - 1;
		if (!id || index >= textures.size()) return;
		auto& t = textures[index];
		if (t.shaderView && t.desc.MipLevels > 1 && (t.desc.MiscFlags & D3D11_RESOURCE_MISC_GENERATE_MIPS) != 0)
		{
			dc.GenerateMips(t.shaderView);
		}
	}

	void ReleaseTexture(ID_TEXTURE id) override
	{
		ReleaseTextureBind(id);
	}

	ID_TEXTURE FindTexture(cstr name) const
	{
		auto i = mapNameToTexture.find(name);
		return i != mapNameToTexture.end() ? i->second : ID_TEXTURE::Invalid();
	}

	bool TryGetTextureDesc(TextureDesc& desc, ID_TEXTURE id) const override
	{
		size_t index = id.value - 1;
		if (index < 0 || index >= textures.size())
		{
			return false;
		}

		const auto& t = textures[index];
		if (!t.texture) return false;
		GetTextureDesc(desc, *t.texture);
		return true;
	}

	Vec2i GetTextureSpan(ID_TEXTURE id) const override
	{
		TextureDesc desc;
		if (!TryGetTextureDesc(OUT desc, id))
		{
			return { 0,0 };
		}

		Vec2i span = { (int32)desc.width, (int32)desc.height };
		return span;
	}

	Vec2i GetRenderTargetSpan(ID_TEXTURE id) const override
	{
		TextureDesc desc;
		if (!TryGetTextureDesc(OUT desc, id))
		{
			auto* backBuffer = specialResources.BackBuffer();
			if (backBuffer)
			{
				Vec2i span = { 0,0 };

				ID3D11Resource* bbResource = nullptr;
				backBuffer->GetResource(OUT &bbResource);
				ID3D11Texture2D* tx2D = nullptr;
				if (SUCCEEDED(bbResource->QueryInterface<ID3D11Texture2D>(&tx2D)))
				{
					D3D11_TEXTURE2D_DESC bbRDesc;
					tx2D->GetDesc(OUT & bbRDesc);
					span = { (int32)bbRDesc.Width, (int32)bbRDesc.Height };
				}
				else
				{
					span = { 0,0 };
				}
				// QueryInterface leaves tx2D null if it fails
				if (tx2D) tx2D->Release();
				bbResource->Release();
				return span;
			}
			else
			{
				return { 0,0 };
			}
		}

		Vec2i span = { (int32)desc.width, (int32)desc.height };
		return span;
	}

	void ShowTextureVenue(IMathsVisitor& visitor) override
	{
		if (orderedTextureList.empty())
		{
			for (auto& t : mapNameToTexture)
			{
				TextureItem item { t.second, (cstr) t.first };
				orderedTextureList.push_back(item);
			}

			std::sort(orderedTextureList.begin(), orderedTextureList.end());
		}

		for (auto& t : orderedTextureList)
		{
			auto& tx = textures[t.id.value - 1];

			D3D11_TEXTURE2D_DESC desc;
			tx.texture->GetDesc(&desc);
			char name[64];
			SafeFormat(name, 64, "TxId %u", t.id.value);
			visitor.ShowSelectableString("overlay.select.texture", name, "  %s - 0x%p. %d x %d. %d levels", t.name.c_str(), (const void*)tx.texture, desc.Width, desc.Height, desc.MipLevels);
		}
	}

	TextureBind& GetTexture(ID_TEXTURE id) override
	{
		size_t index = id.value - 1;
		if (index >= textures.size())
		{
			Throw(0, "%s: Bad texture id", __ROCOCO_FUNCTION__);
		}

		auto& t = textures[index];
		return t;
	}

	TextureBind GetTextureNoThrow(ID_TEXTURE id)
	{
		size_t index = id.value - 1;
		if (index >= textures.size())
		{
			return TextureBind();
		}

		auto& t = textures[index];
		return t;
	}
};

namespace Rococo::DX11
{
	IDX11TextureManager* CreateTextureManager(IO::IInstallation& installation, ID3D11Device& device, ID3D11DeviceContext& dc, IDX11SpecialResources& specialResources)
	{
		return new DX11TextureManager(installation, device, dc, specialResources);
	}
}