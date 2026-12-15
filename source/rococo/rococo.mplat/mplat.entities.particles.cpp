// The particle system of scripts, IParticleSystem in Rococo.sxh. Its emitters follow bodies of the ECS and drive the GPU particle system of the renderer, IGPUParticles, which
// calls UpdateEmitters each frame before it simulates. Here on the CPU are only the emitters: their slots, emission counts, the positions of their bodies, and the wandering
// attractor of the candle flame. The particles themselves live on the GPU. See dx11.gpu.particles.cpp, particles.api.hlsl and Maths::Particles in rococo.maths.h
#include <rococo.mplat.h>
#include <rococo.maths.h>
#include <rococo.time.h>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <random>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Entities;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Maths::Particles;

namespace ANON
{
	enum class EEmitterKind
	{
		General,
		VerticalFlame,
		Dust
	};

	struct Emitter
	{
		EEmitterKind kind = EEmitterKind::General;
		uint32 slot = 0;
		ParticleEmitterDef def;
		FlameDef flame;
		SpectrumKey keys[MAX_SPECTRUM_KEYS];
		uint32 numberOfKeys = 0;
		float accumulator = 0;
		uint32 pendingBurst = 0;
		uint32 seed = 0;

		// The wandering attractor of the vertical flame, as the CPU flame of old had it, see UpdateFlameAttractor
		Vec3 attractor{ 0,0,0 };
		bool hasAttractor = false;
		float attractorClock = 0;
	};

	struct FieldBinding
	{
		ID_ENTITY id;
		ParticleForceFieldDef def;
		bool isActive = false;
		bool isDirty = true;
	};

	struct Slot
	{
		bool isInUse = false;
		double freeAfter = 0;	// Simulation time after which the particles of the last emitter of the slot are dead
	};

	float Clamp01(float f)
	{
		return f < 0 ? 0 : (f > 1.0f ? 1.0f : f);
	}

	struct ParticleSystem final : public IParticleSystemSupervisor, public IGPUParticleEmitterSource
	{
		IRenderer& renderer;
		std::unordered_map<ID_ENTITY, Emitter, Hash<ID_ENTITY>> emitters;
		Slot slots[MAX_EMITTERS];
		FieldBinding fields[MAX_FORCE_FIELDS];
		std::vector<SpectrumKey> spectrum;
		std::default_random_engine rng;
		double time = 0;
		uint32 nextSeed = 1;

		ParticleSystem(IRenderer& _renderer): renderer(_renderer)
		{
			rng.seed((uint32)Time::TickCount());
			renderer.GPUParticles().SetEmitterSource(this);
		}

		~ParticleSystem()
		{
			renderer.GPUParticles().SetEmitterSource(nullptr);
		}

		void Free() override
		{
			delete this;
		}

		float AnyFloat(float minValue, float maxValue)
		{
			float f = rng() / (float)rng.max();
			return (maxValue - minValue) * f + minValue;
		}

		uint32 AllocateSlot()
		{
			for (uint32 i = 0; i < MAX_EMITTERS; i++)
			{
				if (!slots[i].isInUse && slots[i].freeAfter <= time)
				{
					slots[i].isInUse = true;
					return i;
				}
			}

			Throw(0, "ParticleSystem: every one of the %u emitter slots is in use or waiting for its particles to die. Snuff some emitters", (uint32) MAX_EMITTERS);
		}

		void ReleaseSlot(const Emitter& e)
		{
			float maxLife = max(e.def.minLifeSpan, e.def.maxLifeSpan);
			slots[e.slot].isInUse = false;
			slots[e.slot].freeAfter = time + maxLife + 0.25;
			renderer.GPUParticles().ClearEmitter(e.slot);
		}

		Emitter& AddEmitter(ID_ENTITY id, EEmitterKind kind, const ParticleEmitterDef& def)
		{
			Snuff(id);

			Emitter e;
			e.kind = kind;
			e.def = def;
			memset(&e.flame, 0, sizeof e.flame);
			memset(e.keys, 0, sizeof e.keys);
			e.pendingBurst = def.burstCount > 0 ? (uint32)def.burstCount : 0;
			e.seed = nextSeed++;
			e.slot = AllocateSlot();
			return emitters[id] = e;
		}

