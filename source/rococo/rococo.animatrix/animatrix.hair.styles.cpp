// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Editable SEXML hairstyle serialization, baked binary hairstyle models, shared hair texture cache, and Combat fighter hair builder.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.covered.h>
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.sexml.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <RAL/RAL.h>
#include <algorithm>
#include <math.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;
using namespace Rococo::Sex::SEXML;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr HAIRSTYLE_DIR_PING = "!animatrix/hairstyles";
		constexpr cstr HAIRSTYLE_SEXML_EXT = ".hairstyle.sexml";
		constexpr cstr HAIRSTYLE_MODEL_EXT = ".hairmodel";
		constexpr uint32 HAIRMODEL_MAGIC = 0x444D4852u; // "RHMD"
		constexpr uint32 HAIRMODEL_VERSION = 1u;
		constexpr uint32 HAIRMODEL_BUN_TAIL_MAGIC = 0x4E554248u; // 'HBUN', starts the bun range tail after the vertices

		struct HairModelBunTail
		{
			uint32 magic = HAIRMODEL_BUN_TAIL_MAGIC;
			uint32 rangeCount = 0;
		};

		struct HairModelHeader
		{
			uint32 magic = HAIRMODEL_MAGIC;
			uint32 version = HAIRMODEL_VERSION;
			int32 strandCount = 128;
			float hairLength = 0.85f;
			float tangleChance = 0.15f;
			float tangleAmount = 0.25f;
			int32 seed = 1;
			uint32 rootColour = 0;
			uint32 tipColour = 0;
			uint32 variationColour = 0;
			uint32 vertexCount = 0;
		};

		struct HairModelVertex
		{
			float px = 0.0f, py = 0.0f, pz = 0.0f;
			float nx = 0.0f, ny = 0.0f, nz = 1.0f;
			float u = 0.0f, v = 0.0f;
		};

		uint32 PackRGBA(RGBAb c)
		{
			return ((uint32)c.red) | ((uint32)c.green << 8) | ((uint32)c.blue << 16) | ((uint32)c.alpha << 24);
		}

		RGBAb UnpackRGBA(uint32 v)
		{
			return RGBAb((uint8)(v & 0xFFu), (uint8)((v >> 8) & 0xFFu), (uint8)((v >> 16) & 0xFFu), (uint8)((v >> 24) & 0xFFu));
		}

		void SanitizeStem(cstr rawName, OUT char* outStem, size_t cap)
		{
			if (!outStem || cap == 0) return;
			size_t w = 0;
			if (rawName)
			{
				for (cstr p = rawName; *p && w + 1 < cap; ++p)
				{
					char c = *p;
					bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
					if (ok) outStem[w++] = c;
					else if (c == ' ' && w > 0 && outStem[w - 1] != '_') outStem[w++] = '_';
				}
			}
			while (w > 0 && outStem[w - 1] == '_') w--;
			outStem[w] = 0;
			if (w == 0) SafeFormat(outStem, cap, "hairstyle_001");
		}

		// No ping-path API exists for checking or creating resource directories.
		void EnsureDir(Platform& platform, cstr pingDir)
		{
			WideFilePath sysDir;
			platform.os.installation.ConvertPingPathToSysPath(pingDir, OUT sysDir);
			if (!IO::IsDirectory(sysDir))
			{
				IO::CreateDirectoryFolder(sysDir);
			}
		}

		void AppendFloat(ISEXMLBuilder& b, cstr name, float v)
		{
			char buf[32] = {};
			SafeFormat(buf, "%.5f", (double)v);
			b.AddAtomicAttribute(name, buf);
		}

		void AppendVec3(ISEXMLBuilder& b, cstr name, cr_vec3 v)
		{
			b.AddDirective(name);
			AppendFloat(b, "X", v.x);
			AppendFloat(b, "Y", v.y);
			AppendFloat(b, "Z", v.z);
			b.CloseDirective();
		}

		void AppendColour(ISEXMLBuilder& b, cstr name, RGBAb c)
		{
			b.AddDirective(name);
			b.AddAtomicAttribute("R", (int32)c.red);
			b.AddAtomicAttribute("G", (int32)c.green);
			b.AddAtomicAttribute("B", (int32)c.blue);
			b.AddAtomicAttribute("A", (int32)c.alpha);
			b.CloseDirective();
		}

		float ParseFloat(const ISEXMLDirective& d, cstr name, float fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			return (s && *s) ? (float)atof(s) : fallback;
		}

		int32 ParseInt(const ISEXMLDirective& d, cstr name, int32 fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			return (s && *s) ? atoi(s) : fallback;
		}

		bool ParseBool(const ISEXMLDirective& d, cstr name, bool fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return EqI(s, "true") || EqI(s, "1");
		}

		Vec3 ParseVec3Directive(const ISEXMLDirective& d, cr_vec3 fallback)
		{
			return Vec3{ ParseFloat(d, "X", fallback.x), ParseFloat(d, "Y", fallback.y), ParseFloat(d, "Z", fallback.z) };
		}

		RGBAb ParseColourDirective(const ISEXMLDirective& d, RGBAb fallback)
		{
			return RGBAb(
				(uint8)clamp(ParseInt(d, "R", fallback.red), 0, 255),
				(uint8)clamp(ParseInt(d, "G", fallback.green), 0, 255),
				(uint8)clamp(ParseInt(d, "B", fallback.blue), 0, 255),
				(uint8)clamp(ParseInt(d, "A", fallback.alpha), 0, 255));
		}

		bool SameCardSettings(const HairCardSettings& a, const HairCardSettings& b)
		{
			return a.strandCount == b.strandCount
				&& fabsf(a.hairLength - b.hairLength) < 1.0e-5f
				&& fabsf(a.tangleChance - b.tangleChance) < 1.0e-5f
				&& fabsf(a.tangleAmount - b.tangleAmount) < 1.0e-5f
				&& a.seed == b.seed
				&& PackRGBA(a.rootColour) == PackRGBA(b.rootColour)
				&& PackRGBA(a.tipColour) == PackRGBA(b.tipColour)
				&& PackRGBA(a.variationColour) == PackRGBA(b.variationColour);
		}

		// Lightweight head-bone-local scalp proxy built from a fighter's head/face vertices for editable SEXML hairstyles in Combat.
		class SimpleHeadSurface final : public IHairHeadSurface
		{
			static constexpr int32 SLICES = 24;
			static constexpr int32 SECTORS = 36;
			static constexpr int32 BANDS = 16;

			Vec3 axisOrigin{ 0.0f, 0.0f, 0.0f };
			Vec3 craniumCentre{ 0.0f, 0.0f, 0.06f };
			Vec3 headFront{ 0.0f, 1.0f, 0.0f };
			float zMin = -0.10f;
			float zMax = 0.20f;
			float crownZ = 0.18f;
			float widestZ = 0.06f;
			float proxyR[SLICES][SECTORS] = {};
			float sphereR[BANDS][SECTORS] = {};
			bool valid = false;

			static float WrapSector(float f)
			{
				f = f - floorf(f / (float)SECTORS) * (float)SECTORS;
				return f;
			}

			static float Sample2D(const float* tbl, int32 rows, float fr, float fa)
			{
				int32 r0 = clamp((int32)floorf(fr), 0, rows - 1);
				int32 r1 = clamp(r0 + 1, 0, rows - 1);
				float tr = clamp(fr - (float)r0, 0.0f, 1.0f);
				float wa = WrapSector(fa);
				int32 a0 = (int32)floorf(wa) % SECTORS;
				int32 a1 = (a0 + 1) % SECTORS;
				float ta = wa - floorf(wa);
				float v00 = tbl[r0 * SECTORS + a0];
				float v01 = tbl[r0 * SECTORS + a1];
				float v10 = tbl[r1 * SECTORS + a0];
				float v11 = tbl[r1 * SECTORS + a1];
				float v0 = v00 + (v01 - v00) * ta;
				float v1 = v10 + (v11 - v10) * ta;
				return v0 + (v1 - v0) * tr;
			}

			static float SectorOf(float theta)
			{
				float n = (theta + PI()) / (2.0f * PI());
				n = n - floorf(n);
				return n * (float)SECTORS - 0.5f;
			}

			float SampleProxy(float z, float theta) const
			{
				float dz = max(0.01f, zMax - zMin) / (float)SLICES;
				return Sample2D(&proxyR[0][0], SLICES, (z - zMin) / dz - 0.5f, SectorOf(theta));
			}

			float SampleSphere(float phi, float theta) const
			{
				float fb = clamp(phi, 0.0f, 0.5f * PI()) / (0.5f * PI()) * (float)BANDS - 0.5f;
				return Sample2D(&sphereR[0][0], BANDS, fb, SectorOf(theta));
			}

		public:
			void BuildFromHeadLocalPoints(const std::vector<Vec3>& pts)
			{
				valid = false;
				if (pts.size() < 16) return;
				Vec3 sum{ 0.0f, 0.0f, 0.0f };
				zMin = 1.0e9f;
				zMax = -1.0e9f;
				for (const auto& p : pts)
				{
					sum = sum + p;
					zMin = min(zMin, p.z);
					zMax = max(zMax, p.z);
				}
				Vec3 mean = sum * (1.0f / (float)pts.size());
				axisOrigin = mean;
				crownZ = zMax;
				widestZ = zMin + 0.55f * (zMax - zMin);
				craniumCentre = Vec3{ mean.x, mean.y, widestZ };

				memset(proxyR, 0, sizeof(proxyR));
				memset(sphereR, 0, sizeof(sphereR));
				const float dz = max(0.01f, zMax - zMin) / (float)SLICES;
				for (const auto& p : pts)
				{
					float dx = p.x - axisOrigin.x;
					float dy = p.y - axisOrigin.y;
					float r = hypotf(dx, dy);
					float theta = atan2f(dy, dx);
					int32 s = clamp((int32)floorf((p.z - zMin) / dz), 0, SLICES - 1);
					float n = (theta + PI()) / (2.0f * PI());
					n = n - floorf(n);
					int32 a = clamp((int32)floorf(n * (float)SECTORS), 0, SECTORS - 1);
					proxyR[s][a] = max(proxyR[s][a], r);

					Vec3 v = p - craniumCentre;
					if (v.z >= -0.01f)
					{
						float rho = Length(v);
						float phi = atan2f(max(0.0f, v.z), hypotf(v.x, v.y));
						int32 b = clamp((int32)floorf((phi / (0.5f * PI())) * (float)BANDS), 0, BANDS - 1);
						sphereR[b][a] = max(sphereR[b][a], rho);
					}
				}
				// Fill empty bins from neighbours
				for (int32 pass = 0; pass < 4; pass++)
				{
					for (int32 s = 0; s < SLICES; s++)
					{
						for (int32 a = 0; a < SECTORS; a++)
						{
							if (proxyR[s][a] < 1.0e-4f)
							{
								float nb = max(proxyR[s][(a + SECTORS - 1) % SECTORS], proxyR[s][(a + 1) % SECTORS]);
								if (s > 0) nb = max(nb, proxyR[s - 1][a]);
								if (s + 1 < SLICES) nb = max(nb, proxyR[s + 1][a]);
								proxyR[s][a] = nb;
							}
						}
					}
					for (int32 b = 0; b < BANDS; b++)
					{
						for (int32 a = 0; a < SECTORS; a++)
						{
							if (sphereR[b][a] < 1.0e-4f)
							{
								float nb = max(sphereR[b][(a + SECTORS - 1) % SECTORS], sphereR[b][(a + 1) % SECTORS]);
								if (b > 0) nb = max(nb, sphereR[b - 1][a]);
								if (b + 1 < BANDS) nb = max(nb, sphereR[b + 1][a]);
								sphereR[b][a] = nb;
							}
						}
					}
				}
				valid = true;
			}

			bool IsValid() const override { return valid; }
			Vec3 AxisOrigin() const override { return axisOrigin; }
			Vec3 CraniumCentre() const override { return craniumCentre; }
			Vec3 HeadFront() const override { return headFront; }
			float CrownZ() const override { return crownZ; }
			float WidestZ() const override { return widestZ; }
			Vec3 PartingUp() const override { return Vec3{ 0.0f, 0.0f, 1.0f }; }
			bool IsPartingPoint(cr_vec3) const override { return true; }
			float PartingLimit(cr_vec3) const override { return zMin; }
			bool UseSphere(cr_vec3 p) const override { return p.z >= craniumCentre.z; }

			void QueryProxy(cr_vec3 p, OUT float& outRadius, OUT float& outDrDz, OUT Vec3& outNormal) const override
			{
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : 0.0f;
				float dz = max(0.01f, zMax - zMin) / (float)SLICES;
				outRadius = SampleProxy(p.z, theta);
				float rUp = SampleProxy(p.z + dz, theta);
				float rDn = SampleProxy(p.z - dz, theta);
				outDrDz = (rUp - rDn) / max(1.0e-4f, 2.0f * dz);
				Vec3 rad = r > 1.0e-5f ? Vec3{ dx / r, dy / r, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
				float len = Length(rad - Vec3{ 0.0f, 0.0f, outDrDz });
				outNormal = len > 1.0e-5f ? (rad - Vec3{ 0.0f, 0.0f, outDrDz }) * (1.0f / len) : rad;
			}

			float HullExcess(cr_vec3 p) const override
			{
				if (!valid) return 0.0f;
				if (UseSphere(p))
				{
					Vec3 v = p - craniumCentre;
					float rho = Length(v);
					float phi = atan2f(v.z, hypotf(v.x, v.y));
					float theta = atan2f(v.y, v.x);
					return SampleSphere(phi, theta) - rho;
				}
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : 0.0f;
				return SampleProxy(p.z, theta) - r;
			}

			void PushOutside(Vec3& p, float clearance, OUT Vec3* outNormal, float hullShrink) const override
			{
				if (!valid)
				{
					if (outNormal) *outNormal = Vec3{ 0.0f, 0.0f, 1.0f };
					return;
				}
				if (UseSphere(p))
				{
					Vec3 v = p - craniumCentre;
					float rho = Length(v);
					Vec3 dirOut = rho > 1.0e-5f ? v * (1.0f / rho) : Vec3{ 0.0f, 0.0f, 1.0f };
					float phi = atan2f(v.z, hypotf(v.x, v.y));
					float theta = atan2f(v.y, v.x);
					float hull = max(0.0f, SampleSphere(phi, theta) - hullShrink);
					if (rho < hull + clearance) p = craniumCentre + dirOut * (hull + clearance);
					if (outNormal) *outNormal = dirOut;
					return;
				}
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : 0.0f;
				Vec3 rad = r > 1.0e-5f ? Vec3{ dx / r, dy / r, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
				float hull = max(0.0f, SampleProxy(p.z, theta) - hullShrink);
				if (r < hull + clearance)
				{
					p.x = axisOrigin.x + rad.x * (hull + clearance);
					p.y = axisOrigin.y + rad.y * (hull + clearance);
				}
				if (outNormal)
				{
					float pr = 0.0f, dr = 0.0f;
					QueryProxy(p, OUT pr, OUT dr, OUT *outNormal);
				}
			}

			bool RayPick(cr_vec3, cr_vec3, OUT Vec3&, OUT Vec3&) const override { return false; }

			void ProjectToScalp(Vec3& p, OUT Vec3& outNormal) const override
			{
				if (!valid)
				{
					outNormal = Vec3{ 0.0f, 0.0f, 1.0f };
					return;
				}
				if (UseSphere(p))
				{
					Vec3 v = p - craniumCentre;
					float rho = Length(v);
					Vec3 dirOut = rho > 1.0e-5f ? v * (1.0f / rho) : Vec3{ 0.0f, 0.0f, 1.0f };
					float phi = atan2f(v.z, hypotf(v.x, v.y));
					float theta = atan2f(v.y, v.x);
					float hull = SampleSphere(phi, theta);
					if (hull > 0.01f) p = craniumCentre + dirOut * hull;
					outNormal = dirOut;
					return;
				}
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : 0.0f;
				Vec3 rad = r > 1.0e-5f ? Vec3{ dx / r, dy / r, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
				float hull = SampleProxy(p.z, theta);
				if (hull > 0.01f)
				{
					p.x = axisOrigin.x + rad.x * hull;
					p.y = axisOrigin.y + rad.y * hull;
				}
				float pr = 0.0f, dr = 0.0f;
				QueryProxy(p, OUT pr, OUT dr, OUT outNormal);
			}
		};

		class HairStyleTextureCache final : public IHairStyleTextureCache
		{
			Platform& platform;
			struct Entry
			{
				HairCardSettings settings;
				IHairCardTextures* textures = nullptr;
			};
			std::vector<Entry> entries;
			AutoFree<IHairBraidTextures> braids;

		public:
			explicit HairStyleTextureCache(Platform& _platform) : platform(_platform), braids(CreateHairBraidTextures(_platform)) {}

			~HairStyleTextureCache()
			{
				for (auto& e : entries)
				{
					if (e.textures) e.textures->Free();
				}
				entries.clear();
			}

			void Free() override { delete this; }

			IHairBraidTextures& Braids() override { return *braids; }

			IHairCardTextures& GetOrCreate(const HairCardSettings& settings) override
			{
				for (auto& e : entries)
				{
					if (e.textures && SameCardSettings(e.settings, settings))
					{
						return *e.textures;
					}
				}
				IHairCardTextures* tex = CreateHairCardTextures(platform);
				tex->EnsureGenerated(settings);
				entries.push_back(Entry{ settings, tex });
				return *tex;
			}
		};

		bool ContainsIgnoreCase(cstr haystack, cstr needle)
		{
			if (!haystack || !needle || !*needle) return false;
			size_t nlen = strlen(needle);
			for (cstr p = haystack; *p; p++)
			{
				size_t i = 0;
				while (i < nlen && p[i])
				{
					char a = p[i];
					char b = needle[i];
					if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
					if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
					if (a != b) break;
					i++;
				}
				if (i == nlen) return true;
			}
			return false;
		}

		// Hair cards: a strand direction map, or alpha clipped and drawn from both sides
		bool DollSectionIsHair(const DollSettings& doll, cstr subModel, int32 index)
		{
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
				{
					const SectionSettings& s = doll.sections[i];
					return s.hairTangent.length() > 0 || (s.alphaClip && s.twoSided);
				}
			}
			return false;
		}

		bool DollSectionIsHidden(const DollSettings& doll, cstr subModel, int32 index)
		{
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
				{
					return doll.sections[i].hidden;
				}
			}
			return false;
		}

		cstr DollFoldHelpersOf(const DollSettings& doll, cstr subModel)
		{
			for (int32 i = 0; i < doll.skinFoldCount; i++)
			{
				if (EqI(doll.skinFolds[i].subModel.c_str(), subModel)) return doll.skinFolds[i].helperBones.c_str();
			}
			return "";
		}

		bool AppendageHasHairSection(const DollSettings& doll, cstr subModel)
		{
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				if (EqI(doll.sections[i].subModel.c_str(), subModel))
				{
					const SectionSettings& s = doll.sections[i];
					if (s.hairTangent.length() > 0 || (s.alphaClip && s.twoSided)) return true;
				}
			}
			return ContainsIgnoreCase(subModel, "hair");
		}

			// Groups the LOD 0 triangles of a hair appendage into UV islands: triangles are joined when they share an edge whose two ends match in position and UV.
			// Each island is one card of the atlas. Its UVs are then stretched onto the full 0..1 strip, keeping the authored direction, so low V stays the root.
			// Every other island has U mirrored, which cuts repetition when many cards share one atlas region. Only the caller's copy of the corners is changed.
			void RemapHairCardIslands(const DollSettings& doll, const Geometry::ILod& lod, cstr subName, Apparel::CoveredBodyCorner* corners, int32 cornerCount)
			{
				int32 triangleCount = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					triangleCount += (int32)lod.GetSection(s).GetTriangleArray().nElements;
				}
				if (triangleCount <= 0 || cornerCount < 3 * triangleCount) return;

				bool anyHairSection = false;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					if (DollSectionIsHair(doll, subName, s)) anyHairSection = true;
				}

				auto vertices = lod.GetVertexArray();

				struct CornerKey
				{
					int32 px = 0;
					int32 py = 0;
					int32 pz = 0;
					int32 u = 0;
					int32 v = 0;
				};
				struct EdgeRef
				{
					CornerKey a;
					CornerKey b;
					int32 triangle = 0;
				};

				auto quantize = [](float value, float scale) -> int32
				{
					return (int32)floorf(value * scale + 0.5f);
				};
				auto keyOf = [&](int32 index) -> CornerKey
				{
					CornerKey key;
					if (index < 0 || (size_t)index >= vertices.nElements) return key;
					const auto& src = vertices.data[index];
					key.px = quantize(src.position.x, 100000.0f);
					key.py = quantize(src.position.y, 100000.0f);
					key.pz = quantize(src.position.z, 100000.0f);
					key.u = quantize(src.uv.x, 100000.0f);
					key.v = quantize(src.uv.y, 100000.0f);
					return key;
				};
				auto lessKey = [](const CornerKey& a, const CornerKey& b) -> bool
				{
					if (a.px != b.px) return a.px < b.px;
					if (a.py != b.py) return a.py < b.py;
					if (a.pz != b.pz) return a.pz < b.pz;
					if (a.u != b.u) return a.u < b.u;
					return a.v < b.v;
				};
				auto sameKey = [](const CornerKey& a, const CornerKey& b) -> bool
				{
					return a.px == b.px && a.py == b.py && a.pz == b.pz && a.u == b.u && a.v == b.v;
				};

				std::vector<uint8> remapTriangle((size_t)triangleCount, 0);
				std::vector<int32> parent((size_t)triangleCount, 0);
				for (int32 t = 0; t < triangleCount; t++) parent[(size_t)t] = t;

				auto findRoot = [&](int32 x) -> int32
				{
					while (parent[(size_t)x] != x)
					{
						parent[(size_t)x] = parent[(size_t)parent[(size_t)x]];
						x = parent[(size_t)x];
					}
					return x;
				};

				std::vector<EdgeRef> edges;
				edges.reserve((size_t)triangleCount * 3);
				int32 triangleIndex = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					bool remap = !anyHairSection || DollSectionIsHair(doll, subName, s);
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++, triangleIndex++)
					{
						if (!remap) continue;
						remapTriangle[(size_t)triangleIndex] = 1;
						Geometry::Triangle tri = triangles.data[i];
						int32 idx[3] = { tri.A, tri.B, tri.C };
						for (int32 k = 0; k < 3; k++)
						{
							EdgeRef edge;
							edge.a = keyOf(idx[k]);
							edge.b = keyOf(idx[(k + 1) % 3]);
							if (lessKey(edge.b, edge.a)) std::swap(edge.a, edge.b);
							edge.triangle = triangleIndex;
							edges.push_back(edge);
						}
					}
				}

				std::sort(edges.begin(), edges.end(), [&](const EdgeRef& lhs, const EdgeRef& rhs)
				{
					if (!sameKey(lhs.a, rhs.a)) return lessKey(lhs.a, rhs.a);
					if (!sameKey(lhs.b, rhs.b)) return lessKey(lhs.b, rhs.b);
					return lhs.triangle < rhs.triangle;
				});

				for (size_t i = 1; i < edges.size(); i++)
				{
					if (sameKey(edges[i].a, edges[i - 1].a) && sameKey(edges[i].b, edges[i - 1].b))
					{
						int32 ra = findRoot(edges[i].triangle);
						int32 rb = findRoot(edges[i - 1].triangle);
						if (ra != rb) parent[(size_t)ra] = rb;
					}
				}

				std::vector<int32> islandOf((size_t)triangleCount, -1);
				std::vector<int32> islandRoot;
				for (int32 t = 0; t < triangleCount; t++)
				{
					if (!remapTriangle[(size_t)t]) continue;
					int32 root = findRoot(t);
					int32 island = -1;
					for (size_t k = 0; k < islandRoot.size(); k++)
					{
						if (islandRoot[k] == root) { island = (int32)k; break; }
					}
					if (island < 0)
					{
						island = (int32)islandRoot.size();
						islandRoot.push_back(root);
					}
					islandOf[(size_t)t] = island;
				}

				int32 islandCount = (int32)islandRoot.size();
				if (islandCount <= 0) return;

				std::vector<float> uMin((size_t)islandCount, 0.0f);
				std::vector<float> uMax((size_t)islandCount, 0.0f);
				std::vector<float> vMin((size_t)islandCount, 0.0f);
				std::vector<float> vMax((size_t)islandCount, 0.0f);
				std::vector<uint8> seen((size_t)islandCount, 0);
				for (int32 t = 0; t < triangleCount; t++)
				{
					int32 island = islandOf[(size_t)t];
					if (island < 0) continue;
					for (int32 k = 0; k < 3; k++)
					{
						Vec2 uv = corners[3 * t + k].uv;
						if (!seen[(size_t)island])
						{
							uMin[(size_t)island] = uMax[(size_t)island] = uv.x;
							vMin[(size_t)island] = vMax[(size_t)island] = uv.y;
							seen[(size_t)island] = 1;
						}
						else
						{
							uMin[(size_t)island] = min(uMin[(size_t)island], uv.x);
							uMax[(size_t)island] = max(uMax[(size_t)island], uv.x);
							vMin[(size_t)island] = min(vMin[(size_t)island], uv.y);
							vMax[(size_t)island] = max(vMax[(size_t)island], uv.y);
						}
					}
				}

				for (int32 t = 0; t < triangleCount; t++)
				{
					int32 island = islandOf[(size_t)t];
					if (island < 0) continue;
					float du = uMax[(size_t)island] - uMin[(size_t)island];
					float dv = vMax[(size_t)island] - vMin[(size_t)island];
					bool mirror = (island & 1) != 0;
					for (int32 k = 0; k < 3; k++)
					{
						Vec2& uv = corners[3 * t + k].uv;
						float u = du > 1.0e-6f ? (uv.x - uMin[(size_t)island]) / du : 0.5f;
						float v = dv > 1.0e-6f ? (uv.y - vMin[(size_t)island]) / dv : 0.5f;
						u = clamp(u, 0.0f, 1.0f);
						v = clamp(v, 0.0f, 1.0f);
						if (mirror) u = 1.0f - u;
						uv.x = u;
						uv.y = v;
					}
				}
			}

			// Builds a skinned copy of one hair appendage with the generated hair card textures attached.
			// srcEntity is the appendage whose current skinned sub model is copied, so a morph already applied to the doll is included
			bool BuildAppliedHairMeshShared(Platform& platform, const DollSettings& doll, ROID srcEntity, cstr subName, IdDollModel dollModelId, cr_m4x4 model, IHairCardTextures& textures, cstr meshName, OUT ROID& ioEntityId)
			{
				ioEntityId = ROID();
				if (!srcEntity || !subName || !meshName) return false;

				auto skeleton = API::ForISkeletonComponent::Get(srcEntity);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				if (!subModel || subModel->GetLODCount() <= 0) return false;

				const Geometry::ILod& lod = subModel->Lod(0);
				int32 triangleCount = 0;
				int32 cornerCapacity = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					int32 n = (int32)lod.GetSection(s).GetTriangleArray().nElements;
					triangleCount += n;
					cornerCapacity += 3 * n;
				}
				if (triangleCount <= 0) return false;

				std::vector<uint8> covered((size_t)triangleCount, 0);
				std::vector<Apparel::CoveredBodyCorner> corners((size_t)cornerCapacity);
				int32 cornerCount = Apparel::BuildCoveredBodySkin(*subModel, DollFoldHelpersOf(doll, subName), subName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered.data(), triangleCount, corners.data(), cornerCapacity);
				RemapHairCardIslands(doll, lod, subName, corners.data(), cornerCount);

				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName));
				for (int32 i = 0; i + 2 < cornerCount; i += 3)
				{
					ObjectVertex v[3];
					Graphics::BoneWeights w[3];
					for (int32 k = 0; k < 3; k++)
					{
						const Apparel::CoveredBodyCorner& c = corners[(size_t)(i + k)];
						v[k] = ObjectVertex{};
						v[k].position = c.position;
						v[k].normal = c.normal;
						v[k].uv = c.uv;
						v[k].material = MaterialVertexData::Untextured(c.colour, c.gloss);
						for (int32 b = 0; b < Apparel::CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; b++)
						{
							w[k].index[b] = c.boneWeights.index[b];
							w[k].weight[b] = c.boneWeights.weight[b];
						}
					}
					mb.AddTriangle(v[0], v[1], v[2]);
					mb.AddBoneWeights(w[0], w[1], w[2]);
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(meshName), true);
				mb.SetSpecialAmbientShader(to_fstring(meshName), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

				ID_SYS_MESH meshId;
				AABB bounds;
				if (!mb.TryGetByName(meshName, OUT meshId, OUT bounds)) return false;

				int32 sectionCount = lod.GetSectionCount();
				std::vector<RAL::RALMeshSection> sections((size_t)sectionCount);
				for (int32 s = 0; s < sectionCount; s++)
				{
					RAL::RALMeshSection& section = sections[(size_t)s];
					Texturing::SectionVertexRange range = Texturing::GetSectionVertexRange(lod, s);
					section.firstVertex = (uint32)range.firstVertex;
					section.vertexCount = (uint32)range.vertexCount;
					section.isHidden = DollSectionIsHidden(doll, subName, s);
					section.colour = textures.ColourTexture();
					section.hairPalette = textures.PaletteTexture();
					section.normal = textures.NormalTexture();
					section.srmf = textures.SrmfTexture();
					section.hairTangent = textures.TangentTexture();
					section.isAlphaClipped = true;
					section.isTwoSided = true;
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
				}
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());

				ROID id = platform.world.ECS.NewROID();
				auto created = API::ForIBodyComponent::Add(id);
				created->SetModelMatrix(model);
				created->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
				created->SetMeshByName(to_fstring(meshName));
				platform.world.dollHouse.BindSkinnedBody(id, dollModelId, to_fstring(subName));
				if (auto body = API::ForIBodyComponent::Get(id))
				{
					body->SetMesh(meshId);
				}
				ioEntityId = id;
				return true;
			}
	}

	bool BuildAppliedHairCardMesh(Platform& platform, const DollSettings& doll, Components::ROID srcEntity, cstr subName, Dolls::IdDollModel dollModelId, cr_m4x4 model, IHairCardTextures& textures, cstr meshName, OUT Components::ROID& ioEntityId)
	{
		return BuildAppliedHairMeshShared(platform, doll, srcEntity, subName, dollModelId, model, textures, meshName, OUT ioEntityId);
	}

	int32 CollectAppliedHairAppendages(const DollSettings& doll, OUT int32* outIndices, int32 capacity)
	{
		if (!outIndices || capacity <= 0) return 0;
		int32 count = 0;
		int32 headAppendage = -1;
		for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
		{
			if (doll.face.length() > 0 && EqI(doll.face.c_str(), doll.appendages[i].c_str()))
			{
				headAppendage = i;
			}
			else if (AppendageHasHairSection(doll, doll.appendages[i].c_str()) && count < capacity)
			{
				outIndices[count++] = i;
			}
		}

		// If no appendage was identified as hair, the editor treats every appendage other than the head as hair cards
		if (count == 0)
		{
			for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES && count < capacity; i++)
			{
				if (i != headAppendage) outIndices[count++] = i;
			}
		}
		return count;
	}


	bool SaveEditableHairStyleSEXML(
		Platform& platform,
		cstr name,
		const HairStyleEditableData& data,
		OUT char* errBuf,
		size_t errCap)
	{
		try
		{
			EnsureDir(platform, "!animatrix");
			EnsureDir(platform, HAIRSTYLE_DIR_PING);
			char stem[96] = {};
			SanitizeStem(name, OUT stem, sizeof(stem));
			char pingPath[256] = {};
			SafeFormat(pingPath, "%s/%s%s", HAIRSTYLE_DIR_PING, stem, HAIRSTYLE_SEXML_EXT);
			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);

			OS::SaveSXMLBySysPath(sysPath, false, [&data](ISEXMLBuilder& b)
			{
				b.AddDirective("HairStyle");
				b.AddAtomicAttribute("Version", 1);

				b.AddDirective("CardTexture");
				b.AddAtomicAttribute("StrandCount", data.cardSettings.strandCount);
				AppendFloat(b, "HairLength", data.cardSettings.hairLength);
				AppendFloat(b, "TangleChance", data.cardSettings.tangleChance);
				AppendFloat(b, "TangleAmount", data.cardSettings.tangleAmount);
				b.AddAtomicAttribute("Seed", data.cardSettings.seed);
				AppendColour(b, "RootColour", data.cardSettings.rootColour);
				AppendColour(b, "TipColour", data.cardSettings.tipColour);
				AppendColour(b, "VariationColour", data.cardSettings.variationColour);
				b.CloseDirective();

				for (const auto& part : data.partings)
				{
					b.AddDirective("Parting");
					if (part.mirrored) b.AddAtomicAttribute("Mirrored", "true");
					for (const auto& pt : part.controlPts)
					{
						AppendVec3(b, "Control", pt);
					}
					for (int32 s = 0; s < 2; s++)
					{
						const auto& side = part.sides[s];
						b.AddDirective("Side");
						b.AddAtomicAttribute("Index", s);
						b.AddAtomicAttribute("Generated", part.sideGenerated[s] ? "true" : "false");
						b.AddAtomicAttribute("CardsPerLayer", side.cardsPerLayer);
						b.AddAtomicAttribute("LayerCount", side.layerCount);
						AppendFloat(b, "LayerSpacing", side.layerSpacing);
						AppendFloat(b, "FanAngleDeg", side.fanAngleDeg);
						AppendFloat(b, "Length", side.length);
						AppendFloat(b, "TipWidth", side.tipWidth);
						b.AddAtomicAttribute("LateralLevel", side.lateralLevel);
						b.AddAtomicAttribute("CurlLevel", side.curlLevel);
						b.AddAtomicAttribute("Seed", side.seed);
						AppendFloat(b, "Gather", side.gather);
						AppendFloat(b, "FlowRootU", part.flowRootU[s]);
						for (const auto& fp : part.flowControlPts[s])
						{
							AppendVec3(b, "FlowPt", fp);
						}
						b.CloseDirective();
					}
					b.CloseDirective();
				}

				for (const auto& card : data.manualCards)
				{
					b.AddDirective("ManualCard");
					AppendFloat(b, "Length", card.length);
					AppendFloat(b, "TipWidth", card.tipWidth);
					b.AddAtomicAttribute("LateralLevel", card.lateralLevel);
					b.AddAtomicAttribute("LateralSeed", (int32)card.lateralSeed);
					b.AddAtomicAttribute("CurlLevel", card.curlLevel);
					b.AddAtomicAttribute("CurlSeed", (int32)card.curlSeed);
					AppendVec3(b, "RootPos", card.rootPos);
					AppendVec3(b, "RootNormal", card.rootNormal);
					b.CloseDirective();
				}

				for (const auto& bun : data.buns)
				{
					b.AddDirective("Bun");
					WriteBunSettingsAttributes(b, bun.settings);
					AppendVec3(b, "AttachPos", bun.attachPos);
					AppendVec3(b, "AttachNormal", bun.attachNormal);
					b.CloseDirective();
				}

				b.CloseDirective();
			});
			return true;
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "%s", ex.Message());
			return false;
		}
	}

	bool LoadEditableHairStyleSEXML(
		Platform& platform,
		cstr fileName,
		OUT HairStyleEditableData& outData,
		OUT char* errBuf,
		size_t errCap)
	{
		try
		{
			outData = HairStyleEditableData{};
			if (!fileName || !*fileName)
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No hairstyle selected");
				return false;
			}
			char pingPath[256] = {};
			SafeFormat(pingPath, "%s/%s", HAIRSTYLE_DIR_PING, fileName);
			HairSEXMLResource resource;
			if (!resource.TryLoad(platform, pingPath))
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Hairstyle file not found: %s", fileName);
				return false;
			}

			bool found = false;
			const std::vector<char> sexmlText = resource.Text();
			OS::ParseSXMLFromString(pingPath, sexmlText.data(), [&outData, &found](const ISEXMLDirectiveList& top)
			{
				for (size_t i = 0; i < top.NumberOfDirectives(); i++)
				{
					auto& root = top[i];
					if (!EqI(root.FQName(), "HairStyle")) continue;
					found = true;

					for (size_t c = 0; c < root.NumberOfChildren(); c++)
					{
						auto& d = root.GetChild(c);
						cstr fq = d.FQName();
						if (EqI(fq, "CardTexture"))
						{
							outData.cardSettings.strandCount = clamp(ParseInt(d, "StrandCount", outData.cardSettings.strandCount), 20, 256);
							outData.cardSettings.hairLength = clamp(ParseFloat(d, "HairLength", outData.cardSettings.hairLength), 0.1f, 1.0f);
							outData.cardSettings.tangleChance = clamp(ParseFloat(d, "TangleChance", outData.cardSettings.tangleChance), 0.0f, 1.0f);
							outData.cardSettings.tangleAmount = clamp(ParseFloat(d, "TangleAmount", outData.cardSettings.tangleAmount), 0.0f, 1.0f);
							outData.cardSettings.seed = clamp(ParseInt(d, "Seed", outData.cardSettings.seed), 1, 999);
							for (size_t k = 0; k < d.NumberOfChildren(); k++)
							{
								auto& ch = d.GetChild(k);
								if (EqI(ch.FQName(), "RootColour")) outData.cardSettings.rootColour = ParseColourDirective(ch, outData.cardSettings.rootColour);
								else if (EqI(ch.FQName(), "TipColour")) outData.cardSettings.tipColour = ParseColourDirective(ch, outData.cardSettings.tipColour);
								else if (EqI(ch.FQName(), "VariationColour")) outData.cardSettings.variationColour = ParseColourDirective(ch, outData.cardSettings.variationColour);
							}
						}
						else if (EqI(fq, "Parting"))
						{
							HairStylePartingRecord part{};
							part.mirrored = ParseBool(d, "Mirrored", false);
							for (size_t k = 0; k < d.NumberOfChildren(); k++)
							{
								auto& ch = d.GetChild(k);
								if (EqI(ch.FQName(), "Control"))
								{
									part.controlPts.push_back(ParseVec3Directive(ch, Vec3{ 0.0f, 0.0f, 0.0f }));
								}
								else if (EqI(ch.FQName(), "Side"))
								{
									int32 sIdx = clamp(ParseInt(ch, "Index", 0), 0, 1);
									part.sideGenerated[sIdx] = ParseBool(ch, "Generated", false);
									auto& side = part.sides[sIdx];
									side.cardsPerLayer = ParseInt(ch, "CardsPerLayer", side.cardsPerLayer);
									side.layerCount = ParseInt(ch, "LayerCount", side.layerCount);
									side.layerSpacing = ParseFloat(ch, "LayerSpacing", side.layerSpacing);
									side.fanAngleDeg = ParseFloat(ch, "FanAngleDeg", side.fanAngleDeg);
									side.length = ParseFloat(ch, "Length", side.length);
									side.tipWidth = ParseFloat(ch, "TipWidth", side.tipWidth);
									side.lateralLevel = ParseInt(ch, "LateralLevel", side.lateralLevel);
									side.curlLevel = ParseInt(ch, "CurlLevel", side.curlLevel);
									side.seed = ParseInt(ch, "Seed", side.seed);
									side.gather = ParseFloat(ch, "Gather", side.gather);
									part.flowRootU[sIdx] = clamp(ParseFloat(ch, "FlowRootU", 0.5f), 0.0f, 1.0f);
									for (size_t fk = 0; fk < ch.NumberOfChildren(); fk++)
									{
										auto& fc = ch.GetChild(fk);
										if (EqI(fc.FQName(), "FlowPt"))
										{
											part.flowControlPts[sIdx].push_back(ParseVec3Directive(fc, Vec3{ 0.0f, 0.0f, 0.0f }));
										}
									}
								}
							}
							if (part.controlPts.size() >= 2)
							{
								outData.partings.push_back(std::move(part));
							}
						}
						else if (EqI(fq, "ManualCard"))
						{
							HairStyleManualCardRecord card{};
							card.length = ParseFloat(d, "Length", card.length);
							card.tipWidth = ParseFloat(d, "TipWidth", card.tipWidth);
							card.lateralLevel = ParseInt(d, "LateralLevel", card.lateralLevel);
							card.lateralSeed = (uint32)max(1, ParseInt(d, "LateralSeed", (int32)card.lateralSeed));
							card.curlLevel = ParseInt(d, "CurlLevel", card.curlLevel);
							card.curlSeed = (uint32)max(1, ParseInt(d, "CurlSeed", (int32)card.curlSeed));
							for (size_t k = 0; k < d.NumberOfChildren(); k++)
							{
								auto& ch = d.GetChild(k);
								if (EqI(ch.FQName(), "RootPos")) card.rootPos = ParseVec3Directive(ch, card.rootPos);
								else if (EqI(ch.FQName(), "RootNormal")) card.rootNormal = ParseVec3Directive(ch, card.rootNormal);
							}
							outData.manualCards.push_back(card);
						}
						else if (EqI(fq, "Bun"))
						{
							HairStyleBunRecord bun{};
							ReadBunSettingsAttributes(d, OUT bun.settings);
							for (size_t k = 0; k < d.NumberOfChildren(); k++)
							{
								auto& ch = d.GetChild(k);
								if (EqI(ch.FQName(), "AttachPos")) bun.attachPos = ParseVec3Directive(ch, bun.attachPos);
								else if (EqI(ch.FQName(), "AttachNormal")) bun.attachNormal = ParseVec3Directive(ch, bun.attachNormal);
							}
							outData.buns.push_back(bun);
						}
					}
					break;
				}
			});
			if (!found)
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No (HairStyle ...) directive in %s", fileName);
				return false;
			}
			return true;
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "%s", ex.Message());
			return false;
		}
	}

	bool SaveBakedHairStyleModel(
		Platform& platform,
		cstr name,
		const HairCardSettings& cardSettings,
		const std::vector<Graphics::ObjectVertex>& headLocalVerts,
		const std::vector<HairBunVertexRange>& bunRanges,
		OUT char* errBuf,
		size_t errCap)
	{
		if (headLocalVerts.size() < 3)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No generated hair geometry to bake");
			return false;
		}
		EnsureDir(platform, "!animatrix");
		EnsureDir(platform, HAIRSTYLE_DIR_PING);
		char stem[96] = {};
		SanitizeStem(name, OUT stem, sizeof(stem));
		char pingPath[256] = {};
		SafeFormat(pingPath, "%s/%s%s", HAIRSTYLE_DIR_PING, stem, HAIRSTYLE_MODEL_EXT);
		WideFilePath sysPath;
		platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);

		HairModelHeader hdr{};
		hdr.magic = HAIRMODEL_MAGIC;
		hdr.version = HAIRMODEL_VERSION;
		hdr.strandCount = cardSettings.strandCount;
		hdr.hairLength = cardSettings.hairLength;
		hdr.tangleChance = cardSettings.tangleChance;
		hdr.tangleAmount = cardSettings.tangleAmount;
		hdr.seed = cardSettings.seed;
		hdr.rootColour = PackRGBA(cardSettings.rootColour);
		hdr.tipColour = PackRGBA(cardSettings.tipColour);
		hdr.variationColour = PackRGBA(cardSettings.variationColour);
		hdr.vertexCount = (uint32)headLocalVerts.size();

		std::vector<HairModelVertex> packed(headLocalVerts.size());
		for (size_t i = 0; i < headLocalVerts.size(); i++)
		{
			const auto& v = headLocalVerts[i];
			packed[i] = HairModelVertex{ v.position.x, v.position.y, v.position.z, v.normal.x, v.normal.y, v.normal.z, v.uv.x, v.uv.y };
		}

		const size_t vertexBytes = packed.size() * sizeof(HairModelVertex);
		std::vector<uint8> bytes(sizeof(hdr) + vertexBytes);
		memcpy(bytes.data(), &hdr, sizeof(hdr));
		memcpy(bytes.data() + sizeof(hdr), packed.data(), vertexBytes);

		// Bun ranges follow the vertices, so each bun is drawn with its braid texture. Older builds read only the vertices and ignore this tail
		if (!bunRanges.empty())
		{
			HairModelBunTail tail{};
			tail.rangeCount = (uint32)bunRanges.size();
			size_t at = bytes.size();
			bytes.resize(at + sizeof(tail) + bunRanges.size() * sizeof(HairBunVertexRange));
			memcpy(bytes.data() + at, &tail, sizeof(tail));
			memcpy(bytes.data() + at + sizeof(tail), bunRanges.data(), bunRanges.size() * sizeof(HairBunVertexRange));
		}
		try
		{
			IO::SaveBinaryFile(sysPath, bytes.data(), bytes.size());
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Write failed for %s: %s", pingPath, ex.Message());
			return false;
		}
		return true;
	}

	bool LoadBakedHairStyleModel(
		Platform& platform,
		cstr fileName,
		OUT HairCardSettings& outCardSettings,
		OUT std::vector<Graphics::ObjectVertex>& outHeadLocalVerts,
		OUT std::vector<HairBunVertexRange>& outBunRanges,
		OUT char* errBuf,
		size_t errCap)
	{
		outHeadLocalVerts.clear();
		outBunRanges.clear();
		if (!fileName || !*fileName)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No hairstyle model selected");
			return false;
		}
		char pingPath[256] = {};
		SafeFormat(pingPath, "%s/%s", HAIRSTYLE_DIR_PING, fileName);
		AutoFree<IExpandingBuffer> loader = CreateExpandingBuffer(64 * 1024);
		try
		{
			platform.os.installation.LoadResource(pingPath, *loader, 0);
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Could not read hairstyle model %s: %s", fileName, ex.Message());
			return false;
		}

		HairModelHeader hdr{};
		bool ok = loader->Length() >= sizeof(hdr);
		if (ok) memcpy(&hdr, loader->GetData(), sizeof(hdr));
		if (!ok || hdr.magic != HAIRMODEL_MAGIC || hdr.version != HAIRMODEL_VERSION || hdr.vertexCount < 3 || hdr.vertexCount > 2000000u)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Invalid or unsupported hairmodel file: %s", fileName);
			return false;
		}

		outCardSettings.strandCount = clamp(hdr.strandCount, 20, 256);
		outCardSettings.hairLength = clamp(hdr.hairLength, 0.1f, 1.0f);
		outCardSettings.tangleChance = clamp(hdr.tangleChance, 0.0f, 1.0f);
		outCardSettings.tangleAmount = clamp(hdr.tangleAmount, 0.0f, 1.0f);
		outCardSettings.seed = clamp(hdr.seed, 1, 999);
		outCardSettings.rootColour = UnpackRGBA(hdr.rootColour);
		outCardSettings.tipColour = UnpackRGBA(hdr.tipColour);
		outCardSettings.variationColour = UnpackRGBA(hdr.variationColour);

		const size_t vertexBytes = (size_t)hdr.vertexCount * sizeof(HairModelVertex);
		std::vector<HairModelVertex> packed((size_t)hdr.vertexCount);
		ok = loader->Length() - sizeof(hdr) >= vertexBytes;
		if (ok) memcpy(packed.data(), loader->GetData() + sizeof(hdr), vertexBytes);
		if (!ok)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Truncated hairmodel file: %s", fileName);
			return false;
		}

		const auto mat = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);
		outHeadLocalVerts.resize(packed.size());
		for (size_t i = 0; i < packed.size(); i++)
		{
			const auto& pv = packed[i];
			ObjectVertex ov{};
			ov.position = Vec3{ pv.px, pv.py, pv.pz };
			ov.normal = Vec3{ pv.nx, pv.ny, pv.nz };
			ov.uv = Vec2{ pv.u, pv.v };
			ov.material = mat;
			outHeadLocalVerts[i] = ov;
		}

		const size_t tailAt = sizeof(hdr) + vertexBytes;
		if (loader->Length() >= tailAt + sizeof(HairModelBunTail))
		{
			HairModelBunTail tail{};
			memcpy(&tail, loader->GetData() + tailAt, sizeof(tail));
			const size_t available = loader->Length() - (tailAt + sizeof(tail));
			const size_t newRangeBytes = (size_t)tail.rangeCount * sizeof(HairBunVertexRange);
			const size_t oldRangeBytes = (size_t)tail.rangeCount * (sizeof(uint32) * 2 + sizeof(float));
			const bool oldRanges = tail.rangeCount > 0 && available >= oldRangeBytes && available < newRangeBytes;
			const size_t rangeBytes = oldRanges ? oldRangeBytes : newRangeBytes;
			if (tail.magic == HAIRMODEL_BUN_TAIL_MAGIC && tail.rangeCount <= 4096u && available >= rangeBytes)
			{
				outBunRanges.resize(tail.rangeCount);
				if (oldRanges)
				{
					const uint8* src = loader->GetData() + tailAt + sizeof(tail);
					for (uint32 i = 0; i < tail.rangeCount; i++)
					{
						HairBunVertexRange range{};
						memcpy(&range.firstVertex, src + i * 12, sizeof(uint32));
						memcpy(&range.vertexCount, src + i * 12 + 4, sizeof(uint32));
						memcpy(&range.depthStrength, src + i * 12 + 8, sizeof(float));
						range.shape = 0;
						outBunRanges[i] = range;
					}
				}
				else if (rangeBytes > 0) memcpy(outBunRanges.data(), loader->GetData() + tailAt + sizeof(tail), rangeBytes);
				for (auto& range : outBunRanges)
				{
					if (range.firstVertex > outHeadLocalVerts.size() || range.vertexCount > outHeadLocalVerts.size() - range.firstVertex) { outBunRanges.clear(); break; }
				}
			}
		}
		return true;
	}

	bool IsBakedHairStyleFileName(cstr fileName)
	{
		if (!fileName) return false;
		size_t n = strlen(fileName);
		size_t ext = strlen(HAIRSTYLE_MODEL_EXT);
		return n > ext && EqI(fileName + (n - ext), HAIRSTYLE_MODEL_EXT);
	}

	void ListSavedHairStyles(Platform& platform, OUT std::vector<SavedHairStyleEntry>& outEntries)
	{
		outEntries.clear();
		HairResourceListing listing(platform, HAIRSTYLE_DIR_PING);
		platform.plumbing.utilities.EnumerateFiles(listing, HAIRSTYLE_DIR_PING);
		for (const auto& file : listing.names)
		{
			char name[256] = {};
			size_t w = 0;
			for (cstr p = file.c_str(); *p && w + 1 < sizeof(name); ++p)
			{
				name[w++] = ((unsigned char)*p < 128) ? *p : '_';
			}
			name[w] = 0;
			const size_t sLen = strlen(HAIRSTYLE_SEXML_EXT);
			const size_t mLen = strlen(HAIRSTYLE_MODEL_EXT);
			if (w > sLen && EqI(name + (w - sLen), HAIRSTYLE_SEXML_EXT))
			{
				SavedHairStyleEntry e;
				e.fileName = name;
				e.isBaked = false;
				outEntries.push_back(std::move(e));
			}
			else if (w > mLen && EqI(name + (w - mLen), HAIRSTYLE_MODEL_EXT))
			{
				SavedHairStyleEntry e;
				e.fileName = name;
				e.isBaked = true;
				outEntries.push_back(std::move(e));
			}
		}

		std::sort(outEntries.begin(), outEntries.end(), [](const SavedHairStyleEntry& a, const SavedHairStyleEntry& b)
		{
			return strcmp(a.fileName.c_str(), b.fileName.c_str()) < 0;
		});
	}

	IHairStyleTextureCache* CreateHairStyleTextureCache(Platform& platform)
	{
		return new HairStyleTextureCache(platform);
	}

	// Splits a hairstyle mesh into sections: the hair cards keep the card strip maps, and each bun range gets its braid maps.
	// Every section shares the card palette, so buns take the hair colours
	void AppendHairStyleSections(Platform& platform, IHairCardTextures& textures, IHairBraidTextures& braids, uint32 vertexCount, const std::vector<HairBunVertexRange>& bunRanges, OUT std::vector<RAL::RALMeshSection>& outSections)
	{
		outSections.clear();
		auto shader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
		auto addCards = [&](uint32 first, uint32 count)
		{
			if (count == 0) return;
			RAL::RALMeshSection section{};
			section.firstVertex = first;
			section.vertexCount = count;
			section.colour = textures.ColourTexture();
			section.hairPalette = textures.PaletteTexture();
			section.normal = textures.NormalTexture();
			section.srmf = textures.SrmfTexture();
			section.hairTangent = textures.TangentTexture();
			section.psAmbientShader = shader;
			section.isTwoSided = true;
			section.isAlphaClipped = true;
			outSections.push_back(section);
		};
		std::vector<HairBunVertexRange> sorted = bunRanges;
		std::sort(sorted.begin(), sorted.end(), [](const HairBunVertexRange& a, const HairBunVertexRange& b) { return a.firstVertex < b.firstVertex; });
		uint32 cursor = 0;
		for (const auto& range : sorted)
		{
			if (range.firstVertex < cursor || range.firstVertex + range.vertexCount > vertexCount) continue;
			addCards(cursor, range.firstVertex - cursor);
			RAL::RALMeshSection section{};
			section.firstVertex = range.firstVertex;
			section.vertexCount = range.vertexCount;
			braids.GetMaps(range.depthStrength, range.shape == 1, OUT section.colour, OUT section.normal, OUT section.srmf, OUT section.hairTangent);
			section.hairPalette = textures.PaletteTexture();
			section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.braid.ps");
			section.isTwoSided = true;
			section.isAlphaClipped = true;
			outSections.push_back(section);
			cursor = range.firstVertex + range.vertexCount;
		}
		addCards(cursor, vertexCount - cursor);
	}

	bool BuildHairStyleMeshForHead(
		Platform& platform,
		IHairStyleTextureCache& texCache,
		cstr fileName,
		cstr meshName,
		const std::vector<Vec3>& fighterHeadLocalPoints,
		const HairMirrorPlane& mirrorPlane,
		OUT ROID& ioEntityId,
		OUT char* errBuf,
		size_t errCap)
	{
		HairCardSettings cardSettings{};
		std::vector<ObjectVertex> verts;
		std::vector<HairBunVertexRange> bunRanges;
		if (IsBakedHairStyleFileName(fileName))
		{
			if (!LoadBakedHairStyleModel(platform, fileName, OUT cardSettings, OUT verts, OUT bunRanges, errBuf, errCap))
			{
				return false;
			}
		}
		else
		{
			HairStyleEditableData data{};
			if (!LoadEditableHairStyleSEXML(platform, fileName, OUT data, errBuf, errCap))
			{
				return false;
			}
			cardSettings = data.cardSettings;
			SimpleHeadSurface surface;
			surface.BuildFromHeadLocalPoints(fighterHeadLocalPoints);
			for (size_t i = 0; i < data.partings.size(); i++)
			{
				const auto& part = data.partings[i];
				for (int32 s = 0; s < 2; s++)
				{
					if (part.sideGenerated[s])
					{
						EmitHairPartingSideVertices(surface, part, (int32)i, s, part.mirrored ? &mirrorPlane : nullptr, OUT verts);
					}
				}
			}
			for (const auto& card : data.manualCards)
			{
				EmitManualHairCardVertices(surface, card, OUT verts);
			}
			for (const auto& bun : data.buns)
			{
				Vec3 bunAxis = HairBunSkullAxis(surface, bun.attachPos, bun.settings.ringRadius + bun.settings.tubeRadius, bun.attachNormal);
				Vec3 bunPos = HairBunSeatedPos(surface, bun.attachPos, bunAxis, bun.settings);
				HairBunVertexRange range{};
				range.firstVertex = (uint32)verts.size();
				EmitHairBunVertices(bunPos, bunAxis, bun.settings, &texCache.Braids(), OUT verts);
				range.vertexCount = (uint32)verts.size() - range.firstVertex;
				range.depthStrength = bun.settings.depthStrength;
				range.shape = bun.settings.shape;
				if (range.vertexCount > 0) bunRanges.push_back(range);
			}
		}

		if (verts.size() < 3)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Hairstyle '%s' has no generated geometry", fileName);
			return false;
		}

		IHairCardTextures& textures = texCache.GetOrCreate(cardSettings);
		auto& mb = platform.graphics.meshes;
		mb.Begin(to_fstring(meshName));
		for (size_t i = 0; i + 2 < verts.size(); i += 3)
		{
			mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
		}
		mb.End(false, false);

		ID_SYS_MESH meshId;
		AABB bounds{};
		if (!mb.TryGetByName(meshName, OUT meshId, OUT bounds))
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Could not register mesh %s", meshName);
			return false;
		}

		mb.SetShadowCasting(to_fstring(meshName), true);
		std::vector<RAL::RALMeshSection> sections;
		AppendHairStyleSections(platform, textures, texCache.Braids(), (uint32)verts.size(), bunRanges, OUT sections);
		platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());
		std::vector<float> boundDepths;
		for (const auto& range : bunRanges) boundDepths.push_back(range.depthStrength);
		texCache.Braids().SetCombinedMeshDepths(meshName, boundDepths);

		if (!ioEntityId || !platform.world.ECS.IsActive(ioEntityId))
		{
			ioEntityId = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(ioEntityId);
			body->SetMesh(meshId);
			body->SetModelMatrix(Matrix4x4::Identity());
			body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
			body->SetTransparency(0.0f);
		}
		else if (auto body = API::ForIBodyComponent::Get(ioEntityId))
		{
			body->SetMesh(meshId);
			body->SetTransparency(0.0f);
		}
		return true;
	}

	bool BuildHairStyleMeshFromEditable(
		Platform& platform,
		IHairStyleTextureCache& texCache,
		const HairStyleEditableData& data,
		cstr meshName,
		const std::vector<Vec3>& fighterHeadLocalPoints,
		const HairMirrorPlane& mirrorPlane,
		OUT ROID& ioEntityId,
		OUT char* errBuf,
		size_t errCap)
	{
		HairCardSettings cardSettings = data.cardSettings;
		std::vector<ObjectVertex> verts;
		std::vector<HairBunVertexRange> bunRanges;
		SimpleHeadSurface surface;
		surface.BuildFromHeadLocalPoints(fighterHeadLocalPoints);
		for (size_t i = 0; i < data.partings.size(); i++)
		{
			const auto& part = data.partings[i];
			for (int32 s = 0; s < 2; s++)
			{
				if (part.sideGenerated[s])
				{
					EmitHairPartingSideVertices(surface, part, (int32)i, s, part.mirrored ? &mirrorPlane : nullptr, OUT verts);
				}
			}
		}
		for (const auto& card : data.manualCards)
		{
			EmitManualHairCardVertices(surface, card, OUT verts);
		}
		for (const auto& bun : data.buns)
		{
			Vec3 bunAxis = HairBunSkullAxis(surface, bun.attachPos, bun.settings.ringRadius + bun.settings.tubeRadius, bun.attachNormal);
			Vec3 bunPos = HairBunSeatedPos(surface, bun.attachPos, bunAxis, bun.settings);
			HairBunVertexRange range{};
			range.firstVertex = (uint32)verts.size();
			EmitHairBunVertices(bunPos, bunAxis, bun.settings, &texCache.Braids(), OUT verts);
			range.vertexCount = (uint32)verts.size() - range.firstVertex;
			range.depthStrength = bun.settings.depthStrength;
			range.shape = bun.settings.shape;
			if (range.vertexCount > 0) bunRanges.push_back(range);
		}

		if (verts.size() < 3)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "The hair editor's current hair has no generated geometry");
			return false;
		}

		IHairCardTextures& textures = texCache.GetOrCreate(cardSettings);
		auto& mb = platform.graphics.meshes;
		mb.Begin(to_fstring(meshName));
		for (size_t i = 0; i + 2 < verts.size(); i += 3)
		{
			mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
		}
		mb.End(false, false);

		ID_SYS_MESH meshId;
		AABB bounds{};
		if (!mb.TryGetByName(meshName, OUT meshId, OUT bounds))
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Could not register mesh %s", meshName);
			return false;
		}

		mb.SetShadowCasting(to_fstring(meshName), true);
		std::vector<RAL::RALMeshSection> sections;
		AppendHairStyleSections(platform, textures, texCache.Braids(), (uint32)verts.size(), bunRanges, OUT sections);
		platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());
		std::vector<float> boundDepths;
		for (const auto& range : bunRanges) boundDepths.push_back(range.depthStrength);
		texCache.Braids().SetCombinedMeshDepths(meshName, boundDepths);

		if (!ioEntityId || !platform.world.ECS.IsActive(ioEntityId))
		{
			ioEntityId = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(ioEntityId);
			body->SetMesh(meshId);
			body->SetModelMatrix(Matrix4x4::Identity());
			body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
			body->SetTransparency(0.0f);
		}
		else if (auto body = API::ForIBodyComponent::Get(ioEntityId))
		{
			body->SetMesh(meshId);
			body->SetTransparency(0.0f);
		}
		return true;
	}
}
