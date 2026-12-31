// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// GPU compute cloth solver for the DX11 renderer (see IGPUClothSolver in rococo.cloth.gpu.h and cloth.*.cs.hlsl).
// Runs Verlet integration, gusting triangle wind, CSR-gather Jacobi link passes, tethers, capsules, 3D SDF mesh + chord collisions,
// partition plane, parallel-reduced damping, speed clamp, and area-weighted vertex normals on DirectCompute (cs_5_0).
// If compiled .cs shaders are missing or device creation fails, IsAvailable() returns false and ClothPhysics falls back to CPU.
#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include <rococo.io.h>
#include <rococo.maths.h>
#include <rococo.os.h>
#include <vector>
#include <string.h>
#include <math.h>
#include <algorithm>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Maths::Physics;

namespace
{
	constexpr UINT CLOTH_GROUP_SIZE = 256;

	inline UINT DispatchCount(uint32 elements)
	{
		return (elements + CLOTH_GROUP_SIZE - 1) / CLOTH_GROUP_SIZE;
	}

	struct GPUClothParticleGPU
	{
		Vec3 position{ 0, 0, 0 };
		float inverseMass = 0.0f;
		Vec3 previous{ 0, 0, 0 };
		float radius = 0.0f;
		float floorPush = 0.0f;
		float pad[3] = { 0, 0, 0 };
	};
	static_assert(sizeof(GPUClothParticleGPU) == 48, "GPUClothParticleGPU size mismatch");

	struct GPUClothTriangleGPU
	{
		int32 a = 0;
		int32 b = 0;
		int32 c = 0;
		int32 pad = 0;
	};
	static_assert(sizeof(GPUClothTriangleGPU) == 16, "GPUClothTriangleGPU size mismatch");

	struct GPUClothEdgeGPU
	{
		int32 a = 0;
		int32 b = 0;
	};
	static_assert(sizeof(GPUClothEdgeGPU) == 8, "GPUClothEdgeGPU size mismatch");

	struct GPUClothCapsuleGPU
	{
		Vec3 a{ 0, 0, 0 };
		float radius = 0.0f;
		Vec3 b{ 0, 0, 0 };
		float pad = 0.0f;
	};
	static_assert(sizeof(GPUClothCapsuleGPU) == 32, "GPUClothCapsuleGPU size mismatch");

	struct GPUClothTetherGPU
	{
		Vec3 target{ 0, 0, 0 };
		float stiffness = 0.0f;
		float maxDistance = 0.0f;
		float pad[3] = { 0, 0, 0 };
	};
	static_assert(sizeof(GPUClothTetherGPU) == 32, "GPUClothTetherGPU size mismatch");

	struct GPUClothChordDeltaGPU
	{
		Vec3 posDelta{ 0, 0, 0 };
		uint32 hit = 0;
		Vec3 prevDelta{ 0, 0, 0 };
		float pad = 0.0f;
	};
	static_assert(sizeof(GPUClothChordDeltaGPU) == 32, "GPUClothChordDeltaGPU size mismatch");