		void GetDefaultEmitter(ParticleEmitterDef& def) override
		{
			memset(&def, 0, sizeof def);
			def.direction = { 0, 0, 1 };
			def.coneAngle = 30.0f;
			def.minSpeed = 0.5f;
			def.maxSpeed = 1.0f;
			def.minLifeSpan = 1.0f;
			def.maxLifeSpan = 1.0f;
			def.minStartSize = def.maxStartSize = 0.05f;
			def.minEndSize = def.maxEndSize = 0.05f;
			def.turbulenceScale = 1.0f;
			def.turbulenceSpeed = 1.0f;
			def.restitution = 0.3f;
			def.friction = 0.2f;
			def.minHeight = -1000.0f;
			def.maxHeight = 1000.0f;
			def.emissive = 1.0f;
			def.softDistance = 0.1f;
		}

		void AddEmitter(const ParticleEmitterDef& def, ID_ENTITY id) override
		{
			AddEmitter(id, EEmitterKind::General, def);
		}

		void AddDust(int32 particles, Metres meanParticleSize, Metres range, Metres minHeight, Metres maxHeight, RGBAb colour, ID_ENTITY id) override
		{
			// The CPU dust of old kept a fixed number of motes, each living 3 to 5 seconds, respawned within the range and heights, drifting down with random kicks.
			// Here the motes are emitted at the rate that keeps that number alive, drift down slowly and wander in curl noise
			ParticleEmitterDef def;
			GetDefaultEmitter(def);
			def.isAlphaBlended = 1;
			def.rate = max(0, particles) / 4.0f;
			def.burstCount = max(0, particles) / 2;
			def.offset = { 0, 0, 0.5f * (minHeight + maxHeight) };
			def.spawnExtent = { range, range, 0.5f * fabsf(maxHeight - minHeight) };
			def.direction = { 0, 0, -1 };
			def.coneAngle = 0;
			def.minSpeed = def.maxSpeed = 0.05f;
			def.velocityJitter = { 0.05f, 0.05f, 0.02f };
			def.minLifeSpan = 3.0f;
			def.maxLifeSpan = 5.0f;
			def.minStartSize = def.minEndSize = 0.5f * meanParticleSize;
			def.maxStartSize = def.maxEndSize = 1.5f * meanParticleSize;
			def.linearDrag = 0.5f;
			def.turbulence = 0.1f;
			def.turbulenceScale = 2.0f;
			def.turbulenceSpeed = 0.3f;
			def.hasHeightLimits = 1;
			def.minHeight = min((float)minHeight, (float)maxHeight);
			def.maxHeight = max((float)minHeight, (float)maxHeight);
			def.softDistance = 0.05f;

			Emitter& e = AddEmitter(id, EEmitterKind::Dust, def);

			// The colour of the dust, fading in and out so motes do not pop
			RGBA c((float)colour.red / 255.0f, (float)colour.green / 255.0f, (float)colour.blue / 255.0f, (float)colour.alpha / 255.0f);
			RGBA clear(c.red, c.green, c.blue, 0);
			e.keys[0] = { clear, 0.0f, 1.0f, 1.0f, 0 };
			e.keys[1] = { c, 0.2f, 1.0f, 1.0f, 0 };
			e.keys[2] = { c, 0.8f, 1.0f, 1.0f, 0 };
			e.keys[3] = { clear, 1.0f, 1.0f, 1.0f, 0 };
			e.numberOfKeys = 4;
		}

