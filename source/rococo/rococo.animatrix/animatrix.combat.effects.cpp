// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Combat effects for Animatrix: sparks where steel weapons meet, blood spatter where a held weapon hits flesh, and bleeding cut lines on the fighter cut.
// All points live in one circular buffer sized to MaxParticles, shared by both fighters, simulated on the CPU once a frame and drawn through the
// renderer's plasma particles (particle.vs, plasma.gs, plasma.ps). Sparks are added to the scene with the plasma blend. Blood and cut points are marked in
// geometry.y, and the renderer draws those with alpha blending so they stay dark red. No GPU compute particles and no new shader.

#include "animatrix.impl.h"
#include <rococo.renderer.h>
#include <rococo.random.h>
#include <math.h>

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr float SPARK_MIN_LIFETIME_SECONDS = 0.2f;    // The shortest time the longest-lived spark of a burst lives
		constexpr float SPARK_MAX_LIFETIME_SECONDS = 0.6f;    // The longest a spark lives, as asked
		constexpr float SPARK_MIN_SHARE = 0.3333f;            // The share of SparkCount a contact of no impulse still gives
		constexpr float EFFECT_GRAVITY = 9.81f;               // m/s^2, +z up
		constexpr float BLOOD_DRAG_PER_SECOND = 2.5f;         // Blood drops slow in the air, a share of their speed lost per second
		constexpr float DRIP_SPEED = 0.05f;                   // m/s. A drip leaves the cut slowly, downwards
		constexpr float EFFECT_FLOOR_HEIGHT = 0.002f;         // Metres. A flying drop that reaches the floor dies there
		constexpr float SPRITE_CLIP_PER_METRE = 1.6f;         // Clip units of sprite radius per metre at one metre from the eye: about 1 / tan(half the vertical field of view)
		constexpr float CUT_SURFACE_LIFT = 0.8f;              // Of the size of its sprite. How far a cut point is drawn off the surface, towards the eye, as a flat sprite on a slope would be half buried
		constexpr float BLOOD_OPACITY = 5.0f;                 // Cancels the fifth of the alpha that plasma.ps gives a sprite, so blood and sparks are solid at the middle
		constexpr float CUT_FADE_SECONDS = 2.0f;              // Seconds. A cut point fades out over its last seconds
		constexpr int32 CLUSTER_POINTS = 5;                  // Points in the cluster a thrust leaves
		constexpr float CLUSTER_RADIUS = 0.012f;             // Metres. How far the cluster spreads from the wound
		constexpr int32 MAX_PENDING_EVENTS = 4096;           // Events kept for the recorder between two recorded frames. More than a frame can make

		enum class EEffectKind : uint8
		{
			Dead = 0,
			Spark,
			Blood,   // A flying drop, from a hit or a drip
			Cut      // A point of a cut line, fixed to a bone
		};

		struct EffectPoint
		{
			EEffectKind kind = EEffectKind::Dead;
			int32 fighter = 0;
			int32 bone = -1;
			Vec3 position{ 0, 0, 0 };   // World, or bone space for a cut point
			Vec3 velocity{ 0, 0, 0 };   // World, m/s
			Vec3 normal{ 0, 0, 1 };     // Bone space outward normal of a cut point
			float age = 0.0f;          // Seconds
			float lifetime = 0.0f;     // Seconds
			float size = 0.005f;       // Metres, as spawned
			float sizeScale = 1.0f;    // The random share of the size setting, so a later change of size shows on points already made
			float dripTimer = 0.0f;    // Seconds until a cut point drips
			uint32 seed = 0;
		};

		// A small random generator of its own, so effects never take numbers from the AI's stream
		struct EffectRandom
		{
			uint32 state = 1;

			void Seed(uint32 s) { state = s ? s : 0x9E3779B9u; }

			uint32 Next()
			{
				state ^= state << 13;
				state ^= state >> 17;
				state ^= state << 5;
				return state;
			}

			float Unit() { return (float)(Next() >> 8) * (1.0f / 16777216.0f); }
			float Range(float lo, float hi) { return lo + (hi - lo) * Unit(); }
		};

		Vec3 AnyPerpendicular(cr_vec3 n)
		{
			Vec3 axis = fabsf(n.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 p = Cross(axis, n);
			float len = Length(p);
			return len > 1.0e-6f ? p * (1.0f / len) : Vec3{ 1, 0, 0 };
		}

		uint8 ToByte(float v)
		{
			return (uint8)clamp((int32)(v * 255.0f + 0.5f), 0, 255);
		}

		class CombatEffects final : public ICombatEffects
		{
			static constexpr int32 BONE_CACHE_SIZE = 512; // Direct-mapped cache: a cut point's bone is looked up once a frame for all the points on it

			struct BoneCacheEntry
			{
				Matrix4x4 boneToWorld = Matrix4x4::Identity();
				uint32 generation = 0;
				int32 fighter = -1;
				int32 bone = -1;
				bool valid = false;
			};

			CombatEffectsSettings settings;
			std::vector<EffectPoint> points = std::vector<EffectPoint>((size_t)COMBAT_EFFECT_MIN_CAPACITY); // Grows or shrinks only when MaxParticles changes
			std::vector<BoneCacheEntry> boneCache = std::vector<BoneCacheEntry>((size_t)BONE_CACHE_SIZE);
			uint32 boneCacheGeneration = 0;
			int32 nextSlot = 0;       // Where the next point goes. When the ring has filled, this is also the oldest point
			int32 usedSlots = 0;      // Slots written since the ring was last cleared or resized, up to the size of the ring
			uint32 serial = 0;        // Counts events, to seed each differently

			CombatEffectEvent pending[MAX_PENDING_EVENTS];
			int32 pendingCount = 0;

			EffectPoint& Alloc()
			{
				int32 limit = (int32)points.size();
				EffectPoint& p = points[(size_t)nextSlot];
				nextSlot = nextSlot + 1 == limit ? 0 : nextSlot + 1;
				if (usedSlots < limit) usedSlots++;
				p = EffectPoint();
				return p;
			}

			// Makes the ring the new size and keeps the newest live points, oldest first
			void ResizeRing(int32 size)
			{
				int32 oldSize = (int32)points.size();
				int32 start = usedSlots == oldSize ? nextSlot : 0;
				int32 live = 0;
				for (int32 k = 0; k < usedSlots; k++)
				{
					int32 i = start + k;
					if (i >= oldSize) i -= oldSize;
					if (points[(size_t)i].kind != EEffectKind::Dead) live++;
				}
				int32 skip = max(0, live - size);
				std::vector<EffectPoint> resized((size_t)size);
				int32 kept = 0;
				for (int32 k = 0; k < usedSlots; k++)
				{
					int32 i = start + k;
					if (i >= oldSize) i -= oldSize;
					const EffectPoint& p = points[(size_t)i];
					if (p.kind == EEffectKind::Dead) continue;
					if (skip > 0)
					{
						skip--;
						continue;
					}
					resized[(size_t)kept++] = p;
				}
				points.swap(resized);
				usedSlots = kept;
				nextSlot = kept == size ? 0 : kept;
			}

			void Keep(ECombatEffectEvent type, int32 fighter, int32 bone, uint32 seed, float strength, cr_vec3 position, cr_vec3 direction)
			{
				if (pendingCount >= MAX_PENDING_EVENTS) return;
				CombatEffectEvent& e = pending[pendingCount++];
				e = CombatEffectEvent();
				e.type = (int32)type;
				e.fighter = fighter;
				e.bone = bone;
				e.seed = seed;
				e.strength = strength;
				e.position = position;
				e.direction = direction;
			}

			void SpawnSparks(cr_vec3 position, float impulseJ, uint32 seed)
			{
				EffectRandom rng;
				rng.Seed(seed);
				float share = clamp(impulseJ / max(0.1f, settings.sparkFullImpulse), SPARK_MIN_SHARE, 1.0f);
				int32 count = clamp((int32)(settings.sparkCount * share + 0.5f), 1, 64);
				float life = clamp(settings.sparkLifetime, SPARK_MIN_LIFETIME_SECONDS, SPARK_MAX_LIFETIME_SECONDS);
				for (int32 i = 0; i < count; i++)
				{
					EffectPoint& p = Alloc();
					p.kind = EEffectKind::Spark;
					p.position = position;
					// Outwards in any direction but upwards: sparks fall from the start
					Vec3 dir{ rng.Range(-1.0f, 1.0f), rng.Range(-1.0f, 1.0f), rng.Range(-1.0f, 0.0f) };
					float len = Length(dir);
					if (len < 1.0e-4f) dir = Vec3{ 1, 0, 0 }; else dir = dir * (1.0f / len);
					float speed = settings.sparkSpeed * rng.Range(0.35f, 1.0f) * (0.6f + 0.4f * share);
					p.velocity = dir * speed + Vec3{ 0, 0, -0.3f };
					p.age = 0.0f;
					p.lifetime = life * rng.Range(0.6f, 1.0f);
					p.sizeScale = rng.Range(0.7f, 1.2f);
					p.size = settings.sparkSize * p.sizeScale;
				}
			}

			void SpawnBlood(cr_vec3 position, cr_vec3 sprayDirection, float share, uint32 seed)
			{
				EffectRandom rng;
				rng.Seed(seed);
				Vec3 spray = NormalizeOr(sprayDirection, Vec3{ 0, 0, 1 });
				int32 count = clamp((int32)(settings.bloodCount * clamp(share, 0.0f, 1.0f) + 0.5f), 1, 64);
				for (int32 i = 0; i < count; i++)
				{
					EffectPoint& p = Alloc();
					p.kind = EEffectKind::Blood;
					Vec3 scatter{ rng.Range(-1.0f, 1.0f), rng.Range(-1.0f, 1.0f), rng.Range(-1.0f, 1.0f) };
					Vec3 dir = NormalizeOr(spray + scatter * 0.55f, spray);
					p.position = position + dir * 0.005f;
					p.velocity = dir * settings.bloodSpeed * rng.Range(0.3f, 1.0f) + Vec3{ 0, 0, 0.4f };
					p.age = 0.0f;
					p.lifetime = settings.bloodLifetime * rng.Range(0.6f, 1.0f);
					p.sizeScale = rng.Range(0.6f, 1.3f);
					p.size = settings.bloodSize * p.sizeScale;
				}
			}

			void SpawnCutPoint(int32 fighter, int32 bone, cr_vec3 local, cr_vec3 localNormal, uint32 seed, bool cluster)
			{
				EffectRandom rng;
				rng.Seed(seed);
				Vec3 n = NormalizeOr(localNormal, Vec3{ 0, 0, 1 });
				Vec3 u = AnyPerpendicular(n);
				Vec3 v = Cross(n, u);
				int32 count = cluster ? CLUSTER_POINTS : 1;
				for (int32 i = 0; i < count; i++)
				{
					EffectPoint& p = Alloc();
					p.kind = EEffectKind::Cut;
					p.fighter = fighter;
					p.bone = bone;
					float jitter = cluster ? CLUSTER_RADIUS : settings.cutJitter;
					float a = rng.Range(0.0f, 6.2831853f);
					float r = jitter * sqrtf(rng.Unit());
					p.position = local + u * (r * cosf(a)) + v * (r * sinf(a));
					p.normal = n;
					p.age = 0.0f;
					p.lifetime = max(0.1f, settings.cutLifetime);
					p.sizeScale = rng.Range(0.8f, 1.2f);
					p.size = settings.cutSize * p.sizeScale;
					p.seed = rng.Next();
					p.dripTimer = settings.dripInterval > 0.0f ? settings.dripInterval * rng.Range(0.3f, 1.7f) : 1.0e9f;
				}
			}

			void SpawnDrip(cr_vec3 world, uint32 seed)
			{
				EffectRandom rng;
				rng.Seed(seed);
				EffectPoint& p = Alloc();
				p.kind = EEffectKind::Blood;
				p.position = world;
				p.velocity = Vec3{ rng.Range(-0.05f, 0.05f), rng.Range(-0.05f, 0.05f), -DRIP_SPEED };
				p.age = 0.0f;
				p.lifetime = max(0.05f, settings.dripLifetime) * rng.Range(0.7f, 1.0f);
				p.sizeScale = 0.8f;
				p.size = settings.bloodSize * p.sizeScale;
			}

			void Play(const CombatEffectEvent& ev)
			{
				switch ((ECombatEffectEvent)ev.type)
				{
				case ECombatEffectEvent::Sparks: SpawnSparks(ev.position, ev.strength, ev.seed); break;
				case ECombatEffectEvent::Blood: SpawnBlood(ev.position, ev.direction, ev.strength, ev.seed); break;
				case ECombatEffectEvent::Cut: SpawnCutPoint(ev.fighter, ev.bone, ev.position, ev.direction, ev.seed, false); break;
				case ECombatEffectEvent::Cluster: SpawnCutPoint(ev.fighter, ev.bone, ev.position, ev.direction, ev.seed, true); break;
				case ECombatEffectEvent::Clear: ClearPoints(); break;
				}
			}

			void ClearPoints()
			{
				for (int32 i = 0; i < usedSlots; i++) points[(size_t)i] = EffectPoint();
				nextSlot = 0;
				usedSlots = 0;
			}

			uint32 NextSeed()
			{
				serial++;
				return serial * 2654435761u + 12345u;
			}

		public:
			void SetSettings(const CombatEffectsSettings& s) override
			{
				settings = s;
				settings.sparkLifetime = clamp(settings.sparkLifetime, SPARK_MIN_LIFETIME_SECONDS, SPARK_MAX_LIFETIME_SECONDS);
				settings.maxParticles = clamp(settings.maxParticles, COMBAT_EFFECT_MIN_CAPACITY, COMBAT_EFFECT_MAX_CAPACITY);
				settings.sparkBrightness = clamp(settings.sparkBrightness, 0.0f, 2.0f);
				settings.bloodBrightness = clamp(settings.bloodBrightness, 0.0f, 2.0f);
				if ((int32)points.size() != settings.maxParticles) ResizeRing(settings.maxParticles);
			}

			void Clear() override
			{
				ClearPoints();
				pendingCount = 0;
			}

			void AddSparks(cr_vec3 position, float impulseJ) override
			{
				CombatEffectEvent ev;
				ev.type = (int32)ECombatEffectEvent::Sparks;
				ev.seed = NextSeed();
				ev.strength = impulseJ;
				ev.position = position;
				Keep(ECombatEffectEvent::Sparks, 0, -1, ev.seed, impulseJ, position, Vec3{ 0, 0, 1 });
				Play(ev);
			}

			void AddBlood(cr_vec3 position, cr_vec3 sprayDirection, float share) override
			{
				uint32 seed = NextSeed();
				Keep(ECombatEffectEvent::Blood, 0, -1, seed, share, position, sprayDirection);
				CombatEffectEvent ev;
				ev.type = (int32)ECombatEffectEvent::Blood;
				ev.seed = seed;
				ev.strength = share;
				ev.position = position;
				ev.direction = sprayDirection;
				Play(ev);
			}

			void AddCutPoint(int32 fighter, int32 bone, cr_vec3 boneLocalPosition, cr_vec3 boneLocalNormal) override
			{
				uint32 seed = NextSeed();
				Keep(ECombatEffectEvent::Cut, fighter, bone, seed, 1.0f, boneLocalPosition, boneLocalNormal);
				CombatEffectEvent ev;
				ev.type = (int32)ECombatEffectEvent::Cut;
				ev.fighter = fighter;
				ev.bone = bone;
				ev.seed = seed;
				ev.position = boneLocalPosition;
				ev.direction = boneLocalNormal;
				Play(ev);
			}

			void AddCluster(int32 fighter, int32 bone, cr_vec3 boneLocalPosition, cr_vec3 boneLocalNormal) override
			{
				uint32 seed = NextSeed();
				Keep(ECombatEffectEvent::Cluster, fighter, bone, seed, 1.0f, boneLocalPosition, boneLocalNormal);
				CombatEffectEvent ev;
				ev.type = (int32)ECombatEffectEvent::Cluster;
				ev.fighter = fighter;
				ev.bone = bone;
				ev.seed = seed;
				ev.position = boneLocalPosition;
				ev.direction = boneLocalNormal;
				Play(ev);
			}

			void AddClear() override
			{
				Keep(ECombatEffectEvent::Clear, 0, -1, 0, 0.0f, Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 1 });
				ClearPoints();
			}

			void PlayEvent(const CombatEffectEvent& ev) override
			{
				Play(ev);
			}

			void Advance(float dt, const ICombatEffectBones& bones) override
			{
				if (dt <= 0.0f) return;
				// Drips are made after the loop, so a new drip is not aged in the frame it appears and cannot overwrite the point it came from mid-loop
				constexpr int32 MAX_DRIPS_PER_FRAME = 32;
				Vec3 dripWorld[MAX_DRIPS_PER_FRAME];
				uint32 dripSeed[MAX_DRIPS_PER_FRAME];
				int32 dripCount = 0;

				for (int32 i = 0; i < usedSlots; i++)
				{
					EffectPoint& p = points[(size_t)i];
					if (p.kind == EEffectKind::Dead) continue;
					p.age += dt;
					if (p.age >= p.lifetime)
					{
						p.kind = EEffectKind::Dead;
						continue;
					}
					if (p.kind == EEffectKind::Spark)
					{
						p.velocity.z -= EFFECT_GRAVITY * dt;
						p.position += p.velocity * dt;
					}
					else if (p.kind == EEffectKind::Blood)
					{
						p.velocity.z -= EFFECT_GRAVITY * dt;
						float drag = max(0.0f, 1.0f - BLOOD_DRAG_PER_SECOND * dt);
						p.velocity = p.velocity * drag;
						p.position += p.velocity * dt;
						if (p.position.z <= EFFECT_FLOOR_HEIGHT) p.kind = EEffectKind::Dead;
					}
					else if (p.kind == EEffectKind::Cut && settings.dripInterval > 0.0f)
					{
						p.dripTimer -= dt;
						if (p.dripTimer <= 0.0f)
						{
							EffectRandom rng;
							rng.Seed(p.seed ^ (uint32)(p.age * 1000.0f));
							p.dripTimer = settings.dripInterval * rng.Range(0.5f, 1.5f);
							Matrix4x4 boneToWorld = Matrix4x4::Identity();
							if (dripCount < MAX_DRIPS_PER_FRAME && p.bone >= 0 && bones.TryGetBoneToWorld(p.fighter, p.bone, OUT boneToWorld))
							{
								dripWorld[dripCount] = TransformPosition(boneToWorld, p.position);
								dripSeed[dripCount] = rng.Next();
								dripCount++;
							}
						}
					}
				}

				for (int32 i = 0; i < dripCount; i++)
				{
					SpawnDrip(dripWorld[i], dripSeed[i]);
				}
			}

			void Submit(Graphics::IParticles& particles, const ICombatEffectBones& bones, cr_vec3 eye) override
			{
				particles.ClearPlasma();
				if (!settings.enabled) return;
				boneCacheGeneration++;

				for (int32 i = 0; i < usedSlots; i++)
				{
					const EffectPoint& p = points[(size_t)i];
					if (p.kind == EEffectKind::Dead) continue;

					float baseSize = p.kind == EEffectKind::Spark ? settings.sparkSize : (p.kind == EEffectKind::Cut ? settings.cutSize : settings.bloodSize);
					float drawSize = baseSize * p.sizeScale;

					Vec3 world = p.position;
					float fade = 1.0f;
					if (p.kind == EEffectKind::Cut)
					{
						if (p.bone < 0) continue;
						uint32 hash = (uint32)p.bone * 2654435761u + (uint32)p.fighter;
						BoneCacheEntry& cached = boneCache[(size_t)((hash ^ (hash >> 15)) & (uint32)(BONE_CACHE_SIZE - 1))];
						if (cached.generation != boneCacheGeneration || cached.fighter != p.fighter || cached.bone != p.bone)
						{
							cached.generation = boneCacheGeneration;
							cached.fighter = p.fighter;
							cached.bone = p.bone;
							cached.boneToWorld = Matrix4x4::Identity();
							cached.valid = bones.TryGetBoneToWorld(p.fighter, p.bone, OUT cached.boneToWorld);
						}
						if (!cached.valid) continue;
						world = TransformPosition(cached.boneToWorld, p.position);
						// Lift it a little towards the eye, so it sits on the visible surface rather than in it
						Vec3 toEye = eye - world;
						float len = Length(toEye);
						if (len > 1.0e-4f) world += toEye * (CUT_SURFACE_LIFT * drawSize / len);
						float left = p.lifetime - p.age;
						fade = clamp(left / CUT_FADE_SECONDS, 0.0f, 1.0f);
					}
					else
					{
						fade = clamp(1.0f - p.age / max(0.001f, p.lifetime), 0.0f, 1.0f);
					}

					Graphics::ParticleVertex v;
					v.worldPosition = world;
					bool blood = p.kind != EEffectKind::Spark;
					Vec3 colour = blood ? settings.bloodColour * settings.bloodBrightness : settings.sparkColour * settings.sparkBrightness;
					float alpha = 1.0f;
					if (blood)
					{
						// Alpha blended: fade by thinning the colour towards nothing only at the end, and by alpha
						alpha = fade;
					}
					else
					{
						// Additive: fade by darkening
						colour = colour * fade;
					}
					v.colour = RGBAb(ToByte(colour.x), ToByte(colour.y), ToByte(colour.z), ToByte(alpha));
					// geometry.x: the sprite radius in clip units at one metre, scaled by the shader's perspective. geometry.y: 1 for blood, drawn alpha blended. geometry.z: its opacity
					// geometry.z 5 cancels the 0.2 of plasma.ps. Blood brightness below 1 also thins the opacity, down to 1
					float opacity = blood ? clamp(BLOOD_OPACITY * settings.bloodBrightness, 1.0f, BLOOD_OPACITY) : BLOOD_OPACITY;
					v.geometry = Vec4{ drawSize * SPRITE_CLIP_PER_METRE, blood ? 1.0f : 0.0f, opacity, 0.0f };
					particles.AddPlasma(v);
				}
			}

			int32 TakeNewEvents(CombatEffectEvent* outEvents, int32 capacity) override
			{
				int32 n = min(pendingCount, capacity);
				for (int32 i = 0; i < n; i++) outEvents[i] = pending[i];
				// Keep what did not fit, for the recorder to take next
				for (int32 i = n; i < pendingCount; i++) pending[i - n] = pending[i];
				pendingCount -= n;
				return n;
			}

			void DiscardNewEvents() override
			{
				pendingCount = 0;
			}

			void Free() override
			{
				delete this;
			}
		};
	}

	ICombatEffects* CreateCombatEffects()
	{
		return new CombatEffects();
	}
}
