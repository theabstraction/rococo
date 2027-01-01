// GPU braid fibres for the Animatrix Braid Editor.
// The CPU uploads centreline samples and one record per fibre. The vertex shader expands SV_VertexID into camera-facing ribbons.

#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include <rococo.io.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Graphics;

static_assert(TXUNIT_HAIR_FIBRE_DESCS == TXUNIT_HAIR_FIBRE_SAMPLES + 1 && TXUNIT_HAIR_FIBRE_PARAMS == TXUNIT_HAIR_FIBRE_SAMPLES + 2,
	"The braid fibre structured buffers are bound together as three consecutive vertex shader slots");

namespace ANON
{
	struct GpuBuffer
	{
		AutoRelease<ID3D11Buffer> buffer;
		AutoRelease<ID3D11ShaderResourceView> srv;
		uint32 capacity = 0;
		uint32 stride = 0;

		void Release()
		{
			srv = nullptr;
			buffer = nullptr;
			capacity = 0;
		}

		bool Ensure(ID3D11Device& device, uint32 newStride, uint32 count, cstr name)
		{
			if (buffer && capacity >= count && stride == newStride) return true;
			Release();
			if (count == 0) return false;
			stride = newStride;
			capacity = count;
			D3D11_BUFFER_DESC desc = {};
			desc.ByteWidth = stride * capacity;
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = stride;
			if (FAILED(device.CreateBuffer(&desc, nullptr, &buffer))) return false;
			DX11::NameDX11Object(buffer, name);
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
			srvDesc.Format = DXGI_FORMAT_UNKNOWN;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
			srvDesc.Buffer.FirstElement = 0;
			srvDesc.Buffer.NumElements = capacity;
			if (FAILED(device.CreateShaderResourceView(buffer, &srvDesc, &srv))) return false;
			return true;
		}

		bool Upload(ID3D11DeviceContext& dc, const void* data, uint32 count)
		{
			if (!buffer || count == 0 || count > capacity) return false;
			D3D11_MAPPED_SUBRESOURCE mapped = {};
			if (FAILED(dc.Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
			memcpy(mapped.pData, data, (size_t)stride * (size_t)count);
			dc.Unmap(buffer, 0);
			return true;
		}
	};

	struct HairFibres : IHairFibreRenderer
	{
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		IO::IInstallation& installation;

		GpuBuffer samples;
		GpuBuffer fibres;
		GpuBuffer constants; // One HairFibreDrawParams record
		AutoRelease<ID3D11VertexShader> vs;
		AutoRelease<ID3D11PixelShader> ps;
		AutoRelease<ID3D11RasterizerState> noCull;
		AutoFree<IExpandingBuffer> loader;
		bool shadersTried = false;
		bool shadersReady = false;
		bool visible = false;
		uint32 vertexCount = 0;
		uint32 drawsIssued = 0;
		uint32 verticesDrawn = 0;
		HairFibreDrawParams params{};

		HairFibres(ID3D11Device& _device, ID3D11DeviceContext& _dc, IO::IInstallation& _installation)
			: device(_device), dc(_dc), installation(_installation), loader(CreateExpandingBuffer(256_kilobytes))
		{
		}

		bool LoadShader(cstr pingPath, bool pixel)
		{
			try
			{
				installation.LoadResource(pingPath, *loader, 256_kilobytes);
			}
			catch (IException&)
			{
				return false;
			}
			if (loader->Length() == 0) return false;
			if (pixel)
			{
				return SUCCEEDED(device.CreatePixelShader(loader->GetData(), loader->Length(), nullptr, &ps));
			}
			return SUCCEEDED(device.CreateVertexShader(loader->GetData(), loader->Length(), nullptr, &vs));
		}

		bool EnsureShaders()
		{
			if (shadersReady) return true;
			if (shadersTried) return false;
			shadersTried = true;
			if (!LoadShader("!shaders/compiled/hair.fibres.vs", false)) return false;
			if (!LoadShader("!shaders/compiled/hair.fibres.ps", true)) return false;

			D3D11_RASTERIZER_DESC rs = {};
			rs.FillMode = D3D11_FILL_SOLID;
			rs.CullMode = D3D11_CULL_NONE;
			rs.DepthClipEnable = TRUE;
			if (FAILED(device.CreateRasterizerState(&rs, &noCull))) return false;

			shadersReady = true;
			return true;
		}

		void Upload(const HairFibreSample* sampleData, int32 sampleCount, const HairFibreDesc* fibreData, int32 fibreCount, const HairFibreDrawParams& drawParams) override
		{
			params = drawParams;
			visible = false;
			vertexCount = 0;
			if (!sampleData || !fibreData || sampleCount <= 0 || fibreCount <= 0) return;
			if (!samples.Ensure(device, sizeof(HairFibreSample), (uint32)sampleCount, "Animatrix braid fibre samples")) return;
			if (!fibres.Ensure(device, sizeof(HairFibreDesc), (uint32)fibreCount, "Animatrix braid fibres")) return;
			if (!samples.Upload(dc, sampleData, (uint32)sampleCount)) return;
			if (!fibres.Upload(dc, fibreData, (uint32)fibreCount)) return;
			if (!constants.Ensure(device, sizeof(HairFibreDrawParams), 1, "Animatrix braid fibre parameters")) return;
			if (!constants.Upload(dc, &params, 1)) return;
			vertexCount = (uint32)fibreCount * params.lengthSegments * 6u;
			visible = vertexCount > 0;
		}

		void SetVisible(bool isVisible) override
		{
			visible = isVisible && vertexCount > 0;
		}

		void Draw() override
		{
			if (!visible || vertexCount == 0) return;
			if (!EnsureShaders()) return;

			dc.IASetInputLayout(nullptr);
			dc.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			ID3D11Buffer* noVB = nullptr;
			UINT zero = 0;
			dc.IASetVertexBuffers(0, 1, &noVB, &zero, &zero);
			dc.VSSetShader(vs, nullptr, 0);
			dc.GSSetShader(nullptr, nullptr, 0);
			dc.PSSetShader(ps, nullptr, 0);
			// All constant-buffer slots b0 to b13 belong to the pipeline, so the fibre parameters are a structured buffer
			ID3D11ShaderResourceView* views[3] = { samples.srv, fibres.srv, constants.srv };
			dc.VSSetShaderResources(TXUNIT_HAIR_FIBRE_SAMPLES, 3, views);
			ID3D11ShaderResourceView* paramView = constants.srv;
			dc.PSSetShaderResources(TXUNIT_HAIR_FIBRE_PARAMS, 1, &paramView);
			dc.RSSetState(noCull);
			dc.Draw(vertexCount, 0);
			drawsIssued++;
			verticesDrawn += vertexCount;

			ID3D11ShaderResourceView* nullViews[3] = {};
			dc.VSSetShaderResources(TXUNIT_HAIR_FIBRE_SAMPLES, 3, nullViews);
			dc.PSSetShaderResources(TXUNIT_HAIR_FIBRE_PARAMS, 1, nullViews);
		}

		HairFibreDrawStats DrawStats() const override
		{
			HairFibreDrawStats stats{};
			stats.shadersTried = shadersTried;
			stats.shadersReady = shadersReady;
			stats.visible = visible;
			stats.drawsIssued = drawsIssued;
			stats.verticesDrawn = verticesDrawn;
			stats.vertexCount = vertexCount;
			return stats;
		}

		void Free() override { delete this; }
	};
}

namespace Rococo::DX11
{
	IHairFibreRenderer* CreateHairFibreRenderer(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation)
	{
		return new ANON::HairFibres(device, dc, installation);
	}
}
