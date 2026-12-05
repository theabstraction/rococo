#include "dx11.renderer.h"
#include <rococo.renderer.h>
#include "rococo.dx11.api.h"
#include "rococo.textures.h"
#include "dx11helpers.inl"
#include "rococo.imaging.h"

#include <vector>
#include <rococo.hashtable.h>

using namespace Rococo;
using namespace Rococo::DX11;
using namespace Rococo::Graphics::Textures;
using namespace Rococo::Strings;

namespace Rococo::DX11
{	
	struct CubeLoader : public DX11::IColourBitmapLoadEvent
	{
		size_t face;
		int width;
		std::vector<RGBAb> expandedBuffer;

		void OnLoad(const RGBAb* pixels, const Vec2i& span) override
		{
			if (width == 0)
			{
				width = span.x;
				if (span.x != span.y)
				{
					Throw(0, "CubeLoader::OnLoad: image was not sqaure");
				}

				expandedBuffer.resize(6 * width * width);
			}

			if (span.x != width || span.y != width)
			{
				Throw(0, "Image span %d x %d did not match the cube texture face width [%d]", span.x, span.y, width);
			}

			size_t sizeOfImageBytes = width * width * sizeof(RGBAb);
			char* dest = (char*)expandedBuffer.data();
			memcpy(dest + face * sizeOfImageBytes, pixels, sizeOfImageBytes);
		}
	};

	struct CubeTextures: public IDX11CubeTextures
	{
		std::vector<DX11::TextureBind> cubeTextureArray;
		stringmap<ID_CUBE_TEXTURE> nameToCubeTexture;

		ID3D11Device& device;
		ID3D11DeviceContext& dc;

		enum { CUBE_ID_BASE = 100000000 };

		int32 cubeMaterialId[6] = { -1,-1,-1,-1,-1,-1 };

		CubeTextures(ID3D11Device& _device, ID3D11DeviceContext& _dc) : device(_device), dc(_dc)
		{

		}

		virtual ~CubeTextures()
		{
			for (auto& t : cubeTextureArray)
			{
				if (t.shaderView) t.shaderView->Release();
				if (t.texture) t.texture->Release();
			}
		}