	struct GPUClothFloat4
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		float w = 0.0f;
	};
	static_assert(sizeof(GPUClothFloat4) == 16, "GPUClothFloat4 size mismatch");

	struct GPUClothCB
	{
		uint32 particleCount = 0;
		uint32 triangleCount = 0;
		uint32 edgeCount = 0;
		uint32 capsuleCount = 0;

		float dt = 0.0f;
		float simTime = 0.0f;
		float sinceReset = 0.0f;
		float windRamp = 1.0f;

		float stiffness = 1.0f;
		float damping = 0.0f;
		float friction = 0.0f;
		float maxSpeed = 0.0f;

		float floorHeight = 0.0f;
		uint32 hasFloor = 0;
		uint32 hasPinTargets = 0;
		float pinFrac = 0.0f;

		uint32 hasTethers = 0;
		uint32 hasSdf = 0;
		uint32 hasPartitionPlane = 0;
		float partitionGap = 0.0f;

		Vec3 partitionOrigin{ 0, 0, 0 };
		float sdfInvStep = 0.0f;

		Vec3 partitionNormal{ 0, 1, 0 };
		float sdfValidLimit = 0.0f;

		Vec3 sdfOrigin{ 0, 0, 0 };
		float sdfMaxQuery = 0.0f;

		int32 sdfDimX = 0;
		int32 sdfDimY = 0;
		int32 sdfDimZ = 0;
		float sdfClearance = 0.0f;

		float sdfInsideDepth = 0.0f;
		float windSpeed = 0.0f;
		float windYaw = 0.0f;
		float windGustiness = 0.0f;

		float windTurbulence = 0.0f;
		float windTurbulenceScale = 0.0f;
		float airDensity = 0.0f;
		float airNormalCoeff = 0.0f;

		float airTangentCoeff = 0.0f;
		uint32 groupCount = 0;
		float pad0 = 0.0f;
		float pad1 = 0.0f;
	};
	static_assert(sizeof(GPUClothCB) == 192, "GPUClothCB size mismatch");

	struct ClothBuffer
	{
		AutoRelease<ID3D11Buffer> buffer;
		AutoRelease<ID3D11ShaderResourceView> srv;
		AutoRelease<ID3D11UnorderedAccessView> uav;
		UINT capacity = 0;
		UINT stride = 0;

		void Release()
		{
			uav = nullptr;
			srv = nullptr;
			buffer = nullptr;
			capacity = 0;
			stride = 0;
		}

		void Ensure(ID3D11Device& device, UINT elementStride, UINT elementCount, bool withSRV, bool withUAV, const void* initialData, cstr debugName)
		{
			if (elementCount == 0)
			{
				Release();
				return;
			}

			if (initialData == nullptr && buffer != nullptr && stride == elementStride && capacity >= elementCount)
			{
				return;
			}

			Release();

			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = elementStride * elementCount;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = (withSRV ? D3D11_BIND_SHADER_RESOURCE : 0) | (withUAV ? D3D11_BIND_UNORDERED_ACCESS : 0);
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = elementStride;

			D3D11_SUBRESOURCE_DATA initData;
			ZeroMemory(&initData, sizeof initData);
			initData.pSysMem = initialData;

			VALIDATEDX11(device.CreateBuffer(&desc, initialData ? &initData : nullptr, &buffer));
			DX11::NameDX11Object(buffer, debugName);

			if (withSRV)
			{
				D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
				ZeroMemory(&srvDesc, sizeof srvDesc);
				srvDesc.Format = DXGI_FORMAT_UNKNOWN;
				srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
				srvDesc.Buffer.FirstElement = 0;
				srvDesc.Buffer.NumElements = elementCount;
				VALIDATEDX11(device.CreateShaderResourceView(buffer, &srvDesc, &srv));
				DX11::NameDX11Object(srv, debugName, "srv");
			}

			if (withUAV)
			{
				D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc;
				ZeroMemory(&uavDesc, sizeof uavDesc);
				uavDesc.Format = DXGI_FORMAT_UNKNOWN;
				uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
				uavDesc.Buffer.FirstElement = 0;
				uavDesc.Buffer.NumElements = elementCount;
				VALIDATEDX11(device.CreateUnorderedAccessView(buffer, &uavDesc, &uav));
				DX11::NameDX11Object(uav, debugName, "uav");
			}

			capacity = elementCount;
			stride = elementStride;
		}
	};

	struct ClothStagingBuffer
	{
		AutoRelease<ID3D11Buffer> buffer;
		UINT byteWidth = 0;

		void Release()
		{
			buffer = nullptr;
			byteWidth = 0;
		}

		void Ensure(ID3D11Device& device, UINT bytes, cstr debugName)
		{
			if (bytes == 0)
			{
				Release();
				return;
			}
			if (buffer != nullptr && byteWidth == bytes)
			{
				return;
			}
			Release();

			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = bytes;
			desc.Usage = D3D11_USAGE_STAGING;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &buffer));
			DX11::NameDX11Object(buffer, debugName);
			byteWidth = bytes;
		}
	};

	struct ClothShaders
	{
		AutoRelease<ID3D11ComputeShader> integrate;
		AutoRelease<ID3D11ComputeShader> windSample;
		AutoRelease<ID3D11ComputeShader> windTri;
		AutoRelease<ID3D11ComputeShader> windApply;
		AutoRelease<ID3D11ComputeShader> links;
		AutoRelease<ID3D11ComputeShader> constraints;
		AutoRelease<ID3D11ComputeShader> chordsEdge;
		AutoRelease<ID3D11ComputeShader> chordsTri;
		AutoRelease<ID3D11ComputeShader> chordsApply;
		AutoRelease<ID3D11ComputeShader> partition;
		AutoRelease<ID3D11ComputeShader> dampReduce;
		AutoRelease<ID3D11ComputeShader> dampFinal;
		AutoRelease<ID3D11ComputeShader> dampApply;
		AutoRelease<ID3D11ComputeShader> normalsTri;
		AutoRelease<ID3D11ComputeShader> normalsVert;
		AutoRelease<ID3D11ComputeShader> sdfSplat;
		AutoRelease<ID3D11ComputeShader> sdfFinalize;
		AutoRelease<ID3D11ComputeShader> projectOut;
		bool hasSdfBuild = false;
		bool hasProjectOut = false;
	};

	struct alignas(16) GPUClothSdfBuildCB
	{
		Vec3 sdfOrigin;
		float sdfStep;
		float sdfInvStep;
		float sdfBand;
		uint32 sdfNx;
		uint32 sdfNy;
		uint32 sdfNz;
		uint32 triangleCount;
		float sdfUnpopulated;
		float pad0;
	};
	static_assert(sizeof(GPUClothSdfBuildCB) == 48, "GPUClothSdfBuildCB must match SdfBuildCB in HLSL");

	class DX11GPUClothInstance final : public IGPUClothInstance
	{
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		ClothShaders& shaders;

		AutoRelease<ID3D11Buffer> cbParams;

		uint32 particleCount = 0;
		uint32 triangleCount = 0;
		uint32 edgeCount = 0;
		uint32 capsuleCount = 0;
		uint32 groupCount = 0;
		uint32 currentParticleBuf = 0;

		bool hasShear = false;
		bool hasBend = false;
		bool hasBone = false;
		bool hasSdf = false;
		bool hasPinTargetsBuf = false;
		bool hasTethersBuf = false;
		bool hasPartitionBuf = false;

		Vec3 sdfOrigin{ 0, 0, 0 };
		float sdfInvStep = 0.0f;
		float sdfValidLimit = 0.0f;
		float sdfMaxQuery = 0.0f;
		float sdfClearance = 0.0f;
		float sdfInsideDepth = 0.0f;
		int32 sdfDimX = 0;
		int32 sdfDimY = 0;
		int32 sdfDimZ = 0;

		ClothBuffer particles[2];
		ClothBuffer winds;
		ClothBuffer triForceShare;
		ClothBuffer triNormals;
		ClothBuffer normalsOut;
		ClothBuffer chordEdgeDeltas;
		ClothBuffer chordTriDeltas;
		ClothBuffer groupSums;
		ClothBuffer meanVelocity;

		ClothBuffer stretchOffsets;
		ClothBuffer stretchEntries;
		ClothBuffer shearOffsets;
		ClothBuffer shearEntries;
		ClothBuffer bendOffsets;
		ClothBuffer bendEntries;
		ClothBuffer boneOffsets;
		ClothBuffer boneEntries;

		ClothBuffer triangles;
		ClothBuffer particleTriOffsets;
		ClothBuffer particleTris;

		ClothBuffer edges;
		ClothBuffer particleEdgeOffsets;
		ClothBuffer particleEdges;

		ClothBuffer capsules;
		ClothBuffer pinStart;
		ClothBuffer pinTargets;
		ClothBuffer tethers;
		ClothBuffer partitionSides;

		AutoRelease<ID3D11Texture3D> sdfTex;
		AutoRelease<ID3D11ShaderResourceView> sdfSrv;
		AutoRelease<ID3D11UnorderedAccessView> sdfUav;
		AutoRelease<ID3D11Buffer> cbSdfBuild;
		ClothBuffer sdfTriangles;
		ClothBuffer sdfPacked;

		ClothStagingBuffer particlesStaging;
		ClothStagingBuffer normalsStaging;

		std::vector<GPUClothParticleGPU> hostParticles;
		std::vector<GPUClothFloat4> hostFloat4;

		void ClearComputeBindings()
		{
			ID3D11UnorderedAccessView* nullUAVs[2] = { nullptr, nullptr };
			dc.CSSetUnorderedAccessViews(0, 2, nullUAVs, nullptr);

			ID3D11ShaderResourceView* nullSRVs[4] = { nullptr, nullptr, nullptr, nullptr };
			dc.CSSetShaderResources(0, 4, nullSRVs);
			dc.CSSetShader(nullptr, nullptr, 0);
		}

		void WriteCB(const GPUClothCB& cb)
		{
			D3D11_MAPPED_SUBRESOURCE mapped;
			ZeroMemory(&mapped, sizeof mapped);
			VALIDATEDX11(dc.Map(cbParams, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
			memcpy(mapped.pData, &cb, sizeof cb);
			dc.Unmap(cbParams, 0);
			ID3D11Buffer* cbs[1] = { cbParams };
			dc.CSSetConstantBuffers(0, 1, cbs);
		}

		void EnsureConstantBuffer()
		{
			if (cbParams != nullptr) return;
			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = sizeof(GPUClothCB);
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &cbParams));
			DX11::NameDX11Object(cbParams, "GPU cloth constants");
		}

		void PackParticles(const PhysicsParticle* src, int32 count)
		{
			hostParticles.resize((size_t)count);
			for (int32 i = 0; i < count; i++)
			{
				GPUClothParticleGPU& dst = hostParticles[(size_t)i];
				dst.position = src[i].position;
				dst.inverseMass = src[i].inverseMass;
				dst.previous = src[i].previous;
				dst.radius = src[i].radius;
				dst.floorPush = src[i].floorPush;
				dst.pad[0] = dst.pad[1] = dst.pad[2] = 0.0f;
			}
		}

	public:
		DX11GPUClothInstance(ID3D11Device& _device, ID3D11DeviceContext& _dc, ClothShaders& _shaders)
			: device(_device), dc(_dc), shaders(_shaders)
		{
		}

		void Free() override
		{
			delete this;
		}

		bool UploadTopology(const GPUClothTopologyDesc& desc) override
		{
			if (desc.particleCount <= 0 || !desc.particles)
			{
				particleCount = 0;
				return false;
			}

			try
			{
				EnsureConstantBuffer();

				particleCount = (uint32)desc.particleCount;
				triangleCount = (desc.triangles && desc.triangleCount > 0) ? (uint32)desc.triangleCount : 0;
				edgeCount = (desc.edges && desc.edgeCount > 0) ? (uint32)desc.edgeCount : 0;
				groupCount = DispatchCount(particleCount);
				currentParticleBuf = 0;

				PackParticles(desc.particles, desc.particleCount);
				particles[0].Ensure(device, sizeof(GPUClothParticleGPU), particleCount, true, true, hostParticles.data(), "GPU cloth particles 0");
				particles[1].Ensure(device, sizeof(GPUClothParticleGPU), particleCount, true, true, hostParticles.data(), "GPU cloth particles 1");

				winds.Ensure(device, sizeof(GPUClothFloat4), particleCount, true, true, nullptr, "GPU cloth winds");
				normalsOut.Ensure(device, sizeof(GPUClothFloat4), particleCount, true, true, nullptr, "GPU cloth normals");
				groupSums.Ensure(device, sizeof(GPUClothFloat4), std::max<UINT>(1, groupCount), true, true, nullptr, "GPU cloth group sums");
				meanVelocity.Ensure(device, sizeof(GPUClothFloat4), 1, true, true, nullptr, "GPU cloth mean velocity");

				if (desc.stretchOffsets && desc.stretchEntries && desc.stretchEntryCount > 0)
				{
					stretchOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.stretchOffsets, "GPU cloth stretch offsets");
					stretchEntries.Ensure(device, sizeof(GPUClothLinkEntry), (UINT)desc.stretchEntryCount, true, false, desc.stretchEntries, "GPU cloth stretch entries");
				}
				else
				{
					stretchOffsets.Release();
					stretchEntries.Release();
				}

				hasShear = (desc.shearOffsets && desc.shearEntries && desc.shearEntryCount > 0);
				if (hasShear)
				{
					shearOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.shearOffsets, "GPU cloth shear offsets");
					shearEntries.Ensure(device, sizeof(GPUClothLinkEntry), (UINT)desc.shearEntryCount, true, false, desc.shearEntries, "GPU cloth shear entries");
				}
				else
				{
					shearOffsets.Release();
					shearEntries.Release();
				}

				hasBend = (desc.bendOffsets && desc.bendEntries && desc.bendEntryCount > 0);
				if (hasBend)
				{
					bendOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.bendOffsets, "GPU cloth bend offsets");
					bendEntries.Ensure(device, sizeof(GPUClothLinkEntry), (UINT)desc.bendEntryCount, true, false, desc.bendEntries, "GPU cloth bend entries");
				}
				else
				{
					bendOffsets.Release();
					bendEntries.Release();
				}

				hasBone = (desc.boneOffsets && desc.boneEntries && desc.boneEntryCount > 0);
				if (hasBone)
				{
					boneOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.boneOffsets, "GPU cloth bone offsets");
					boneEntries.Ensure(device, sizeof(GPUClothLinkEntry), (UINT)desc.boneEntryCount, true, false, desc.boneEntries, "GPU cloth bone entries");
				}
				else
				{
					boneOffsets.Release();
					boneEntries.Release();
				}

				if (triangleCount > 0)
				{
					std::vector<GPUClothTriangleGPU> gpuTris(triangleCount);
					for (uint32 t = 0; t < triangleCount; t++)
					{
						gpuTris[t].a = desc.triangles[t].a;
						gpuTris[t].b = desc.triangles[t].b;
						gpuTris[t].c = desc.triangles[t].c;
						gpuTris[t].pad = 0;
					}
					triangles.Ensure(device, sizeof(GPUClothTriangleGPU), triangleCount, true, false, gpuTris.data(), "GPU cloth triangles");
					triForceShare.Ensure(device, sizeof(GPUClothFloat4), triangleCount, true, true, nullptr, "GPU cloth tri force");
					triNormals.Ensure(device, sizeof(GPUClothFloat4), triangleCount, true, true, nullptr, "GPU cloth tri normals");
					chordTriDeltas.Ensure(device, sizeof(GPUClothChordDeltaGPU), triangleCount, true, true, nullptr, "GPU cloth tri chord deltas");

					particleTriOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.particleTriOffsets, "GPU cloth particle tri offsets");
					if (desc.particleTris && desc.particleTriCount > 0)
					{
						particleTris.Ensure(device, sizeof(int32), (UINT)desc.particleTriCount, true, false, desc.particleTris, "GPU cloth particle tris");
					}
					else
					{
						particleTris.Release();
					}
				}
				else
				{
					triangles.Release();
					triForceShare.Release();
					triNormals.Release();
					chordTriDeltas.Release();
					particleTriOffsets.Release();
					particleTris.Release();
				}

				if (edgeCount > 0)
				{
					std::vector<GPUClothEdgeGPU> gpuEdges(edgeCount);
					for (uint32 e = 0; e < edgeCount; e++)
					{
						gpuEdges[e].a = desc.edges[2 * e];
						gpuEdges[e].b = desc.edges[2 * e + 1];
					}
					edges.Ensure(device, sizeof(GPUClothEdgeGPU), edgeCount, true, false, gpuEdges.data(), "GPU cloth edges");
					chordEdgeDeltas.Ensure(device, sizeof(GPUClothChordDeltaGPU), edgeCount, true, true, nullptr, "GPU cloth edge chord deltas");
					particleEdgeOffsets.Ensure(device, sizeof(int32), particleCount + 1, true, false, desc.particleEdgeOffsets, "GPU cloth particle edge offsets");
					if (desc.particleEdges && desc.particleEdgeCount > 0)
					{
						particleEdges.Ensure(device, sizeof(int32), (UINT)desc.particleEdgeCount, true, false, desc.particleEdges, "GPU cloth particle edges");
					}
					else
					{
						particleEdges.Release();
					}
				}
				else
				{
					edges.Release();
					chordEdgeDeltas.Release();
					particleEdgeOffsets.Release();
					particleEdges.Release();
				}

				particlesStaging.Ensure(device, particleCount * sizeof(GPUClothParticleGPU), "GPU cloth particles staging");
				normalsStaging.Ensure(device, particleCount * sizeof(GPUClothFloat4), "GPU cloth normals staging");

				return true;
			}
			catch (IException&)
			{
				particleCount = 0;
				return false;
			}
		}

		void UploadParticles(const PhysicsParticle* src, int32 count) override
		{
			if (!src || count <= 0 || (uint32)count != particleCount || particles[currentParticleBuf].buffer == nullptr)
			{
				return;
			}
			PackParticles(src, count);
			dc.UpdateSubresource(particles[currentParticleBuf].buffer, 0, nullptr, hostParticles.data(), 0, 0);
		}

		void UploadCapsules(const ParticleCapsule* src, int32 count) override
		{
			if (!src || count <= 0)
			{
				capsuleCount = 0;
				capsules.Release();
				return;
			}
			capsuleCount = (uint32)count;
			std::vector<GPUClothCapsuleGPU> gpuCaps(capsuleCount);
			for (uint32 k = 0; k < capsuleCount; k++)
			{
				gpuCaps[k].a = src[k].a;
				gpuCaps[k].radius = src[k].radius;
				gpuCaps[k].b = src[k].b;
				gpuCaps[k].pad = 0.0f;
			}
			capsules.Ensure(device, sizeof(GPUClothCapsuleGPU), capsuleCount, true, false, gpuCaps.data(), "GPU cloth capsules");
		}

		void UploadSdf(const ParticleMeshSdfView* sdf) override
		{
			sdfUav = nullptr;
			sdfSrv = nullptr;
			sdfTex = nullptr;
			hasSdf = false;
			if (!sdf || !sdf->voxels || sdf->nx < 2 || sdf->ny < 2 || sdf->nz < 2)
			{
				return;
			}

			D3D11_TEXTURE3D_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.Width = (UINT)sdf->nx;
			desc.Height = (UINT)sdf->ny;
			desc.Depth = (UINT)sdf->nz;
			desc.MipLevels = 1;
			desc.Format = DXGI_FORMAT_R32_FLOAT;
			desc.Usage = D3D11_USAGE_IMMUTABLE;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

			D3D11_SUBRESOURCE_DATA initData;
			ZeroMemory(&initData, sizeof initData);
			initData.pSysMem = sdf->voxels;
			initData.SysMemPitch = (UINT)sdf->nx * sizeof(float);
			initData.SysMemSlicePitch = (UINT)sdf->nx * (UINT)sdf->ny * sizeof(float);

			VALIDATEDX11(device.CreateTexture3D(&desc, &initData, &sdfTex));
			DX11::NameDX11Object(sdfTex, "GPU cloth collider SDF");

			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
			ZeroMemory(&srvDesc, sizeof srvDesc);
			srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
			srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
			srvDesc.Texture3D.MostDetailedMip = 0;
			srvDesc.Texture3D.MipLevels = 1;
			VALIDATEDX11(device.CreateShaderResourceView(sdfTex, &srvDesc, &sdfSrv));
			DX11::NameDX11Object(sdfSrv, "GPU cloth collider SDF srv");

			sdfOrigin = sdf->origin;
			sdfInvStep = sdf->invStep;
			sdfValidLimit = sdf->validLimit;
			sdfMaxQuery = sdf->maxQuery;
			sdfClearance = sdf->clearance;
			sdfInsideDepth = sdf->insideDepth;
			sdfDimX = sdf->nx;
			sdfDimY = sdf->ny;
			sdfDimZ = sdf->nz;
			hasSdf = true;
		}

		bool CanBuildSdf() const override
		{
			return shaders.hasSdfBuild;
		}

		bool BuildSdf(const ParticleMeshSdfView& meta, const ParticleMeshSdfTriangle* triSrc, int32 triCount) override
		{
			if (!shaders.hasSdfBuild || !triSrc || triCount <= 0 || meta.nx < 2 || meta.ny < 2 || meta.nz < 2 || meta.step <= 0.0f || meta.band <= 0.0f)
			{
				return false;
			}

			const uint32 voxelCount = (uint32)meta.nx * (uint32)meta.ny * (uint32)meta.nz;
			if (voxelCount == 0) return false;

			if (cbSdfBuild == nullptr)
			{
				D3D11_BUFFER_DESC cbDesc;
				ZeroMemory(&cbDesc, sizeof cbDesc);
				cbDesc.ByteWidth = sizeof(GPUClothSdfBuildCB);
				cbDesc.Usage = D3D11_USAGE_DYNAMIC;
				cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
				cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
				VALIDATEDX11(device.CreateBuffer(&cbDesc, nullptr, &cbSdfBuild));
				DX11::NameDX11Object(cbSdfBuild, "GPU cloth SDF build CB");
			}

			// Reuse the 3D texture if its dimensions and UAV already match
			if (!sdfTex || !sdfUav || !sdfSrv || sdfDimX != meta.nx || sdfDimY != meta.ny || sdfDimZ != meta.nz)
			{
				sdfUav = nullptr;
				sdfSrv = nullptr;
				sdfTex = nullptr;

				D3D11_TEXTURE3D_DESC texDesc;
				ZeroMemory(&texDesc, sizeof texDesc);
				texDesc.Width = (UINT)meta.nx;
				texDesc.Height = (UINT)meta.ny;
				texDesc.Depth = (UINT)meta.nz;
				texDesc.MipLevels = 1;
				texDesc.Format = DXGI_FORMAT_R32_FLOAT;
				texDesc.Usage = D3D11_USAGE_DEFAULT;
				texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
				VALIDATEDX11(device.CreateTexture3D(&texDesc, nullptr, &sdfTex));
				DX11::NameDX11Object(sdfTex, "GPU cloth collider SDF (GPU built)");

				D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
				ZeroMemory(&srvDesc, sizeof srvDesc);
				srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
				srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
				srvDesc.Texture3D.MostDetailedMip = 0;
				srvDesc.Texture3D.MipLevels = 1;
				VALIDATEDX11(device.CreateShaderResourceView(sdfTex, &srvDesc, &sdfSrv));
				DX11::NameDX11Object(sdfSrv, "GPU cloth collider SDF srv");

				D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc;
				ZeroMemory(&uavDesc, sizeof uavDesc);
				uavDesc.Format = DXGI_FORMAT_R32_FLOAT;
				uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
				uavDesc.Texture3D.MipSlice = 0;
				uavDesc.Texture3D.FirstWSlice = 0;
				uavDesc.Texture3D.WSize = (UINT)meta.nz;
				VALIDATEDX11(device.CreateUnorderedAccessView(sdfTex, &uavDesc, &sdfUav));
				DX11::NameDX11Object(sdfUav, "GPU cloth collider SDF uav");
			}

			sdfTriangles.Ensure(device, sizeof(ParticleMeshSdfTriangle), (uint32)triCount, true, false, triSrc, "GPU cloth SDF triangles");
			sdfPacked.Ensure(device, sizeof(uint32), voxelCount, true, true, nullptr, "GPU cloth SDF packed");

			GPUClothSdfBuildCB cb;
			cb.sdfOrigin = meta.origin;
			cb.sdfStep = meta.step;
			cb.sdfInvStep = meta.invStep;
			cb.sdfBand = meta.band;
			cb.sdfNx = (uint32)meta.nx;
			cb.sdfNy = (uint32)meta.ny;
			cb.sdfNz = (uint32)meta.nz;
			cb.triangleCount = (uint32)triCount;
			cb.sdfUnpopulated = 1.0e6f;
			cb.pad0 = 0.0f;

			D3D11_MAPPED_SUBRESOURCE mapped;
			ZeroMemory(&mapped, sizeof mapped);
			VALIDATEDX11(dc.Map(cbSdfBuild, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
			memcpy(mapped.pData, &cb, sizeof cb);
			dc.Unmap(cbSdfBuild, 0);

			ClearComputeBindings();
			ID3D11Buffer* cbs[1] = { cbSdfBuild };
			dc.CSSetConstantBuffers(0, 1, cbs);

			// 1. Initialize packed buffer to 0xFFFFFFFF (unpopulated)
			UINT clearVals[4] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
			dc.ClearUnorderedAccessViewUint(sdfPacked.uav, clearVals);

			// 2. Splat triangles into packed atomic min buffer
			ID3D11ShaderResourceView* splatSrvs[1] = { sdfTriangles.srv };
			ID3D11UnorderedAccessView* splatUavs[1] = { sdfPacked.uav };
			dc.CSSetShader(shaders.sdfSplat, nullptr, 0);
			dc.CSSetShaderResources(0, 1, splatSrvs);
			dc.CSSetUnorderedAccessViews(0, 1, splatUavs, nullptr);
			dc.Dispatch(((uint32)triCount + 63u) / 64u, 1, 1);
			ClearComputeBindings();

			// 3. Finalize packed (dSq, signBit) directly into Texture3D<float>
			ID3D11ShaderResourceView* finSrvs[1] = { sdfPacked.srv };
			ID3D11UnorderedAccessView* finUavs[1] = { sdfUav };
			dc.CSSetConstantBuffers(0, 1, cbs);
			dc.CSSetShader(shaders.sdfFinalize, nullptr, 0);
			dc.CSSetShaderResources(0, 1, finSrvs);
			dc.CSSetUnorderedAccessViews(0, 1, finUavs, nullptr);
			dc.Dispatch(((uint32)meta.nx + 7u) / 8u, ((uint32)meta.ny + 3u) / 4u, ((uint32)meta.nz + 3u) / 4u);
			ClearComputeBindings();

			sdfOrigin = meta.origin;
			sdfInvStep = meta.invStep;
			sdfValidLimit = meta.validLimit;
			sdfMaxQuery = meta.maxQuery;
			sdfClearance = meta.clearance;
			sdfInsideDepth = meta.insideDepth;
			sdfDimX = meta.nx;
			sdfDimY = meta.ny;
			sdfDimZ = meta.nz;
			hasSdf = true;
			return true;
		}

		void UploadPinTargets(const Vec3* startSrc, const Vec3* targetSrc, int32 count) override
		{
			if (!startSrc || !targetSrc || count <= 0 || (uint32)count != particleCount)
			{
				hasPinTargetsBuf = false;
				return;
			}
			hostFloat4.resize(particleCount);
			for (uint32 i = 0; i < particleCount; i++)
			{
				hostFloat4[i] = GPUClothFloat4{ startSrc[i].x, startSrc[i].y, startSrc[i].z, 0.0f };
			}
			pinStart.Ensure(device, sizeof(GPUClothFloat4), particleCount, true, false, hostFloat4.data(), "GPU cloth pin start");

			for (uint32 i = 0; i < particleCount; i++)
			{
				hostFloat4[i] = GPUClothFloat4{ targetSrc[i].x, targetSrc[i].y, targetSrc[i].z, 0.0f };
			}
			pinTargets.Ensure(device, sizeof(GPUClothFloat4), particleCount, true, false, hostFloat4.data(), "GPU cloth pin targets");
			hasPinTargetsBuf = true;
		}

		void UploadTethers(const Vec3* targets, const float* stiffness, const float* maxDistance, int32 count) override
		{
			if (!targets || count <= 0 || particleCount == 0)
			{
				hasTethersBuf = false;
				tethers.Release();
				return;
			}
			std::vector<GPUClothTetherGPU> gpuTethers(particleCount);
			uint32 limit = std::min<uint32>(particleCount, (uint32)count);
			for (uint32 i = 0; i < limit; i++)
			{
				gpuTethers[i].target = targets[i];
				gpuTethers[i].stiffness = stiffness ? clamp(stiffness[i], 0.0f, 1.0f) : 0.0f;
				gpuTethers[i].maxDistance = maxDistance ? max(0.0f, maxDistance[i]) : 0.0f;
			}
			tethers.Ensure(device, sizeof(GPUClothTetherGPU), particleCount, true, false, gpuTethers.data(), "GPU cloth tethers");
			hasTethersBuf = true;
		}

		void UploadPartitionSides(const int8* sides, int32 count) override
		{
			if (!sides || count <= 0 || particleCount == 0)
			{
				hasPartitionBuf = false;
				partitionSides.Release();
				return;
			}
			std::vector<int32> gpuSides(particleCount, 0);
			uint32 limit = std::min<uint32>(particleCount, (uint32)count);
			for (uint32 i = 0; i < limit; i++)
			{
				gpuSides[i] = (int32)sides[i];
			}
			partitionSides.Ensure(device, sizeof(int32), particleCount, true, false, gpuSides.data(), "GPU cloth partition sides");
			hasPartitionBuf = true;
		}

		bool CanProjectOut() const override
		{
			return shaders.hasProjectOut && hasSdf;
		}

		bool ProjectOut(const GPUClothProjectOutDesc& desc) override
		{
			if (!CanProjectOut() || particleCount == 0 || particles[currentParticleBuf].buffer == nullptr)
			{
				return false;
			}

			const UINT pGroups = DispatchCount(particleCount);
			const UINT tGroups = triangleCount > 0 ? DispatchCount(triangleCount) : 0;
			const UINT eGroups = edgeCount > 0 ? DispatchCount(edgeCount) : 0;

			GPUClothCB cb;
			cb.particleCount = particleCount;
			cb.triangleCount = triangleCount;
			cb.edgeCount = edgeCount;
			cb.friction = 0.0f;
			cb.hasSdf = 1u;
			cb.hasPartitionPlane = (desc.hasPartitionPlane && hasPartitionBuf) ? 1u : 0u;
			cb.partitionGap = desc.partitionGap;
			cb.partitionOrigin = desc.partitionOrigin;
			cb.partitionNormal = desc.partitionNormal;
			cb.sdfOrigin = sdfOrigin;
			cb.sdfInvStep = sdfInvStep;
			cb.sdfValidLimit = sdfValidLimit;
			cb.sdfMaxQuery = sdfMaxQuery;
			cb.sdfDimX = sdfDimX;
			cb.sdfDimY = sdfDimY;
			cb.sdfDimZ = sdfDimZ;
			cb.sdfClearance = sdfClearance;
			cb.sdfInsideDepth = min(max(0.0f, desc.searchDepth), sdfMaxQuery);
			cb.groupCount = pGroups;

			EnsureConstantBuffer();
			WriteCB(cb);

			auto runParticleProject = [&]()
			{
				ID3D11ShaderResourceView* srvs[1] = { sdfSrv };
				ID3D11UnorderedAccessView* uavs[1] = { particles[currentParticleBuf].uav };
				dc.CSSetShaderResources(0, 1, srvs);
				dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
				dc.CSSetShader(shaders.projectOut, nullptr, 0);
				dc.Dispatch(pGroups, 1, 1);
				ClearComputeBindings();
			};

			// 1. Initial particle project-out
			runParticleProject();

			// 2. Chord project-out passes (particles start at rest, so chords preserve position == previous)
			for (int32 cp = 0; cp < desc.chordPasses; cp++)
			{
				if (edgeCount > 0 && edges.srv != nullptr && particleEdgeOffsets.srv != nullptr && particleEdges.srv != nullptr)
				{
					ID3D11ShaderResourceView* eSrvs[3] = { particles[currentParticleBuf].srv, edges.srv, sdfSrv };
					ID3D11UnorderedAccessView* eUavs[1] = { chordEdgeDeltas.uav };
					dc.CSSetShaderResources(0, 3, eSrvs);
					dc.CSSetUnorderedAccessViews(0, 1, eUavs, nullptr);
					dc.CSSetShader(shaders.chordsEdge, nullptr, 0);
					dc.Dispatch(eGroups, 1, 1);
					ClearComputeBindings();

					ID3D11ShaderResourceView* eaSrvs[3] = { particleEdgeOffsets.srv, particleEdges.srv, chordEdgeDeltas.srv };
					ID3D11UnorderedAccessView* eaUavs[1] = { particles[currentParticleBuf].uav };
					dc.CSSetShaderResources(0, 3, eaSrvs);
					dc.CSSetUnorderedAccessViews(0, 1, eaUavs, nullptr);
					dc.CSSetShader(shaders.chordsApply, nullptr, 0);
					dc.Dispatch(pGroups, 1, 1);
					ClearComputeBindings();
				}

				if (triangleCount > 0 && triangles.srv != nullptr && particleTriOffsets.srv != nullptr && particleTris.srv != nullptr)
				{
					ID3D11ShaderResourceView* tSrvs[3] = { particles[currentParticleBuf].srv, triangles.srv, sdfSrv };
					ID3D11UnorderedAccessView* tUavs[1] = { chordTriDeltas.uav };
					dc.CSSetShaderResources(0, 3, tSrvs);
					dc.CSSetUnorderedAccessViews(0, 1, tUavs, nullptr);
					dc.CSSetShader(shaders.chordsTri, nullptr, 0);
					dc.Dispatch(tGroups, 1, 1);
					ClearComputeBindings();

					ID3D11ShaderResourceView* taSrvs[3] = { particleTriOffsets.srv, particleTris.srv, chordTriDeltas.srv };
					ID3D11UnorderedAccessView* taUavs[1] = { particles[currentParticleBuf].uav };
					dc.CSSetShaderResources(0, 3, taSrvs);
					dc.CSSetUnorderedAccessViews(0, 1, taUavs, nullptr);
					dc.CSSetShader(shaders.chordsApply, nullptr, 0);
					dc.Dispatch(pGroups, 1, 1);
					ClearComputeBindings();
				}
			}

			// 3. Final particle project-out
			runParticleProject();

			// 4. Optional partition plane (e.g. trouser sagittal midline)
			if (cb.hasPartitionPlane != 0)
			{
				ID3D11ShaderResourceView* pSrvs[1] = { partitionSides.srv };
				ID3D11UnorderedAccessView* pUavs[1] = { particles[currentParticleBuf].uav };
				dc.CSSetShaderResources(0, 1, pSrvs);
				dc.CSSetUnorderedAccessViews(0, 1, pUavs, nullptr);
				dc.CSSetShader(shaders.partition, nullptr, 0);
				dc.Dispatch(pGroups, 1, 1);
				ClearComputeBindings();
			}

			return true;
		}

		bool Step(const GPUClothStepDesc& desc) override
		{
			if (particleCount == 0 || desc.stepsToRun <= 0 || desc.substepsPerStep <= 0 || !(desc.substepSeconds > 0.0f))
			{
				return true;
			}
			if (particles[currentParticleBuf].buffer == nullptr)
			{
				return false;
			}

			const UINT pGroups = DispatchCount(particleCount);
			const UINT tGroups = triangleCount > 0 ? DispatchCount(triangleCount) : 0;
			const UINT eGroups = edgeCount > 0 ? DispatchCount(edgeCount) : 0;
			const int32 totalSubsteps = desc.stepsToRun * desc.substepsPerStep;

			GPUClothCB cb;
			cb.particleCount = particleCount;
			cb.triangleCount = triangleCount;
			cb.edgeCount = edgeCount;
			cb.capsuleCount = capsuleCount;
			cb.dt = desc.substepSeconds;
			cb.damping = desc.damping;
			cb.friction = desc.friction;
			cb.maxSpeed = desc.maxSpeed;
			cb.floorHeight = desc.floorHeight;
			cb.hasFloor = desc.hasFloor ? 1u : 0u;
			cb.hasPinTargets = (desc.hasPinTargets && hasPinTargetsBuf) ? 1u : 0u;
			cb.hasTethers = (desc.hasTethers && hasTethersBuf) ? 1u : 0u;
			cb.hasSdf = hasSdf ? 1u : 0u;
			cb.hasPartitionPlane = (desc.hasPartitionPlane && hasPartitionBuf) ? 1u : 0u;
			cb.partitionGap = desc.partitionGap;
			cb.partitionOrigin = desc.partitionOrigin;
			cb.partitionNormal = desc.partitionNormal;
			cb.sdfOrigin = sdfOrigin;
			cb.sdfInvStep = sdfInvStep;
			cb.sdfValidLimit = sdfValidLimit;
			cb.sdfMaxQuery = sdfMaxQuery;
			cb.sdfDimX = sdfDimX;
			cb.sdfDimY = sdfDimY;
			cb.sdfDimZ = sdfDimZ;
			cb.sdfClearance = sdfClearance;
			cb.sdfInsideDepth = sdfInsideDepth;
			cb.windSpeed = desc.wind.speed;
			cb.windYaw = desc.wind.yaw.radians;
			cb.windGustiness = desc.wind.gustiness;
			cb.windTurbulence = desc.wind.turbulence;
			cb.windTurbulenceScale = desc.wind.turbulenceScale;
			cb.airDensity = desc.air.airDensity;
			cb.airNormalCoeff = desc.air.normalCoefficient;
			cb.airTangentCoeff = desc.air.tangentCoefficient;
			cb.groupCount = pGroups;

			float simTime = desc.simTimeStart;
			float sinceReset = desc.sinceResetStart;
			int32 substepIndex = 0;

			auto runLinkPass = [&](ClothBuffer& offsetsBuf, ClothBuffer& entriesBuf, float k)
			{
				if (offsetsBuf.srv == nullptr || entriesBuf.srv == nullptr || !(k > 0.0f)) return;
				cb.stiffness = k;
				WriteCB(cb);

				uint32 nextBuf = 1u - currentParticleBuf;
				ID3D11ShaderResourceView* srvs[3] = { particles[currentParticleBuf].srv, offsetsBuf.srv, entriesBuf.srv };
				ID3D11UnorderedAccessView* uavs[1] = { particles[nextBuf].uav };
				dc.CSSetShaderResources(0, 3, srvs);
				dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
				dc.CSSetShader(shaders.links, nullptr, 0);
				dc.Dispatch(pGroups, 1, 1);
				ClearComputeBindings();
				currentParticleBuf = nextBuf;
			};

			for (int32 st = 0; st < desc.stepsToRun; st++)
			{
				for (int32 s = 0; s < desc.substepsPerStep; s++)
				{
					substepIndex++;
					simTime += desc.substepSeconds;
					sinceReset += desc.substepSeconds;

					cb.simTime = simTime;
					cb.sinceReset = sinceReset;
					float ramp = desc.windRampSeconds > 0.0f ? clamp(sinceReset / desc.windRampSeconds, 0.0f, 1.0f) : 1.0f;
					cb.windRamp = ramp * ramp * (3.0f - 2.0f * ramp);
					cb.pinFrac = (totalSubsteps > 0) ? (float)substepIndex / (float)totalSubsteps : 1.0f;
					cb.stiffness = 1.0f;
					WriteCB(cb);

					// 1. Pin targets + Verlet IntegrateParticles
					{
						ID3D11ShaderResourceView* srvs[2] = { pinStart.srv, pinTargets.srv };
						ID3D11UnorderedAccessView* uavs[1] = { particles[currentParticleBuf].uav };
						dc.CSSetShaderResources(0, 2, srvs);
						dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
						dc.CSSetShader(shaders.integrate, nullptr, 0);
						dc.Dispatch(pGroups, 1, 1);
						ClearComputeBindings();
					}

					// 2. Gusting wind on triangles
					if (desc.isWindOn && desc.wind.speed > 0.0f && triangleCount > 0 && particleTris.srv != nullptr)
					{
						// 2a. Sample wind per particle
						{
							ID3D11ShaderResourceView* srvs[1] = { particles[currentParticleBuf].srv };
							ID3D11UnorderedAccessView* uavs[1] = { winds.uav };
							dc.CSSetShaderResources(0, 1, srvs);
							dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
							dc.CSSetShader(shaders.windSample, nullptr, 0);
							dc.Dispatch(pGroups, 1, 1);
							ClearComputeBindings();
						}
						// 2b. Aerodynamic force share per triangle
						{
							ID3D11ShaderResourceView* srvs[3] = { particles[currentParticleBuf].srv, triangles.srv, winds.srv };
							ID3D11UnorderedAccessView* uavs[1] = { triForceShare.uav };
							dc.CSSetShaderResources(0, 3, srvs);
							dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
							dc.CSSetShader(shaders.windTri, nullptr, 0);
							dc.Dispatch(tGroups, 1, 1);
							ClearComputeBindings();
						}
						// 2c. Gather force share per particle
						{
							ID3D11ShaderResourceView* srvs[3] = { particleTriOffsets.srv, particleTris.srv, triForceShare.srv };
							ID3D11UnorderedAccessView* uavs[1] = { particles[currentParticleBuf].uav };
							dc.CSSetShaderResources(0, 3, srvs);
							dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
							dc.CSSetShader(shaders.windApply, nullptr, 0);
							dc.Dispatch(pGroups, 1, 1);
							ClearComputeBindings();
						}
					}

					// 3. Structural + Shear Jacobi link passes
					for (int32 pass = 0; pass < desc.structuralPasses; pass++)
					{
						runLinkPass(stretchOffsets, stretchEntries, 1.0f);
						if (hasShear)
						{
							runLinkPass(shearOffsets, shearEntries, 1.0f);
						}
					}

					// 4. Bend Jacobi link pass
					if (hasBend && desc.bendStiffness > 0.0f)
					{
						runLinkPass(bendOffsets, bendEntries, desc.bendStiffness);
					}

					// 4b. Boning band Jacobi link passes (along-seam bone chords and stiffened seam-allowance band)
					if (hasBone && desc.boneStiffness > 0.0f && desc.bonePasses > 0)
					{
						for (int32 pass = 0; pass < desc.bonePasses; pass++)
						{
							runLinkPass(boneOffsets, boneEntries, desc.boneStiffness);
						}
					}

					// 5. Tethers + Capsules + Mesh SDF + Floor
					if (cb.hasTethers || capsuleCount > 0 || hasSdf || cb.hasFloor)
					{
						ID3D11ShaderResourceView* srvs[3] = { tethers.srv, capsules.srv, sdfSrv };
						ID3D11UnorderedAccessView* uavs[1] = { particles[currentParticleBuf].uav };
						dc.CSSetShaderResources(0, 3, srvs);
						dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
						dc.CSSetShader(shaders.constraints, nullptr, 0);
						dc.Dispatch(pGroups, 1, 1);
						ClearComputeBindings();
					}

					// 6. Chords (edge midpoints + triangle centroids against SDF)
					bool solveChords = (s + desc.chordSubsteps >= desc.substepsPerStep);
					if (solveChords && hasSdf && triangleCount > 0)
					{
						for (int32 pass = 0; pass < desc.chordPasses; pass++)
						{
							if (edgeCount > 0 && particleEdges.srv != nullptr)
							{
								ID3D11ShaderResourceView* eSrvs[3] = { particles[currentParticleBuf].srv, edges.srv, sdfSrv };
								ID3D11UnorderedAccessView* eUavs[1] = { chordEdgeDeltas.uav };
								dc.CSSetShaderResources(0, 3, eSrvs);
								dc.CSSetUnorderedAccessViews(0, 1, eUavs, nullptr);
								dc.CSSetShader(shaders.chordsEdge, nullptr, 0);
								dc.Dispatch(eGroups, 1, 1);
								ClearComputeBindings();

								ID3D11ShaderResourceView* aSrvs[3] = { particleEdgeOffsets.srv, particleEdges.srv, chordEdgeDeltas.srv };
								ID3D11UnorderedAccessView* aUavs[1] = { particles[currentParticleBuf].uav };
								dc.CSSetShaderResources(0, 3, aSrvs);
								dc.CSSetUnorderedAccessViews(0, 1, aUavs, nullptr);
								dc.CSSetShader(shaders.chordsApply, nullptr, 0);
								dc.Dispatch(pGroups, 1, 1);
								ClearComputeBindings();
							}

							if (particleTris.srv != nullptr)
							{
								ID3D11ShaderResourceView* tSrvs[3] = { particles[currentParticleBuf].srv, triangles.srv, sdfSrv };
								ID3D11UnorderedAccessView* tUavs[1] = { chordTriDeltas.uav };
								dc.CSSetShaderResources(0, 3, tSrvs);
								dc.CSSetUnorderedAccessViews(0, 1, tUavs, nullptr);
								dc.CSSetShader(shaders.chordsTri, nullptr, 0);
								dc.Dispatch(tGroups, 1, 1);
								ClearComputeBindings();

								ID3D11ShaderResourceView* aSrvs[3] = { particleTriOffsets.srv, particleTris.srv, chordTriDeltas.srv };
								ID3D11UnorderedAccessView* aUavs[1] = { particles[currentParticleBuf].uav };
								dc.CSSetShaderResources(0, 3, aSrvs);
								dc.CSSetUnorderedAccessViews(0, 1, aUavs, nullptr);
								dc.CSSetShader(shaders.chordsApply, nullptr, 0);
								dc.Dispatch(pGroups, 1, 1);
								ClearComputeBindings();
							}
						}
					}

					// 7. Partition plane
					if (cb.hasPartitionPlane)
					{
						ID3D11ShaderResourceView* srvs[1] = { partitionSides.srv };
						ID3D11UnorderedAccessView* uavs[1] = { particles[currentParticleBuf].uav };
						dc.CSSetShaderResources(0, 1, srvs);
						dc.CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
						dc.CSSetShader(shaders.partition, nullptr, 0);
						dc.Dispatch(pGroups, 1, 1);
						ClearComputeBindings();
					}

					// 8. DampParticleMotion (parallel reduction) + ClampParticleSpeeds
					{
						ID3D11ShaderResourceView* rSrvs[1] = { particles[currentParticleBuf].srv };
						ID3D11UnorderedAccessView* rUavs[1] = { groupSums.uav };
						dc.CSSetShaderResources(0, 1, rSrvs);
						dc.CSSetUnorderedAccessViews(0, 1, rUavs, nullptr);
						dc.CSSetShader(shaders.dampReduce, nullptr, 0);
						dc.Dispatch(pGroups, 1, 1);
						ClearComputeBindings();

						ID3D11ShaderResourceView* fSrvs[1] = { groupSums.srv };
						ID3D11UnorderedAccessView* fUavs[1] = { meanVelocity.uav };
						dc.CSSetShaderResources(0, 1, fSrvs);
						dc.CSSetUnorderedAccessViews(0, 1, fUavs, nullptr);
						dc.CSSetShader(shaders.dampFinal, nullptr, 0);
						dc.Dispatch(1, 1, 1);
						ClearComputeBindings();

						ID3D11ShaderResourceView* aSrvs[1] = { meanVelocity.srv };
						ID3D11UnorderedAccessView* aUavs[1] = { particles[currentParticleBuf].uav };
						dc.CSSetShaderResources(0, 1, aSrvs);
						dc.CSSetUnorderedAccessViews(0, 1, aUavs, nullptr);
						dc.CSSetShader(shaders.dampApply, nullptr, 0);
						dc.Dispatch(pGroups, 1, 1);
						ClearComputeBindings();
					}
				}
			}

			return true;
		}

		bool ComputeNormals() override
		{
			if (particleCount == 0 || particles[currentParticleBuf].buffer == nullptr)
			{
				return false;
			}

			GPUClothCB cb;
			cb.particleCount = particleCount;
			cb.triangleCount = triangleCount;
			WriteCB(cb);

			if (triangleCount > 0 && particleTris.srv != nullptr)
			{
				ID3D11ShaderResourceView* tSrvs[2] = { particles[currentParticleBuf].srv, triangles.srv };
				ID3D11UnorderedAccessView* tUavs[1] = { triNormals.uav };
				dc.CSSetShaderResources(0, 2, tSrvs);
				dc.CSSetUnorderedAccessViews(0, 1, tUavs, nullptr);
				dc.CSSetShader(shaders.normalsTri, nullptr, 0);
				dc.Dispatch(DispatchCount(triangleCount), 1, 1);
				ClearComputeBindings();

				ID3D11ShaderResourceView* vSrvs[3] = { particleTriOffsets.srv, particleTris.srv, triNormals.srv };
				ID3D11UnorderedAccessView* vUavs[1] = { normalsOut.uav };
				dc.CSSetShaderResources(0, 3, vSrvs);
				dc.CSSetUnorderedAccessViews(0, 1, vUavs, nullptr);
				dc.CSSetShader(shaders.normalsVert, nullptr, 0);
				dc.Dispatch(DispatchCount(particleCount), 1, 1);
				ClearComputeBindings();
			}

			return true;
		}

		bool ReadbackParticles(OUT PhysicsParticle* dst, int32 count) override
		{
			if (!dst || count <= 0 || (uint32)count != particleCount || particlesStaging.buffer == nullptr)
			{
				return false;
			}
			dc.CopyResource(particlesStaging.buffer, particles[currentParticleBuf].buffer);
			D3D11_MAPPED_SUBRESOURCE mapped;
			ZeroMemory(&mapped, sizeof mapped);
			if (FAILED(dc.Map(particlesStaging.buffer, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				return false;
			}
			const auto* src = static_cast<const GPUClothParticleGPU*>(mapped.pData);
			for (uint32 i = 0; i < particleCount; i++)
			{
				dst[i].position = src[i].position;
				dst[i].previous = src[i].previous;
				dst[i].inverseMass = src[i].inverseMass;
				dst[i].radius = src[i].radius;
				dst[i].floorPush = src[i].floorPush;
			}
			dc.Unmap(particlesStaging.buffer, 0);
			return true;
		}

		bool ReadbackNormals(OUT Vec3* dst, int32 count) override
		{
			if (!dst || count <= 0 || (uint32)count != particleCount || normalsStaging.buffer == nullptr)
			{
				return false;
			}
			if (triangleCount == 0)
			{
				for (uint32 i = 0; i < particleCount; i++) dst[i] = Vec3{ 1, 0, 0 };
				return true;
			}
			dc.CopyResource(normalsStaging.buffer, normalsOut.buffer);
			D3D11_MAPPED_SUBRESOURCE mapped;
			ZeroMemory(&mapped, sizeof mapped);
			if (FAILED(dc.Map(normalsStaging.buffer, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				return false;
			}
			const auto* src = static_cast<const GPUClothFloat4*>(mapped.pData);
			for (uint32 i = 0; i < particleCount; i++)
			{
				dst[i] = Vec3{ src[i].x, src[i].y, src[i].z };
			}
			dc.Unmap(normalsStaging.buffer, 0);
			return true;
		}
	};

	class DX11GPUClothSolver final : public DX11::IDX11GPUClothSolver
	{
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		IO::IInstallation& installation;
		AutoFree<IExpandingBuffer> loaderBuffer;
		ClothShaders shaders;
		bool triedLoad = false;
		bool isAvailable = false;

		void LoadCS(cstr pingPath, AutoRelease<ID3D11ComputeShader>& outCS)
		{
			installation.LoadResource(pingPath, *loaderBuffer, 256_kilobytes);
			if (loaderBuffer->Length() == 0)
			{
				Throw(0, "%s: %s was empty", __ROCOCO_FUNCTION__, pingPath);
			}
			VALIDATEDX11(device.CreateComputeShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &outCS));
			DX11::NameDX11Object(outCS, pingPath);
		}

		void TryLoadShaders()
		{
			if (triedLoad) return;
			triedLoad = true;
			try
			{
				LoadCS("!shaders/compiled/cloth.integrate.cs", shaders.integrate);
				LoadCS("!shaders/compiled/cloth.wind.sample.cs", shaders.windSample);
				LoadCS("!shaders/compiled/cloth.wind.tri.cs", shaders.windTri);
				LoadCS("!shaders/compiled/cloth.wind.apply.cs", shaders.windApply);
				LoadCS("!shaders/compiled/cloth.links.cs", shaders.links);
				LoadCS("!shaders/compiled/cloth.constraints.cs", shaders.constraints);
				LoadCS("!shaders/compiled/cloth.chords.edge.cs", shaders.chordsEdge);
				LoadCS("!shaders/compiled/cloth.chords.tri.cs", shaders.chordsTri);
				LoadCS("!shaders/compiled/cloth.chords.apply.cs", shaders.chordsApply);
				LoadCS("!shaders/compiled/cloth.partition.cs", shaders.partition);
				LoadCS("!shaders/compiled/cloth.damp.reduce.cs", shaders.dampReduce);
				LoadCS("!shaders/compiled/cloth.damp.final.cs", shaders.dampFinal);
				LoadCS("!shaders/compiled/cloth.damp.apply.cs", shaders.dampApply);
				LoadCS("!shaders/compiled/cloth.normals.tri.cs", shaders.normalsTri);
				LoadCS("!shaders/compiled/cloth.normals.vert.cs", shaders.normalsVert);
				isAvailable = true;
			}
			catch (IException&)
			{
				// Compiled cloth compute shaders not yet present or device error; ClothPhysics falls back to CPU
				isAvailable = false;
			}

			if (isAvailable)
			{
				try
				{
					LoadCS("!shaders/compiled/cloth.sdf.splat.cs", shaders.sdfSplat);
					LoadCS("!shaders/compiled/cloth.sdf.finalize.cs", shaders.sdfFinalize);
					shaders.hasSdfBuild = true;
				}
				catch (IException&)
				{
					// Optional GPU SDF build shaders not yet compiled; ClothPhysics falls back to CPU SDF build
					shaders.sdfSplat = nullptr;
					shaders.sdfFinalize = nullptr;
					shaders.hasSdfBuild = false;
				}

				try
				{
					LoadCS("!shaders/compiled/cloth.project.cs", shaders.projectOut);
					shaders.hasProjectOut = true;
				}
				catch (IException&)
				{
					// Optional GPU project-out shader not yet compiled; ClothPhysics falls back to CPU project-out
					shaders.projectOut = nullptr;
					shaders.hasProjectOut = false;
				}
			}
		}

	public:
		DX11GPUClothSolver(ID3D11Device& _device, ID3D11DeviceContext& _dc, IO::IInstallation& _installation)
			: device(_device), dc(_dc), installation(_installation)
		{
			loaderBuffer = CreateExpandingBuffer(64_kilobytes);
		}

		void Free() override
		{
			delete this;
		}

		bool IsAvailable() override
		{
			TryLoadShaders();
			return isAvailable;
		}

		IGPUClothInstance* CreateInstance() override
		{
			if (!IsAvailable())
			{
				return nullptr;
			}
			return new DX11GPUClothInstance(device, dc, shaders);
		}
	};
}

namespace Rococo::DX11
{
	IDX11GPUClothSolver* CreateGPUClothSolver(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation)
	{
		return new DX11GPUClothSolver(device, dc, installation);
	}
}
