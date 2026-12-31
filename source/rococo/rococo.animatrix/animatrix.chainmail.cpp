// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Chainmail and scale mail for Animatrix, as point sprite suits.
// One sprite quad per ring or scale is laid on the live morphed body surface, in the body's tangent plane, and skinned with the body.
// By default the bind-pose quads and their bone weights are uploaded once, and the vertex shader skins them each frame with the body palette,
// so a frame costs no work per ring on the CPU and uploads no vertices. The old CPU skinning is kept for comparison: set the environment
// variable ANIMATRIX_MAIL_CPU_SKIN=1 before starting Animatrix to use it.
// A procedurally generated texture array holds 8 views of a ring, and 8 of a scale, from different angles, each with a normal map.
// The pixel shader g.chainmail.ps selects and blends the views by the angle between the view and the surface, discards transparent texels
// and writes depth. Model-agnostic: the suit covers the body sub model, whatever its bones.

#include "animatrix.impl.h"
#include <rococo.apparel.profile.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.textures.h>
#include <3D/rococo.mesh-builder.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <math.h>
#include <stdlib.h>

namespace Rococo::Animatrix
{
	using namespace Rococo::Dolls;
	using namespace Rococo::Dolls::Geometry;
	using namespace Rococo::Dolls::Skinning;
	using namespace Rococo::Graphics;

	namespace
	{
		constexpr float MAIL_PI = 3.14159265358979323846f;
		constexpr int32 MAIL_SPAN = 128;
		constexpr int32 MAIL_VIEWS = 8;
		constexpr int32 MAIL_SLICES = 32; // 8 chain colours, 8 chain normals, 8 scale colours, 8 scale normals
		constexpr int32 MAIL_MAX_SPRITES = 120000;

		// True unless ANIMATRIX_MAIL_CPU_SKIN=1 asks for the old per-frame CPU skinning, kept for comparing the two
		[[nodiscard]] bool MailUsesGpuSkinning()
		{
			char value[8] = { 0 };
			size_t length = 0;
			if (getenv_s(&length, value, sizeof(value), "ANIMATRIX_MAIL_CPU_SKIN") != 0) return true;
			return !(length == 2 && value[0] == '1');
		}

		[[nodiscard]] Vec3 MailNormalize(Vec3 v, Vec3 fallback)
		{
			float lenSq = Dot(v, v);
			if (lenSq < 1.0e-12f) return fallback;
			return v * (1.0f / sqrtf(lenSq));
		}

