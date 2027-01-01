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

	// The meshes that UpdateDynamicPositionsAndNormals moved to a dynamic vertex buffer, keyed by the index of the mesh, with the CPU copy of their vertices that each update patches
	std::unordered_map<size_t, std::vector<ObjectVertex>> dynamicMeshes;

	struct PhongControlBuffer
	{
		AutoRelease<ID3D11Buffer> buffer;
		AutoRelease<ID3D11ShaderResourceView> srv;
		uint32 capacity = 0;
	};
	std::unordered_map<size_t, PhongControlBuffer> phongControlBuffers;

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
			if (x.phongSamplesBuffer) x.phongSamplesBuffer->Free();
		}

		meshBuffers.clear();
		meshSections.clear();
		dynamicMeshes.clear();
		phongControlBuffers.clear();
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
		dynamicMeshes.erase((size_t)id.value);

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

		if (meshBuffers[id.value].phongSamplesBuffer)
		{
			meshBuffers[id.value].phongSamplesBuffer->Free();
			meshBuffers[id.value].phongSamplesBuffer = nullptr;
		}
		meshBuffers[id.value].phongControlSRV = nullptr;
		phongControlBuffers.erase((size_t)id.value);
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
		dynamicMeshes.erase((size_t)id.value);
		if (m.phongSamplesBuffer)
		{
			m.phongSamplesBuffer->Free();
			m.phongSamplesBuffer = nullptr;
		}
		m.phongControlSRV = nullptr;
		phongControlBuffers.erase((size_t)id.value);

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

	// Copies the bytes of a GPU buffer, immutable or not, to the CPU through a staging buffer
	void ReadBack(ID3D11Buffer& source, void* destination, size_t nBytes)
	{
		D3D11_BUFFER_DESC desc;
		source.GetDesc(&desc);
		if (desc.ByteWidth < nBytes)
		{
			Throw(0, "%s: the buffer has %u bytes, not %llu", __ROCOCO_FUNCTION__, desc.ByteWidth, (unsigned long long) nBytes);
		}

		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;
		desc.StructureByteStride = 0;

		AutoRelease<ID3D11Buffer> staging;
		VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &staging));
		dc.CopyResource(staging, &source);

		D3D11_MAPPED_SUBRESOURCE map;
		VALIDATEDX11(dc.Map(staging, 0, D3D11_MAP_READ, 0, &map));
		memcpy(destination, map.pData, nBytes);
		dc.Unmap(staging, 0);
	}

	void UpdateDynamicPositionsAndNormals(ID_SYS_MESH id, const Vec3* positions, const Vec3* normals, uint32 nVertices) override
	{
		auto& m = GetBuffer(id);
		if (positions == nullptr || normals == nullptr || m.vertexBuffer == nullptr || nVertices == 0 || nVertices != m.numberOfVertices)
		{
			Throw(0, "%s: %u vertices given for mesh %llu, which has %u", __ROCOCO_FUNCTION__, nVertices, (unsigned long long) id.value, m.numberOfVertices);
		}

		auto i = dynamicMeshes.find((size_t)id.value);
		if (i == dynamicMeshes.end())
		{
			// The first update: the vertices are read back once, and the immutable buffer is swapped for a dynamic one
			std::vector<ObjectVertex> copy(nVertices);
			auto* source = static_cast<IDX11IRALVertexDataBuffer*>(m.vertexBuffer)->RawBuffer();
			ReadBack(*source, copy.data(), sizeof(ObjectVertex) * nVertices);

			char name[64];
			SafeFormat(name, "Mesh %llu dynamic vertices", (unsigned long long) id.value);
			auto* dynamicBuffer = new DX11_RAL_DynamicVertexBuffer(device, dc, sizeof(ObjectVertex), nVertices, name);
			m.vertexBuffer->Free();
			m.vertexBuffer = dynamicBuffer;
			i = dynamicMeshes.insert(std::make_pair((size_t)id.value, std::move(copy))).first;
		}

		auto& vertices = i->second;
		if (vertices.size() < nVertices)
		{
			Throw(0, "%s: the dynamic copy of mesh %llu has %llu vertices, fewer than the %u given", __ROCOCO_FUNCTION__, (unsigned long long) id.value, (unsigned long long) vertices.size(), nVertices);
		}
		ObjectVertex* vertexPtr = vertices.data();
		for (uint32 k = 0; k < nVertices; k++)
		{
			vertexPtr[k].position = positions[k];
			vertexPtr[k].normal = normals[k];
		}

		m.vertexBuffer->CopyDataToBuffer(vertices.data(), sizeof(ObjectVertex) * nVertices);
		meshUpdateCount++;
	}

	void SetPhongSamples(ID_SYS_MESH id, const PhongSampleVertex* samples, uint32 nVertices) override
	{
		auto& m = GetBuffer(id);
		if (samples == nullptr || nVertices == 0)
		{
			if (m.phongSamplesBuffer)
			{
				m.phongSamplesBuffer->Free();
				m.phongSamplesBuffer = nullptr;
			}
			return;
		}

		if (nVertices != m.numberOfVertices)
		{
			Throw(E_INVALIDARG, "%s: %u Phong samples given for mesh %llu, which has %u vertices", __ROCOCO_FUNCTION__, nVertices, (unsigned long long) id.value, m.numberOfVertices);
		}

		char name[64];
		SafeFormat(name, "Mesh %llu Phong samples", (unsigned long long) id.value);
		auto* newSamples = DX11::CreateRALImmutableVertexBuffer(device, dc, samples, nVertices, name);
		if (m.phongSamplesBuffer) m.phongSamplesBuffer->Free();
		m.phongSamplesBuffer = newSamples;
	}

	void UpdatePhongControlPoints(ID_SYS_MESH id, const PhongControlPoint* controlPoints, uint32 nControlPoints) override
	{
		auto& m = GetBuffer(id);
		if (controlPoints == nullptr || nControlPoints == 0)
		{
			m.phongControlSRV = nullptr;
			phongControlBuffers.erase((size_t)id.value);
			return;
		}

		auto& entry = phongControlBuffers[(size_t)id.value];
		if (entry.buffer == nullptr || nControlPoints > entry.capacity)
		{
			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = sizeof(PhongControlPoint) * nControlPoints;
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = sizeof(PhongControlPoint);

			AutoRelease<ID3D11Buffer> newBuf;
			VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &newBuf));

			char name[64];
			SafeFormat(name, "Mesh %llu Phong control points", (unsigned long long) id.value);
			DX11::NameDX11Object(newBuf, name);

			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
			ZeroMemory(&srvDesc, sizeof srvDesc);
			srvDesc.Format = DXGI_FORMAT_UNKNOWN;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
			srvDesc.Buffer.FirstElement = 0;
			srvDesc.Buffer.NumElements = nControlPoints;

			AutoRelease<ID3D11ShaderResourceView> newSrv;
			VALIDATEDX11(device.CreateShaderResourceView(newBuf, &srvDesc, &newSrv));

			// Copy assignment, so the entry takes a reference (and releases any smaller buffer it had) and the locals release theirs. Detach would release them here, leaving the entry dangling
			entry.buffer = newBuf;
			entry.srv = newSrv;
			entry.capacity = nControlPoints;
		}

		D3D11_MAPPED_SUBRESOURCE mapped;
		VALIDATEDX11(dc.Map(entry.buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
		memcpy(mapped.pData, controlPoints, sizeof(PhongControlPoint) * nControlPoints);
		dc.Unmap(entry.buffer, 0);

		m.phongControlSRV = reinterpret_cast<RAL::ISysShaderView*>((ID3D11ShaderResourceView*)entry.srv);
		meshUpdateCount++;
	}
};

namespace Rococo::DX11
{
	IDX11Meshes* CreateMeshManager(ID3D11Device& device, ID3D11DeviceContext& dc)
	{
		return new DX11Meshes(device, dc);
	}
}