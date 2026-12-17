// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor.dll: IClothPhysics, the state of a cloth and its fixed steps, over the stateless functions of Maths::Physics. A substep: IntegrateParticles with gravity, the gusting wind on
// the triangles, passes of the stretch (and shear) links, a soft pass of the bend links, the capsules, the floor, then damping and the speed guard
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <vector>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Maths::Physics;

namespace
{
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
		std::vector<ParticleCapsule> colliders;
		AerodynamicSettings air;
		GustingWind wind;
		bool isWindOn = true;
		float simTime = 0;
		float sinceReset = 0;
		float accumulator = 0;
		int32 lastSubsteps = 0;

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
		}

		void Substep(float h)
		{
			simTime += h;
			sinceReset += h;
			int32 n = (int32)particles.size();
			PhysicsParticle* p = particles.data();
			IntegrateParticles(p, n, Vec3{ 0, 0, -9.81f }, h);

			float ramp = settings.windRampSeconds > 0 ? clamp(sinceReset / settings.windRampSeconds, 0.0f, 1.0f) : 1.0f;
			ramp = ramp * ramp * (3.0f - 2.0f * ramp);
			if (isWindOn && wind.speed > 0)
			{
				for (int32 i = 0; i < n; i++) winds[i] = GetGustingWindVelocity(wind, p[i].position, simTime) * ramp;
			}
			else
			{
				for (auto& w : winds) w = Vec3{ 0, 0, 0 };
			}

			// Still air drags the cloth too, so it is applied with or without the wind
			ApplyParticleTriangleWind(p, n, triangles.data(), (int32)triangles.size(), winds.data(), air, h);

			for (int32 pass = 0; pass < settings.structuralPasses; pass++)
			{
				SolveParticleLinks(p, n, stretch.data(), (int32)stretch.size());
				if (!shear.empty()) SolveParticleLinks(p, n, shear.data(), (int32)shear.size());
			}
			SolveParticleLinksSoft(p, n, bend.data(), (int32)bend.size(), settings.bendStiffness);
			if (!colliders.empty()) SolveParticleCapsules(p, n, colliders.data(), (int32)colliders.size(), settings.friction);
			if (settings.hasFloor) SolveParticleFloor(p, n, settings.floorHeight);

			DampParticleMotion(p, n, 0.0f, settings.damping, h);
			ClampParticleSpeeds(p, n, settings.maxSpeed, h);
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
				for (int32 s = 0; s < settings.substeps; s++)
				{
					Substep(h);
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