		void AddVerticalFlame(const FlameDef& flameDef, ID_ENTITY id) override
		{
			// The jet of the CPU flame of old: start within initialSpawnPosRange of the body in x and y, rise at jetSpeed with initialVelocityRange of sideways jitter, turned 30%
			// towards the attractor at birth, and pulled sideways towards it with attractorForce through life
			ParticleEmitterDef def;
			GetDefaultEmitter(def);
			float meanLife = 0.5f * (flameDef.minLifeSpan + flameDef.maxLifeSpan);
			def.rate = meanLife > 0.001f ? max(0, flameDef.particleCount) / meanLife : 0.0f;
			def.spawnExtent = { flameDef.initialSpawnPosRange, flameDef.initialSpawnPosRange, 0.01f };
			def.direction = { 0, 0, 1 };
			def.coneAngle = 0;
			def.minSpeed = def.maxSpeed = flameDef.jetSpeed;
			def.velocityJitter = { flameDef.initialVelocityRange, flameDef.initialVelocityRange, 0 };
			def.minLifeSpan = flameDef.minLifeSpan;
			def.maxLifeSpan = flameDef.maxLifeSpan;
			def.minStartSize = flameDef.minStartParticleSize;
			def.maxStartSize = flameDef.maxStartParticleSize;
			def.minEndSize = flameDef.minEndParticleSize;
			def.maxEndSize = flameDef.maxEndParticleSize;
			def.attractorOffset = { 0, 0, flameDef.attractorHeight };
			def.attractorForce = flameDef.attractorForce;
			def.isAttractorHorizontal = 1;
			def.attractorSpawnBlend = 0.3f;

			// The old sprite gave 0.2 (1 - r^2) of the colour, which averages a third of the (1 - r^2)^2 of particles.ps
			def.emissive = 0.3f;
			def.softDistance = 0.02f;

			Emitter& e = AddEmitter(id, EEmitterKind::VerticalFlame, def);
			e.flame = flameDef;
		}

		void Burst(ID_ENTITY id, int32 count) override
		{
			auto i = emitters.find(id);
			if (i != emitters.end() && count > 0)
			{
				i->second.pendingBurst += (uint32)count;
			}
		}

		void SetForceField(int32 index, const ParticleForceFieldDef& field, ID_ENTITY id) override
		{
			if (index < 0 || index >= MAX_FORCE_FIELDS)
			{
				Throw(0, "ParticleSystem::SetForceField(...): [index] %d was not 0 to %d", index, MAX_FORCE_FIELDS - 1);
			}

			fields[index].id = id;
			fields[index].def = field;
			fields[index].isActive = true;
			fields[index].isDirty = true;
		}

		void ClearForceField(int32 index) override
		{
			if (index >= 0 && index < MAX_FORCE_FIELDS)
			{
				fields[index].isActive = false;
				fields[index].isDirty = true;
			}
		}

		void SetCapacity(int32 maxParticles) override
		{
			auto settings = renderer.GPUParticles().GetSettings();
			settings.capacity = maxParticles;
			renderer.GPUParticles().SetSettings(settings);
		}

		void SetEnabled(boolean32 isEnabled) override
		{
			auto settings = renderer.GPUParticles().GetSettings();
			settings.isEnabled = isEnabled ? 1 : 0;
			renderer.GPUParticles().SetSettings(settings);
		}

		void Clear() override
		{
			emitters.clear();

			for (auto& s : slots)
			{
				s.isInUse = false;
				s.freeAfter = 0;
			}

			for (auto& f : fields)
			{
				f.isActive = false;
				f.isDirty = true;
			}

			for (uint32 i = 0; i < MAX_EMITTERS; i++)
			{
				renderer.GPUParticles().ClearEmitter(i);
			}

			renderer.GPUParticles().KillAll();
		}

		void Snuff(ID_ENTITY id) override
		{
			auto i = emitters.find(id);
			if (i != emitters.end())
			{
				ReleaseSlot(i->second);
				emitters.erase(i);
			}
		}

		void ApplySpectrum(ID_ENTITY id) override
		{
			std::stable_sort(spectrum.begin(), spectrum.end(), [](const SpectrumKey& a, const SpectrumKey& b) { return a.relativeLifeLeft < b.relativeLifeLeft; });

			auto i = emitters.find(id);
			if (i != emitters.end())
			{
				auto& e = i->second;
				e.numberOfKeys = (uint32)spectrum.size();
				for (uint32 k = 0; k < e.numberOfKeys; k++)
				{
					e.keys[k] = spectrum[k];
				}
			}
		}

		void ClearSpectrum() override
		{
			spectrum.clear();
		}

