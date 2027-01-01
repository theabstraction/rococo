// GPU braid fibres for the Animatrix Braid Editor.
// The CPU uploads centreline samples and one record per fibre. The vertex shader expands SV_VertexID into camera-facing ribbons.

#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include <rococo.io.h>
#include <string.h>
#include <vector>
#include <assert.h>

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
		AutoRelease<ID3D11BlendState> edgeBlend;          // Edge pass: alpha blend on colour only, the other G-buffer targets take the fibre's values
		AutoRelease<ID3D11BlendState> noBlend;            // Core pass and opaque path
		AutoRelease<ID3D11DepthStencilState> depthWrite;  // Core pass and opaque path: depth test and depth write
		AutoRelease<ID3D11DepthStencilState> depthTestOnly; // Edge pass: depth test, no depth write
		AutoFree<IExpandingBuffer> loader;
		bool shadersTried = false;
		bool shadersReady = false;
		bool visible = false;
		uint32 vertexCount = 0;
		std::vector<Vec3> centres;   // CPU copy of the bundle sample centres, for ordering the draws back to front
		Vec3 eye{ 0.0f, 0.0f, 0.0f };
		bool hasEye = false;
		struct DrawRange
		{
			uint32 start;
			uint32 count;
		};
		std::vector<DrawRange> ranges;
		uint32 drawsIssued = 0;
		uint32 verticesDrawn = 0;
		float passMode = 0.0f; // pad2 written for the pass being drawn: 1 opaque, 2 cores, 3 edges
		bool rangesCoverAll = true;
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

			D3D11_BLEND_DESC bd = {};
			bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			if (FAILED(device.CreateBlendState(&bd, &noBlend))) return false;
			DX11::NameDX11Object(noBlend, "Animatrix braid fibre no blend");

			// Standard alpha blend on the colour target. Blending the other targets would mix the encoded fibre tangent in depth.y
			// and the glint in position.w with whatever lies behind, so those are written unblended
			bd.IndependentBlendEnable = TRUE;
			bd.RenderTarget[0].BlendEnable = TRUE;
			bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
			bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
			bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			for (int32 i = 1; i < 4; i++)
			{
				bd.RenderTarget[i].BlendEnable = FALSE;
				bd.RenderTarget[i].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			}
			if (FAILED(device.CreateBlendState(&bd, &edgeBlend))) return false;
			DX11::NameDX11Object(edgeBlend, "Animatrix braid fibre edge blend");

			D3D11_DEPTH_STENCIL_DESC dd = {};
			dd.DepthEnable = TRUE;
			dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			if (FAILED(device.CreateDepthStencilState(&dd, &depthWrite))) return false;
			DX11::NameDX11Object(depthWrite, "Animatrix braid fibre depth write");
			dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			if (FAILED(device.CreateDepthStencilState(&dd, &depthTestOnly))) return false;
			DX11::NameDX11Object(depthTestOnly, "Animatrix braid fibre depth test only");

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
			centres.resize((size_t)sampleCount);
			for (int32 i = 0; i < sampleCount; i++) centres[(size_t)i] = sampleData[i].centre;
			if (!fibres.Upload(dc, fibreData, (uint32)fibreCount)) return;
			if (!constants.Ensure(device, sizeof(HairFibreDrawParams), 1, "Animatrix braid fibre parameters")) return;
			if (!constants.Upload(dc, &params, 1)) return;
			vertexCount = (uint32)fibreCount * params.lengthSegments * 6u;
			visible = vertexCount > 0;
		}

		void SetEye(cr_vec3 viewEye) override
		{
			eye = viewEye;
			hasEye = true;
		}

		void SetVisible(bool isVisible) override
		{
			visible = isVisible && vertexCount > 0;
		}

		// Writes the pass mode into pad2 of the parameter record: 1 opaque dithered, 2 opaque cores, 3 blended edges
		bool SetPassMode(float mode)
		{
			passMode = mode;
			HairFibreDrawParams p = params;
			p.pad2 = mode;
			p.drawStart = 0;
			return constants.Upload(dc, &p, 1);
		}

		// Builds the draw ranges of one pass: for each stretch of segments where the back-to-front order of the bundles stays the same,
		// one range per bundle, farthest bundle first. The order comes from the distance of each bundle centreline to the eye, so it follows the camera.
		// Without an eye, or if the layout is unexpected, one range draws everything as before
		void BuildRanges()
		{
			ranges.clear();
			const uint32 bundles = params.bundleCount;
			const uint32 segments = params.lengthSegments;
			const uint32 samplesPerBundle = params.sampleCount;
			const bool canSort = hasEye && bundles >= 1 && bundles <= 8 && segments >= 1 && samplesPerBundle >= 2
				&& centres.size() >= (size_t)bundles * (size_t)samplesPerBundle && params.fibreCount % bundles == 0;
			if (!canSort)
			{
				DrawRange all{};
				all.count = vertexCount;
				ranges.push_back(all);
				return;
			}

			const uint32 perBundle = params.fibreCount / bundles;
			const uint32 vertsPerBundleSegment = perBundle * 6u;
			const Vec3* pCentres = centres.data();

			int32 order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
			int32 runOrder[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
			uint32 runStart = 0;
			for (uint32 seg = 0; seg <= segments; seg++)
			{
				bool same = false;
				if (seg < segments)
				{
					// Farthest first, by insertion sort of the few bundles
					float distSq[8] = {};
					for (uint32 b = 0; b < bundles; b++)
					{
						order[b] = (int32)b;
						const Vec3& c0 = pCentres[b * samplesPerBundle + seg];
						const Vec3& c1 = pCentres[b * samplesPerBundle + min(seg + 1, samplesPerBundle - 1)];
						const Vec3 d = (c0 + c1) * 0.5f - eye;
						distSq[b] = d.x * d.x + d.y * d.y + d.z * d.z;
					}
					for (uint32 i = 1; i < bundles; i++)
					{
						const int32 key = order[i];
						uint32 j = i;
						while (j > 0 && distSq[order[j - 1]] < distSq[key])
						{
							order[j] = order[j - 1];
							j--;
						}
						order[j] = key;
					}
					same = seg > runStart || seg == 0;
					if (seg == 0)
					{
						for (uint32 b = 0; b < bundles; b++) runOrder[b] = order[b];
						same = true;
					}
					else
					{
						for (uint32 b = 0; b < bundles; b++)
						{
							if (runOrder[b] != order[b]) same = false;
						}
					}
				}
				if (!same)
				{
					for (uint32 b = 0; b < bundles; b++)
					{
						const uint32 bundle = (uint32)runOrder[b];
						DrawRange r{};
						r.start = (bundle * segments + runStart) * vertsPerBundleSegment;
						r.count = (seg - runStart) * vertsPerBundleSegment;
						ranges.push_back(r);
					}
					runStart = seg;
					for (uint32 b = 0; b < bundles; b++) runOrder[b] = order[b];
				}
			}
		}

		// Sum of the range counts. Each pass must draw every fibre vertex exactly once
		uint32 RangeVertexTotal() const
		{
			uint32 total = 0;
			const DrawRange* pRanges = ranges.data();
			for (size_t i = 0; i < ranges.size(); i++)
			{
				if (pRanges[i].start > vertexCount || pRanges[i].count > vertexCount - pRanges[i].start) return 0;
				total += pRanges[i].count;
			}
			return total;
		}

		void DrawAll()
		{
			HairFibreDrawParams p = params;
			p.pad2 = passMode;
			p.drawStart = 0;
			constants.Upload(dc, &p, 1);
			dc.Draw(vertexCount, 0);
			drawsIssued++;
			verticesDrawn += vertexCount;
		}

		// D3D11 Draw does not add StartVertexLocation to SV_VertexID, which always counts from 0, so the range start goes in the parameters
		void DrawRanges()
		{
			const uint32 total = RangeVertexTotal();
#ifdef _DEBUG
			assert(total == vertexCount); // Each pass must draw every fibre vertex exactly once
#endif
			if (total != vertexCount)
			{
				rangesCoverAll = false;
				DrawAll();
				return;
			}
			const DrawRange* pRanges = ranges.data();
			for (size_t i = 0; i < ranges.size(); i++)
			{
				if (pRanges[i].count == 0) continue;
				HairFibreDrawParams p = params;
				p.pad2 = passMode;
				p.drawStart = pRanges[i].start;
				if (!constants.Upload(dc, &p, 1)) continue;
				dc.Draw(pRanges[i].count, 0);
				drawsIssued++;
				verticesDrawn += pRanges[i].count;
			}
		}

		void Draw() override
		{
			if (!visible || vertexCount == 0) return;
			if (!EnsureShaders()) return;

			drawsIssued = 0;
			verticesDrawn = 0;
			rangesCoverAll = true;

			// Remember the pipeline's blend and depth state, and put it back afterwards
			ID3D11BlendState* previousBlend = nullptr;
			FLOAT previousFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			UINT previousMask = 0xffffffff;
			dc.OMGetBlendState(&previousBlend, previousFactor, &previousMask);
			ID3D11DepthStencilState* previousDepth = nullptr;
			UINT previousStencil = 0;
			dc.OMGetDepthStencilState(&previousDepth, &previousStencil);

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

			BuildRanges();

			const FLOAT blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			if (params.pad2 > 0.5f)
			{
				// Opaque path for a later bake: one dithered pass, no blending, depth writes on
				SetPassMode(1.0f);
				dc.OMSetBlendState(noBlend, blendFactor, 0xffffffff);
				dc.OMSetDepthStencilState(depthWrite, 0);
				DrawRanges();
			}
			else
			{
				// Generator view. First the opaque cores, coverage alpha 0.5 and above, writing depth
				SetPassMode(2.0f);
				dc.OMSetBlendState(noBlend, blendFactor, 0xffffffff);
				dc.OMSetDepthStencilState(depthWrite, 0);
				DrawRanges();

				// Then the soft edges, thin fibres and strays, blended, depth tested against the cores but not writing depth
				SetPassMode(3.0f);
				dc.OMSetBlendState(edgeBlend, blendFactor, 0xffffffff);
				dc.OMSetDepthStencilState(depthTestOnly, 0);
				DrawRanges();
			}

			dc.OMSetBlendState(previousBlend, previousFactor, previousMask);
			dc.OMSetDepthStencilState(previousDepth, previousStencil);
			if (previousBlend) previousBlend->Release();
			if (previousDepth) previousDepth->Release();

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
			stats.rangesCoverAll = rangesCoverAll;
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