		[[nodiscard]] Vec3 MailMulPoint(const Matrix4x4& m, Vec3 p)
		{
			Vec4 r = m * Vec4{ p.x, p.y, p.z, 1.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		[[nodiscard]] Vec3 MailMulDir(const Matrix4x4& m, Vec3 d)
		{
			Vec4 r = m * Vec4{ d.x, d.y, d.z, 0.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		[[nodiscard]] uint8 ToByte(float x)
		{
			return (uint8)clamp((int32)(x * 255.0f + 0.5f), 0, 255);
		}

		void ParseMailBoneChain(const ISubModel& subModel, cstr chainText, std::vector<int32>& outChain)
		{
			outChain.clear();
			if (!chainText || !*chainText) return;
			const char* p = chainText;
			while (*p)
			{
				while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';') p++;
				if (!*p) break;
				const char* start = p;
				while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != ';') p++;
				char token[128] = { 0 };
				size_t len = min((size_t)(p - start), sizeof(token) - 1);
				memcpy(token, start, len);
				token[len] = 0;
				int32 idx = subModel.GetBoneIndex(token);
				if (idx >= 0) outChain.push_back(idx);
			}
		}

		void MarkMailBoneSubtree(const ArrayInternal<Bone>& bones, int32 rootBone, uint8 sideTag, std::vector<uint8>& boneSide)
		{
			if (rootBone < 0 || rootBone >= (int32)bones.nElements) return;
			boneSide[(size_t)rootBone] = sideTag;
			bool changed = true;
			while (changed)
			{
				changed = false;
				for (int32 i = 0; i < (int32)bones.nElements; i++)
				{
					if (boneSide[(size_t)i] == sideTag) continue;
					int32 parent = bones.data[i].parentBoneId;
					if (parent >= 0 && parent < (int32)bones.nElements && boneSide[(size_t)parent] == sideTag)
					{
						boneSide[(size_t)i] = sideTag;
						changed = true;
					}
				}
			}
		}

		// A ring: a torus lying in the tangent plane, major radius 0.60, tube radius 0.15, so its outer radius is 0.75 of the sprite half extent
		float RingSDF(Vec3 p)
		{
			float q = sqrtf(p.x * p.x + p.y * p.y) - 0.60f;
			return sqrtf(q * q + p.z * p.z) - 0.15f;
		}

		// A scale: a flattened ellipsoid, longer down the body, with its top cut straight where the scale above covers it
		float ScaleSDF(Vec3 p)
		{
			Vec3 r{ 0.62f, 0.86f, 0.11f };
			Vec3 c = p;
			c.y += 0.02f;
			Vec3 q{ c.x / r.x, c.y / r.y, c.z / r.z };
			Vec3 q2{ c.x / (r.x * r.x), c.y / (r.y * r.y), c.z / (r.z * r.z) };
			float k0 = sqrtf(Dot(q, q));
			float k1 = sqrtf(Dot(q2, q2));
			float d = k1 > 1.0e-6f ? k0 * (k0 - 1.0f) / k1 : -r.z;
			float top = c.y - 0.62f;
			return max(d, top);
		}

		struct SpriteHit
		{
			bool hit = false;
			Vec3 normal{ 0, 0, 1 };
			float shade = 1.0f;
		};

		// Marches from the eye side along the view direction onto the tangent plane point q, and gives the surface normal where it first meets the shape.
		// The hit is stored at the tangent plane coordinate q, so the projection of the tangent quad to the screen does not foreshorten the view a second time
		SpriteHit TraceSprite(bool isScale, Vec3 q, Vec3 viewDir)
		{
			SpriteHit result;
			Vec3 origin = q + viewDir * 3.0f;
			Vec3 dir = -viewDir;
			float t = 0.0f;
			for (int32 step = 0; step < 160 && t < 6.0f; step++)
			{
				Vec3 p = origin + dir * t;
				float d = isScale ? ScaleSDF(p) : RingSDF(p);
				if (d < 0.0015f)
				{
					const float e = 0.002f;
					Vec3 n{ 0, 0, 0 };
					if (isScale)
					{
						n.x = ScaleSDF(p + Vec3{ e, 0, 0 }) - ScaleSDF(p - Vec3{ e, 0, 0 });
						n.y = ScaleSDF(p + Vec3{ 0, e, 0 }) - ScaleSDF(p - Vec3{ 0, e, 0 });
						n.z = ScaleSDF(p + Vec3{ 0, 0, e }) - ScaleSDF(p - Vec3{ 0, 0, e });
					}
					else
					{
						n.x = RingSDF(p + Vec3{ e, 0, 0 }) - RingSDF(p - Vec3{ e, 0, 0 });
						n.y = RingSDF(p + Vec3{ 0, e, 0 }) - RingSDF(p - Vec3{ 0, e, 0 });
						n.z = RingSDF(p + Vec3{ 0, 0, e }) - RingSDF(p - Vec3{ 0, 0, e });
					}
					result.hit = true;
					result.normal = MailNormalize(n, Vec3{ 0, 0, 1 });
					if (Dot(result.normal, viewDir) < 0.0f) result.normal = -result.normal;
					Vec3 lightDir = MailNormalize(viewDir + Vec3{ -0.3f, 0.3f, 0.6f }, viewDir);
					result.shade = 0.72f + 0.28f * clamp(Dot(result.normal, lightDir), 0.0f, 1.0f);
					return result;
				}
				t += max(d, 0.001f);
			}
			return result;
		}

		void GenerateMailSprites(Textures::IMipMappedTextureArray& array, ITextureManager& textures)
		{
			std::vector<RGBAb> pixels((size_t)(MAIL_SPAN * MAIL_SPAN));
			for (int32 variant = 0; variant < 2; variant++)
			{
				bool isScale = variant == 1;
				for (int32 k = 0; k < MAIL_VIEWS; k++)
				{
					// View k is tilted (k + 0.5) / 8 of the way from the surface normal to the tangent plane, up to 80 degrees
					float phi = ((float)k + 0.5f) / (float)MAIL_VIEWS * (80.0f * MAIL_PI / 180.0f);
					Vec3 viewDir{ 0.0f, sinf(phi), cosf(phi) };

					for (int32 pass = 0; pass < 2; pass++)
					{
						for (int32 y = 0; y < MAIL_SPAN; y++)
						{
							for (int32 x = 0; x < MAIL_SPAN; x++)
							{
								float sx = ((float)x + 0.5f) / (float)MAIL_SPAN * 2.0f - 1.0f;
								float sy = 1.0f - ((float)y + 0.5f) / (float)MAIL_SPAN * 2.0f;
								SpriteHit h = TraceSprite(isScale, Vec3{ sx, sy, 0.0f }, viewDir);
								RGBAb c{ 0, 0, 0, 0 };
								if (h.hit)
								{
									if (pass == 0)
									{
										uint8 v = ToByte(h.shade);
										c = RGBAb(v, v, v, 255);
									}
									else
									{
										c = RGBAb(ToByte(h.normal.x * 0.5f + 0.5f), ToByte(h.normal.y * 0.5f + 0.5f), ToByte(h.normal.z * 0.5f + 0.5f), 255);
									}
								}
								pixels[(size_t)(y * MAIL_SPAN + x)] = c;
							}
						}
						uint32 slice = (uint32)(variant * 16 + pass * 8 + k);
						textures.WriteRGBATextureArrayTopLevel(array, slice, pixels.data());
					}
				}
			}
		}

		// Shared by every mail rig of the process: the sprite array is the same for all of them
		struct MailTextureCache
		{
			Textures::IMipMappedTextureArraySupervisor* array = nullptr;
			ID_TEXTURE id;
			int32 users = 0;
		};

		MailTextureCache& Cache()
		{
			static MailTextureCache cache;
			return cache;
		}

		// Regions of the skeleton, for telling the armour of one leg from the armour of the other leg across the gap between them
		constexpr uint8 MAIL_REGION_TORSO = 0;
		constexpr uint8 MAIL_REGION_LEFT_ARM = 1;
		constexpr uint8 MAIL_REGION_RIGHT_ARM = 2;
		constexpr uint8 MAIL_REGION_LEFT_LEG = 3;
		constexpr uint8 MAIL_REGION_RIGHT_LEG = 4;
		
		[[nodiscard]] bool MailOppositeLimbs(uint8 a, uint8 b)
		{
			if (a == b) return false;
			bool arms = (a == MAIL_REGION_LEFT_ARM || a == MAIL_REGION_RIGHT_ARM) && (b == MAIL_REGION_LEFT_ARM || b == MAIL_REGION_RIGHT_ARM);
			bool legs = (a == MAIL_REGION_LEFT_LEG || a == MAIL_REGION_RIGHT_LEG) && (b == MAIL_REGION_LEFT_LEG || b == MAIL_REGION_RIGHT_LEG);
			return arms || legs;
		}
		
		[[nodiscard]] int32 MailDominantBone(const SkinWeights4& w)
		{
			int32 best = -1;
			int32 bestW = -1;
			for (int32 k = 0; k < 4; k++)
			{
				if (w.weight[k] > 0 && (int32)w.weight[k] > bestW) { bestW = (int32)w.weight[k]; best = w.bone[k]; }
			}
			return best;
		}
		
		// The worn plate armour in the bind pose, as a spatial hash of its triangles, used to measure how much of each mail sprite it covers
		struct MailOccluderIndex
		{
			std::vector<Vec3> tri;      // 3 positions per triangle
			std::vector<uint8> region; // Per triangle
			float cell = 0.03f;
			std::unordered_map<int64, std::vector<int32>> grid;
			
			[[nodiscard]] static int64 Key(int32 x, int32 y, int32 z)
			{
				return ((int64)(x & 0x1FFFFF)) | ((int64)(y & 0x1FFFFF) << 21) | ((int64)(z & 0x1FFFFF) << 42);
			}
			
			void Build(const MailArmourOccluders& occ, const std::vector<uint8>& boneRegion)
			{
				int32 n = (int32)(occ.positions.size() / 3);
				for (int32 t = 0; t < n; t++)
				{
					Vec3 a = occ.positions[(size_t)(t * 3 + 0)];
					Vec3 b = occ.positions[(size_t)(t * 3 + 1)];
					Vec3 c = occ.positions[(size_t)(t * 3 + 2)];
					if (LengthSq(Cross(b - a, c - a)) < 1.0e-14f) continue;
					int32 idx = (int32)(tri.size() / 3);
					tri.push_back(a); tri.push_back(b); tri.push_back(c);
					uint8 reg = MAIL_REGION_TORSO;
					int32 bone = (size_t)t < occ.bones.size() ? occ.bones[(size_t)t] : -1;
					if (bone >= 0 && (size_t)bone < boneRegion.size()) reg = boneRegion[(size_t)bone];
					region.push_back(reg);
					Vec3 lo{ min(a.x, min(b.x, c.x)), min(a.y, min(b.y, c.y)), min(a.z, min(b.z, c.z)) };
					Vec3 hi{ max(a.x, max(b.x, c.x)), max(a.y, max(b.y, c.y)), max(a.z, max(b.z, c.z)) };
					int32 x0 = (int32)floorf(lo.x / cell), x1 = (int32)floorf(hi.x / cell);
					int32 y0 = (int32)floorf(lo.y / cell), y1 = (int32)floorf(hi.y / cell);
					int32 z0 = (int32)floorf(lo.z / cell), z1 = (int32)floorf(hi.z / cell);
					for (int32 x = x0; x <= x1; x++)
					for (int32 y = y0; y <= y1; y++)
					for (int32 z = z0; z <= z1; z++)
					{
						grid[Key(x, y, z)].push_back(idx);
					}
				}
			}
			
			[[nodiscard]] bool Empty() const { return tri.empty(); }
			
			// True when the ray from p along d meets an armour triangle of the same limb within reach, in front of p
			[[nodiscard]] bool Covered(Vec3 p, Vec3 d, uint8 sampleRegion, float reach, std::vector<int32>& stamp, int32 stampValue) const
			{
				Vec3 q = p + d * reach;
				int32 x0 = (int32)floorf(min(p.x, q.x) / cell), x1 = (int32)floorf(max(p.x, q.x) / cell);
				int32 y0 = (int32)floorf(min(p.y, q.y) / cell), y1 = (int32)floorf(max(p.y, q.y) / cell);
				int32 z0 = (int32)floorf(min(p.z, q.z) / cell), z1 = (int32)floorf(max(p.z, q.z) / cell);
				for (int32 x = x0; x <= x1; x++)
				for (int32 y = y0; y <= y1; y++)
				for (int32 z = z0; z <= z1; z++)
				{
					auto it = grid.find(Key(x, y, z));
					if (it == grid.end()) continue;
					for (int32 t : it->second)
					{
						if (stamp[(size_t)t] == stampValue) continue;
						stamp[(size_t)t] = stampValue;
						if (MailOppositeLimbs(sampleRegion, region[(size_t)t])) continue;
						Vec3 a = tri[(size_t)(t * 3 + 0)];
						Vec3 e1 = tri[(size_t)(t * 3 + 1)] - a;
						Vec3 e2 = tri[(size_t)(t * 3 + 2)] - a;
						Vec3 pv = Cross(d, e2);
						float det = Dot(e1, pv);
						if (fabsf(det) < 1.0e-12f) continue;
						float inv = 1.0f / det;
						Vec3 tv = p - a;
						float u = Dot(tv, pv) * inv;
						if (u < -1.0e-5f || u > 1.0f + 1.0e-5f) continue;
						Vec3 qv = Cross(tv, e1);
						float v = Dot(d, qv) * inv;
						if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f) continue;
						float hit = Dot(e2, qv) * inv;
						if (hit > 1.0e-5f && hit <= reach) return true;
					}
				}
				return false;
			}
		};
		
		// The fraction of a mail sprite quad that lies under worn armour, from a grid of samples over the quad, each tested
		// by a ray outward along the surface normal. The quad is the sprite polygon: its transparent texels are not drawn anyway
		[[nodiscard]] float MailOccludedFraction(const MailOccluderIndex& occ, Vec3 c0, Vec3 c1, Vec3 c3, Vec3 nrm, uint8 sampleRegion, float reach, std::vector<int32>& stamp, int32& stampValue)
		{
			constexpr int32 N = 8;
			int32 covered = 0;
			for (int32 i = 0; i < N; i++)
			{
				for (int32 j = 0; j < N; j++)
				{
					float u = ((float)i + 0.5f) / (float)N;
					float v = ((float)j + 0.5f) / (float)N;
					Vec3 s = c0 + (c1 - c0) * u + (c3 - c0) * v;
					stampValue++;
					if (occ.Covered(s, nrm, sampleRegion, reach, stamp, stampValue)) covered++;
				}
			}
			return (float)covered / (float)(N * N);
		}
		
		struct MailVertex
		{
			Vec3 pos{ 0, 0, 0 };
			Vec3 nrm{ 0, 0, 1 };
			Vec2 uv{ 0, 0 };
			SkinWeights4 weights{};
		};

		class MailRig final : public IMailRig
		{
			Platform& platform;
			HString ownerName;
			HString meshName;
			Components::ROID entityId;
			ID_SYS_MESH meshId;
			bool hasMesh = false;
			bool registered = false;

			std::vector<MailVertex> verts;
			std::vector<int32> indices; // 3 per triangle, 6 per sprite
			std::vector<int32> usedBones;
			std::vector<int32> boneToCompact;
			std::vector<Matrix4x4> skinMatrices;
			std::vector<Vec3> posedPos;
			std::vector<Vec3> posedNrm;
			std::vector<Vec3> scratchPos; // CPU skinning only: the skinned sprite vertices, kept between frames so a frame does not allocate
			std::vector<Vec3> scratchNrm;

			bool gpuSkinned = false;          // The mesh holds bind-pose quads with bone weights, skinned by the vertex shader with the body's palette
			std::vector<int32> foldTargets;   // Helper bone to the ancestor that takes its weight, as the placement folded them
			std::vector<int32> dollBoneToPalette; // Doll bone to its index in the body palette, or -1 when the palette has no entry for it

			void DeprecateEntity()
			{
				if (entityId && platform.world.ECS.IsActive(entityId))
				{
					platform.world.ECS.Deprecate(entityId);
				}
				entityId = Components::ROID();
			}

			void EnsureTextures()
			{
				MailTextureCache& cache = Cache();
				if (!cache.array)
				{
					auto& textures = platform.graphics.renderer.Textures();
					Graphics::TextureArrayCreationFlags flags{};
					flags.allowMipMapGeneration = false;
					flags.allowCPUread = false;
					cache.array = textures.DefineRGBATextureArray(MAIL_SLICES, MAIL_SPAN, flags);
					if (!cache.array) return;
					GenerateMailSprites(*cache.array, textures);
					cache.id = textures.RegisterGenericTextureArray("animatrix.chainmail.sprites", *cache.array);
				}
				if (cache.array && !registered)
				{
					registered = true;
					cache.users++;
				}
			}

			void BindTextures()
			{
				MailTextureCache& cache = Cache();
				if (cache.array && registered)
				{
					platform.graphics.renderer.Textures().SetGenericTextureArray(cache.id);
				}
			}

			void ReleaseTextures()
			{
				MailTextureCache& cache = Cache();
				if (registered)
				{
					registered = false;
					cache.users--;
					if (cache.users <= 0 && cache.array)
					{
						platform.graphics.renderer.Textures().UnregisterGenericTextureArray(cache.id);
						cache.array->Free();
						cache.array = nullptr;
						cache.users = 0;
					}
				}
			}

			int32 AddVertex(Vec3 pos, Vec3 nrm, Vec2 uv, const SkinWeights4& w)
			{
				MailVertex v;
				v.pos = pos;
				v.nrm = nrm;
				v.uv = uv;
				v.weights = w;
				verts.push_back(v);
				return (int32)verts.size() - 1;
			}

			static SkinWeights4 BlendWeights(const SkinWeights4& a, const SkinWeights4& b, const SkinWeights4& c, float wa, float wb, float wc)
			{
				int32 bones[12] = { 0 };
				float ws[12] = { 0 };
				int32 n = 0;
				const SkinWeights4* src[3] = { &a, &b, &c };
				float sw[3] = { wa, wb, wc };
				for (int32 s = 0; s < 3; s++)
				{
					for (int32 k = 0; k < 4; k++)
					{
						float w = (float)src[s]->weight[k] * sw[s];
						if (w <= 0.0f) continue;
						int32 bone = src[s]->bone[k];
						int32 found = -1;
						for (int32 i = 0; i < n; i++) if (bones[i] == bone) { found = i; break; }
						if (found >= 0) ws[found] += w;
						else if (n < 12) { bones[n] = bone; ws[n] = w; n++; }
					}
				}
				SkinWeights4 out{};
				float total = 0.0f;
				for (int32 k = 0; k < 4; k++)
				{
					int32 best = -1;
					for (int32 i = 0; i < n; i++)
					{
						if (ws[i] > 0.0f && (best < 0 || ws[i] > ws[best])) best = i;
					}
					if (best < 0) break;
					out.bone[k] = bones[best];
					total += ws[best];
					ws[best] = -ws[best];
				}
				if (total <= 0.0f)
				{
					out.bone[0] = a.bone[0];
					out.weight[0] = 65535;
					return out;
				}
				int32 sum = 0;
				for (int32 k = 0; k < 4; k++)
				{
					float w = 0.0f;
					for (int32 i = 0; i < n; i++)
					{
						if (ws[i] < 0.0f && bones[i] == out.bone[k]) { w = -ws[i]; break; }
					}
					out.weight[k] = (uint16)clamp((int32)(w / total * 65535.0f + 0.5f), 0, 65535);
					sum += out.weight[k];
				}
				out.weight[0] = (uint16)clamp((int32)out.weight[0] + (65535 - sum), 0, 65535);
				return out;
			}

			void PlaceSprites(const ISubModel& body, const DollSettings& doll, const ArmourSettings& settings, const MailFootwearClip& footwearClip, const MailArmourOccluders* armourOccluders)
			{
				Apparel::ApparelProfilePhase mailPhase;
				verts.clear();
				indices.clear();
				if (body.GetLODCount() <= 0)
				{
					mailPhase.Next(Apparel::EApparelProfileSlot::GenMailPrepare);
					return;
				}
				const ILod& lod = body.Lod(0);
				auto bodyVerts = lod.GetVertexArray();
				if (bodyVerts.nElements == 0)
				{
					mailPhase.Next(Apparel::EApparelProfileSlot::GenMailPrepare);
					return;
				}

				bool isScale = settings.mailType == ArmourSettings::EMailType::Scale;
				float size = clamp(settings.mailSize, 0.006f, 0.040f);
				// The ring's outer radius is 0.75 of the sprite half extent, the scale's half width 0.62
				float quadHalf = isScale ? size * 0.5f / 0.62f : size * 0.5f / 0.75f;
				// Neighbours are closer than a diameter, so neighbouring sprites overlap and the rings appear to cross
				float density = clamp(settings.mailDensity, 0.25f, 2.5f);
				float baseSpacing = isScale ? size * 0.50f : size * 0.52f;
				float spacing = max(baseSpacing / density, 0.002f);

				Vec3 fwd = MailNormalize(doll.modelForward, Vec3{ 1, 0, 0 });
				Vec3 up{ 0, 0, 1 };

				float zMin = 1.0e9f, zMax = -1.0e9f;
				for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
				{
					zMin = min(zMin, bodyVerts.data[i].position.z);
					zMax = max(zMax, bodyVerts.data[i].position.z);
				}
				float zSpan = max(zMax - zMin, 0.01f);

				{
					auto bones = body.GetBoneArray();
					int32 n = (int32)bones.nElements;
					foldTargets.resize((size_t)n);
					for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i;
					for (int32 s = 0; s < doll.skinFoldCount; s++)
					{
						if (Strings::EqI(doll.skinFolds[s].subModel.c_str(), body.Name()) && doll.skinFolds[s].helperBones.length() > 0)
						{
							try { (void)MapSkinFolds(bones, doll.skinFolds[s].helperBones.c_str(), foldTargets.data(), n); }
							catch (IException&) { for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i; }
							break;
						}
					}
				}
				ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
				std::vector<SkinWeights4> vw((size_t)bodyVerts.nElements);
				for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
				{
					vw[(size_t)i] = SelectTopInfluences(bodyVerts.data[i].influences, Vertex::MAX_INFLUENCES, foldArr);
				}

				// Model-agnostic Wellington clip: skip leg/foot sprites below each Wellington's top rim
				std::vector<uint8> legBoneSide;
				bool hasClipZ[2] = { false, false };
				float clipZ[2] = { 0.0f, 0.0f };
				if (footwearClip.clipWellington)
				{
					auto bones = body.GetBoneArray();
					legBoneSide.assign(bones.nElements, 0);
					cstr legChains[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
					for (int32 side = 0; side < 2; side++)
					{
						std::vector<int32> chain;
						ParseMailBoneChain(body, legChains[side], chain);
						if (chain.empty()) continue;
						int32 rootBone = chain.size() >= 2 ? chain[chain.size() - 2] : chain[0];
						MarkMailBoneSubtree(bones, rootBone, (uint8)(side + 1), legBoneSide);
						if (footwearClip.bootOpenings[side].active)
						{
							clipZ[side] = footwearClip.bootOpenings[side].shoulderTopZ;
							hasClipZ[side] = true;
						}
						else
						{
							float minLegZ = 1.0e9f;
							bool foundLegVert = false;
							for (int32 vIdx = 0; vIdx < (int32)bodyVerts.nElements; vIdx++)
							{
								const SkinWeights4& sw = vw[(size_t)vIdx];
								int32 sideW = 0;
								for (int32 k = 0; k < 4; k++)
								{
									int32 b = sw.bone[k];
									if (b >= 0 && (size_t)b < legBoneSide.size() && legBoneSide[(size_t)b] == (uint8)(side + 1))
									{
										sideW += (int32)sw.weight[k];
									}
								}
								if (sideW >= 32768)
								{
									minLegZ = min(minLegZ, bodyVerts.data[vIdx].position.z);
									foundLegVert = true;
								}
							}
							if (foundLegVert)
							{
								clipZ[side] = minLegZ + footwearClip.heelElevation + max(0.08f, footwearClip.bootHeight) + 0.0025f;
								hasClipZ[side] = true;
							}
						}
					}
				}

				// Regions per bone: the arm subtrees (from the shoulder), the leg subtrees (from the hip), the rest torso
				std::vector<uint8> boneRegion;
				{
					auto bones = body.GetBoneArray();
					boneRegion.assign(bones.nElements, MAIL_REGION_TORSO);
					cstr chains[4] = { doll.leftArm.c_str(), doll.rightArm.c_str(), doll.leftLeg.c_str(), doll.rightLeg.c_str() };
					uint8 tags[4] = { MAIL_REGION_LEFT_ARM, MAIL_REGION_RIGHT_ARM, MAIL_REGION_LEFT_LEG, MAIL_REGION_RIGHT_LEG };
					for (int32 c = 0; c < 4; c++)
					{
						std::vector<int32> chain;
						ParseMailBoneChain(body, chains[c], chain);
						if (!chain.empty()) MarkMailBoneSubtree(bones, chain[0], tags[c], boneRegion);
					}
				}
				
				// Hands are never covered with mail: the hand is the third bone of each arm chain, and its subtree holds the fingers
				std::vector<uint8> handBone;
				{
					auto bones = body.GetBoneArray();
					handBone.assign(bones.nElements, 0);
					cstr armChains[2] = { doll.leftArm.c_str(), doll.rightArm.c_str() };
					for (int32 side = 0; side < 2; side++)
					{
						std::vector<int32> chain;
						ParseMailBoneChain(body, armChains[side], chain);
						if (chain.size() >= 3) MarkMailBoneSubtree(bones, chain[2], 1, handBone);
					}
				}
				
				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailPrepare);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailPrepare, (int32)bodyVerts.nElements);
				// Worn plate armour that hides mail under it
				MailOccluderIndex occluders;
				std::vector<int32> occluderStamp;
				int32 occluderStampValue = 0;
				if (armourOccluders && !armourOccluders->positions.empty())
				{
					occluders.Build(*armourOccluders, boneRegion);
					occluderStamp.assign(occluders.region.size(), 0);
				}
				// Headwear can stand well off the scalp, so the outward search reaches this far
				constexpr float MAIL_OCCLUDER_REACH = 0.12f;
				constexpr float MAIL_OCCLUSION_LIMIT = 0.85f;
				
				// Spatial hash to drop samples that land on the same spot from neighbouring triangles
				float cell = spacing * 0.62f;
				std::unordered_map<int64, std::vector<Vec3>> grid;
				auto keyOf = [&](int32 x, int32 y, int32 z) -> int64
				{
					return ((int64)(x & 0x1FFFFF)) | ((int64)(y & 0x1FFFFF) << 21) | ((int64)(z & 0x1FFFFF) << 42);
				};

				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailOccluders);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailOccluders, (int32)(occluders.tri.size() / 3));
				int32 spriteCount = 0;
				int32 sampleCount = 0;
				for (int32 s = 0; s < lod.GetSectionCount() && spriteCount < MAIL_MAX_SPRITES; s++)
				{
					auto tris = lod.GetSection(s).GetTriangleArray();
					for (int32 ti = 0; ti < (int32)tris.nElements && spriteCount < MAIL_MAX_SPRITES; ti++)
					{
						const Dolls::Geometry::Triangle& t = tris.data[ti];
						if (t.A < 0 || t.B < 0 || t.C < 0 || t.A >= (int32)bodyVerts.nElements || t.B >= (int32)bodyVerts.nElements || t.C >= (int32)bodyVerts.nElements) continue;
						const Vertex& va = bodyVerts.data[t.A];
						const Vertex& vb = bodyVerts.data[t.B];
						const Vertex& vc = bodyVerts.data[t.C];
						Vec3 e1 = vb.position - va.position;
						Vec3 e2 = vc.position - va.position;
						Vec3 faceN = Cross(e1, e2);
						float area2 = Length(faceN);
						if (area2 < 1.0e-10f) continue;

						Vec3 avgN = MailNormalize(va.normal + vb.normal + vc.normal, faceN * (1.0f / area2));
						Vec3 nrm = avgN;

						float longest = max(Length(e1), max(Length(e2), Length(vc.position - vb.position)));
						int32 div = clamp((int32)ceilf(longest / spacing), 1, 64);

						for (int32 i = 0; i <= div; i++)
						{
							for (int32 j = 0; j <= div - i; j++)
							{
								float wb = (float)i / (float)div;
								float wc = (float)j / (float)div;
								float wa = 1.0f - wb - wc;
								Vec3 p = va.position * wa + vb.position * wb + vc.position * wc;
								sampleCount++;
								SkinWeights4 w = BlendWeights(vw[(size_t)t.A], vw[(size_t)t.B], vw[(size_t)t.C], wa, wb, wc);
								if (footwearClip.clipWellington && !legBoneSide.empty())
								{
									int32 wL = 0;
									int32 wR = 0;
									for (int32 k = 0; k < 4; k++)
									{
										int32 b = w.bone[k];
										if (b >= 0 && (size_t)b < legBoneSide.size())
										{
											if (legBoneSide[(size_t)b] == 1) wL += (int32)w.weight[k];
											else if (legBoneSide[(size_t)b] == 2) wR += (int32)w.weight[k];
										}
									}
									int32 sampleLeg = (wL > wR && wL >= 16384) ? 0 : (wR > wL && wR >= 16384) ? 1 : -1;
									if (sampleLeg >= 0 && hasClipZ[sampleLeg] && p.z < clipZ[sampleLeg]) continue;
								}

								if (!handBone.empty())
								{
									int32 hw = 0;
									for (int32 k = 0; k < 4; k++)
									{
										int32 b = w.bone[k];
										if (b >= 0 && (size_t)b < handBone.size() && handBone[(size_t)b]) hw += (int32)w.weight[k];
									}
									if (hw >= 32768) continue;
								}
							
								int32 gx = (int32)floorf(p.x / cell);
								int32 gy = (int32)floorf(p.y / cell);
								int32 gz = (int32)floorf(p.z / cell);
								bool tooClose = false;
								for (int32 dx = -1; dx <= 1 && !tooClose; dx++)
								for (int32 dy = -1; dy <= 1 && !tooClose; dy++)
								for (int32 dz = -1; dz <= 1 && !tooClose; dz++)
								{
									auto it = grid.find(keyOf(gx + dx, gy + dy, gz + dz));
									if (it == grid.end()) continue;
									for (const Vec3& q : it->second)
									{
										if (LengthSq(q - p) < cell * cell) { tooClose = true; break; }
									}
								}
								if (tooClose) continue;
								grid[keyOf(gx, gy, gz)].push_back(p);

								// Tangent frame in the surface. The sprite's up follows the body's up, projected onto the surface
								Vec3 ty = up - nrm * Dot(up, nrm);
								if (Dot(ty, ty) < 1.0e-4f) ty = fwd - nrm * Dot(fwd, nrm);
								ty = MailNormalize(ty, Vec3{ 0, 0, 1 });
								Vec3 tx = MailNormalize(Cross(ty, nrm), Vec3{ 1, 0, 0 });
								ty = MailNormalize(Cross(nrm, tx), ty);

								float lift = 0.005f;
								if (isScale)
								{
									// Lower scales stand slightly further out, so each scale covers the top of the one below
									lift += 0.006f * (1.0f - (p.z - zMin) / zSpan);
								}
								else
								{
									// Alternate rings sit a hair further out, so where two rings overlap one is in front of the other
									lift += ((gx + gy + gz) & 1) ? 0.0012f : 0.0f;
								}
								Vec3 centre = p + nrm * lift;

								Vec3 c0 = centre - tx * quadHalf - ty * quadHalf;
								Vec3 c1 = centre + tx * quadHalf - ty * quadHalf;
								Vec3 c2 = centre + tx * quadHalf + ty * quadHalf;
								Vec3 c3 = centre - tx * quadHalf + ty * quadHalf;
								if (!occluders.Empty())
								{
									int32 bone = MailDominantBone(w);
									uint8 reg = (bone >= 0 && (size_t)bone < boneRegion.size()) ? boneRegion[(size_t)bone] : MAIL_REGION_TORSO;
									float occluded = MailOccludedFraction(occluders, c0, c1, c3, nrm, reg, MAIL_OCCLUDER_REACH, occluderStamp, occluderStampValue);
									if (occluded > MAIL_OCCLUSION_LIMIT) continue;
								}
								int32 i0 = AddVertex(c0, nrm, Vec2{ 0, 1 }, w);
								int32 i1 = AddVertex(c1, nrm, Vec2{ 1, 1 }, w);
								int32 i2 = AddVertex(c2, nrm, Vec2{ 1, 0 }, w);
								int32 i3 = AddVertex(c3, nrm, Vec2{ 0, 0 }, w);

								// Wind clockwise seen from outside, as the body triangles are, so the outward side is the front face
								Vec3 cr = Cross(c1 - c0, c2 - c0);
								bool clockwiseFromOutside = Dot(cr, nrm) < 0.0f;
								if (clockwiseFromOutside)
								{
									indices.push_back(i0); indices.push_back(i1); indices.push_back(i2);
									indices.push_back(i0); indices.push_back(i2); indices.push_back(i3);
								}
								else
								{
									indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
									indices.push_back(i0); indices.push_back(i3); indices.push_back(i2);
								}
								spriteCount++;
							}
						}
					}
				}
				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailPlace);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailPlace, sampleCount);
			}

			// Maps each doll bone to its entry in the bone palette that the body's skeleton component gives the renderer, the same way the body's own
			// skinned mesh is mapped. False when the body has no palette yet, or a bone the mail uses has no palette entry: the CPU skinning is used then
			[[nodiscard]] bool MapBonesToBodyPalette(Components::ROID bodyId, const ISubModel& body)
			{
				dollBoneToPalette.clear();
				auto bones = body.GetBoneArray();
				int32 boneCount = (int32)bones.nElements;
				auto bodySkeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				const Matrix4x4* bodyPalette = nullptr;
				uint32 bodyPaletteCount = 0;
				if (boneCount <= 0 || body.GetLODCount() <= 0 || !bodySkeleton) return false;
				if (!bodySkeleton->TryGetBonePalette(OUT bodyPalette, OUT bodyPaletteCount) || bodyPaletteCount == 0) return false;

				try
				{
					ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
					AutoFree<ISubModelSkin> bodySkin = BuildSubModelSkin(body.Lod(0), boneCount, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, foldArr);
					auto paletteBones = bodySkin->PaletteBones();
					if (paletteBones.nElements != (size_t)bodyPaletteCount) return false;

					dollBoneToPalette.assign((size_t)boneCount, -1);
					int32* map = dollBoneToPalette.data();
					for (size_t pi = 0; pi < paletteBones.nElements; pi++)
					{
						int32 b = paletteBones.data[pi];
						if (b >= 0 && b < boneCount) map[b] = (int32)pi;
					}
				}
				catch (IException&)
				{
					dollBoneToPalette.clear();
					return false;
				}

				// Every bone with weight on the mail must be in the palette, so the GPU skins each ring with exactly the bones the CPU skinning used
				const MailVertex* v = verts.data();
				const int32* map = dollBoneToPalette.data();
				int32 mapCount = (int32)dollBoneToPalette.size();
				for (size_t i = 0, n = verts.size(); i < n; i++)
				{
					for (int32 k = 0; k < 4; k++)
					{
						if (v[i].weights.weight[k] == 0) continue;
						int32 b = v[i].weights.bone[k];
						if (b < 0 || b >= mapCount || map[b] < 0) return false;
					}
				}
				return true;
			}

			void Upload(Components::ROID bodyId, const ISubModel& bodySubModel, const ArmourSettings& settings)
			{
				if (indices.empty())
				{
					Destroy();
					return;
				}
				Apparel::ApparelProfilePhase mailPhase;
				EnsureTextures();
				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailTextures);

				bool useGpuSkin = MailUsesGpuSkinning() && MapBonesToBodyPalette(bodyId, bodySubModel);

				Strings::Format(meshName, "%s.mail", ownerName.c_str());
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName.c_str()));

				bool isScale = settings.mailType == ArmourSettings::EMailType::Scale;
				RGBAb tint = settings.mailColour;
				const MailVertex* vertData = verts.data();
				const int32* indexData = indices.data();
				const int32* paletteMap = useGpuSkin ? dollBoneToPalette.data() : nullptr;
				for (size_t k = 0, cornerCount = indices.size(); k + 2 < cornerCount; k += 3)
				{
					ObjectVertex ov[3];
					Graphics::BoneWeights bw[3] = {};
					for (int32 c = 0; c < 3; c++)
					{
						const MailVertex& mv = vertData[indexData[k + (size_t)c]];
						ov[c].position = mv.pos;
						ov[c].normal = mv.nrm;
						ov[c].uv = mv.uv;
						ov[c].material = MaterialVertexData::Untextured(tint, 0.72f);
						ov[c].material.colour = RGBAb(tint.red, tint.green, tint.blue, isScale ? 0 : 255);
						if (useGpuSkin)
						{
							for (int32 j = 0; j < Graphics::BoneWeights::MAX_BONES_PER_VERTEX; j++)
							{
								int32 b = mv.weights.bone[j];
								bool mapped = b >= 0 && b < (int32)dollBoneToPalette.size() && paletteMap[b] >= 0;
								bw[c].index[j] = (uint16)(mapped ? paletteMap[b] : 0);
								bw[c].weight[j] = mv.weights.weight[j];
							}
						}
					}
					mb.AddTriangle(ov[0], ov[1], ov[2]);
					if (useGpuSkin) mb.AddBoneWeights(bw[0], bw[1], bw[2]);
				}
				// GPU skinned: a static mesh, uploaded once. CPU skinned: a dynamic mesh whose posed corners are rewritten every frame
				mb.End(!useGpuSkin, false);
				mb.SetShadowCasting(to_fstring(meshName.c_str()), false);
				if (useGpuSkin)
				{
					// skinned_2bone skins with up to four bones, despite its name
					mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.chainmail.ps"_fstring, false);
					mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/g.chainmail.ps"_fstring, false);
				}
				else
				{
					mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.chainmail.ps"_fstring, false);
					mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.chainmail.ps"_fstring, false);
				}

				AABB bounds;
				hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
				if (!hasMesh)
				{
					mailPhase.Next(Apparel::EApparelProfileSlot::GenMailMesh);
					Destroy();
					return;
				}

				if (!entityId || !platform.world.ECS.IsActive(entityId))
				{
					entityId = platform.world.ECS.NewROID();
					auto body = Components::API::ForIBodyComponent::Add(entityId);
					body->SetMeshByName(to_fstring(meshName.c_str()));
				}
				else if (auto body = Components::API::ForIBodyComponent::Get(entityId))
				{
					body->SetMeshByName(to_fstring(meshName.c_str()));
				}
				FollowDollModel(bodyId, entityId);

				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailMesh);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailMesh, (int32)indices.size());

				gpuSkinned = useGpuSkin;
				if (gpuSkinned)
				{
					// The mail entity draws with the body's bone palette, which the renderer uploads for the body anyway
					auto mailSkeleton = Components::API::ForISkeletonComponent::Get(entityId);
					if (!mailSkeleton) mailSkeleton = Components::API::ForISkeletonComponent::Add(entityId);
					if (mailSkeleton) mailSkeleton->SharePaletteFrom(bodyId);

					// Nothing is skinned on the CPU, so the CPU skinning buffers go
					usedBones.clear();
					boneToCompact.clear();
					skinMatrices.clear();
					posedPos.clear();
					posedNrm.clear();
					scratchPos.clear();
					scratchNrm.clear();
					mailPhase.Next(Apparel::EApparelProfileSlot::GenMailBuffers);
					Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailBuffers, (int32)dollBoneToPalette.size());
					return;
				}
				if (auto mailSkeleton = Components::API::ForISkeletonComponent::Get(entityId))
				{
					mailSkeleton->SharePaletteFrom(Components::ROID());
				}

				usedBones.clear();
				int32 maxBone = 0;
				for (const MailVertex& v : verts)
				{
					for (int32 k = 0; k < 4; k++) if (v.weights.weight[k] > 0) maxBone = max(maxBone, v.weights.bone[k]);
				}
				boneToCompact.assign((size_t)(maxBone + 1), -1);
				for (const MailVertex& v : verts)
				{
					for (int32 k = 0; k < 4; k++)
					{
						if (v.weights.weight[k] == 0) continue;
						int32 b = v.weights.bone[k];
						if (boneToCompact[(size_t)b] < 0)
						{
							boneToCompact[(size_t)b] = (int32)usedBones.size();
							usedBones.push_back(b);
						}
					}
				}
				skinMatrices.resize(usedBones.size());
				posedPos.assign(indices.size(), Vec3{ 0, 0, 0 });
				posedNrm.assign(indices.size(), Vec3{ 0, 0, 1 });
				mailPhase.Next(Apparel::EApparelProfileSlot::GenMailBuffers);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMailBuffers, (int32)usedBones.size());
			}

		public:
			MailRig(Platform& _platform, cstr _ownerName) : platform(_platform), ownerName(_ownerName ? _ownerName : "mail") {}

			~MailRig()
			{
				Destroy();
				ReleaseTextures();
			}

			void Free() override
			{
				delete this;
			}

			Components::ROID EntityId() const override
			{
				return (entityId && hasMesh) ? entityId : Components::ROID();
			}

			void Destroy() override
			{
				DeprecateEntity();
				meshId = ID_SYS_MESH();
				hasMesh = false;
				gpuSkinned = false;
				verts.clear();
				indices.clear();
			}

			void Build(Components::ROID bodyId, const DollSettings& doll, const ArmourSettings& settings, const MailFootwearClip& footwearClip = MailFootwearClip{}, const MailArmourOccluders* armourOccluders = nullptr) override
			{
				if (settings.mailType == ArmourSettings::EMailType::None || !bodyId)
				{
					Destroy();
					return;
				}
				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* bodySubModel = skeleton ? skeleton->DollSubModel() : nullptr;
				if (!bodySubModel || bodySubModel->GetLODCount() <= 0)
				{
					Destroy();
					return;
				}
				Apparel::ApparelGenerationRunScope mailRun;
				Apparel::ApparelProfileScope mailBuildScope(Apparel::EApparelProfileSlot::GenMail);
				try
				{
					PlaceSprites(*bodySubModel, doll, settings, footwearClip, armourOccluders);
					Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::GenMail, (int32)(indices.size() / 6)); // Rings or scales
					Upload(bodyId, *bodySubModel, settings);
					if (EntityId())
					{
						Apparel::ApparelProfileScope firstPoseScope(Apparel::EApparelProfileSlot::GenMailFirstPose);
						PoseMail(bodyId, true);
					}
				}
				catch (IException&)
				{
					Destroy();
				}
			}

			void Update(Components::ROID bodyId) override
			{
				if (!EntityId() || !bodyId) return;
				Apparel::ApparelProfileScope mailScope(Apparel::EApparelProfileSlot::Mail);
				Apparel::AddApparelProfileCount(Apparel::EApparelProfileSlot::Mail, (int32)(indices.size() / 6)); // Rings or scales
				PoseMail(bodyId, false);
			}

			void PoseMail(Components::ROID bodyId, bool isFirstPose)
			{
				if (!EntityId() || !bodyId) return;
				Apparel::ApparelProfilePhase mailPhase;
				BindTextures();
				FollowDollModel(bodyId, entityId);
				if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailPlacement);

				if (gpuSkinned)
				{
					// Skinned by the vertex shader with the body's palette. No work per ring here, and no vertex upload
					auto mailSkeleton = Components::API::ForISkeletonComponent::Get(entityId);
					if (mailSkeleton) mailSkeleton->SharePaletteFrom(bodyId);
					if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailBones);
					return;
				}

				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return;

				int32 boneCount = pose->BoneCount();
				const int32* used = usedBones.data();
				Matrix4x4* matrices = skinMatrices.data();
				for (size_t i = 0, n = usedBones.size(); i < n; i++)
				{
					int32 b = used[i];
					matrices[i] = (b >= 0 && b < boneCount) ? pose->GetSkinMatrix(b) : Matrix4x4::Identity();
				}

				if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailBones);
				constexpr float INV_W = 1.0f / 65535.0f;
				scratchPos.resize(verts.size());
				scratchNrm.resize(verts.size());
				Vec3* sp = scratchPos.data();
				Vec3* sn = scratchNrm.data();
				const MailVertex* vertData = verts.data();
				const int32* compact = boneToCompact.data();
				for (size_t vi = 0, n = verts.size(); vi < n; vi++)
				{
					const MailVertex& v = vertData[vi];
					Vec3 p{ 0, 0, 0 };
					Vec3 nn{ 0, 0, 0 };
					float wsum = 0.0f;
					for (int32 k = 0; k < 4; k++)
					{
						uint16 w16 = v.weights.weight[k];
						if (w16 == 0) continue;
						float wf = (float)w16 * INV_W;
						int32 ci = compact[v.weights.bone[k]];
						if (ci < 0) continue;
						const Matrix4x4& m = matrices[ci];
						p += MailMulPoint(m, v.pos) * wf;
						nn += MailMulDir(m, v.nrm) * wf;
						wsum += wf;
					}
					if (wsum <= 0.0f) { p = v.pos; nn = v.nrm; }
					sp[vi] = p;
					sn[vi] = MailNormalize(nn, v.nrm);
				}
				if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailSkin);
				Vec3* outPos = posedPos.data();
				Vec3* outNrm = posedNrm.data();
				const int32* indexData = indices.data();
				for (size_t k = 0, n = indices.size(); k < n; k++)
				{
					outPos[k] = sp[indexData[k]];
					outNrm[k] = sn[indexData[k]];
				}
				if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailCorners);
				if (!posedPos.empty())
				{
					platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, posedPos.data(), posedNrm.data(), (uint32)posedPos.size());
				}
				if (!isFirstPose) mailPhase.Next(Apparel::EApparelProfileSlot::MailUpload);
			}
		};
	}

	IMailRig* CreateMailRig(Platform& platform, cstr ownerName)
	{
		return new MailRig(platform, ownerName);
	}
}
