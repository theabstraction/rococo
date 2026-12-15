// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Render target snapshots: a target is copied to a staging texture, mapped, decoded on the CPU by Snapshots::Decode and made a volatile bitmap. See rococo.renderer.snapshots.h
#include "dx11.renderer.h"
#include "dx11helpers.inl"
#include <rococo.strings.h>
#include <algorithm>
#include <vector>
#include <string>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace
{
	ESnapshotTexelFormat ToSnapshotFormat(DXGI_FORMAT format)
	{
		switch (format)
		{
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
		case DXGI_FORMAT_R8G8B8A8_TYPELESS:
			return ESnapshotTexelFormat::RGBA8_UNorm;
		case DXGI_FORMAT_B8G8R8A8_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8A8_TYPELESS:
			return ESnapshotTexelFormat::BGRA8_UNorm;
		case DXGI_FORMAT_R8_UNORM:
			return ESnapshotTexelFormat::R8_UNorm;
		case DXGI_FORMAT_R16_FLOAT:
			return ESnapshotTexelFormat::R16_Float;
		case DXGI_FORMAT_R32_FLOAT:
		case DXGI_FORMAT_R32_TYPELESS:
		case DXGI_FORMAT_D32_FLOAT:
			return ESnapshotTexelFormat::R32_Float;
		case DXGI_FORMAT_R32G32_FLOAT:
			return ESnapshotTexelFormat::RG32_Float;
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
			return ESnapshotTexelFormat::RGBA16_Float;
		case DXGI_FORMAT_R16G16B16A16_SNORM:
			return ESnapshotTexelFormat::RGBA16_SNorm;
		case DXGI_FORMAT_R32G32B32A32_FLOAT:
			return ESnapshotTexelFormat::RGBA32_Float;
		case DXGI_FORMAT_R24G8_TYPELESS:
		case DXGI_FORMAT_D24_UNORM_S8_UINT:
			return ESnapshotTexelFormat::D24_UNorm_S8_UInt;
		default:
			return ESnapshotTexelFormat::Unknown;
		}
	}

	struct TargetEntry
	{
		std::string name;
		Vec2i span;
		ESnapshotTexelFormat format;
	};

	struct DX11Snapshots final : Rococo::DX11::IDX11SnapshotsSupervisor
	{
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		Rococo::DX11::IDX11TextureManager& textures;
		std::vector<TargetEntry> targets;
		std::vector<RGBAb> pixels;

		DX11Snapshots(ID3D11Device& _device, ID3D11DeviceContext& _dc, Rococo::DX11::IDX11TextureManager& _textures) : device(_device), dc(_dc), textures(_textures)
		{
		}

		void Free() override
		{
			delete this;
		}

		int32 TargetCount() override
		{
			targets.clear();

			textures.ForEachSnapshotSource([this](cstr name, ID3D11Texture2D& texture)
				{
					D3D11_TEXTURE2D_DESC desc;
					texture.GetDesc(&desc);

					// Multisampled targets and texture arrays cannot be copied to a single staging texture
					if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1 || desc.Width == 0 || desc.Height == 0)
					{
						return;
					}

					targets.push_back(TargetEntry{ name, Vec2i{ (int32)desc.Width, (int32)desc.Height }, ToSnapshotFormat(desc.Format) });
				}
			);

			std::sort(targets.begin(), targets.end(), [](const TargetEntry& a, const TargetEntry& b) { return a.name < b.name; });

			return (int32)targets.size();
		}

		bool TryGetTarget(int32 index, OUT SnapshotTargetInfo& info) override
		{
			if (index < 0 || index >= (int32)targets.size())
			{
				return false;
			}

			auto& t = targets[index];
			info.name = t.name.c_str();
			info.span = t.span;
			info.format = t.format;
			info.defaultView = Snapshots::ChooseView(t.format, info.name);
			return true;
		}

		SnapshotResult TakeSnapshot(cstr targetName, ESnapshotView view, Vec2i maxSpan) override
		{
			if (targetName == nullptr || *targetName == 0)
			{
				Throw(0, "%s: blank target name", __ROCOCO_FUNCTION__);
			}

			if (maxSpan.x <= 0 || maxSpan.y <= 0)
			{
				Throw(0, "%s(%s): the maximum span %d x %d is not positive", __ROCOCO_FUNCTION__, targetName, maxSpan.x, maxSpan.y);
			}

			ID3D11Texture2D* source = nullptr;
			textures.ForEachSnapshotSource([targetName, &source](cstr name, ID3D11Texture2D& texture)
				{
					if (source == nullptr && Eq(name, targetName))
					{
						source = &texture;
					}
				}
			);

			if (source == nullptr)
			{
				Throw(0, "%s: there is no render target named %s", __ROCOCO_FUNCTION__, targetName);
			}

			D3D11_TEXTURE2D_DESC desc;
			source->GetDesc(&desc);

			ESnapshotTexelFormat format = ToSnapshotFormat(desc.Format);
			if (format == ESnapshotTexelFormat::Unknown)
			{
				Throw(0, "%s: %s has DXGI format %u, which snapshots cannot decode", __ROCOCO_FUNCTION__, targetName, (uint32)desc.Format);
			}

			if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1)
			{
				Throw(0, "%s: %s is multisampled or an array", __ROCOCO_FUNCTION__, targetName);
			}

			D3D11_TEXTURE2D_DESC stagingDesc = desc;
			stagingDesc.MipLevels = 1;
			stagingDesc.Usage = D3D11_USAGE_STAGING;
			stagingDesc.BindFlags = 0;
			stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			stagingDesc.MiscFlags = 0;

			// The staging texture lives only for the duration of this call, so it is not named
			AutoRelease<ID3D11Texture2D> staging;
			VALIDATEDX11(device.CreateTexture2D(&stagingDesc, nullptr, &staging));

			// Mip 0 only. A depth-stencil source must be copied whole, so no box is given
			dc.CopySubresourceRegion(staging, 0, 0, 0, 0, source, 0, nullptr);

			Vec2i sourceSpan{ (int32)desc.Width, (int32)desc.Height };
			Vec2i outSpan = Snapshots::FitSpan(sourceSpan, maxSpan);
			pixels.resize((size_t)outSpan.x * (size_t)outSpan.y);

			D3D11_MAPPED_SUBRESOURCE mapped;
			VALIDATEDX11(dc.Map(staging, 0, D3D11_MAP_READ, 0, &mapped));

			Snapshots::DecodeResult decoded;

			try
			{
				Snapshots::SnapshotSource ss;
				ss.texels = (const uint8*)mapped.pData;
				ss.rowPitch = mapped.RowPitch;
				ss.span = sourceSpan;
				ss.format = format;
				decoded = Snapshots::Decode(ss, view, targetName, pixels.data(), outSpan);
			}
			catch (...)
			{
				dc.Unmap(staging, 0);
				throw;
			}

			dc.Unmap(staging, 0);

			char bitmapName[256];
			SafeFormat(bitmapName, "#snapshot/%s", targetName);

			SnapshotResult result;
			result.bitmap = textures.SetVolatileBitmapPixels(bitmapName, pixels.data(), outSpan);
			result.span = outSpan;
			result.sourceSpan = sourceSpan;
			result.format = format;
			result.view = decoded.view;
			result.minValue = decoded.minValue;
			result.maxValue = decoded.maxValue;
			result.nonFiniteCount = decoded.nonFiniteCount;
			result.checksum = Snapshots::Checksum(pixels.data(), pixels.size());
			return result;
		}
	};
}

namespace Rococo::DX11
{
	IDX11SnapshotsSupervisor* CreateSnapshots(ID3D11Device& device, ID3D11DeviceContext& dc, IDX11TextureManager& textures)
	{
		return new DX11Snapshots(device, dc, textures);
	}
}