		void SetSpectrumKey(const RGBA& colour, float relativeLifeTime, float sizeScale, float emissive) override
		{
			if (relativeLifeTime < 0 || relativeLifeTime > 1.0f)
			{
				Throw(0, "ParticleSystem::SetSpectrum(...): [relativeLifeTime] domain is [0,1] ");
			}

			for (auto& k : spectrum)
			{
				if (k.relativeLifeLeft == relativeLifeTime)
				{
					k.colour = colour;
					k.sizeScale = sizeScale;
					k.emissive = emissive;
					return;
				}
			}

			if (spectrum.size() >= MAX_SPECTRUM_KEYS)
			{
				Throw(0, "ParticleSystem::SetSpectrum(...): a spectrum has at most %d keys", MAX_SPECTRUM_KEYS);
			}

			spectrum.push_back({ colour, relativeLifeTime, sizeScale, emissive, 0 });
		}

		void SetSpectrum(const RGBA& colour, float relativeLifeTime) override
		{
			SetSpectrumKey(colour, relativeLifeTime, 1.0f, 1.0f);
		}

		// The wandering attractor of the CPU flame of old, with the same rules: reset within attractorSpawnPosRange of the point attractorHeight above the body when it strays out of
		// the range attractorMinRange to attractorMaxRange, or by chance every attractorAIduration, and otherwise drift and jitter in x and y
		void UpdateFlameAttractor(Emitter& e, cr_vec3 origin, float dt)
		{
			const FlameDef& def = e.flame;

			auto reset = [&]()
			{
				e.attractor = origin + Vec3{ AnyFloat(-1.0f, 1.0f), AnyFloat(-1.0f, 1.0f), 0.0f } * def.attractorSpawnPosRange + Vec3{ 0, 0, def.attractorHeight };
			};

			if (!e.hasAttractor)
			{
				reset();
				e.hasAttractor = true;
			}

			float range = Length(origin - e.attractor);
			if (range > def.attractorMaxRange || range < def.attractorMinRange)
			{
				reset();
			}

			e.attractorClock += dt;
			if (e.attractorClock > def.attractorAIduration)
			{
				e.attractorClock = 0;
				if (AnyFloat(0, 1.0f) < def.attractorResetProbability)
				{
					reset();
				}
			}

			Vec3 delta = e.attractor - origin;
			e.attractor += def.attractorDriftFactor * dt * Vec3{ delta.x, delta.y, 0.0f };
			e.attractor += Vec3{ AnyFloat(-1.0f, 1.0f), AnyFloat(-1.0f, 1.0f), 0.0f } * def.attractorPerturbFactor;
		}

