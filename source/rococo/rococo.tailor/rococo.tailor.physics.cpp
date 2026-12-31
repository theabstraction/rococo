// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor.dll: IClothPhysics, the state of a cloth and its fixed steps, over the stateless functions of Maths::Physics. A substep: IntegrateParticles with gravity, the gusting wind on
// the triangles, passes of the stretch (and shear) links, a soft pass of the bend links, the capsules, the collider mesh, the floor, then damping and the speed guard.
// The collider mesh is Maths::Physics::IParticleMeshCollider: the triangles near each particle are found once a step, and solved against each substep
#include <rococo.tailor.h>
#include <rococo.cloth.gpu.h>
#include <rococo.maths.h>
#include <rococo.api.h>
#include <rococo.time.h>
#include <vector>
#include <queue>
#include <float.h>
#include <algorithm>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Maths::Physics;

namespace
{
	// A Jacobi pass of the links, instead of the Gauss-Seidel sweep of Maths::Physics::SolveParticleLinks: every link's correction is worked out from the
	// positions at the start of the pass, and each particle then moves by the mean of the corrections of its links. The result does not depend on the order
	// of the links, so a shirt drafted mirror-symmetric on a mirror-symmetric body stays so as it settles. The Gauss-Seidel sweep follows the link list,
	// panel by panel, front and back bodices then the left sleeve then the right, and moves one side before the other, which left the settled armholes
	// 10 to 20 mm out of mirror. stiffness is the part of the gap to the rest length closed by a link, 1 for the stretch links, less for soft bend links
	void SolveParticleLinksJacobi(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, float stiffness, std::vector<Vec3>& corrections, std::vector<int32>& linkCounts)
	{
		if (count <= 0 || linkCount <= 0 || !(stiffness > 0.0f)) return;
		float k = min(stiffness, 1.0f);
		corrections.assign((size_t)count, Vec3{ 0, 0, 0 });
		linkCounts.assign((size_t)count, 0);
		for (int32 i = 0; i < linkCount; i++)
		{
			auto& link = links[i];
			if (link.a < 0 || link.b < 0 || link.a >= count || link.b >= count || link.a == link.b) continue;
			auto& a = particles[link.a];
			auto& b = particles[link.b];
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0) continue;
			Vec3 ab = b.position - a.position;
			float d = Length(ab);
			if (d < 1.0e-7f) continue;
			Vec3 correction = ab * (k * (d - link.length) / (d * w));
			corrections[(size_t)link.a] = corrections[(size_t)link.a] + correction * a.inverseMass;
			corrections[(size_t)link.b] = corrections[(size_t)link.b] - correction * b.inverseMass;
			linkCounts[(size_t)link.a]++;
			linkCounts[(size_t)link.b]++;
		}
		for (int32 i = 0; i < count; i++)
		{
			if (linkCounts[(size_t)i] > 0 && particles[i].inverseMass > 0.0f)
			{
				particles[i].position = particles[i].position + corrections[(size_t)i] * (1.0f / (float)linkCounts[(size_t)i]);
			}
		}
	}

	// Jacobi link pass with optional per-link stiffness scale (clamped to [0, 1] per link so Jacobi stays unconditionally stable).
	// Uses raw pointers for the hot loop so Debug builds stay fast.
	void SolveParticleLinksJacobiScaled(PhysicsParticle* particles, int32 count, const ParticleLink* links, const float* scales, int32 linkCount, float stiffness, std::vector<Vec3>& corrections, std::vector<int32>& linkCounts)
	{
		if (count <= 0 || linkCount <= 0 || !(stiffness > 0.0f)) return;
		corrections.assign((size_t)count, Vec3{ 0, 0, 0 });
		linkCounts.assign((size_t)count, 0);
		Vec3* corr = corrections.data();
		int32* cnts = linkCounts.data();
		for (int32 i = 0; i < linkCount; i++)
		{
			const ParticleLink& link = links[i];
			int32 ia = link.a;
			int32 ib = link.b;
			if (ia < 0 || ib < 0 || ia >= count || ib >= count || ia == ib) continue;
			const PhysicsParticle& a = particles[ia];
			const PhysicsParticle& b = particles[ib];
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0.0f) continue;
			Vec3 ab = b.position - a.position;
			float d = Length(ab);
			if (d < 1.0e-7f) continue;
			float lkK = min(stiffness * (scales ? scales[i] : 1.0f), 1.0f);
			if (!(lkK > 0.0f)) continue;
			Vec3 correction = ab * (lkK * (d - link.length) / (d * w));
			corr[ia] = corr[ia] + correction * a.inverseMass;
			corr[ib] = corr[ib] - correction * b.inverseMass;
			cnts[ia]++;
			cnts[ib]++;
		}
		for (int32 i = 0; i < count; i++)
		{
			int32 c = cnts[i];
			if (c > 0 && particles[i].inverseMass > 0.0f)
			{
				particles[i].position = particles[i].position + corr[i] * (1.0f / (float)c);
			}
		}
	}

	constexpr float MESH_CULL_MARGIN = 0.15f;    // Metres round the cloth as loaded that the triangles of the collider mesh are kept within
	constexpr float MESH_CONTACT_MARGIN = 0.012f; // Metres a particle may move in a step and still have the right triangles of the collider mesh
	constexpr float MESH_PROJECT_DEPTH = 0.08f;   // How deep under the collider mesh a particle is found and moved out when the mesh is set and at a reset
	constexpr int32 CHORD_SUBSTEPS = 2;           // The substeps at the end of each step that keep the middles of the cloth's edges and the centroids of its triangles off the collider mesh
	constexpr int32 CHORD_STEP_PASSES = 2;        // Passes of the chords on each of those substeps
	constexpr int32 CHORD_PROJECT_PASSES = 4;     // Passes of the chords when the mesh is set and at a reset

	class ClothPhysics final : public IClothPhysicsSupervisor
	{
		ClothPhysicsSettings settings;
		mutable std::vector<PhysicsParticle> particles;
		std::vector<Vec3> loaded;      // Where Reset puts them
		std::vector<float> areas;      // m^2 each carries
		std::vector<bool> isPinned;
		std::vector<bool> isCuffPin;   // Pinned cuff return edges, left out of the neckline snap
		std::vector<ParticleLink> stretch;
		std::vector<ParticleLink> shear;
		std::vector<ParticleLink> bend;
		std::vector<float> bendScales;     // Per-bend-link stiffness scale from the active boning band (empty = 1.0)
		std::vector<ParticleLink> boneLinks; // Along-seam stretch, 2-hop bone bending chords, and band stretch/shear links
		std::vector<float> boneScales;
		float boningStiffness = 0.0f;
		static constexpr int32 BONING_PASSES = 2;
		std::vector<ParticleTriangle> triangles;
		std::vector<Vec3> winds;
		mutable std::vector<Vec3> normals;
		std::vector<int32> edges;      // The edges of the triangles, each once, as pairs of particle indices, for the chords
		std::vector<ParticleCapsule> colliders;
		AutoFree<IParticleMeshColliderSupervisor> mesh;
		bool hasMesh = false;
		AerodynamicSettings air;
		GustingWind wind;
		bool isWindOn = true;
		float simTime = 0;
		float sinceReset = 0;
		float accumulator = 0;
		int32 lastSubsteps = 0;
		std::vector<Vec3> linkCorrections;   // Scratch of the Jacobi link passes
		std::vector<int32> linkCounts;
		Vec3 partitionOrigin{ 0, 0, 0 };
		Vec3 partitionNormal{ 0, 1, 0 };
		float partitionGap = 0.0f;
		std::vector<int8> partitionSides;
		std::vector<Vec3> pinStart;
		std::vector<Vec3> pinTargets;
		bool hasPinTargets = false;
		std::vector<Vec3> tetherTargets;
		std::vector<float> tetherStiffness;
		std::vector<float> tetherMaxDistance;

		// Set false to fall back to CPU 3D SDF rasterization for every ClothPhysics instance
		static constexpr bool USE_GPU_SDF_BUILD = true;

		Graphics::IGPUClothSolver* gpuSolver = nullptr;
		mutable AutoFree<Graphics::IGPUClothInstance> gpuInstance;
		bool useGpuSdf = USE_GPU_SDF_BUILD;
		bool gpuSdfBuiltOnGpu = false;
		ColliderSetupTimings lastColliderTimings;
		bool gpuTopologyDirty = true;
		mutable bool gpuParticlesDirty = true;
		bool gpuCapsulesDirty = true;
		bool gpuSdfDirty = true;
		bool gpuPinTargetsDirty = false;
		bool gpuTethersDirty = true;
		bool gpuPartitionDirty = true;
		mutable bool cpuParticlesDirty = false;
		mutable bool cpuNormalsDirty = false;
		mutable bool gpuNormalsValid = false;

		static void BuildLinkCsr(
			const std::vector<ParticleLink>& links,
			const std::vector<float>* scales,
			int32 particleCount,
			std::vector<int32>& offsets,
			std::vector<Graphics::GPUClothLinkEntry>& entries)
		{
			offsets.assign((size_t)particleCount + 1, 0);
			for (const auto& lk : links)
			{
				if (lk.a < 0 || lk.b < 0 || lk.a >= particleCount || lk.b >= particleCount || lk.a == lk.b) continue;
				offsets[(size_t)lk.a + 1]++;
				offsets[(size_t)lk.b + 1]++;
			}
			for (int32 i = 0; i < particleCount; i++)
			{
				offsets[(size_t)i + 1] += offsets[(size_t)i];
			}
			entries.resize((size_t)offsets[(size_t)particleCount]);
			std::vector<int32> cursor(offsets.begin(), offsets.begin() + particleCount);
			const bool hasScales = scales && scales->size() == links.size();
			for (size_t i = 0; i < links.size(); i++)
			{
				const auto& lk = links[i];
				if (lk.a < 0 || lk.b < 0 || lk.a >= particleCount || lk.b >= particleCount || lk.a == lk.b) continue;
				float sc = hasScales ? (*scales)[i] : 1.0f;
				entries[(size_t)cursor[(size_t)lk.a]++] = Graphics::GPUClothLinkEntry{ lk.b, lk.length, sc };
				entries[(size_t)cursor[(size_t)lk.b]++] = Graphics::GPUClothLinkEntry{ lk.a, lk.length, sc };
			}
		}

		static void BuildTriangleCsr(
			const std::vector<ParticleTriangle>& tris,
			int32 particleCount,
			std::vector<int32>& offsets,
			std::vector<int32>& indices)
		{
			offsets.assign((size_t)particleCount + 1, 0);
			for (const auto& tri : tris)
			{
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= particleCount || tri.b >= particleCount || tri.c >= particleCount) continue;
				offsets[(size_t)tri.a + 1]++;
				offsets[(size_t)tri.b + 1]++;
				offsets[(size_t)tri.c + 1]++;
			}
			for (int32 i = 0; i < particleCount; i++)
			{
				offsets[(size_t)i + 1] += offsets[(size_t)i];
			}
			indices.resize((size_t)offsets[(size_t)particleCount]);
			std::vector<int32> cursor(offsets.begin(), offsets.begin() + particleCount);
			for (int32 t = 0; t < (int32)tris.size(); t++)
			{
				const auto& tri = tris[(size_t)t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= particleCount || tri.b >= particleCount || tri.c >= particleCount) continue;
				indices[(size_t)cursor[(size_t)tri.a]++] = t;
				indices[(size_t)cursor[(size_t)tri.b]++] = t;
				indices[(size_t)cursor[(size_t)tri.c]++] = t;
			}
		}

		static void BuildEdgeCsr(
			const std::vector<int32>& edgeList,
			int32 particleCount,
			std::vector<int32>& offsets,
			std::vector<int32>& indices)
		{
			int32 edgeCount = (int32)(edgeList.size() / 2);
			offsets.assign((size_t)particleCount + 1, 0);
			for (int32 e = 0; e < edgeCount; e++)
			{
				int32 a = edgeList[(size_t)(2 * e)];
				int32 b = edgeList[(size_t)(2 * e + 1)];
				if (a < 0 || b < 0 || a >= particleCount || b >= particleCount || a == b) continue;
				offsets[(size_t)a + 1]++;
				offsets[(size_t)b + 1]++;
			}
			for (int32 i = 0; i < particleCount; i++)
			{
				offsets[(size_t)i + 1] += offsets[(size_t)i];
			}
			indices.resize((size_t)offsets[(size_t)particleCount]);
			std::vector<int32> cursor(offsets.begin(), offsets.begin() + particleCount);
			for (int32 e = 0; e < edgeCount; e++)
			{
				int32 a = edgeList[(size_t)(2 * e)];
				int32 b = edgeList[(size_t)(2 * e + 1)];
				if (a < 0 || b < 0 || a >= particleCount || b >= particleCount || a == b) continue;
				indices[(size_t)cursor[(size_t)a]++] = e;
				indices[(size_t)cursor[(size_t)b]++] = e;
			}
		}

		bool CanUseMeshSdfOnGpu() const
		{
			if (!hasMesh || !mesh) return true;
			ParticleMeshSdfView sdf;
			if (gpuSdfBuiltOnGpu)
			{
				if (!mesh->GetSdfMeta(OUT sdf)) return false;
			}
			else
			{
				if (!mesh->GetSdfView(OUT sdf)) return false;
			}
			float reach = sdf.clearance > 0.0f ? sdf.clearance : settings.particleRadius;
			return max(reach, sdf.insideDepth) <= sdf.maxQuery;
		}

		bool CanUseGpu() const
		{
			return gpuSolver != nullptr && gpuSolver->IsAvailable() && !particles.empty() && CanUseMeshSdfOnGpu();
		}

		void SyncParticlesToCpu() const
		{
			if (!cpuParticlesDirty) return;
			if (gpuInstance && !particles.empty())
			{
				gpuInstance->ReadbackParticles(particles.data(), (int32)particles.size());
				bool blowup = false;
				for (const auto& q : particles)
				{
					if (!isfinite(q.position.x) || !isfinite(q.position.y) || !isfinite(q.position.z))
					{
						blowup = true;
						break;
					}
				}
				if (blowup)
				{
					for (size_t i = 0; i < particles.size() && i < loaded.size(); i++)
					{
						particles[i].position = particles[i].previous = loaded[i];
						particles[i].floorPush = 0.0f;
					}
					gpuParticlesDirty = true;
					gpuNormalsValid = false;
					cpuNormalsDirty = true;
				}
			}
			cpuParticlesDirty = false;
		}

		void SyncNormalsToCpu() const
		{
			if (!cpuNormalsDirty) return;
			if (gpuNormalsValid && gpuInstance && !normals.empty())
			{
				if (gpuInstance->ReadbackNormals(normals.data(), (int32)normals.size()))
				{
					cpuNormalsDirty = false;
					return;
				}
			}
			SyncParticlesToCpu();
			if (!particles.empty())
			{
				normals.resize(particles.size(), Vec3{ 0, 0, 1 });
				GetParticleTriangleNormals(particles.data(), (int32)particles.size(), triangles.data(), (int32)triangles.size(), normals.data(), Vec3{ 1, 0, 0 });
			}
			cpuNormalsDirty = false;
		}

		bool EnsureGpuReady()
		{
			if (!CanUseGpu()) return false;
			if (!gpuInstance)
			{
				gpuInstance = gpuSolver->CreateInstance();
				if (!gpuInstance) return false;
				gpuTopologyDirty = true;
				gpuParticlesDirty = true;
				gpuCapsulesDirty = true;
				gpuSdfDirty = true;
				gpuTethersDirty = true;
				gpuPartitionDirty = true;
				gpuPinTargetsDirty = hasPinTargets;
			}

			if (gpuTopologyDirty)
			{
				int32 n = (int32)particles.size();
				std::vector<int32> sOff, shOff, bOff, boOff, tOff, tIdx, eOff, eIdx;
				std::vector<Graphics::GPUClothLinkEntry> sEnt, shEnt, bEnt, boEnt;
				BuildLinkCsr(stretch, nullptr, n, sOff, sEnt);
				BuildLinkCsr(shear, nullptr, n, shOff, shEnt);
				BuildLinkCsr(bend, bendScales.empty() ? nullptr : &bendScales, n, bOff, bEnt);
				BuildLinkCsr(boneLinks, boneScales.empty() ? nullptr : &boneScales, n, boOff, boEnt);
				BuildTriangleCsr(triangles, n, tOff, tIdx);
				BuildEdgeCsr(edges, n, eOff, eIdx);

				Graphics::GPUClothTopologyDesc desc;
				desc.particleCount = n;
				desc.particles = particles.data();
				desc.stretchOffsets = sOff.data();
				desc.stretchEntries = sEnt.empty() ? nullptr : sEnt.data();
				desc.stretchEntryCount = (int32)sEnt.size();
				desc.shearOffsets = shEnt.empty() ? nullptr : shOff.data();
				desc.shearEntries = shEnt.empty() ? nullptr : shEnt.data();
				desc.shearEntryCount = (int32)shEnt.size();
				desc.bendOffsets = bEnt.empty() ? nullptr : bOff.data();
				desc.bendEntries = bEnt.empty() ? nullptr : bEnt.data();
				desc.bendEntryCount = (int32)bEnt.size();
				desc.boneOffsets = boEnt.empty() ? nullptr : boOff.data();
				desc.boneEntries = boEnt.empty() ? nullptr : boEnt.data();
				desc.boneEntryCount = (int32)boEnt.size();
				desc.triangles = triangles.empty() ? nullptr : triangles.data();
				desc.triangleCount = (int32)triangles.size();
				desc.particleTriOffsets = tOff.data();
				desc.particleTris = tIdx.empty() ? nullptr : tIdx.data();
				desc.particleTriCount = (int32)tIdx.size();
				desc.edges = edges.empty() ? nullptr : edges.data();
				desc.edgeCount = (int32)(edges.size() / 2);
				desc.particleEdgeOffsets = eOff.data();
				desc.particleEdges = eIdx.empty() ? nullptr : eIdx.data();
				desc.particleEdgeCount = (int32)eIdx.size();

				if (!gpuInstance->UploadTopology(desc)) return false;
				gpuTopologyDirty = false;
				gpuParticlesDirty = false;
				gpuNormalsValid = false;
			}

			if (gpuParticlesDirty)
			{
				gpuInstance->UploadParticles(particles.data(), (int32)particles.size());
				gpuParticlesDirty = false;
				gpuNormalsValid = false;
			}

			if (gpuCapsulesDirty)
			{
				gpuInstance->UploadCapsules(colliders.empty() ? nullptr : colliders.data(), (int32)colliders.size());
				gpuCapsulesDirty = false;
			}

			if (gpuSdfDirty)
			{
				ParticleMeshSdfView sdf;
				if (hasMesh && mesh && mesh->GetSdfView(OUT sdf))
				{
					gpuInstance->UploadSdf(&sdf);
				}
				else
				{
					gpuInstance->UploadSdf(nullptr);
				}
				gpuSdfDirty = false;
			}

			if (gpuPinTargetsDirty && hasPinTargets)
			{
				gpuInstance->UploadPinTargets(pinStart.data(), pinTargets.data(), (int32)particles.size());
				gpuPinTargetsDirty = false;
			}

			if (gpuTethersDirty)
			{
				gpuInstance->UploadTethers(
					tetherTargets.empty() ? nullptr : tetherTargets.data(),
					tetherStiffness.empty() ? nullptr : tetherStiffness.data(),
					tetherMaxDistance.empty() ? nullptr : tetherMaxDistance.data(),
					(int32)tetherTargets.size());
				gpuTethersDirty = false;
			}

			if (gpuPartitionDirty)
			{
				gpuInstance->UploadPartitionSides(partitionSides.empty() ? nullptr : partitionSides.data(), (int32)partitionSides.size());
				gpuPartitionDirty = false;
			}

			return true;
		}

		void ApplyMasses()
		{
			for (size_t i = 0; i < particles.size(); i++)
			{
				float mass = areas[i] * settings.arealDensity;
				particles[i].inverseMass = (isPinned[i] || mass <= 0) ? 0.0f : 1.0f / mass;
				particles[i].radius = settings.particleRadius;
			}
		}

		// Each particle carries a third of the area of each triangle it is a corner of, at its loaded shape
		void AreasFromTriangles()
		{
			areas.assign(particles.size(), 0.0f);
			for (auto& t : triangles)
			{
				Vec3 ab = loaded[t.b] - loaded[t.a];
				Vec3 ac = loaded[t.c] - loaded[t.a];
				float third = Length(Cross(ab, ac)) / 6.0f;
				areas[t.a] += third;
				areas[t.b] += third;
				areas[t.c] += third;
			}
		}

		void Clear()
		{
			particles.clear();
			loaded.clear();
			areas.clear();
			isPinned.clear();
			stretch.clear();
			shear.clear();
			bend.clear();
			triangles.clear();
			edges.clear();
			partitionSides.clear();
			pinStart.clear();
			pinTargets.clear();
			hasPinTargets = false;
			tetherTargets.clear();
			tetherStiffness.clear();
			tetherMaxDistance.clear();
			gpuTopologyDirty = true;
			gpuParticlesDirty = true;
			gpuTethersDirty = true;
			gpuPartitionDirty = true;
			gpuPinTargetsDirty = false;
			cpuParticlesDirty = false;
			cpuNormalsDirty = false;
			gpuNormalsValid = false;
		}

		// The edges of the triangles, each once, sorted
		void BuildEdges()
		{
			std::vector<uint64> keys;
			keys.reserve(3 * triangles.size());
			for (auto& t : triangles)
			{
				const int32 ids[3] = { t.a, t.b, t.c };
				for (int32 k = 0; k < 3; k++)
				{
					uint32 a = (uint32)ids[k];
					uint32 b = (uint32)ids[(k + 1) % 3];
					if (a > b) std::swap(a, b);
					keys.push_back(((uint64)a << 32) | (uint64)b);
				}
			}
			std::sort(keys.begin(), keys.end());
			keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
			edges.clear();
			edges.reserve(2 * keys.size());
			for (uint64 key : keys)
			{
				edges.push_back((int32)(key >> 32));
				edges.push_back((int32)(key & 0xFFFFFFFFull));
			}
		}

		void SolveTethers(PhysicsParticle* p, int32 n) const
		{
			int32 limit = min(n, (int32)tetherTargets.size());
			for (int32 i = 0; i < limit; i++)
			{
				if (p[i].inverseMass <= 0.0f) continue;
				const Vec3 target = tetherTargets[(size_t)i];
				Vec3 delta = target - p[i].position;
				float k = tetherStiffness[(size_t)i];
				if (k > 0.0f)
				{
					p[i].position = p[i].position + delta * k;
					delta = target - p[i].position;
				}
				float maxD = tetherMaxDistance[(size_t)i];
				if (maxD > 0.0f)
				{
					float dSq = LengthSq(delta);
					if (dSq > maxD * maxD)
					{
						float d = sqrtf(dSq);
						p[i].position = target - delta * (maxD / d);
					}
				}
			}
		}

		void SolvePartitionPlane(PhysicsParticle* p, int32 n) const
		{
			int32 limit = min(n, (int32)partitionSides.size());
			for (int32 i = 0; i < limit; i++)
			{
				int8 side = partitionSides[(size_t)i];
				if (side == 0 || p[i].inverseMass <= 0.0f) continue;
				float s = (float)side;
				float d = Dot(p[i].position - partitionOrigin, partitionNormal) * s;
				if (d < partitionGap)
				{
					Vec3 push = partitionNormal * ((partitionGap - d) * s);
					p[i].position = p[i].position + push;
					float vIn = Dot(p[i].position - p[i].previous, partitionNormal) * s;
					if (vIn < 0.0f)
					{
						p[i].previous = p[i].previous + partitionNormal * (vIn * s);
					}
				}
			}
		}

		void SolveChords(int32 passes)
		{
			if (!hasMesh || triangles.empty()) return;
			for (int32 pass = 0; pass < passes; pass++)
			{
				mesh->SolveChords(particles.data(), (int32)particles.size(), edges.data(), (int32)(edges.size() / 2), triangles.data(), (int32)triangles.size(), settings.friction);
			}
		}

		void Substep(float h, bool solveChords)
		{
			simTime += h;
			sinceReset += h;
			int32 n = (int32)particles.size();
			PhysicsParticle* p = particles.data();
			IntegrateParticles(p, n, Vec3{ 0, 0, -9.81f }, h);

			// With the wind off, or no wind, nothing of the wind is computed: no gusts and no air on the triangles, so a cloth that does not blow costs nothing for it
			if (isWindOn && wind.speed > 0)
			{
				float ramp = settings.windRampSeconds > 0 ? clamp(sinceReset / settings.windRampSeconds, 0.0f, 1.0f) : 1.0f;
				ramp = ramp * ramp * (3.0f - 2.0f * ramp);
				for (int32 i = 0; i < n; i++) winds[i] = GetGustingWindVelocity(wind, p[i].position, simTime) * ramp;
				ApplyParticleTriangleWind(p, n, triangles.data(), (int32)triangles.size(), winds.data(), air, h);
			}

			// Jacobi passes, which do not depend on the order of the links, so that the two sides of a mirror-symmetric shirt settle alike (SolveParticleLinksJacobi)
			for (int32 pass = 0; pass < settings.structuralPasses; pass++)
			{
				SolveParticleLinksJacobi(p, n, stretch.data(), (int32)stretch.size(), 1.0f, linkCorrections, linkCounts);
				if (!shear.empty()) SolveParticleLinksJacobi(p, n, shear.data(), (int32)shear.size(), 1.0f, linkCorrections, linkCounts);
			}
			if (bendScales.size() == bend.size())
			{
				SolveParticleLinksJacobiScaled(p, n, bend.data(), bendScales.data(), (int32)bend.size(), settings.bendStiffness, linkCorrections, linkCounts);
			}
			else
			{
				SolveParticleLinksJacobi(p, n, bend.data(), (int32)bend.size(), settings.bendStiffness, linkCorrections, linkCounts);
			}
			if (!boneLinks.empty() && boningStiffness > 0.0f)
			{
				for (int32 pass = 0; pass < BONING_PASSES; pass++)
				{
					SolveParticleLinksJacobiScaled(p, n, boneLinks.data(), boneScales.data(), (int32)boneLinks.size(), boningStiffness, linkCorrections, linkCounts);
				}
			}
			if (!tetherTargets.empty()) SolveTethers(p, n);
			if (!colliders.empty()) SolveParticleCapsules(p, n, colliders.data(), (int32)colliders.size(), settings.friction);
			if (hasMesh) mesh->Solve(p, n, settings.friction);
			if (settings.hasFloor) SolveParticleFloor(p, n, settings.floorHeight);
			if (solveChords) SolveChords(CHORD_STEP_PASSES);
			if (!partitionSides.empty()) SolvePartitionPlane(p, n);

			DampParticleMotion(p, n, 0.0f, settings.damping, h);
			ClampParticleSpeeds(p, n, settings.maxSpeed, h);
		}

		// Any particle under the collider mesh, or nearer it than the clearance, moved out at rest
		static bool TryIntersectRayTriangle(cr_vec3 orig, cr_vec3 dir, cr_vec3 a, cr_vec3 b, cr_vec3 c, float& outT)
		{
			Vec3 ab = b - a;
			Vec3 ac = c - a;
			Vec3 pvec = Cross(dir, ac);
			float det = Dot(ab, pvec);
			if (fabsf(det) < 1.0e-8f) return false;
			float invDet = 1.0f / det;
			Vec3 tvec = orig - a;
			float u = Dot(tvec, pvec) * invDet;
			if (u < -1.0e-5f || u > 1.0f + 1.0e-5f) return false;
			Vec3 qvec = Cross(tvec, ab);
			float v = Dot(dir, qvec) * invDet;
			if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f) return false;
			float t = Dot(ac, qvec) * invDet;
			if (t <= 1.0e-5f) return false;
			outT = t;
			return true;
		}

		// Conforms pinned boundary particles (such as a shirt neckline and shoulder seams) onto the collider surface (+ clearance),
		// considering only triangles at or below the pinned boundary band so head/face geometry above the neck is never involved.
		void SnapPinnedToMesh(const Vec3* vertices, int32 vertexCount, const Maths::Triangulation::IndexTriangle* meshTriangles, int32 triangleCount, float clearance)
		{
			int32 pinCount = 0;
			Vec3 axis{ 0, 0, 0 };
			float minPinZ = FLT_MAX;
			float maxPinZ = -FLT_MAX;
			for (size_t i = 0; i < isPinned.size() && i < loaded.size(); i++)
			{
				if (!isPinned[i]) continue;
				axis = axis + loaded[i];
				minPinZ = min(minPinZ, loaded[i].z);
				maxPinZ = max(maxPinZ, loaded[i].z);
				pinCount++;
			}
			if (pinCount == 0) return;
			axis = axis * (1.0f / (float)pinCount);

			// The pinned return edges of turned-in cuff lips are left where the drafting placed them, against the arm: the snap below is for the neckline and shoulders
			Vec3 neckAxis{ 0, 0, 0 };
			int32 neckCount = 0;
			float neckMinZ = FLT_MAX;
			float neckMaxZ = -FLT_MAX;
			for (size_t i = 0; i < isPinned.size() && i < loaded.size(); i++)
			{
				if (!isPinned[i] || (i < isCuffPin.size() && isCuffPin[i])) continue;
				neckAxis = neckAxis + loaded[i];
				neckMinZ = min(neckMinZ, loaded[i].z);
				neckMaxZ = max(neckMaxZ, loaded[i].z);
				neckCount++;
			}
			if (neckCount == 0) return;
			axis = neckAxis * (1.0f / (float)neckCount);
			minPinZ = neckMinZ;
			maxPinZ = neckMaxZ;

			// Keep only collider triangles in the shoulder/neck-base band (strictly excluding head/chin above the neck)
			float zLo = minPinZ - 0.12f;
			float zHi = maxPinZ + 0.045f;
			std::vector<int32> bandTris;
			bandTris.reserve(512);
			for (int32 t = 0; t < triangleCount; t++)
			{
				const auto& tri = meshTriangles[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= vertexCount || tri.b >= vertexCount || tri.c >= vertexCount) continue;
				float za = vertices[tri.a].z, zb = vertices[tri.b].z, zc = vertices[tri.c].z;
				if (max(za, max(zb, zc)) > zHi) continue;
				if (min(za, min(zb, zc)) < zLo) continue;
				bandTris.push_back(t);
			}
			if (bandTris.empty()) return;

			auto castBand = [&](cr_vec3 orig, cr_vec3 dir, Vec3& outHit) -> bool
			{
				float bestT = FLT_MAX;
				for (int32 ti : bandTris)
				{
					const auto& tri = meshTriangles[ti];
					float t = 0;
					if (TryIntersectRayTriangle(orig, dir, vertices[tri.a], vertices[tri.b], vertices[tri.c], t) && t < bestT)
					{
						bestT = t;
					}
				}
				if (bestT == FLT_MAX) return false;
				outHit = orig + dir * bestT;
				return true;
			};

			float offset = max(clearance, 0.004f);

			// A level pinned ring round the body, such as a trouser waist, is not a neckline: the ray from 10 cm below would run up and out,
			// and at the centre back it can leave the ring lifted and pulled out into a spike. Such a ring is snapped straight inwards,
			// horizontally at its own height, and keeps that height
			if (settings.snapPinnedRingToSkin)
			{
				// Every pinned particle goes to the skin at its own height: a horizontal ray from the axis of the ring out through the particle,
				// taking the first hit of any collider triangle that spans that height, which is the torso wall, never an arm beyond it.
				// If the ray misses, the nearest point of the mesh to the axis at that height. It keeps its height
				float clearanceOut = offset;
				std::vector<Vec3> meshVerts(vertices, vertices + vertexCount);
				std::vector<Maths::Triangulation::IndexTriangle> meshTris(meshTriangles, meshTriangles + triangleCount);
				for (size_t i = 0; i < isPinned.size() && i < particles.size(); i++)
				{
					if (!isPinned[i] || (i < isCuffPin.size() && isCuffPin[i])) continue;
					Vec3 p = loaded[i];
					float dx = p.x - axis.x;
					float dy = p.y - axis.y;
					float r = sqrtf(dx * dx + dy * dy);
					if (r <= 1.0e-4f) continue;
					Vec3 dirOut{ dx / r, dy / r, 0.0f };
					Vec3 from{ axis.x, axis.y, p.z };
					float bestT = FLT_MAX;
					for (int32 t = 0; t < triangleCount; t++)
					{
						const auto& tri = meshTriangles[t];
						if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= vertexCount || tri.b >= vertexCount || tri.c >= vertexCount) continue;
						float za = vertices[tri.a].z, zb = vertices[tri.b].z, zc = vertices[tri.c].z;
						if (min(za, min(zb, zc)) > p.z || max(za, max(zb, zc)) < p.z) continue;
						float tt = 0;
						if (TryIntersectRayTriangle(from, dirOut, vertices[tri.a], vertices[tri.b], vertices[tri.c], tt) && tt > 1.0e-3f && tt < bestT) bestT = tt;
					}
					Vec3 snapped = p;
					bool found = false;
					if (bestT < 0.40f)
					{
						snapped = from + dirOut * (bestT + clearanceOut);
						found = true;
					}
					else
					{
						Vec3 q{ 0, 0, 0 };
						Vec3 nrm{ 0, 0, 1 };
						float sd = 0;
						if (NearestOnMesh(from, meshVerts, meshTris, 1.0f, q, nrm, sd) && LengthSq(q - from) < 0.40f * 0.40f)
						{
							snapped = q + dirOut * clearanceOut;
							found = true;
						}
					}
					if (found && LengthSq(snapped - p) < 0.20f * 0.20f)
					{
						snapped.z = p.z;
						loaded[i] = snapped;
						particles[i].position = snapped;
						particles[i].previous = snapped;
					}
				}
				return;
			}

			Vec3 origin{ axis.x, axis.y, minPinZ - 0.10f };
			for (size_t i = 0; i < isPinned.size() && i < particles.size(); i++)
			{
				if (!isPinned[i] || (i < isCuffPin.size() && isCuffPin[i])) continue;
				Vec3 p = loaded[i];
				Vec3 bestPos = p;
				bool found = false;

				// 1. Spherical inward ray from outside toward the upper-chest origin below the pinned loop:
				// hits the shoulder slope cleanly along the shoulders and the collarbone/trapezius around the neckline
				Vec3 radial = p - origin;
				float rLen = Length(radial);
				if (rLen > 1.0e-4f)
				{
					Vec3 dirOut = radial * (1.0f / rLen);
					Vec3 hit{ 0, 0, 0 };
					if (castBand(origin + dirOut * 0.35f, dirOut * -1.0f, hit) && LengthSq(hit - p) < 0.08f * 0.08f)
					{
						bestPos = hit + dirOut * offset;
						found = true;
					}
				}

				// 2. Fallback: horizontal inward ray toward the axis at p.z (for steep back-neck particles)
				if (!found)
				{
					float dx = p.x - axis.x;
					float dy = p.y - axis.y;
					float r = sqrtf(dx * dx + dy * dy);
					if (r > 1.0e-4f)
					{
						Vec3 dirOut{ dx / r, dy / r, 0.0f };
						Vec3 hit{ 0, 0, 0 };
						if (castBand(Vec3{ axis.x, axis.y, p.z } + dirOut * 0.30f, dirOut * -1.0f, hit) && LengthSq(hit - p) < 0.08f * 0.08f)
						{
							bestPos = hit + dirOut * offset;
							found = true;
						}
					}
				}

				if (found)
				{
					loaded[i] = bestPos;
					particles[i].position = bestPos;
					particles[i].previous = bestPos;
				}
			}
		}

		static Vec3 Flat(cr_vec3 p)
		{
			return Vec3{ p.x, p.y, 0.0f };
		}

		// The nearest point of the collider mesh to p, with the outward normal of its triangle
		bool NearestOnMesh(cr_vec3 p, const std::vector<Vec3>& verts, const std::vector<Maths::Triangulation::IndexTriangle>& tris, float orientation, OUT Vec3& q, OUT Vec3& normal, OUT float& signedDistance) const
		{
			float best = FLT_MAX;
			bool found = false;
			for (auto& t : tris)
			{
				Vec3 weights{ 0, 0, 0 };
				Vec3 c = GetClosestPointOnTriangle(p, verts[(size_t)t.a], verts[(size_t)t.b], verts[(size_t)t.c], weights);
				float d2 = LengthSq(c - p);
				if (d2 < best)
				{
					best = d2;
					q = c;
					normal = NormalizeOr(Cross(verts[(size_t)t.b] - verts[(size_t)t.a], verts[(size_t)t.c] - verts[(size_t)t.a]) * orientation, Vec3{ 0, 0, 1 }, 1.0e-12f);
					found = true;
				}
			}
			if (found) signedDistance = sqrtf(best) * (Dot(p - q, normal) < 0.0f ? -1.0f : 1.0f);
			return found;
		}



		// The drafted shirt does not start where it should round the armholes. The elliptic cylinder of the bodices bridges the hollow of the upper chest in front
		// of the shoulders, so the front bodice beside the armhole starts 20 to 29 mm off the skin and settles bridging it by more than 30 mm. The underarm and the
		// rear armhole seams are welded to the mean of placements that straddle the armpit, so they start up to 28 mm inside the body and the sleeve: the projection
		// out of the mesh then drags them out sideways and leaves a fold of 130 to 155 degrees between the bodice and the sleeve along the rear armhole.
		// So, once the body mesh is known and before anything is projected, the particles round the armholes are placed on the body's contour: each one under the
		// skin, or nearer it than the clearance, goes to the clearance off the nearest point of the skin, and each one of the front that stands further off than
		// the stand-off is drawn in towards it.  The band is found from the capsules: out to the sides of the torso, from under the armpits to the shoulders.
		// Pinned particles (the neckline and the shoulder seams) are left to SnapPinnedToMesh
		void ConformArmholesToMesh(const Vec3* vertices, int32 vertexCount, const Maths::Triangulation::IndexTriangle* meshTriangles, int32 triangleCount, float clearance)
		{
			if (colliders.empty() || loaded.empty() || !vertices || !meshTriangles || vertexCount <= 0 || triangleCount <= 0) return;

			// The torso capsules: the straighter upright of them, against the lateral upper arms. Up is along them, towards the neck, which is the end nearer the upper arms
			Vec3 up{ 0, 0, 1 };
			Vec3 torsoCentre{ 0, 0, 0 };
			int32 torsoCount = 0;
			float torsoRadius = 0.0f;
			for (auto& c : colliders)
			{
				Vec3 d = c.b - c.a;
				if (fabsf(d.z) > 0.8f * Length(d) && fabsf(d.z) > 1.0e-4f)
				{
					torsoCentre = torsoCentre + (c.a + c.b) * 0.5f;
					torsoRadius = max(torsoRadius, c.radius);
					torsoCount++;
				}
			}
			if (torsoCount == 0) return;
			torsoCentre = torsoCentre * (1.0f / (float)torsoCount);

			// The upper arms: the capsules that run out sideways from the torso. Their inner ends are the shoulders. The forearms also run out sideways,
			// from the elbows, so of the lateral capsules the two whose inner ends are highest are taken as the upper arms
			float shoulderHeight = -FLT_MAX;
			float armRadius = 0.0f;
			Vec3 armInner[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
			int32 armCount = 0;
			for (int32 pick = 0; pick < 2; pick++)
			{
				int32 bestIndex = -1;
				Vec3 bestInner{ 0, 0, 0 };
				float bestHeight = -FLT_MAX;
				for (int32 ci = 0; ci < (int32)colliders.size(); ci++)
				{
					auto& c = colliders[(size_t)ci];
					Vec3 d = c.b - c.a;
					Vec3 horizontal = d - up * Dot(d, up);
					if (Length(d) < 1.0e-4f || Length(horizontal) < 0.5f * Length(d)) continue;
					Vec3 inner = Length(Flat(c.a) - Flat(torsoCentre)) < Length(Flat(c.b) - Flat(torsoCentre)) ? c.a : c.b;
					bool taken = false;
					for (int32 k = 0; k < armCount; k++) if (LengthSq(armInner[k] - inner) < 1.0e-10f) taken = true;
					if (taken) continue;
					if (Dot(inner, up) > bestHeight)
					{
						bestHeight = Dot(inner, up);
						bestInner = inner;
						bestIndex = ci;
					}
				}
				if (bestIndex < 0) break;
				armInner[armCount++] = bestInner;
				shoulderHeight = max(shoulderHeight, bestHeight);
				armRadius = max(armRadius, colliders[(size_t)bestIndex].radius);
			}

			if (armCount == 0 || shoulderHeight == -FLT_MAX) return;

			float standOff = max(clearance, 0.005f) + 0.007f;
			float low = shoulderHeight - 3.2f * armRadius;
			float high = shoulderHeight + 1.6f * armRadius;

			// The forward direction: the engine's bodies face +X in their bind pose. Only the front is drawn in; the back keeps its drafted ease
			Vec3 forward{ 1, 0, 0 };

			size_t n = loaded.size();
			std::vector<char> inBand(n, 0);
			for (size_t i = 0; i < n; i++)
			{
				if (isPinned[i]) continue;
				Vec3 p = loaded[i];
				float h = Dot(p, up);
				if (h < low || h > high) continue;
				Vec3 lateral = Flat(p) - Flat(torsoCentre);
				if (Length(lateral) < 0.55f * torsoRadius) continue;
				// Not the sleeve further out along the arm than the shoulder joint, where the sleeve hangs free of the armpit
				bool beyondArm = false;
				for (int32 k = 0; k < min(armCount, 2); k++)
				{
					Vec3 out = Flat(armInner[k]) - Flat(torsoCentre);
					if (Dot(lateral, out) > 1.25f * LengthSq(out)) beyondArm = true;
				}
				if (!beyondArm) inBand[i] = 1;
			}

			// Identify particles adjacent to the armhole band and compute their tight AABB so we only index local collider triangles
			std::vector<char> nearBand = inBand;
			const int32* edgePtr = edges.data();
			size_t edgePairCount = edges.size() / 2;
			std::vector<int32> bandEdges;
			bandEdges.reserve(edgePairCount);
			for (size_t ep = 0; ep < edgePairCount; ep++)
			{
				int32 ei = edgePtr[2 * ep];
				int32 ej = edgePtr[2 * ep + 1];
				if (inBand[(size_t)ei] || inBand[(size_t)ej])
				{
					bandEdges.push_back(ei);
					bandEdges.push_back(ej);
					nearBand[(size_t)ei] = 1;
					nearBand[(size_t)ej] = 1;
				}
			}

			Vec3 bandMin{ FLT_MAX, FLT_MAX, FLT_MAX };
			Vec3 bandMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
			std::vector<int32> nearFreeParticles;
			nearFreeParticles.reserve(n);
			const Vec3* loadedPtr = loaded.data();
			for (size_t i = 0; i < n; i++)
			{
				if (!nearBand[i]) continue;
				const Vec3& p = loadedPtr[i];
				bandMin.x = min(bandMin.x, p.x); bandMin.y = min(bandMin.y, p.y); bandMin.z = min(bandMin.z, p.z);
				bandMax.x = max(bandMax.x, p.x); bandMax.y = max(bandMax.y, p.y); bandMax.z = max(bandMax.z, p.z);
				if (!isPinned[i]) nearFreeParticles.push_back((int32)i);
			}
			if (nearFreeParticles.empty()) return;

			// Compute mesh orientation and filter collider triangles to the armhole band AABB (+15 cm margin)
			double volume = 0.0;
			for (int32 t = 0; t < triangleCount; t++)
			{
				const auto& tri = meshTriangles[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= vertexCount || tri.b >= vertexCount || tri.c >= vertexCount) continue;
				volume += (double)Dot(vertices[tri.a], Cross(vertices[tri.b], vertices[tri.c]));
			}
			float orientation = volume < 0.0 ? -1.0f : 1.0f;

			constexpr float BAND_MARGIN = 0.15f;
			Vec3 boxMin{ bandMin.x - BAND_MARGIN, bandMin.y - BAND_MARGIN, bandMin.z - BAND_MARGIN };
			Vec3 boxMax{ bandMax.x + BAND_MARGIN, bandMax.y + BAND_MARGIN, bandMax.z + BAND_MARGIN };

			struct ArmholeTri
			{
				Vec3 a, b, c, normal;
			};
			std::vector<ArmholeTri> localTris;
			localTris.reserve(2048);
			for (int32 t = 0; t < triangleCount; t++)
			{
				const auto& tri = meshTriangles[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= vertexCount || tri.b >= vertexCount || tri.c >= vertexCount) continue;
				const Vec3& va = vertices[tri.a];
				const Vec3& vb = vertices[tri.b];
				const Vec3& vc = vertices[tri.c];
				if (max(va.x, max(vb.x, vc.x)) < boxMin.x || min(va.x, min(vb.x, vc.x)) > boxMax.x) continue;
				if (max(va.y, max(vb.y, vc.y)) < boxMin.y || min(va.y, min(vb.y, vc.y)) > boxMax.y) continue;
				if (max(va.z, max(vb.z, vc.z)) < boxMin.z || min(va.z, min(vb.z, vc.z)) > boxMax.z) continue;
				ArmholeTri at;
				at.a = va; at.b = vb; at.c = vc;
				at.normal = NormalizeOr(Cross(vb - va, vc - va) * orientation, Vec3{ 0, 0, 1 }, 1.0e-12f);
				localTris.push_back(at);
			}
			if (localTris.empty()) return;

			// Flat 3D uniform grid over localTris with raw pointers (Debug-friendly; ~20-60 tris/query vs 22k brute force)
			constexpr float CELL_SIZE = 0.03f;
			constexpr float INV_CELL = 1.0f / CELL_SIZE;
			int32 gx = max(1, (int32)ceilf((boxMax.x - boxMin.x) * INV_CELL));
			int32 gy = max(1, (int32)ceilf((boxMax.y - boxMin.y) * INV_CELL));
			int32 gz = max(1, (int32)ceilf((boxMax.z - boxMin.z) * INV_CELL));
			int32 gStrideY = gx;
			int32 gStrideZ = gx * gy;
			int32 totalCells = gStrideZ * gz;
			std::vector<int32> cellCounts((size_t)totalCells, 0);
			int32* countsPtr = cellCounts.data();
			const ArmholeTri* lTris = localTris.data();
			int32 lTriCount = (int32)localTris.size();

			for (int32 ti = 0; ti < lTriCount; ti++)
			{
				const ArmholeTri& at = lTris[ti];
				int32 x0 = clamp((int32)floorf((min(at.a.x, min(at.b.x, at.c.x)) - boxMin.x) * INV_CELL), 0, gx - 1);
				int32 x1 = clamp((int32)floorf((max(at.a.x, max(at.b.x, at.c.x)) - boxMin.x) * INV_CELL), 0, gx - 1);
				int32 y0 = clamp((int32)floorf((min(at.a.y, min(at.b.y, at.c.y)) - boxMin.y) * INV_CELL), 0, gy - 1);
				int32 y1 = clamp((int32)floorf((max(at.a.y, max(at.b.y, at.c.y)) - boxMin.y) * INV_CELL), 0, gy - 1);
				int32 z0 = clamp((int32)floorf((min(at.a.z, min(at.b.z, at.c.z)) - boxMin.z) * INV_CELL), 0, gz - 1);
				int32 z1 = clamp((int32)floorf((max(at.a.z, max(at.b.z, at.c.z)) - boxMin.z) * INV_CELL), 0, gz - 1);
				for (int32 iz = z0; iz <= z1; iz++)
					for (int32 iy = y0; iy <= y1; iy++)
						for (int32 ix = x0; ix <= x1; ix++)
							countsPtr[iz * gStrideZ + iy * gStrideY + ix]++;
			}

			std::vector<int32> cellOffsets((size_t)totalCells + 1, 0);
			int32* offPtr = cellOffsets.data();
			for (int32 c = 0; c < totalCells; c++) offPtr[c + 1] = offPtr[c] + countsPtr[c];
			std::vector<int32> cellTris((size_t)offPtr[totalCells]);
			int32* cTrisPtr = cellTris.data();
			std::vector<int32> cursor(cellOffsets.begin(), cellOffsets.begin() + totalCells);
			int32* curPtr = cursor.data();

			for (int32 ti = 0; ti < lTriCount; ti++)
			{
				const ArmholeTri& at = lTris[ti];
				int32 x0 = clamp((int32)floorf((min(at.a.x, min(at.b.x, at.c.x)) - boxMin.x) * INV_CELL), 0, gx - 1);
				int32 x1 = clamp((int32)floorf((max(at.a.x, max(at.b.x, at.c.x)) - boxMin.x) * INV_CELL), 0, gx - 1);
				int32 y0 = clamp((int32)floorf((min(at.a.y, min(at.b.y, at.c.y)) - boxMin.y) * INV_CELL), 0, gy - 1);
				int32 y1 = clamp((int32)floorf((max(at.a.y, max(at.b.y, at.c.y)) - boxMin.y) * INV_CELL), 0, gy - 1);
				int32 z0 = clamp((int32)floorf((min(at.a.z, min(at.b.z, at.c.z)) - boxMin.z) * INV_CELL), 0, gz - 1);
				int32 z1 = clamp((int32)floorf((max(at.a.z, max(at.b.z, at.c.z)) - boxMin.z) * INV_CELL), 0, gz - 1);
				for (int32 iz = z0; iz <= z1; iz++)
					for (int32 iy = y0; iy <= y1; iy++)
						for (int32 ix = x0; ix <= x1; ix++)
							cTrisPtr[curPtr[iz * gStrideZ + iy * gStrideY + ix]++] = ti;
			}

			std::vector<uint32> stamps((size_t)lTriCount, 0);
			uint32* stampPtr = stamps.data();
			uint32 curStamp = 0;

			auto nearestLocal = [&](cr_vec3 p, OUT Vec3& q, OUT Vec3& normal, OUT float& signedDistance) -> bool
			{
				if (++curStamp == 0)
				{
					for (int32 k = 0; k < lTriCount; k++) stampPtr[k] = 0;
					curStamp = 1;
				}
				int32 cx = clamp((int32)floorf((p.x - boxMin.x) * INV_CELL), 0, gx - 1);
				int32 cy = clamp((int32)floorf((p.y - boxMin.y) * INV_CELL), 0, gy - 1);
				int32 cz = clamp((int32)floorf((p.z - boxMin.z) * INV_CELL), 0, gz - 1);
				float best = FLT_MAX;
				bool found = false;
				int32 maxRing = max(gx, max(gy, gz));
				for (int32 ring = 0; ring <= maxRing; ring++)
				{
					if (found)
					{
						float minPossible = max(0.0f, (float)(ring - 1) * CELL_SIZE);
						if (minPossible * minPossible >= best) break;
					}
					int32 x0 = max(0, cx - ring), x1 = min(gx - 1, cx + ring);
					int32 y0 = max(0, cy - ring), y1 = min(gy - 1, cy + ring);
					int32 z0 = max(0, cz - ring), z1 = min(gz - 1, cz + ring);
					for (int32 iz = z0; iz <= z1; iz++)
					{
						bool zShell = (iz == cz - ring || iz == cz + ring);
						int32 zBase = iz * gStrideZ;
						for (int32 iy = y0; iy <= y1; iy++)
						{
							bool yzShell = zShell || (iy == cy - ring || iy == cy + ring);
							int32 yzBase = zBase + iy * gStrideY;
							for (int32 ix = x0; ix <= x1; ix++)
							{
								if (!yzShell && ix != cx - ring && ix != cx + ring) continue;
								int32 cell = yzBase + ix;
								int32 s0 = offPtr[cell], s1 = offPtr[cell + 1];
								for (int32 s = s0; s < s1; s++)
								{
									int32 ti = cTrisPtr[s];
									if (stampPtr[ti] == curStamp) continue;
									stampPtr[ti] = curStamp;
									const ArmholeTri& at = lTris[ti];
									Vec3 w{ 0, 0, 0 };
									Vec3 cp = GetClosestPointOnTriangle(p, at.a, at.b, at.c, OUT w);
									float d2 = LengthSq(cp - p);
									if (d2 < best)
									{
										best = d2;
										q = cp;
										normal = at.normal;
										found = true;
									}
								}
							}
						}
					}
				}
				if (found) signedDistance = sqrtf(best) * (Dot(p - q, normal) < 0.0f ? -1.0f : 1.0f);
				return found;
			};

			std::vector<Vec3> placed = loaded;
			Vec3* placedPtr = placed.data();
			for (size_t i = 0; i < n; i++)
			{
				if (!inBand[i]) continue;
				Vec3 q{ 0, 0, 0 };
				Vec3 normal{ 0, 0, 1 };
				float sd = 0.0f;
				if (!nearestLocal(placedPtr[i], q, normal, sd)) continue;
				if (sd < standOff && sd < clearance + 0.002f)
				{
					placedPtr[i] = q + normal * standOff;
				}
				else if (sd > standOff + 0.005f && Dot(normal, forward) > 0.3f)
				{
					placedPtr[i] = q + normal * (standOff + 0.4f * (sd - standOff));
				}
			}

			// The particles can be off the skin while the flat chords between them, across the crease of the armpit, cut into it. The projection of the chords
			// then pushes the seam particles out sideways and folds the sleeve against the bodice. So each edge with an end in the band whose middle is nearer
			// the skin than the chord clearance is lifted out along the skin's outward normal, by moving its free ends, until its middle is clear
			float chordClear = max(clearance, 0.004f);
			const int32* bandEdgePtr = bandEdges.data();
			size_t bandEdgePairs = bandEdges.size() / 2;
			const int32* nearFreePtr = nearFreeParticles.data();
			size_t nearFreeCount = nearFreeParticles.size();
			for (int32 pass = 0; pass < 6; pass++)
			{
				int32 moved = 0;
				for (size_t e = 0; e < bandEdgePairs; e++)
				{
					int32 i = bandEdgePtr[2 * e];
					int32 j = bandEdgePtr[2 * e + 1];
					Vec3 middle = (placedPtr[i] + placedPtr[j]) * 0.5f;
					Vec3 q{ 0, 0, 0 };
					Vec3 normal{ 0, 0, 1 };
					float sd = 0.0f;
					if (!nearestLocal(middle, q, normal, sd) || sd >= chordClear) continue;
					bool freeI = !isPinned[(size_t)i];
					bool freeJ = !isPinned[(size_t)j];
					if (!freeI && !freeJ) continue;
					float share = freeI && freeJ ? 0.5f : 1.0f;
					Vec3 push = normal * ((chordClear - sd) * share);
					if (freeI) placedPtr[i] = placedPtr[i] + push;
					if (freeJ) placedPtr[j] = placedPtr[j] + push;
					moved++;
				}
				for (size_t k = 0; k < nearFreeCount; k++)
				{
					int32 i = nearFreePtr[k];
					Vec3 q{ 0, 0, 0 };
					Vec3 normal{ 0, 0, 1 };
					float sd = 0.0f;
					if (nearestLocal(placedPtr[i], q, normal, sd) && sd < standOff)
					{
						placedPtr[i] = q + normal * standOff;
					}
				}
				if (moved == 0) break;
			}

			for (size_t i = 0; i < n; i++)
			{
				if (!inBand[i]) continue;
				loaded[i] = placed[i];
				particles[i].position = particles[i].previous = placed[i];
			}
		}

		bool ProjectOutOfMesh()
		{
			if (!hasMesh || particles.empty()) return false;

			if (useGpuSdf && gpuSdfBuiltOnGpu && EnsureGpuReady() && gpuInstance && gpuInstance->CanProjectOut())
			{
				Graphics::GPUClothProjectOutDesc desc;
				desc.searchDepth = MESH_PROJECT_DEPTH;
				desc.chordPasses = triangles.empty() ? 0 : CHORD_PROJECT_PASSES;
				desc.hasPartitionPlane = !partitionSides.empty();
				desc.partitionOrigin = partitionOrigin;
				desc.partitionNormal = partitionNormal;
				desc.partitionGap = partitionGap;
				if (gpuInstance->ProjectOut(desc))
				{
					cpuParticlesDirty = true;
					cpuNormalsDirty = true;
					gpuNormalsValid = false;
					return true;
				}
			}

			SyncParticlesToCpu();
			int32 moved = mesh->ProjectOut(particles.data(), (int32)particles.size(), MESH_PROJECT_DEPTH);
			for (int32 pass = 0; pass < CHORD_PROJECT_PASSES && !triangles.empty(); pass++)
			{
				moved += mesh->ProjectOutChords(particles.data(), (int32)particles.size(), edges.data(), (int32)(edges.size() / 2), triangles.data(), (int32)triangles.size(), MESH_PROJECT_DEPTH);
			}
			if (moved > 0)
			{
				// The chords may have moved particles back within reach of the surface at their corners: the particles again, at rest
				mesh->ProjectOut(particles.data(), (int32)particles.size(), MESH_PROJECT_DEPTH);
				if (!partitionSides.empty()) SolvePartitionPlane(particles.data(), (int32)particles.size());
				UpdateNormals();
			}
			gpuParticlesDirty = true;
			gpuNormalsValid = false;
			return false;
		}

		float SubstepSeconds() const
		{
			return settings.stepSeconds / (float)max(1, settings.substeps);
		}

	public:
		void Free() override
		{
			delete this;
		}

		void LoadFromTesselator(const Graphics::IClothTesselator& tess) override
		{
			Clear();
			int32 n = tess.ParticleCount();
			auto* src = tess.Particles();
			particles.resize((size_t)n);
			loaded.resize((size_t)n);
			areas.resize((size_t)n);
			isPinned.resize((size_t)n);
			isCuffPin.assign((size_t)n, false);
			for (int32 i = 0; i < n; i++)
			{
				loaded[i] = src[i].position;
				areas[i] = src[i].area;
				isPinned[i] = src[i].isPinned;
				isCuffPin[i] = src[i].isCuffPin;
			}

			int32 nt = tess.TriangleCount();
			auto* tri = tess.ParticleTriangles();
			for (int32 i = 0; i < nt; i++)
			{
				auto& t = tri[i];
				if (t.a == t.b || t.b == t.c || t.c == t.a) continue;
				triangles.push_back(ParticleTriangle{ t.a, t.b, t.c });
			}
			BuildEdges();

			auto copyLinks = [&tess](Graphics::EClothLink kind, std::vector<ParticleLink>& out)
			{
				int32 count = tess.LinkCount(kind);
				auto* links = tess.Links(kind);
				for (int32 i = 0; i < count; i++) out.push_back(ParticleLink{ links[i].a, links[i].b, links[i].length });
			};
			copyLinks(Graphics::EClothLink::Structural, stretch);
			copyLinks(Graphics::EClothLink::Bend, bend);
			bendScales.clear();
			boneLinks.clear();
			boneScales.clear();
			boningStiffness = 0.0f;

			Reset();
		}

		void SetBoningBand(const int32* seamEdgePairs, int32 edgeCount, float bandHalfWidth, float stiffness) override
		{
			bendScales.clear();
			boneLinks.clear();
			boneScales.clear();
			boningStiffness = clamp(stiffness, 0.0f, 1.0f);
			gpuTopologyDirty = true;

			int32 n = (int32)loaded.size();
			if (!seamEdgePairs || edgeCount <= 0 || boningStiffness <= 0.0f || bandHalfWidth <= 1.0e-5f || n <= 0)
			{
				return;
			}

			// 1. Build CSR adjacency over rest stretch links for capped multi-source Dijkstra
			std::vector<int32> adjOff((size_t)n + 1, 0);
			for (const auto& lk : stretch)
			{
				if (lk.a < 0 || lk.b < 0 || lk.a >= n || lk.b >= n || lk.a == lk.b) continue;
				adjOff[(size_t)lk.a + 1]++;
				adjOff[(size_t)lk.b + 1]++;
			}
			for (int32 i = 0; i < n; i++) adjOff[(size_t)i + 1] += adjOff[(size_t)i];
			struct AdjEdge { int32 to; float len; };
			std::vector<AdjEdge> adj((size_t)adjOff[(size_t)n]);
			std::vector<int32> cursor(adjOff.begin(), adjOff.begin() + n);
			for (const auto& lk : stretch)
			{
				if (lk.a < 0 || lk.b < 0 || lk.a >= n || lk.b >= n || lk.a == lk.b) continue;
				adj[(size_t)cursor[(size_t)lk.a]++] = AdjEdge{ lk.b, lk.length };
				adj[(size_t)cursor[(size_t)lk.b]++] = AdjEdge{ lk.a, lk.length };
			}

			// 2. Seed Dijkstra from all boning seam vertices, capped at bandHalfWidth
			std::vector<float> dist((size_t)n, FLT_MAX);
			using DistNode = std::pair<float, int32>;
			std::priority_queue<DistNode, std::vector<DistNode>, std::greater<DistNode>> pq;
			std::vector<std::vector<int32>> seamAdj((size_t)n);

			auto makeEdgeKey = [](int32 a, int32 b) -> uint64
			{
				if (a > b) std::swap(a, b);
				return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
			};
			std::vector<uint64> addedBoneKeys;
			addedBoneKeys.reserve((size_t)edgeCount * 4);

			const Vec3* restPos = loaded.data();
			for (int32 e = 0; e < edgeCount; e++)
			{
				int32 ea = seamEdgePairs[2 * e + 0];
				int32 eb = seamEdgePairs[2 * e + 1];
				if (ea < 0 || eb < 0 || ea >= n || eb >= n || ea == eb) continue;
				if (dist[(size_t)ea] > 0.0f) { dist[(size_t)ea] = 0.0f; pq.push(DistNode{ 0.0f, ea }); }
				if (dist[(size_t)eb] > 0.0f) { dist[(size_t)eb] = 0.0f; pq.push(DistNode{ 0.0f, eb }); }
				seamAdj[(size_t)ea].push_back(eb);
				seamAdj[(size_t)eb].push_back(ea);

				// Along-seam 1-hop stretch link
				uint64 key = makeEdgeKey(ea, eb);
				addedBoneKeys.push_back(key);
				float restLen = Length(restPos[eb] - restPos[ea]);
				if (restLen > 1.0e-5f)
				{
					boneLinks.push_back(ParticleLink{ ea, eb, restLen });
					boneScales.push_back(1.0f);
				}
			}

			const AdjEdge* adjData = adj.data();
			const int32* offData = adjOff.data();
			float* distData = dist.data();
			while (!pq.empty())
			{
				DistNode top = pq.top();
				pq.pop();
				float d = top.first;
				int32 u = top.second;
				if (d > distData[u] || d >= bandHalfWidth) continue;
				int32 start = offData[u];
				int32 end = offData[u + 1];
				for (int32 ei = start; ei < end; ei++)
				{
					int32 v = adjData[ei].to;
					float nd = d + adjData[ei].len;
					if (nd < bandHalfWidth && nd < distData[v])
					{
						distData[v] = nd;
						pq.push(DistNode{ nd, v });
					}
				}
			}

			// 3. Smooth falloff band weight: 1 on seam, 0 at bandHalfWidth
			std::vector<float> bandWeight((size_t)n, 0.0f);
			float invHalf = 1.0f / bandHalfWidth;
			float* bwData = bandWeight.data();
			for (int32 i = 0; i < n; i++)
			{
				float d = distData[i];
				if (d < bandHalfWidth)
				{
					float t = 1.0f - d * invHalf;
					bwData[i] = t * t * (3.0f - 2.0f * t);
				}
			}

			// 4. Along-seam 2-hop "bone" bending chords (resists buckling along the seam chain)
			std::sort(addedBoneKeys.begin(), addedBoneKeys.end());
			addedBoneKeys.erase(std::unique(addedBoneKeys.begin(), addedBoneKeys.end()), addedBoneKeys.end());
			std::vector<uint64> chordKeys;
			for (int32 v = 0; v < n; v++)
			{
				auto& nbrs = seamAdj[(size_t)v];
				if (nbrs.size() < 2) continue;
				std::sort(nbrs.begin(), nbrs.end());
				nbrs.erase(std::unique(nbrs.begin(), nbrs.end()), nbrs.end());
				size_t deg = nbrs.size();
				for (size_t i = 0; i < deg; i++)
				{
					int32 u1 = nbrs[i];
					Vec3 d1 = restPos[u1] - restPos[v];
					float l1 = Length(d1);
					if (l1 < 1.0e-5f) continue;
					d1 = d1 * (1.0f / l1);
					for (size_t j = i + 1; j < deg; j++)
					{
						int32 u2 = nbrs[j];
						Vec3 d2 = restPos[u2] - restPos[v];
						float l2 = Length(d2);
						if (l2 < 1.0e-5f) continue;
						d2 = d2 * (1.0f / l2);
						// Only chain pairs that continue smoothly across v (angle > ~110 deg)
						if (Dot(d1, d2) < -0.35f)
						{
							uint64 ck = makeEdgeKey(u1, u2);
							if (!std::binary_search(addedBoneKeys.begin(), addedBoneKeys.end(), ck))
							{
								chordKeys.push_back(ck);
							}
						}
					}
				}
			}
			std::sort(chordKeys.begin(), chordKeys.end());
			chordKeys.erase(std::unique(chordKeys.begin(), chordKeys.end()), chordKeys.end());
			for (uint64 ck : chordKeys)
			{
				int32 u1 = (int32)(uint32)(ck >> 32);
				int32 u2 = (int32)(uint32)(ck & 0xFFFFFFFFull);
				float restLen = Length(restPos[u2] - restPos[u1]);
				if (restLen > 1.0e-5f)
				{
					boneLinks.push_back(ParticleLink{ u1, u2, restLen });
					boneScales.push_back(1.0f);
				}
			}

			// 5. Raise bend link stiffness in the band (and include band bend links in boneLinks if base bendStiffness is near zero)
			float baseBend = max(settings.bendStiffness, 0.0f);
			float targetBend = min(1.0f, baseBend + boningStiffness * (1.0f - baseBend));
			bendScales.assign(bend.size(), 1.0f);
			for (size_t i = 0; i < bend.size(); i++)
			{
				const auto& lk = bend[i];
				if (lk.a < 0 || lk.b < 0 || lk.a >= n || lk.b >= n) continue;
				float w = max(bwData[lk.a], bwData[lk.b]);
				if (w > 0.01f)
				{
					if (baseBend > 1.0e-3f)
					{
						float eff = baseBend + (targetBend - baseBend) * w;
						bendScales[i] = eff / baseBend;
					}
					else
					{
						boneLinks.push_back(lk);
						boneScales.push_back(w);
					}
				}
			}

			// 6. Add band stretch & shear links to the bone pass so the ~1 cm seam allowance resists stretching and shearing more than free fabric
			auto addBandLinks = [&](const std::vector<ParticleLink>& src)
			{
				for (const auto& lk : src)
				{
					if (lk.a < 0 || lk.b < 0 || lk.a >= n || lk.b >= n) continue;
					float w = 0.5f * (bwData[lk.a] + bwData[lk.b]);
					if (w > 0.05f)
					{
						uint64 k = makeEdgeKey(lk.a, lk.b);
						if (!std::binary_search(addedBoneKeys.begin(), addedBoneKeys.end(), k))
						{
							boneLinks.push_back(lk);
							boneScales.push_back(w);
						}
					}
				}
			};
			addBandLinks(stretch);
			addBandLinks(shear);
		}

		void LoadGrid(const Vec3* positions, const bool* pinned, int32 columns, int32 rows) override
		{
			Clear();
			if (positions == nullptr || columns < 2 || rows < 2) return;
			int32 n = columns * rows;
			particles.resize((size_t)n);
			loaded.assign(positions, positions + n);
			isPinned.resize((size_t)n);
			for (int32 i = 0; i < n; i++)
			{
				isPinned[i] = pinned ? pinned[i] : false;
				particles[i].position = particles[i].previous = positions[i];
			}

			auto make = [&](EParticleGridLinks kind, std::vector<ParticleLink>& out)
			{
				out.resize((size_t)GetParticleGridLinkCount(columns, rows, kind));
				out.resize((size_t)MakeParticleGridLinks(particles.data(), columns, rows, kind, out.data(), (int32)out.size()));
			};
			make(EParticleGridLinks::Structural, stretch);
			make(EParticleGridLinks::Shear, shear);
			make(EParticleGridLinks::Bend, bend);

			triangles.resize(2 * (size_t)(columns - 1) * (size_t)(rows - 1));
			triangles.resize((size_t)MakeParticleGridTriangles(columns, rows, triangles.data(), (int32)triangles.size()));

			AreasFromTriangles();
			BuildEdges();
			Reset();
		}

		void SetSettings(const ClothPhysicsSettings& s) override
		{
			settings = s;
			settings.substeps = max(1, settings.substeps);
			settings.structuralPasses = max(1, settings.structuralPasses);
			settings.maxStepsPerAdvance = max(1, settings.maxStepsPerAdvance);
			if (settings.stepSeconds <= 0) settings.stepSeconds = 1.0f / 60.0f;
			settings.bendStiffness = clamp(settings.bendStiffness, 0.0f, 1.0f);
			if (!particles.empty())
			{
				SyncParticlesToCpu();
				ApplyMasses();
				gpuParticlesDirty = true;
			}
		}

		const ClothPhysicsSettings& Settings() const override
		{
			return settings;
		}

		void SetWind(const GustingWind& w, bool isOn) override
		{
			wind = w;
			isWindOn = isOn;
		}

		void SetColliders(const ParticleCapsule* capsules, int32 count) override
		{
			colliders.clear();
			if (capsules && count > 0) colliders.assign(capsules, capsules + count);
			gpuCapsulesDirty = true;
		}

		void SetColliderMesh(const Vec3* vertices, int32 vertexCount, const Maths::Triangulation::IndexTriangle* meshTriangles, int32 triangleCount, float clearance) override
		{
			SyncParticlesToCpu();
			hasMesh = false;
			gpuSdfBuiltOnGpu = false;
			gpuSdfDirty = true;
			lastColliderTimings = ColliderSetupTimings();
			if (!mesh) mesh = CreateParticleMeshCollider();
			if (!vertices || !meshTriangles || vertexCount <= 0 || triangleCount <= 0)
			{
				mesh->Clear();
				return;
			}

			Time::ticks t0 = Time::TickCount();
			ParticleMeshSettings meshSettings;
			meshSettings.clearance = clearance;
			meshSettings.buildSdf = false;
			meshSettings.sdfBandDepth = (useGpuSdf && gpuSolver && gpuSolver->IsAvailable()) ? MESH_PROJECT_DEPTH : 0.0f;
			if (!loaded.empty())
			{
				meshSettings.isCulled = true;
				meshSettings.cullMargin = MESH_CULL_MARGIN;
				meshSettings.cullMin = meshSettings.cullMax = loaded[0];
				for (auto& q : loaded)
				{
					meshSettings.cullMin = Vec3{ min(meshSettings.cullMin.x, q.x), min(meshSettings.cullMin.y, q.y), min(meshSettings.cullMin.z, q.z) };
					meshSettings.cullMax = Vec3{ max(meshSettings.cullMax.x, q.x), max(meshSettings.cullMax.y, q.y), max(meshSettings.cullMax.z, q.z) };
				}
			}

			mesh->SetMesh(vertices, vertexCount, meshTriangles, triangleCount, meshSettings);
			mesh->SetContactMargin(MESH_CONTACT_MARGIN);
			hasMesh = !mesh->IsEmpty();
			Time::ticks t1 = Time::TickCount();
			lastColliderTimings.weldAndGridTicks = t1 - t0;

			if (hasMesh)
			{
				ParticleMeshSdfView meta;
				bool hasMeta = mesh->GetSdfMeta(OUT meta);
				int32 keptTris = mesh->CopySdfTriangles(nullptr, 0);
				lastColliderTimings.keptTriangles = keptTris;
				lastColliderTimings.sdfVoxels = hasMeta ? (meta.nx * meta.ny * meta.nz) : 0;

				bool builtOnGpu = false;
				if (useGpuSdf && hasMeta && keptTris > 0 && gpuSolver && gpuSolver->IsAvailable())
				{
					if (!gpuInstance) gpuInstance = gpuSolver->CreateInstance();
					float reach = meta.clearance > 0.0f ? meta.clearance : settings.particleRadius;
					if (gpuInstance && gpuInstance->CanBuildSdf() && max(reach, meta.insideDepth) <= meta.maxQuery)
					{
						std::vector<ParticleMeshSdfTriangle> sdfTris((size_t)keptTris);
						const int32 copied = mesh->CopySdfTriangles(sdfTris.data(), keptTris);
						if (copied == keptTris && gpuInstance->BuildSdf(meta, sdfTris.data(), copied))
						{
							builtOnGpu = true;
							gpuSdfBuiltOnGpu = true;
							gpuSdfDirty = false;
						}
					}
				}

				if (builtOnGpu)
				{
					Time::ticks t2 = Time::TickCount();
					lastColliderTimings.sdfBuildTicks = t2 - t1;
					lastColliderTimings.sdfUploadTicks = 0;
					lastColliderTimings.sdfBuiltOnGpu = true;
				}
				else
				{
					mesh->BuildSdf();
					Time::ticks t2 = Time::TickCount();
					lastColliderTimings.sdfBuildTicks = t2 - t1;
					lastColliderTimings.sdfBuiltOnGpu = false;

					if (gpuSolver && gpuSolver->IsAvailable())
					{
						if (!gpuInstance) gpuInstance = gpuSolver->CreateInstance();
						ParticleMeshSdfView sdf;
						if (gpuInstance && mesh->GetSdfView(OUT sdf))
						{
							gpuInstance->UploadSdf(&sdf);
							gpuSdfDirty = false;
						}
					}
					Time::ticks t2b = Time::TickCount();
					lastColliderTimings.sdfUploadTicks = t2b - t2;
				}
			}

			Time::ticks tSnap0 = Time::TickCount();
			if (hasMesh && !settings.skipPinnedSnap) SnapPinnedToMesh(vertices, vertexCount, meshTriangles, triangleCount, clearance);
			Time::ticks tArm0 = Time::TickCount();
			lastColliderTimings.pinSnapTicks = tArm0 - tSnap0;
			if (hasMesh && !settings.skipPinnedSnap) ConformArmholesToMesh(vertices, vertexCount, meshTriangles, triangleCount, clearance);
			Time::ticks tProj0 = Time::TickCount();
			lastColliderTimings.armholeConformTicks = tProj0 - tArm0;
			gpuParticlesDirty = true;
			gpuNormalsValid = false;
			lastColliderTimings.projectOutOnGpu = ProjectOutOfMesh();
			lastColliderTimings.projectOutTicks = Time::TickCount() - tProj0;
		}

		void Reset() override
		{
			size_t n = loaded.size();
			particles.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				auto& p = particles[i];
				p.position = p.previous = loaded[i];
				p.floorPush = 0;
			}
			ApplyMasses();
			winds.assign(n, Vec3{ 0, 0, 0 });
			normals.assign(n, Vec3{ 0, 0, 1 });
			sinceReset = 0;
			accumulator = 0;
			cpuParticlesDirty = false;
			cpuNormalsDirty = false;
			gpuNormalsValid = false;
			UpdateNormals();
			gpuParticlesDirty = true;
			ProjectOutOfMesh();
		}

		int32 Advance(float dt) override
		{
			lastSubsteps = 0;
			if (particles.empty() || !(dt > 0)) return 0;
			float step = settings.stepSeconds;
			accumulator = min(accumulator + dt, settings.maxStepsPerAdvance * step);
			int32 stepsToRun = (step > 0.0f) ? (int32)floorf(accumulator / step) : 0;
			int32 totalSubsteps = stepsToRun * settings.substeps;
			float h = SubstepSeconds();

			if (stepsToRun > 0 && EnsureGpuReady())
			{
				Graphics::GPUClothStepDesc stepDesc;
				stepDesc.substepSeconds = h;
				stepDesc.simTimeStart = simTime;
				stepDesc.sinceResetStart = sinceReset;
				stepDesc.stepsToRun = stepsToRun;
				stepDesc.substepsPerStep = settings.substeps;
				stepDesc.structuralPasses = settings.structuralPasses;
				stepDesc.chordSubsteps = CHORD_SUBSTEPS;
				stepDesc.chordPasses = CHORD_STEP_PASSES;
				stepDesc.bendStiffness = settings.bendStiffness;
				stepDesc.boneStiffness = boningStiffness;
				stepDesc.bonePasses = BONING_PASSES;
				stepDesc.damping = settings.damping;
				stepDesc.friction = settings.friction;
				stepDesc.maxSpeed = settings.maxSpeed;
				stepDesc.floorHeight = settings.floorHeight;
				stepDesc.windRampSeconds = settings.windRampSeconds;
				stepDesc.hasFloor = settings.hasFloor;
				stepDesc.isWindOn = isWindOn;
				stepDesc.wind = wind;
				stepDesc.air = air;
				stepDesc.hasPinTargets = hasPinTargets;
				stepDesc.hasTethers = !tetherTargets.empty();
				stepDesc.hasPartitionPlane = !partitionSides.empty();
				stepDesc.partitionOrigin = partitionOrigin;
				stepDesc.partitionNormal = partitionNormal;
				stepDesc.partitionGap = partitionGap;

				if (gpuInstance->Step(stepDesc))
				{
					accumulator -= (float)stepsToRun * step;
					simTime += (float)totalSubsteps * h;
					sinceReset += (float)totalSubsteps * h;
					lastSubsteps = totalSubsteps;
					hasPinTargets = false;
					cpuParticlesDirty = true;
					cpuNormalsDirty = true;
					gpuNormalsValid = false;
					return lastSubsteps;
				}
			}

			SyncParticlesToCpu();
			int32 substepIndex = 0;
			for (int32 st = 0; st < stepsToRun; st++)
			{
				accumulator -= step;
				if (hasMesh) mesh->FindContacts(particles.data(), (int32)particles.size());
				for (int32 s = 0; s < settings.substeps; s++)
				{
					substepIndex++;
					if (hasPinTargets && totalSubsteps > 0)
					{
						float frac = (float)substepIndex / (float)totalSubsteps;
						size_t n = particles.size();
						for (size_t i = 0; i < n; i++)
						{
							if (!isPinned[i]) continue;
							particles[i].previous = particles[i].position;
							particles[i].position = pinStart[i] + (pinTargets[i] - pinStart[i]) * frac;
						}
					}
					Substep(h, s + CHORD_SUBSTEPS >= settings.substeps);
					lastSubsteps++;
				}
			}
			if (hasPinTargets)
			{
				if (totalSubsteps == 0)
				{
					size_t n = particles.size();
					for (size_t i = 0; i < n; i++)
					{
						if (!isPinned[i]) continue;
						particles[i].previous = particles[i].position;
						particles[i].position = pinTargets[i];
					}
				}
				hasPinTargets = false;
			}

			for (auto& q : particles)
			{
				if (!isfinite(q.position.x) || !isfinite(q.position.y) || !isfinite(q.position.z))
				{
					Reset();
					break;
				}
			}
			if (lastSubsteps > 0 || totalSubsteps == 0)
			{
				gpuParticlesDirty = true;
				gpuNormalsValid = false;
			}
			return lastSubsteps;
		}

		int32 ParticleCount() const override { return (int32)particles.size(); }
		const PhysicsParticle* Particles() const override
		{
			SyncParticlesToCpu();
			return particles.data();
		}
		int32 TriangleCount() const override { return (int32)triangles.size(); }
		const ParticleTriangle* Triangles() const override { return triangles.data(); }

		void UpdateNormals() override
		{
			if (particles.empty()) return;
			if (cpuParticlesDirty && gpuInstance && CanUseGpu() && !gpuTopologyDirty && !gpuParticlesDirty)
			{
				if (gpuInstance->ComputeNormals())
				{
					gpuNormalsValid = true;
					cpuNormalsDirty = true;
					return;
				}
			}
			SyncParticlesToCpu();
			GetParticleTriangleNormals(particles.data(), (int32)particles.size(), triangles.data(), (int32)triangles.size(), normals.data(), Vec3{ 1, 0, 0 });
			cpuNormalsDirty = false;
			gpuNormalsValid = false;
		}

		const Vec3* Normals() const override
		{
			SyncNormalsToCpu();
			return normals.data();
		}

		void GetStats(ClothPhysicsStats& t) const override
		{
			SyncParticlesToCpu();
			t = ClothPhysicsStats();
			t.particles = (int32)particles.size();
			t.links = (int32)(stretch.size() + shear.size() + bend.size());
			t.triangles = (int32)triangles.size();
			t.substeps = lastSubsteps;
			if (hasMesh)
			{
				ParticleMeshStats meshStats;
				mesh->GetStats(meshStats);
				t.meshTriangles = meshStats.triangles;
				t.meshContacts = meshStats.contacts;
			}
			if (particles.empty()) return;

			float h = SubstepSeconds();
			t.maxSpeed = GetMaxParticleSpeed(particles.data(), (int32)particles.size(), h);
			float energy = 0;
			for (size_t i = 0; i < particles.size(); i++)
			{
				auto& p = particles[i];
				if (p.inverseMass <= 0) continue;
				energy += 0.5f * LengthSq(GetParticleVelocity(p, h)) / p.inverseMass;
			}
			t.kineticEnergy = energy;

			float worst = 0;
			for (auto& link : stretch)
			{
				if (link.length <= 0) continue;
				worst = max(worst, Length(particles[link.b].position - particles[link.a].position) / link.length - 1.0f);
			}
			t.maxStretch = worst;

			Vec3 middle = particles[particles.size() / 2].position;
			float ramp = settings.windRampSeconds > 0 ? clamp(sinceReset / settings.windRampSeconds, 0.0f, 1.0f) : 1.0f;
			t.gustNow = isWindOn ? Length(GetGustingWindVelocity(wind, middle, simTime)) * ramp : 0.0f;
		}

		void LoadMesh(
			const Vec3* positions,
			const uint8* pinned,
			int32 particleCount,
			const ParticleTriangle* meshTris,
			int32 triangleCount,
			const ParticleLink* stretchLinks,
			int32 stretchLinkCount,
			const ParticleLink* shearLinks,
			int32 shearLinkCount,
			const ParticleLink* bendLinks,
			int32 bendLinkCount) override
		{
			Clear();
			if (!positions || particleCount <= 0) return;
			particles.resize((size_t)particleCount);
			loaded.assign(positions, positions + particleCount);
			isPinned.resize((size_t)particleCount);
			isCuffPin.assign((size_t)particleCount, false);
			for (int32 i = 0; i < particleCount; i++)
			{
				isPinned[(size_t)i] = pinned ? (pinned[i] != 0) : false;
				particles[(size_t)i].position = particles[(size_t)i].previous = positions[i];
			}
			if (meshTris && triangleCount > 0)
			{
				triangles.reserve((size_t)triangleCount);
				for (int32 i = 0; i < triangleCount; i++)
				{
					const auto& tri = meshTris[i];
					if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= particleCount || tri.b >= particleCount || tri.c >= particleCount) continue;
					if (tri.a == tri.b || tri.b == tri.c || tri.c == tri.a) continue;
					triangles.push_back(tri);
				}
			}
			auto copyValidLinks = [particleCount](const ParticleLink* srcLinks, int32 count, std::vector<ParticleLink>& dst)
			{
				if (!srcLinks || count <= 0) return;
				dst.reserve((size_t)count);
				for (int32 i = 0; i < count; i++)
				{
					const auto& lk = srcLinks[i];
					if (lk.a < 0 || lk.b < 0 || lk.a >= particleCount || lk.b >= particleCount || lk.a == lk.b || !(lk.length > 0.0f)) continue;
					dst.push_back(lk);
				}
			};
			copyValidLinks(stretchLinks, stretchLinkCount, stretch);
			copyValidLinks(shearLinks, shearLinkCount, shear);
			copyValidLinks(bendLinks, bendLinkCount, bend);
			AreasFromTriangles();
			BuildEdges();
			Reset();
		}

		void SetPartitionPlane(cr_vec3 planeOrigin, cr_vec3 planeNormal, const int8* particleSides, int32 count, float minGap) override
		{
			partitionOrigin = planeOrigin;
			partitionNormal = NormalizeOr(planeNormal, Vec3{ 0, 1, 0 });
			partitionGap = max(0.0f, minGap);
			partitionSides.clear();
			if (particleSides && count > 0)
			{
				partitionSides.assign(particleSides, particleSides + count);
			}
			gpuPartitionDirty = true;
		}

		void SetPinnedTargets(const Vec3* positions, int32 count) override
		{
			if (!positions || count <= 0 || particles.empty())
			{
				hasPinTargets = false;
				gpuPinTargetsDirty = false;
				return;
			}
			SyncParticlesToCpu();
			size_t n = particles.size();
			pinStart.resize(n);
			pinTargets.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				pinStart[i] = particles[i].position;
				pinTargets[i] = ((int32)i < count) ? positions[i] : particles[i].position;
			}
			hasPinTargets = true;
			gpuPinTargetsDirty = true;
		}

		void SetParticleTethers(const Vec3* targets, const float* stiffness, const float* maxDistance, int32 count) override
		{
			if (!targets || count <= 0)
			{
				tetherTargets.clear();
				tetherStiffness.clear();
				tetherMaxDistance.clear();
				gpuTethersDirty = true;
				return;
			}
			tetherTargets.assign(targets, targets + count);
			tetherStiffness.resize((size_t)count);
			tetherMaxDistance.resize((size_t)count);
			for (int32 i = 0; i < count; i++)
			{
				tetherStiffness[(size_t)i] = stiffness ? clamp(stiffness[i], 0.0f, 1.0f) : 0.0f;
				tetherMaxDistance[(size_t)i] = maxDistance ? max(0.0f, maxDistance[i]) : 0.0f;
			}
			gpuTethersDirty = true;
		}

		void SnapPositions(const Vec3* positions, int32 count) override
		{
			if (!positions || count <= 0) return;
			int32 limit = min(count, (int32)particles.size());
			if (limit < (int32)particles.size()) SyncParticlesToCpu();
			for (int32 i = 0; i < limit; i++)
			{
				particles[(size_t)i].position = positions[i];
				particles[(size_t)i].previous = positions[i];
				particles[(size_t)i].floorPush = 0.0f;
			}
			accumulator = 0.0f;
			hasPinTargets = false;
			gpuPinTargetsDirty = false;
			cpuParticlesDirty = false;
			gpuParticlesDirty = true;
			gpuNormalsValid = false;
		}

		void TransformState(const Matrix4x4& transform) override
		{
			SyncParticlesToCpu();
			for (auto& p : particles)
			{
				p.position = TransformPosition(transform, p.position);
				p.previous = TransformPosition(transform, p.previous);
			}
			gpuParticlesDirty = true;
			gpuNormalsValid = false;
		}

		void SetGPUSolver(Graphics::IGPUClothSolver* solver) override
		{
			if (solver == gpuSolver) return;
			SyncParticlesToCpu();
			SyncNormalsToCpu();
			gpuInstance = nullptr;
			gpuSolver = solver;
			gpuSdfBuiltOnGpu = false;
			if (hasMesh && mesh) mesh->BuildSdf();
			gpuTopologyDirty = true;
			gpuParticlesDirty = true;
			gpuCapsulesDirty = true;
			gpuSdfDirty = true;
			gpuTethersDirty = true;
			gpuPartitionDirty = true;
			gpuPinTargetsDirty = hasPinTargets;
			gpuNormalsValid = false;
		}

		void SetUseGpuSdf(bool enabled) override
		{
			useGpuSdf = enabled;
		}

		void GetLastColliderSetupTimings(OUT ColliderSetupTimings& timings) const override
		{
			timings = lastColliderTimings;
		}

		bool IsUsingGPU() const override
		{
			return gpuSolver != nullptr && gpuSolver->IsAvailable() && CanUseMeshSdfOnGpu();
		}
	};
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API IClothPhysicsSupervisor* CreateClothPhysics()
	{
		return new ClothPhysics();
	}
}
