#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include <RAL/RAL.h>
#include "dx11helpers.inl"
#include "dx11buffers.inl"
#include <vector>
#include <unordered_map>

using namespace Rococo::DX11;
using namespace Rococo::Strings;
using namespace Rococo::RAL;
using namespace Rococo::Graphics;

struct DX11Meshes : public IDX11Meshes
{
	ID3D11Device& device;
	ID3D11DeviceContext& dc;

	std::vector<RAL::RALMeshBuffer> meshBuffers;

	// The sections of the meshes that have them, keyed by the index of the mesh. RALMeshBuffer::sections points into the vector, which only changes in SetMeshSections and RemoveSections
	std::unordered_map<size_t, std::vector<RAL::RALMeshSection>> meshSections;

	int64 meshUpdateCount = 0;

	DX11Meshes(ID3D11Device& _device, ID3D11DeviceContext& _dc): device(_device), dc(_dc)
	{

	}

	virtual ~DX11Meshes()
	{
		ClearMeshes();
	}

	void Free() override
	{
		delete this;
	}

	ID_SYS_MESH CreateTriangleMesh(const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) override
	{
		char meshName[64];
		SafeFormat(meshName, "Mesh %llu vertices", (unsigned long long) meshBuffers.size());
		char weightsName[64];
		SafeFormat(weightsName, "Mesh %llu bone weights", (unsigned long long) meshBuffers.size());

		auto* meshBuffer = vertices ? DX11::CreateRALImmutableVertexBuffer(device, dc, vertices, nVertices, meshName) : nullptr;
		auto* weightsBuffer = weights ? DX11::CreateRALImmutableVertexBuffer(device, dc, weights, nVertices, weightsName) : nullptr;
		meshBuffers.push_back(RAL::RALMeshBuffer{ meshBuffer, weightsBuffer, nVertices, RAL::PrimitiveTopology::TRIANGLELIST, ID_PIXEL_SHADER(), ID_PIXEL_SHADER(), ID_VERTEX_SHADER(), ID_VERTEX_SHADER(), false, false });
		int32 index = (int32)meshBuffers.size();
		return ID_SYS_MESH(index - 1);
	}

	ID_SYS_MESH CreateSkyMesh(const SkyVertex* vertices, uint32 nVertices) override
	{
		char meshName[64];
		SafeFormat(meshName, "Sky mesh %llu vertices", (unsigned long long) meshBuffers.size());

		auto* meshBuffer = vertices ? DX11::CreateRALImmutableVertexBuffer(device, dc, vertices, nVertices, meshName) : nullptr;
		meshBuffers.push_back(RAL::RALMeshBuffer{ meshBuffer, nullptr, nVertices, RAL::PrimitiveTopology::TRIANGLELIST, ID_PIXEL_SHADER(), ID_PIXEL_SHADER(), ID_VERTEX_SHADER(), ID_VERTEX_SHADER(), false, false });
		int32 index = (int32)meshBuffers.size();
		return ID_SYS_MESH(index - 1);
	}

	void GetMeshDesc(char desc[256], ID_SYS_MESH id) override
	{
		if (!id || id.value >= meshBuffers.size())
		{
			CopyString(desc, 256, "invalid id");
		}
		else
		{
			auto& m = meshBuffers[id.value];

			if (m.vertexBuffer)
			{
				UINT byteWidth = 0;
				D3D11_BUFFER_DESC bdesc;
				ToDX11(*m.vertexBuffer).GetDesc(&bdesc);
				byteWidth += bdesc.ByteWidth;

				if (m.weightsBuffer)
				{
					ToDX11(*m.weightsBuffer).GetDesc(&bdesc);
					byteWidth += bdesc.ByteWidth;
				}
				SafeFormat(desc, 256, " %p %6d %svertices. %6u bytes", m.vertexBuffer, m.numberOfVertices, m.weightsBuffer != nullptr ? "(weighted) " : "", byteWidth);
			}
			else
			{
				CopyString(desc, 256, "Null object");
			}
		}
	}

	void SetShadowCasting(ID_SYS_MESH id, boolean32 isActive) override
	{
		if (!id || id.value >= meshBuffers.size())
		{
			Throw(0, "DX11ApRenderer::SetShadowCasting(...): unknown id");
		}
		else
		{
			auto& m = meshBuffers[id.value];
			m.disableShadowCasting = !isActive;
		}
	}