		GPUParticleEmitter ToGPU(Emitter& e, cr_vec3 origin, float dt)
		{
			const ParticleEmitterDef& def = e.def;

			GPUParticleEmitter g;
			memset(&g, 0, sizeof g);

			auto& p = g.physics;
			p.gravity = def.gravity;
			p.linearDrag = max(0.0f, def.linearDrag);
			p.wind = def.wind;
			p.quadraticDrag = max(0.0f, def.quadraticDrag);
			p.attractor = origin + def.attractorOffset;
			p.attractorForce = def.attractorForce;
			p.buoyancy = def.buoyancy;
			p.heatDecay = max(0.0f, def.heatDecay);
			p.turbulence = def.turbulence;
			p.turbulenceScale = def.turbulenceScale;
			p.turbulenceSpeed = def.turbulenceSpeed;
			p.groundHeight = origin.z + def.groundHeight;
			p.restitution = Clamp01(def.restitution);
			p.friction = Clamp01(def.friction);
			p.minHeight = origin.z + def.minHeight;
			p.maxHeight = origin.z + def.maxHeight;
			p.fieldMask = (uint32)def.fieldMask & ((1u << MAX_FORCE_FIELDS) - 1);

			uint32 flags = 0;
			if (def.collidesWithGround) flags |= PARTICLE_COLLIDE_GROUND;
			if (def.collidesWithScene) flags |= PARTICLE_COLLIDE_DEPTH;
			if (def.isAttractorHorizontal) flags |= PARTICLE_HORIZONTAL_ATTRACTOR;
			if (def.hasHeightLimits) flags |= PARTICLE_KILL_OUTSIDE_HEIGHTS;
			if (def.isAlphaBlended) flags |= PARTICLE_ALPHA_BLEND;
			p.flags = flags;

			if (e.kind == EEmitterKind::VerticalFlame)
			{
				UpdateFlameAttractor(e, origin, dt);
				p.attractor = e.attractor;
			}

			g.spawnCentre = origin + def.offset;
			g.spawnRadius = max(0.0f, def.spawnRadius);
			g.spawnExtent = Vec3{ fabsf(def.spawnExtent.x), fabsf(def.spawnExtent.y), fabsf(def.spawnExtent.z) };

			Vec3 dir;
			g.direction = TryNormalize(def.direction, dir) ? dir : Vec3{ 0, 0, 1 };

			float coneDegrees = def.coneAngle < 0 ? 0 : (def.coneAngle > 180.0f ? 180.0f : def.coneAngle);
			g.cosHalfAngle = cosf(coneDegrees * 0.0174532925f);
			g.velocityJitter = def.velocityJitter;

			g.minSpeed = def.minSpeed;
			g.maxSpeed = def.maxSpeed;
			g.minLifeSpan = max(0.001f, min(def.minLifeSpan, def.maxLifeSpan));
			g.maxLifeSpan = max(0.001f, max(def.minLifeSpan, def.maxLifeSpan));
			g.minStartSize = def.minStartSize;
			g.maxStartSize = def.maxStartSize;
			g.minEndSize = def.minEndSize;
			g.maxEndSize = def.maxEndSize;
			g.minSpin = def.minSpin * 0.0174532925f;
			g.maxSpin = def.maxSpin * 0.0174532925f;
			g.initialHeat = def.initialHeat;
			g.attractorSpawnBlend = Clamp01(def.attractorSpawnBlend);
			g.softDistance = max(0.0f, def.softDistance);
			g.emissive = max(0.0f, def.emissive);
			g.numberOfKeys = e.numberOfKeys;
			g.seed = e.seed;
			memcpy(g.keys, e.keys, sizeof g.keys);

			g.emitCount = TakeEmissionCount(e.accumulator, def.rate, dt) + e.pendingBurst;
			e.pendingBurst = 0;
			return g;
		}

		void UpdateEmitters(float dt, IGPUParticles& gpu) override
		{
			time += dt;

			for (auto i = emitters.begin(); i != emitters.end();)
			{
				auto body = API::ForIBodyComponent::Get(i->first);
				if (!body)
				{
					// The body is gone, so is its emitter. Its particles live out their lives
					ReleaseSlot(i->second);
					i = emitters.erase(i);
					continue;
				}

				Vec3 origin = body->Model().GetPosition();
				gpu.SetEmitter(i->second.slot, ToGPU(i->second, origin, dt));
				++i;
			}

			for (uint32 k = 0; k < MAX_FORCE_FIELDS; k++)
			{
				auto& f = fields[k];
				ForceField field;
				memset(&field, 0, sizeof field);

				if (f.isActive)
				{
					auto body = API::ForIBodyComponent::Get(f.id);
					if (!body)
					{
						f.isActive = false;
					}
					else
					{
						field.centre = body->Model().GetPosition() + f.def.offset;
						field.radius = f.def.radius;
						Vec3 axis;
						field.axis = TryNormalize(f.def.axis, axis) ? axis : Vec3{ 0, 0, 1 };
						field.swirl = f.def.swirl;
						field.strength = f.def.strength;
						field.softening = max(0.0f, f.def.softening);
						field.axialPull = f.def.axialPull;
						gpu.SetForceField(k, field);
						f.isDirty = false;
						continue;
					}
				}

				if (f.isDirty || !f.isActive)
				{
					gpu.SetForceField(k, field);
					f.isDirty = false;
				}
			}
		}
	};
}

namespace Rococo::Entities
{
	IParticleSystemSupervisor* CreateParticleSystem(IRenderer& renderer)
	{
		return new ANON::ParticleSystem(renderer);
	}
}
