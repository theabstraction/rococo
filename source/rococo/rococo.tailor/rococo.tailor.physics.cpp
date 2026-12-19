// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor.dll: IClothPhysics, the state of a cloth and its fixed steps, over the stateless functions of Maths::Physics. A substep: IntegrateParticles with gravity, the gusting wind on
// the triangles, passes of the stretch (and shear) links, a soft pass of the bend links, the capsules, the collider mesh, the floor, then damping and the speed guard.
// The collider mesh is Maths::Physics::IParticleMeshCollider: the triangles near each particle are found once a step, and solved against each substep
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <rococo.api.h>
#include <vector>
#include <float.h>
#include <algorithm>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Maths::Physics;

namespace
{
	constexpr float MESH_CULL_MARGIN = 0.15f;    // Metres round the cloth as loaded that the triangles of the collider mesh are kept within
	constexpr float MESH_CONTACT_MARGIN = 0.012f; // Metres a particle may move in a step and still have the right triangles of the collider mesh
	constexpr float MESH_PROJECT_DEPTH = 0.08f;   // How deep under the collider mesh a particle is found and moved out when the mesh is set and at a reset
	constexpr int32 CHORD_SUBSTEPS = 2;           // The substeps at the end of each step that keep the middles of the cloth's edges and the centroids of its triangles off the collider mesh
	constexpr int32 CHORD_STEP_PASSES = 2;        // Passes of the chords on each of those substeps
	constexpr int32 CHORD_PROJECT_PASSES = 4;     // Passes of the chords when the mesh is set and at a reset

	class ClothPhysics final : public IClothPhysicsSupervisor
	{
		ClothPhysicsSettings settings;
		std::vector<PhysicsParticle> particles;
		std::vector<Vec3> loaded;      // Where Reset puts them
		std::vector<float> areas;      // m^2 each carries
		std::vector<bool> isPinned;
		std::vector<ParticleLink> stretch;
		std::vector<ParticleLink> shear;
		std::vector<ParticleLink> bend;
		std::vector<ParticleTriangle> triangles;
		std::vector<Vec3> winds;
		std::vector<Vec3> normals;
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
		int32 linkSweepCount = 0;   // Structural link passes so far, whose parity gives the direction of the next Gauss-Seidel sweep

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

			// Gauss-Seidel passes in alternating directions, so that the end of the link list solved last, and so best satisfied, changes from pass to pass:
			// the links follow the panels, front and back bodices then the left sleeve then the right, and always ending with the right sleeve would favour it
			for (int32 pass = 0; pass < settings.structuralPasses; pass++)
			{
				bool reverse = (linkSweepCount & 1) != 0;
				linkSweepCount++;
				SolveParticleLinks(p, n, stretch.data(), (int32)stretch.size(), reverse);
				if (!shear.empty()) SolveParticleLinks(p, n, shear.data(), (int32)shear.size(), reverse);
			}
			SolveParticleLinksSoft(p, n, bend.data(), (int32)bend.size(), settings.bendStiffness);
			if (!colliders.empty()) SolveParticleCapsules(p, n, colliders.data(), (int32)colliders.size(), settings.friction);
			if (hasMesh) mesh->Solve(p, n, settings.friction);
			if (settings.hasFloor) SolveParticleFloor(p, n, settings.floorHeight);
			if (solveChords) SolveChords(CHORD_STEP_PASSES);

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
			Vec3 origin{ axis.x, axis.y, minPinZ - 0.10f };
			for (size_t i = 0; i < isPinned.size() && i < particles.size(); i++)
			{
				if (!isPinned[i]) continue;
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

		void ProjectOutOfMesh()
		{
			if (!hasMesh || particles.empty()) return;
			int32 moved = mesh->ProjectOut(particles.data(), (int32)particles.size(), MESH_PROJECT_DEPTH);
			for (int32 pass = 0; pass < CHORD_PROJECT_PASSES && !triangles.empty(); pass++)
			{
				moved += mesh->ProjectOutChords(particles.data(), (int32)particles.size(), edges.data(), (int32)(edges.size() / 2), triangles.data(), (int32)triangles.size(), MESH_PROJECT_DEPTH);
			}
			if (moved > 0)
			{
				// The chords may have moved particles back within reach of the surface at their corners: the particles again, at rest
				mesh->ProjectOut(particles.data(), (int32)particles.size(), MESH_PROJECT_DEPTH);
				UpdateNormals();
			}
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
			for (int32 i = 0; i < n; i++)
			{
				loaded[i] = src[i].position;
				areas[i] = src[i].area;
				isPinned[i] = src[i].isPinned;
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

			Reset();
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
			if (!particles.empty()) ApplyMasses();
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
		}

		void SetColliderMesh(const Vec3* vertices, int32 vertexCount, const Maths::Triangulation::IndexTriangle* meshTriangles, int32 triangleCount, float clearance) override
		{
			hasMesh = false;
			if (!mesh) mesh = CreateParticleMeshCollider();
			if (!vertices || !meshTriangles || vertexCount <= 0 || triangleCount <= 0)
			{
				mesh->Clear();
				return;
			}

			ParticleMeshSettings meshSettings;
			meshSettings.clearance = clearance;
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
			if (hasMesh) SnapPinnedToMesh(vertices, vertexCount, meshTriangles, triangleCount, clearance);
			ProjectOutOfMesh();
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
			UpdateNormals();
			ProjectOutOfMesh();
		}

		int32 Advance(float dt) override
		{
			lastSubsteps = 0;
			if (particles.empty() || !(dt > 0)) return 0;
			float step = settings.stepSeconds;
			accumulator = min(accumulator + dt, settings.maxStepsPerAdvance * step);
			float h = SubstepSeconds();
			while (accumulator >= step)
			{
				accumulator -= step;
				if (hasMesh) mesh->FindContacts(particles.data(), (int32)particles.size());
				for (int32 s = 0; s < settings.substeps; s++)
				{
					Substep(h, s + CHORD_SUBSTEPS >= settings.substeps);
					lastSubsteps++;
				}
			}

			for (auto& q : particles)
			{
				if (!isfinite(q.position.x) || !isfinite(q.position.y) || !isfinite(q.position.z))
				{
					Reset();
					break;
				}
			}
			return lastSubsteps;
		}

		int32 ParticleCount() const override { return (int32)particles.size(); }
		const PhysicsParticle* Particles() const override { return particles.data(); }
		int32 TriangleCount() const override { return (int32)triangles.size(); }
		const ParticleTriangle* Triangles() const override { return triangles.data(); }

		void UpdateNormals() override
		{
			if (particles.empty()) return;
			GetParticleTriangleNormals(particles.data(), (int32)particles.size(), triangles.data(), (int32)triangles.size(), normals.data(), Vec3{ 1, 0, 0 });
		}

		const Vec3* Normals() const override
		{
			return normals.data();
		}

		void GetStats(ClothPhysicsStats& t) const override
		{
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
	};
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API IClothPhysicsSupervisor* CreateClothPhysics()
	{
		return new ClothPhysics();
	}
}