	void ShowVenue(IMathsVisitor& visitor) override
	{
		visitor.ShowDecimal("Number of meshes", (int64)meshBuffers.size());
		visitor.ShowDecimal("Mesh updates", meshUpdateCount);
	}

	void ClearMeshes() override
	{
		for (auto& x : meshBuffers)
		{
			if (x.vertexBuffer) x.vertexBuffer->Free();
			if (x.weightsBuffer) x.weightsBuffer->Free();
		}

		meshBuffers.clear();
		meshSections.clear();
	}

	void RemoveSections(size_t index, RAL::RALMeshBuffer& m)
	{
		m.sections = nullptr;
		m.numberOfSections = 0;
		meshSections.erase(index);
	}

	void SetMeshSections(ID_SYS_MESH id, const RAL::RALMeshSection* sections, uint32 nSections) override
	{
		auto& m = GetBuffer(id);

		if (nSections > 0 && sections == nullptr)
		{
			Throw(E_INVALIDARG, "%s: %u sections were specified, but the section array was null", __ROCOCO_FUNCTION__, nSections);
		}

		if (m.topology != RAL::PrimitiveTopology::TRIANGLELIST)
		{
			Throw(E_INVALIDARG, "%s: only triangle list meshes can have sections", __ROCOCO_FUNCTION__);
		}

		for (uint32 i = 0; i < nSections; i++)
		{
			const auto& s = sections[i];

			// The sum is 64 bit, so it cannot wrap
			uint64 end = (uint64)s.firstVertex + (uint64)s.vertexCount;
			if ((s.firstVertex % 3) != 0 || (s.vertexCount % 3) != 0 || end > (uint64)m.numberOfVertices)
			{
				Throw(E_INVALIDARG, "%s: section %u, %u vertices from vertex %u, is not a whole number of triangles within the %u vertices of the mesh", __ROCOCO_FUNCTION__, i, s.vertexCount, s.firstVertex, m.numberOfVertices);
			}
		}

		if (nSections == 0)
		{
			RemoveSections(id.value, m);
			return;
		}

		auto& store = meshSections[id.value];
		store.assign(sections, sections + nSections);

		m.sections = store.data();
		m.numberOfSections = nSections;
	}

	void DeleteMesh(ID_SYS_MESH id) override
	{
		if (id.value < 0 || id.value >= meshBuffers.size()) Throw(0, "DX11AppRenderer::DeleteMesh(...): Bad ID_SYS_MESH");

		meshBuffers[id.value].numberOfVertices = 0;
		RemoveSections(id.value, meshBuffers[id.value]);

		if (meshBuffers[id.value].vertexBuffer)
		{
			meshBuffers[id.value].vertexBuffer->Free();
			meshBuffers[id.value].vertexBuffer = nullptr;
		}

		if (meshBuffers[id.value].weightsBuffer)
		{
			meshBuffers[id.value].weightsBuffer->Free();
			meshBuffers[id.value].weightsBuffer = nullptr;
		}
	}

	RAL::RALMeshBuffer& GetBuffer(ID_SYS_MESH id) override
	{
		if (id.value < 0 || id.value >= meshBuffers.size())
		{
			Throw(E_INVALIDARG, "renderer.SetSpecialAmbientShader(ID_SYS_MESH id, ....) - Bad id ");
		}

		auto& m = meshBuffers[id.value];
		return m;
	}

	void UpdateMesh(ID_SYS_MESH id, const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) override
	{
		auto& m = GetBuffer(id);

		meshUpdateCount++;

		RemoveSections(id.value, m);

		m.numberOfVertices = nVertices;

		char meshName[64];
		SafeFormat(meshName, "Mesh %llu vertices", (unsigned long long) id.value);
		char weightsName[64];
		SafeFormat(weightsName, "Mesh %llu bone weights", (unsigned long long) id.value);

		auto* newMesh = vertices != nullptr ? DX11::CreateRALImmutableVertexBuffer(device, dc, vertices, nVertices, meshName) : nullptr;
		auto* newWeights = weights != nullptr ? DX11::CreateRALImmutableVertexBuffer(device, dc, weights, nVertices, weightsName) : nullptr;

		if (m.vertexBuffer) m.vertexBuffer->Free();
		m.vertexBuffer = newMesh;

		if (m.weightsBuffer) m.weightsBuffer->Free();
		m.weightsBuffer = newWeights;
	}
};

namespace Rococo::DX11
{
	IDX11Meshes* CreateMeshManager(ID3D11Device& device, ID3D11DeviceContext& dc)
	{
		return new DX11Meshes(device, dc);
	}
}