		ID_CUBE_TEXTURE CreateCubeTexture(IDX11TextureLoader& textureLoader, cstr path, cstr extension) override
		{
			auto i = nameToCubeTexture.find(path);
			if (i != nameToCubeTexture.end())
			{
				return i->second;
			}

			const char* short_filenames[6] = { "posx", "negx", "posy", "negy", "posz", "negz" };

			CubeLoader cubeloader;
			cubeloader.width = 0;
			cubeloader.face = 0;

			D3D11_SUBRESOURCE_DATA initData[6];

			for (auto f : short_filenames)
			{
				U8FilePath fullpath;
				Format(fullpath, "%s%s.%s", path, f, extension);
				textureLoader.LoadColourBitmapIntoAddress(fullpath, cubeloader);

				size_t sizeofImage = cubeloader.width * cubeloader.width;

				initData[cubeloader.face].pSysMem = cubeloader.expandedBuffer.data() + sizeofImage * cubeloader.face;
				initData[cubeloader.face].SysMemPitch = cubeloader.width * sizeof(RGBAb);
				initData[cubeloader.face].SysMemSlicePitch = 0;

				cubeloader.face++;
			}

			// The cube texture has a full mip chain, so that surfaces with low gloss reflect a blurred environment rather than a sharp mirror image of it. See ModulateWithEnvMap in mplat.api.hlsl
			// The chain is generated on the GPU, which needs the texture to be a render target. Mip 0 of each face is copied from the images, then GenerateMips fills in the rest
			D3D11_TEXTURE2D_DESC desc;
			ZeroMemory(&desc, sizeof(desc));
			desc.Width = cubeloader.width;
			desc.Height = cubeloader.width;
			desc.ArraySize = 6;
			desc.SampleDesc.Count = 1;
			desc.SampleDesc.Quality = 0;
			desc.MipLevels = 0; // The full chain
			desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
			desc.CPUAccessFlags = 0;
			desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;

			ID3D11Texture2D* pTexCube = nullptr;

			// Textures with D3D11_RESOURCE_MISC_GENERATE_MIPS cannot be given initial data
			VALIDATEDX11(device.CreateTexture2D(&desc, nullptr, &pTexCube));
			NameDX11Object(pTexCube, path);

			D3D11_TEXTURE2D_DESC createdDesc;
			pTexCube->GetDesc(&createdDesc);

			for (UINT face = 0; face < 6; face++)
			{
				dc.UpdateSubresource(pTexCube, D3D11CalcSubresource(0, face, createdDesc.MipLevels), nullptr, initData[face].pSysMem, initData[face].SysMemPitch, 0);
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC srDesc;
			srDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			srDesc.TextureCube.MipLevels = (UINT) -1; // All the mips from MostDetailedMip down
			srDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
			srDesc.TextureCube.MostDetailedMip = 0;

			ID3D11ShaderResourceView* view = nullptr;
			HRESULT hr = device.CreateShaderResourceView(pTexCube, &srDesc, &view);
			if FAILED(hr)
			{
				pTexCube->Release();
				Throw(hr, "DX11Renderer::CreateCubeTexture: Error creating shader resource view for cube texture");
			}

			NameDX11Object(view, path, "srv");

			dc.GenerateMips(view);

			DX11::TextureBind tb;
			tb.shaderView = view;
			tb.texture = pTexCube;

			cubeTextureArray.push_back(tb);

			size_t index = cubeTextureArray.size() + CUBE_ID_BASE;
			auto id = ID_CUBE_TEXTURE{ index };

			nameToCubeTexture[path] = id;

			return id;
		}
		void Free() override
		{
			delete this;
		}

		ID3D11ShaderResourceView* GetShaderView(ID_CUBE_TEXTURE id) override
		{
			size_t index = id.value - CUBE_ID_BASE - 1;
			if (index < cubeTextureArray.size())
			{
				return cubeTextureArray[index].shaderView;
			}
			else
			{
				return nullptr;
			}
		}

		ID_CUBE_TEXTURE CreateCubeTextureFromMaterialArray(int32 XMaxFace, int32 XMinFace, int32 YMaxFace, int32 YMinFace, int32 ZMaxFace, int32 ZMinFace, IDX11BitmapArray& materialArray) override
		{
			int32 newMaterialids[6] = { XMaxFace, XMinFace, YMaxFace, YMinFace, ZMaxFace, ZMinFace };

			D3D11_TEXTURE2D_DESC desc;
			ZeroMemory(&desc, sizeof(desc));
			desc.Width = materialArray.Width();
			desc.Height = materialArray.Width();
			desc.ArraySize = 6;
			desc.SampleDesc.Count = 1;
			desc.SampleDesc.Quality = 0;
			desc.MipLevels = 1;
			desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.CPUAccessFlags = 0;
			desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;

			AutoRelease<ID3D11Texture2D> pTexCube = nullptr;
			VALIDATEDX11(device.CreateTexture2D(&desc, nullptr, &pTexCube));

			char skyboxName[128];
			Strings::SafeFormat(skyboxName, "Skybox cube from material array [%d %d %d %d %d %d]", XMaxFace, XMinFace, YMaxFace, YMinFace, ZMaxFace, ZMinFace);
			NameDX11Object(pTexCube, skyboxName);

			ID3D11ShaderResourceView* view = nullptr;
			D3D11_SHADER_RESOURCE_VIEW_DESC srDesc;
			srDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			srDesc.TextureCube.MipLevels = 1;
			srDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
			srDesc.TextureCube.MostDetailedMip = 0;

			HRESULT hr = device.CreateShaderResourceView(pTexCube, &srDesc, &view);
			if FAILED(hr)
			{
				// pTexCube is an AutoRelease, so it releases the texture as the exception unwinds
				Throw(hr, "DX11Renderer::SyncCubeTexture: Error creating shader resource view for cube texture");
			}

			NameDX11Object(view, skyboxName, "srv");

			for (UINT i = 0; i < 6; ++i)
			{
				if (cubeMaterialId[i] != newMaterialids[i])
				{
					cubeMaterialId[i] = newMaterialids[i];

					D3D11_BOX srcbox;
					srcbox.left = 0;
					srcbox.top = 0;
					srcbox.front = 0;
					srcbox.right = materialArray.Width();
					srcbox.bottom = materialArray.Width();
					srcbox.back = 1;

					UINT subresourceIndex = D3D11CalcSubresource(0, cubeMaterialId[i], materialArray.Binding().desc.MipLevels);
					dc.CopySubresourceRegion(pTexCube, i, 0, 0, 0, materialArray.Binding().texture, subresourceIndex, &srcbox);
				}
			}

			pTexCube->GetDesc(&desc);
			pTexCube->AddRef();
			cubeTextureArray.push_back(TextureBind{ desc, pTexCube.Detach(), view });
			size_t index = CUBE_ID_BASE + cubeTextureArray.size();
			return ID_CUBE_TEXTURE(index);
		}

		ID_CUBE_TEXTURE AddCubeTexture(ID3D11Texture2D* texture, ID3D11ShaderResourceView* shaderView) override;
		void ReleaseCubeTexture(ID_CUBE_TEXTURE id) override;
	};

	ID_CUBE_TEXTURE CubeTextures::AddCubeTexture(ID3D11Texture2D* texture, ID3D11ShaderResourceView* shaderView)
	{
		if (!texture || !shaderView)
		{
			Throw(0, "%s: null texture or shader view", __ROCOCO_FUNCTION__);
		}

		TextureBind tb;
		texture->GetDesc(&tb.desc);
		tb.texture = texture;
		tb.shaderView = shaderView;
		cubeTextureArray.push_back(tb);
		return ID_CUBE_TEXTURE(CUBE_ID_BASE + cubeTextureArray.size());
	}

	void CubeTextures::ReleaseCubeTexture(ID_CUBE_TEXTURE id)
	{
		size_t index = id.value - CUBE_ID_BASE - 1;
		if (index >= cubeTextureArray.size())
		{
			return;
		}

		auto& t = cubeTextureArray[index];
		if (t.shaderView) t.shaderView->Release();
		if (t.texture) t.texture->Release();
		t.shaderView = nullptr;
		t.texture = nullptr;
	}

	IDX11CubeTextures* CreateCubeTextureManager(ID3D11Device& device, ID3D11DeviceContext& dc)
	{
		return new CubeTextures(device, dc);
	}
}