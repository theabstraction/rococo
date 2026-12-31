// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Hair Editor stage for rococo.animatrix: the doll's head alone, framed by a free WASD + right-drag camera,
// with 8 preset viewing angles, a hair on/off toggle (default off), and a procedural 256x2048 hair card generator
// that can be applied onto a stage-owned copy of the doll's hair cards without mutating the shared doll model.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.h>
#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.strings.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <RAL/RAL.h>
#include <algorithm>
#include <math.h>
#include <exception>
#include <utility>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr HAIR_FLOOR_MESH = "animatrix.hair.floor";
		constexpr cstr HAIR_HEAD_MESH = "animatrix.hair.head";
		constexpr float FLOOR_HALF_SPAN = 3.0f;
		constexpr float DRAG_DEGREES_PER_PIXEL = 0.30f;
		constexpr float FREE_PITCH_LIMIT = 85.0f;
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 100.0f;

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

		constexpr float HAIR_CARD_MIN_LENGTH = 0.0127f;     // 0.5 inch
		constexpr float HAIR_CARD_MAX_LENGTH = 0.45f;       // Shoulder length
		constexpr float HAIR_CARD_DEFAULT_LENGTH = 0.16f;
		constexpr float HAIR_CARD_MIN_TIP_WIDTH = 0.01f;
		constexpr float HAIR_CARD_MAX_TIP_WIDTH = 0.18f;
		constexpr float HAIR_CARD_DEFAULT_TIP_WIDTH = 0.045f;
		constexpr float HAIR_CARD_CLEARANCE = 0.0015f;       // Gap from the hull once the card has left the root
		constexpr float HAIR_CARD_ROOT_BLEND = 0.025f;       // Distance over which the card leaves the anchor and meets the hull
		constexpr float HAIR_CARD_WHEEL_DEGREES = 6.0f;
		constexpr int32 HAIR_CARD_MIN_SEGMENTS = 6;
		constexpr int32 HAIR_CARD_MAX_SEGMENTS = 16;
		constexpr int32 HAIR_CARD_ACROSS_QUADS = 2;

		uint32 SplitMix32Card(uint32 x)
		{
			x += 0x9E3779B9u;
			x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
			x = (x ^ (x >> 13)) * 0xC2B2AE35u;
			return x ^ (x >> 16);
		}

		float CardRand01(uint32& state)
		{
			state = SplitMix32Card(state);
			return (float)(state & 0x00FFFFFFu) * (1.0f / 16777216.0f);
		}

		float SmoothStep01(float t)
		{
			float c = clamp(t, 0.0f, 1.0f);
			return c * c * (3.0f - 2.0f * c);
		}

		bool IntersectRayTriangle(cr_vec3 orig, cr_vec3 dir, cr_vec3 v0, cr_vec3 v1, cr_vec3 v2, bool twoSided, OUT float& outT)
		{
			Vec3 e1 = v1 - v0;
			Vec3 e2 = v2 - v0;
			Vec3 pvec = Cross(dir, e2);
			float det = Dot(e1, pvec);
			if (twoSided)
			{
				if (fabsf(det) < 1.0e-7f) return false;
			}
			else
			{
				if (det < 1.0e-7f) return false;
			}
			float invDet = 1.0f / det;
			Vec3 tvec = orig - v0;
			float u = Dot(tvec, pvec) * invDet;
			if (u < 0.0f || u > 1.0f) return false;
			Vec3 qvec = Cross(tvec, e1);
			float v = Dot(dir, qvec) * invDet;
			if (v < 0.0f || u + v > 1.0f) return false;
			float t = Dot(e2, qvec) * invDet;
			if (t <= 1.0e-5f) return false;
			outT = t;
			return true;
		}

		bool IntersectRayAABB(cr_vec3 orig, cr_vec3 dir, const AABB& box)
		{
			float tmin = -1.0e30f;
			float tmax = 1.0e30f;
			float o[3] = { orig.x, orig.y, orig.z };
			float d[3] = { dir.x, dir.y, dir.z };
			float bmin[3] = { box.minXYZ.x, box.minXYZ.y, box.minXYZ.z };
			float bmax[3] = { box.maxXYZ.x, box.maxXYZ.y, box.maxXYZ.z };
			for (int32 i = 0; i < 3; i++)
			{
				if (fabsf(d[i]) < 1.0e-8f)
				{
					if (o[i] < bmin[i] || o[i] > bmax[i]) return false;
				}
				else
				{
					float inv = 1.0f / d[i];
					float t1 = (bmin[i] - o[i]) * inv;
					float t2 = (bmax[i] - o[i]) * inv;
					if (t1 > t2) std::swap(t1, t2);
					if (t1 > tmin) tmin = t1;
					if (t2 < tmax) tmax = t2;
					if (tmin > tmax) return false;
				}
			}
			return tmax >= 0.0f;
		}

		bool PartingListContains(cstr list, cstr name)
		{
			if (!list || !name || !*name) return false;
			auto separator = [](char c) { return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\r' || c == '\n'; };
			while (*list)
			{
				while (*list && separator(*list)) ++list;
				cstr start = list;
				while (*list && !separator(*list)) ++list;
				size_t n = (size_t)(list - start);
				if (n == 0 || strlen(name) != n) continue;
				bool same = true;
				for (size_t i = 0; i < n; ++i)
				{
					char a = start[i], b = name[i];
					if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
					if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
					if (a != b) { same = false; break; }
				}
				if (same) return true;
			}
			return false;
		}

		// Recognize whole words, so eyelids, eye sacks, eyelashes and unrelated names do not raise the parting limit
		bool PartingFeatureName(cstr name, bool ear, bool* outNumbered = nullptr)
		{
			auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
			auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
			auto alpha = [&](char c) { return upper(c) || lower(c); };
			bool found = false;
			bool numbered = false;
			for (size_t i = 0; name[i]; )
			{
				if (!alpha(name[i]))
				{
					if (name[i] >= '0' && name[i] <= '9') numbered = true;
					++i;
					continue;
				}
				char token[64] = {};
				size_t n = 0;
				bool tooLong = false;
				while (alpha(name[i]))
				{
					char c = name[i++];
					if (n < sizeof(token) - 1) token[n++] = upper(c) ? (char)(c - 'A' + 'a') : c;
					else tooLong = true;
					char next = name[i];
					if (upper(next) && (lower(c) || (upper(c) && lower(name[i + 1])))) break;
				}
				token[n] = 0;
				if (tooLong) continue;
				if (ear)
				{
					if (strcmp(token, "ear") == 0 || strcmp(token, "ears") == 0 ||
						strcmp(token, "leftear") == 0 || strcmp(token, "rightear") == 0) found = true;
				}
				else
				{
					if (strcmp(token, "eye") == 0 || strcmp(token, "eyes") == 0 ||
						strcmp(token, "eyeball") == 0 || strcmp(token, "eyeballs") == 0 ||
						strcmp(token, "lefteye") == 0 || strcmp(token, "righteye") == 0 ||
						strcmp(token, "leye") == 0 || strcmp(token, "reye") == 0) found = true;
				}
				if (strcmp(token, "lid") == 0 || strcmp(token, "lids") == 0 ||
					strcmp(token, "brow") == 0 || strcmp(token, "brows") == 0 ||
					strcmp(token, "lash") == 0 || strcmp(token, "lashes") == 0 ||
					strcmp(token, "upper") == 0 || strcmp(token, "lower") == 0 ||
					strcmp(token, "lobe") == 0 || strcmp(token, "top") == 0 ||
					strcmp(token, "bottom") == 0) return false;
			}
			if (outNumbered) *outNumbered = numbered;
			return found;
		}

		struct PartingHeightAverage
		{
			float sum = 0.0f;
			int32 count = 0;
			void Add(float h) { sum += h; ++count; }
			float Value() const { return count > 0 ? sum / (float)count : 0.0f; }
		};

		struct HeadSurfaceData : public IHairHeadSurface
		{
			static constexpr int32 PROXY_SLICES = 128;
			static constexpr int32 PROXY_SECTORS = 96;
			static constexpr int32 SPHERE_BANDS = 48;

			struct Tri
			{
				uint32 a = 0;
				uint32 b = 0;
				uint32 c = 0;
				Vec3 normal{ 0.0f, 0.0f, 1.0f };
			};

			std::vector<Vec3> verts;
			std::vector<Tri> tris;
			AABB bounds{};
			static constexpr int32 GRID_N = 20;
			float gridMin[3] = { 0.0f, 0.0f, 0.0f };
			float gridMax[3] = { 0.0f, 0.0f, 0.0f };
			float gridCell[3] = { 1.0f, 1.0f, 1.0f };
			std::vector<uint32> gridOffsets;
			std::vector<uint32> gridTris;
			mutable std::vector<uint32> gridVisited;
			mutable uint32 gridSerial = 0;
			Vec3 axisOrigin{ 0.0f, 0.0f, 1.5f };
			Vec3 headFront{ 1.0f, 0.0f, 0.0f };
			float proxyZMin = 1.0f;
			float proxyZMax = 1.8f;
			float crownZ = 1.75f;
			float widestZ = 1.55f;
			float partingFrontHeight = 1.55f;
			float partingBackHeight = 1.55f;
			Vec3 partingUp{ 0.0f, 0.0f, 1.0f };
			Vec3 partingCentre{ 0.0f, 0.0f, 1.5f };
			float proxyRadius[PROXY_SLICES][PROXY_SECTORS] = {};
			// Outer hull of the cranium measured from craniumCentre, by elevation band (0 at the horizon, SPHERE_BANDS-1 at the crown) and sector
			Vec3 craniumCentre{ 0.0f, 0.0f, 1.6f };
			float sphereRadius[SPHERE_BANDS][PROXY_SECTORS] = {};
			bool valid = false;

			void Clear()
			{
				verts.clear();
				tris.clear();
				gridOffsets.clear();
				gridTris.clear();
				gridVisited.clear();
				bounds.Empty();
				valid = false;
			}

			static float WrapSector(float fa)
			{
				float n = (float)PROXY_SECTORS;
				fa = fmodf(fa, n);
				if (fa < 0.0f) fa += n;
				return fa;
			}

			int32 SectorForAngle(float theta) const
			{
				float norm = (theta + PI()) / (2.0f * PI());
				norm = norm - floorf(norm);
				int32 idx = (int32)(norm * (float)PROXY_SECTORS);
				return clamp(idx, 0, PROXY_SECTORS - 1);
			}

			int32 SliceForZ(float z) const
			{
				float span = max(0.01f, proxyZMax - proxyZMin);
				float norm = (z - proxyZMin) / span;
				int32 idx = (int32)floorf(norm * (float)PROXY_SLICES);
				return clamp(idx, 0, PROXY_SLICES - 1);
			}

			float SliceCentreZ(int32 sl) const
			{
				float dz = max(0.01f, proxyZMax - proxyZMin) / (float)PROXY_SLICES;
				return proxyZMin + ((float)sl + 0.5f) * dz;
			}

			// Bilinear interpolation of a sector table whose samples sit at sector and row centres
			static float SampleTable(const float* table, int32 rows, float fr, float fa)
			{
				fr = clamp(fr, 0.0f, (float)(rows - 1));
				int32 r0 = clamp((int32)floorf(fr), 0, rows - 1);
				int32 r1 = min(r0 + 1, rows - 1);
				float tr = fr - (float)r0;

				fa = WrapSector(fa);
				int32 a0 = ((int32)floorf(fa)) % PROXY_SECTORS;
				int32 a1 = (a0 + 1) % PROXY_SECTORS;
				float ta = fa - floorf(fa);

				const float* row0 = table + (size_t)r0 * PROXY_SECTORS;
				const float* row1 = table + (size_t)r1 * PROXY_SECTORS;
				float v0 = row0[a0] + (row0[a1] - row0[a0]) * ta;
				float v1 = row1[a0] + (row1[a1] - row1[a0]) * ta;
				return v0 + (v1 - v0) * tr;
			}

			static float SectorCoord(float theta)
			{
				float norm = (theta + PI()) / (2.0f * PI());
				norm = norm - floorf(norm);
				return norm * (float)PROXY_SECTORS - 0.5f;
			}

			float SampleProxyRadius(float z, float theta) const
			{
				float dz = max(0.01f, proxyZMax - proxyZMin) / (float)PROXY_SLICES;
				float fr = (z - proxyZMin) / dz - 0.5f;
				return SampleTable(&proxyRadius[0][0], PROXY_SLICES, fr, SectorCoord(theta));
			}

			float SampleSphereRadius(float phi, float theta) const
			{
				float fb = clamp(phi, 0.0f, 0.5f * PI()) / (0.5f * PI()) * (float)SPHERE_BANDS - 0.5f;
				return SampleTable(&sphereRadius[0][0], SPHERE_BANDS, fb, SectorCoord(theta));
			}

			bool IsValid() const override { return valid; }
			Vec3 AxisOrigin() const override { return axisOrigin; }
			Vec3 CraniumCentre() const override { return craniumCentre; }
			Vec3 HeadFront() const override { return headFront; }
			float CrownZ() const override { return crownZ; }
			float WidestZ() const override { return widestZ; }
			Vec3 PartingUp() const override { return partingUp; }
			bool IsPartingPoint(cr_vec3 p) const override
			{
				return Dot(p, partingUp) >= PartingLimit(p);
			}
			float PartingLimit(cr_vec3 p) const override
			{
				float limit = partingFrontHeight;
				Vec3 d = p - partingCentre;
				d = d - partingUp * Dot(d, partingUp);
				float len = Length(d);
				if (len > 1.0e-5f)
				{
					// Front and sides use eye/ear level. Behind the ears the limit falls smoothly toward the base of the skull.
					float t = clamp((-Dot(d, headFront) / len) / 0.70710678f, 0.0f, 1.0f);
					t = t * t * (3.0f - 2.0f * t);
					limit = partingFrontHeight + (partingBackHeight - partingFrontHeight) * t;
				}
				return limit;
			}

			bool UseSphere(cr_vec3 p) const override
			{
				return p.z >= craniumCentre.z;
			}

			void QueryProxy(cr_vec3 p, OUT float& outRadius, OUT float& outDrDz, OUT Vec3& outNormal) const override
			{
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : atan2f(-headFront.y, -headFront.x);
				float dz = (proxyZMax - proxyZMin) / (float)PROXY_SLICES;
				outRadius = SampleProxyRadius(p.z, theta);
				float rUp = SampleProxyRadius(p.z + dz, theta);
				float rDn = SampleProxyRadius(p.z - dz, theta);
				outDrDz = (rUp - rDn) / max(1.0e-4f, 2.0f * dz);

				Vec3 radDir = r > 1.0e-5f ? Vec3{ dx / r, dy / r, 0.0f } : Vec3{ cosf(theta), sinf(theta), 0.0f };
				if (UseSphere(p))
				{
					Vec3 v = p - craniumCentre;
					outNormal = NormalizeOr(v, Vec3{ 0.0f, 0.0f, 1.0f });
					return;
				}
				// Surface is r - R(z) = 0, so outward normal is proportional to (radDir, -dR/dz)
				outNormal = NormalizeOr(Vec3{ radDir.x, radDir.y, clamp(-outDrDz, -2.0f, 2.0f) }, Vec3{ radDir.x, radDir.y, 0.0f });
			}

			// How far the hull sits outside p, measured radially from the cranium centre above its height and horizontally below it
			float HullExcess(cr_vec3 p) const override
			{
				if (UseSphere(p))
				{
					Vec3 v = p - craniumCentre;
					float rho = Length(v);
					float phi = atan2f(v.z, hypotf(v.x, v.y));
					float theta = atan2f(v.y, v.x);
					return SampleSphereRadius(phi, theta) - rho;
				}
				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				return SampleProxyRadius(p.z, atan2f(dy, dx)) - hypotf(dx, dy);
			}

			// hullShrink pulls the hull inward locally, used to meet the anchor near the root
			void PushOutside(Vec3& p, float clearance, OUT Vec3* outNormal = nullptr, float hullShrink = 0.0f) const override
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
					Vec3 dirOut = NormalizeOr(v, Vec3{ 0.0f, 0.0f, 1.0f });
					float phi = atan2f(v.z, hypotf(v.x, v.y));
					float theta = atan2f(v.y, v.x);
					float hull = max(0.0f, SampleSphereRadius(phi, theta) - hullShrink);
					if (rho < hull + clearance)
					{
						p = craniumCentre + dirOut * (hull + clearance);
					}
					if (outNormal) *outNormal = dirOut;
					return;
				}

				float dx = p.x - axisOrigin.x;
				float dy = p.y - axisOrigin.y;
				float r = hypotf(dx, dy);
				float theta = r > 1.0e-5f ? atan2f(dy, dx) : atan2f(-headFront.y, -headFront.x);
				Vec3 radDir = r > 1.0e-5f ? Vec3{ dx / r, dy / r, 0.0f } : Vec3{ -headFront.x, -headFront.y, 0.0f };
				float hull = max(0.0f, SampleProxyRadius(p.z, theta) - hullShrink);
				if (r < hull + clearance)
				{
					float targetR = hull + clearance;
					p.x = axisOrigin.x + radDir.x * targetR;
					p.y = axisOrigin.y + radDir.y * targetR;
				}

				if (outNormal)
				{
					float proxyR = 0.0f;
					float dRdz = 0.0f;
					QueryProxy(p, OUT proxyR, OUT dRdz, OUT *outNormal);
				}
			}

			int32 GridIndex(int32 axis, float value) const
			{
				float f = (value - gridMin[axis]) / gridCell[axis];
				if (!(f > 0.0f)) return 0;
				if (f >= (float)GRID_N) return GRID_N - 1;
				return (int32)f;
			}

			void BuildPickGrid()
			{
				const int32 cells = GRID_N * GRID_N * GRID_N;
				gridOffsets.assign((size_t)cells + 1, 0);
				gridTris.clear();
				gridVisited.assign(tris.size(), 0);
				gridSerial = 0;
				if (tris.empty()) return;

				float lo[3] = { bounds.minXYZ.x, bounds.minXYZ.y, bounds.minXYZ.z };
				float hi[3] = { bounds.maxXYZ.x, bounds.maxXYZ.y, bounds.maxXYZ.z };
				for (int32 a = 0; a < 3; ++a)
				{
					gridMin[a] = lo[a] - 0.0001f;
					gridMax[a] = hi[a] + 0.0001f;
					gridCell[a] = (gridMax[a] - gridMin[a]) / (float)GRID_N;
				}

				for (int32 pass = 0; pass < 2; ++pass)
				{
					std::vector<uint32> next;
					if (pass == 1)
					{
						for (int32 c = 0; c < cells; ++c) gridOffsets[(size_t)c + 1] += gridOffsets[(size_t)c];
						gridTris.resize(gridOffsets.back());
						next = gridOffsets;
					}
					for (size_t i = 0; i < tris.size(); ++i)
					{
						const Tri& tri = tris[i];
						const Vec3& a = verts[tri.a];
						const Vec3& b = verts[tri.b];
						const Vec3& c = verts[tri.c];
						const float av[3] = { a.x, a.y, a.z };
						const float bv[3] = { b.x, b.y, b.z };
						const float cv[3] = { c.x, c.y, c.z };
						int32 first[3] = {}, last[3] = {};
						for (int32 k = 0; k < 3; ++k)
						{
							first[k] = GridIndex(k, min(av[k], min(bv[k], cv[k])) - 0.00001f);
							last[k] = GridIndex(k, max(av[k], max(bv[k], cv[k])) + 0.00001f);
						}
						for (int32 z = first[2]; z <= last[2]; ++z)
							for (int32 y = first[1]; y <= last[1]; ++y)
								for (int32 x = first[0]; x <= last[0]; ++x)
								{
									const int32 cell = (z * GRID_N + y) * GRID_N + x;
									if (pass == 0) ++gridOffsets[(size_t)cell + 1];
									else gridTris[next[(size_t)cell]++] = (uint32)i;
								}
					}
				}
			}

			bool RayPick(cr_vec3 orig, cr_vec3 dir, OUT Vec3& outPos, OUT Vec3& outNormal) const override
			{
				if (!valid || tris.empty() || !IntersectRayAABB(orig, dir, bounds)) return false;
				float bestT = 1.0e30f;
				int32 bestTri = -1;

				auto test = [&](size_t i)
				{
					const Tri& tri = tris[i];
					float t = 0.0f;
					if (IntersectRayTriangle(orig, dir, verts[tri.a], verts[tri.b], verts[tri.c], true, OUT t) &&
						(t < bestT || (t == bestT && (int32)i < bestTri)))
					{
						bestT = t;
						bestTri = (int32)i;
					}
				};

				if (gridOffsets.empty())
				{
					for (size_t i = 0; i < tris.size(); ++i) test(i);
				}
				else
				{
					const float o[3] = { orig.x, orig.y, orig.z };
					const float d[3] = { dir.x, dir.y, dir.z };
					float enter = 0.0f;
					float leave = 1.0e30f;
					for (int32 a = 0; a < 3; ++a)
					{
						if (d[a] == 0.0f)
						{
							if (o[a] < gridMin[a] || o[a] > gridMax[a]) return false;
						}
						else
						{
							float t0 = (gridMin[a] - o[a]) / d[a];
							float t1 = (gridMax[a] - o[a]) / d[a];
							if (t0 > t1) std::swap(t0, t1);
							enter = max(enter, t0);
							leave = min(leave, t1);
						}
					}
					if (enter > leave) return false;

					int32 cell[3] = {}, step[3] = {};
					float tNext[3] = {};
					for (int32 a = 0; a < 3; ++a)
					{
						cell[a] = GridIndex(a, o[a] + d[a] * enter);
						if (d[a] == 0.0f)
						{
							tNext[a] = 1.0e30f;
						}
						else
						{
							step[a] = d[a] > 0.0f ? 1 : -1;
							const int32 edge = cell[a] + (step[a] > 0 ? 1 : 0);
							tNext[a] = (gridMin[a] + (float)edge * gridCell[a] - o[a]) / d[a];
						}
					}

					if (++gridSerial == 0)
					{
						std::fill(gridVisited.begin(), gridVisited.end(), 0u);
						gridSerial = 1;
					}

					for (int32 iteration = 0; iteration <= 3 * GRID_N; ++iteration)
					{
						const int32 index = (cell[2] * GRID_N + cell[1]) * GRID_N + cell[0];
						for (uint32 j = gridOffsets[(size_t)index]; j < gridOffsets[(size_t)index + 1]; ++j)
						{
							const uint32 ti = gridTris[j];
							if (gridVisited[ti] == gridSerial) continue;
							gridVisited[ti] = gridSerial;
							test(ti);
						}

						int32 axis = 0;
						if (tNext[1] < tNext[axis]) axis = 1;
						if (tNext[2] < tNext[axis]) axis = 2;
						if (bestTri >= 0 && bestT < tNext[axis] - 0.00001f) break;
						if (tNext[axis] > leave) break;
						cell[axis] += step[axis];
						if (cell[axis] < 0 || cell[axis] >= GRID_N) break;
						const int32 edge = cell[axis] + (step[axis] > 0 ? 1 : 0);
						tNext[axis] = (gridMin[axis] + (float)edge * gridCell[axis] - o[axis]) / d[axis];
					}
				}

				if (bestTri < 0) return false;
				outPos = orig + dir * bestT;
				Vec3 n = tris[(size_t)bestTri].normal;
				if (Dot(n, dir) > 0.0f) n = -n;
				outNormal = NormalizeOr(n, Vec3{ 0.0f, 0.0f, 1.0f });
				return true;
			}

			void ProjectToScalp(Vec3& p, OUT Vec3& outNormal) const override
			{
				if (!valid)
				{
					outNormal = Vec3{ 0.0f, 0.0f, 1.0f };
					return;
				}
				Vec3 fromCentre = p - craniumCentre;
				Vec3 dirOut = NormalizeOr(fromCentre, Vec3{ 0.0f, 0.0f, 1.0f });
				Vec3 rayOrig = craniumCentre + dirOut * 0.45f;
				Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
				Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
				if (RayPick(rayOrig, -dirOut, OUT hitPos, OUT hitNormal))
				{
					p = hitPos;
					outNormal = hitNormal;
					return;
				}
				PushOutside(p, 0.0f, &outNormal, 0.0f);
			}

			bool ReseatPointAtAngle(cr_vec3 oldRoot, float deltaRadians, OUT Vec3& newRoot, OUT Vec3& newNormal) const
			{
				if (!valid) return false;
				float dx = oldRoot.x - axisOrigin.x;
				float dy = oldRoot.y - axisOrigin.y;
				float c = cosf(deltaRadians);
				float s = sinf(deltaRadians);
				float rdx = dx * c - dy * s;
				float rdy = dx * s + dy * c;
				float horizLen = hypotf(rdx, rdy);

				if (horizLen > 0.008f)
				{
					Vec3 radDir{ rdx / horizLen, rdy / horizLen, 0.0f };
					Vec3 target{ axisOrigin.x + rdx, axisOrigin.y + rdy, oldRoot.z };
					Vec3 rayOrig = target + radDir * 0.30f;
					Vec3 rayDir = -radDir;
					if (RayPick(rayOrig, rayDir, OUT newRoot, OUT newNormal))
					{
						return true;
					}
				}

				// Fallback near the very top crown: cast inward toward the head centre
				Vec3 fromCentre{ rdx, rdy, oldRoot.z - axisOrigin.z };
				Vec3 dirOut = NormalizeOr(fromCentre, Vec3{ 0.0f, 0.0f, 1.0f });
				Vec3 rayOrig = axisOrigin + dirOut * 0.40f;
				return RayPick(rayOrig, -dirOut, OUT newRoot, OUT newNormal);
			}
		};

		struct PlacedHairCard
		{
			Vec3 rootPos{ 0.0f, 0.0f, 0.0f };
			Vec3 rootNormal{ 0.0f, 0.0f, 1.0f };
			float length = HAIR_CARD_DEFAULT_LENGTH;
			float tipWidth = HAIR_CARD_DEFAULT_TIP_WIDTH;
			int32 lateralLevel = 1;       // 1 = straight, 9 = most lateral waviness
			uint32 lateralSeed = 101u;
			int32 curlLevel = 1;          // 1 = straight, 9 = most end curl/bend
			uint32 curlSeed = 202u;

			int32 segmentCount = 0;
			int32 triangleCount = 0;
			int32 rowCount = 0;
			Vec3 leftEdge[HairCardOverlay::MAX_ROWS] = {};
			Vec3 centreLine[HairCardOverlay::MAX_ROWS] = {};
			Vec3 rightEdge[HairCardOverlay::MAX_ROWS] = {};

			struct PickTri
			{
				Vec3 a, b, c;
			};
			std::vector<PickTri> pickTris;
			AABB pickBounds{};

			HString meshName;
			ROID entityId;
			bool hasMesh = false;
			bool dirty = true;
		};

		class HairStage final : public IHairStage
		{
			Platform& platform;
			AnimatrixConfig config;
			bool isActive = false;

			ROID floorId;
			ROID bodyId;
			ROID appendageIds[MAX_DOLL_APPENDAGES];
			int32 appendageCount = 0;
			int32 headAppendage = -1;          // The appendage shown as the head, or -1 when the head is the Body
			bool headIsCutBody = false;        // The head is this stage's own mesh of the Body, cut below the neck
			int32 hairAppendages[MAX_DOLL_APPENDAGES] = {};
			int32 hairAppendageCount = 0;
			ROID appliedHairIds[MAX_DOLL_APPENDAGES];
			int32 appliedHairCount = 0;

			IdDollModel dollModelId;
			Matrix4x4 dollModelMatrix = Matrix4x4::Identity();
			bool hasDoll = false;
			bool showHair = false;
			bool isApplied = false;
			HString status{ "Ready" };

			HairCardSettings cardSettings;
			AutoFree<IHairCardTextures> cardTextures;
			AutoFree<IHairBraidTextures> braidTextures;
			AutoFree<IHairPartingSystem> partings;
			AutoFree<IHairBunSystem> buns;
			bool isViewingBakedModel = false;
			HString loadedStyleName;
			HString bakedMeshName;
			ROID bakedEntityId;

			HeadSurfaceData headSurface;
			std::vector<PlacedHairCard> placedCards;
			PlacedHairCard previewCard;
			int32 selectedCardIndex = -1;
			int32 selectionBeforePlanting = -1;
			bool isPlanting = false;
			bool hasPreviewHit = false;
			uint32 nextCardSeed = 1001u;
			uint32 nextCardMeshSerial = 1u;
			// Last-used settings, copied into a new card when planting starts
			float activeLength = HAIR_CARD_DEFAULT_LENGTH;
			float activeTipWidth = HAIR_CARD_DEFAULT_TIP_WIDTH;
			int32 activeLateralLevel = 1;
			uint32 activeLateralSeed = 101u;
			int32 activeCurlLevel = 1;
			uint32 activeCurlSeed = 202u;

			// Free camera: WASD moves cameraEye, right button drags viewYaw/viewPitch, wheel dollies along ViewForward()
			Vec3 focusPoint{ 0.0f, 0.0f, 1.5f };
			float defaultViewDistance = 0.8f;
			Vec3 cameraEye{ 0.8f, 0.0f, 1.55f };
			Degrees viewYaw{ 180.0f };
			Degrees viewPitch{ 0.0f };
			bool isViewPlaced = false;
			AABB headBounds{};
			Vec2i viewScreen{ 0, 0 };
			GuiRect viewVisible{};
			Degrees lastAzimuth{ 0.0f };
			Degrees lastElevation{ 6.0f };
			bool isPresetView = true;

			Vec3 ViewForward() const
			{
				return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
			}

			void Deprecate(ROID& id)
			{
				if (id && platform.world.ECS.IsActive(id))
				{
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
			}

			ROID CreateBodyEntity(cstr meshName)
			{
				ROID id = platform.world.ECS.NewROID();
				auto body = API::ForIBodyComponent::Add(id);
				body->SetModelMatrix(dollModelMatrix);
				body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(HAIR_FLOOR_MESH));

				const int32 cells = 12;
				float step = (2.0f * FLOOR_HALF_SPAN) / (float)cells;
				for (int32 ix = 0; ix < cells; ix++)
				{
					for (int32 iy = 0; iy < cells; iy++)
					{
						float x0 = -FLOOR_HALF_SPAN + ix * step;
						float y0 = -FLOOR_HALF_SPAN + iy * step;
						float x1 = x0 + step;
						float y1 = y0 + step;
						bool dark = ((ix + iy) & 1) == 0;
						RGBAb col = dark ? RGBAb(46, 50, 58, 0) : RGBAb(56, 61, 70, 0);
						auto mat = MaterialVertexData::Untextured(col, 0.08f);
						auto mk = [&](float x, float y)
						{
							ObjectVertex v{};
							v.position = Vec3{ x, y, 0.0f };
							v.normal = Vec3{ 0, 0, 1 };
							v.uv = Vec2{ 0, 0 };
							v.material = mat;
							return v;
						};
						ObjectVertex a = mk(x0, y0);
						ObjectVertex b = mk(x1, y0);
						ObjectVertex c = mk(x1, y1);
						ObjectVertex d = mk(x0, y1);
						mb.AddTriangle(a, b, c);
						mb.AddTriangle(a, c, d);
					}
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(HAIR_FLOOR_MESH), false);
			}

			static bool IsHairSection(const SectionSettings& s)
			{
				// Hair cards: a strand direction map, or alpha clipped and drawn from both sides
				return s.hairTangent.length() > 0 || (s.alphaClip && s.twoSided);
			}

			bool SectionIsHair(cstr subModel, int32 index) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
					{
						return IsHairSection(doll.sections[i]);
					}
				}
				return false;
			}

			bool SectionIsHiddenInConfig(cstr subModel, int32 index) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
					{
						return doll.sections[i].hidden;
					}
				}
				return false;
			}

			bool AppendageHasHairSection(cstr subModel) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && IsHairSection(doll.sections[i]))
					{
						return true;
					}
				}
				return ContainsIgnoreCase(subModel, "hair");
			}

			// The height, in the bind model space, below which the Body is cut: the first bone of the head chain, the neck, as the doll file names it
			bool TryGetNeckHeight(const Skinning::ISkeletonPose& pose, ArrayInternal<Geometry::Bone> bones, OUT float& height) const
			{
				cstr chain = config.doll.gaze.headChain.c_str();
				char first[128] = { 0 };
				int32 n = 0;
				while (*chain == ' ' || *chain == ',') chain++;
				while (*chain && *chain != ' ' && *chain != ',' && n < 127) first[n++] = *chain++;
				first[n] = 0;
				if (n == 0) return false;
				for (size_t b = 0; b < bones.nElements; b++)
				{
					if (Eq(bones.data[b].boneName, first))
					{
						height = pose.GetBindWorld((int32)b).GetPosition().z;
						return true;
					}
				}
				return false;
			}

			cstr FoldHelpersOf(cstr subModel) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.skinFoldCount; i++)
				{
					if (EqI(doll.skinFolds[i].subModel.c_str(), subModel)) return doll.skinFolds[i].helperBones.c_str();
				}
				return "";
			}

			ID_TEXTURE LoadTextureOrNone(const HString& pingPath)
			{
				if (pingPath.length() == 0) return ID_TEXTURE::Invalid();
				try
				{
					return platform.graphics.renderer.Textures().LoadDDSTexture(pingPath.c_str());
				}
				catch (IException&)
				{
					return ID_TEXTURE::Invalid();
				}
			}

			ID_PIXEL_SHADER ResolveSectionShader(const RAL::RALMeshSection& section)
			{
				if (!section.colour) return ID_PIXEL_SHADER::Invalid();
				Texturing::SectionMaps maps{};
				maps.hasColour = true;
				maps.hasNormal = (bool)section.normal;
				maps.hasSRMF = (bool)section.srmf;
				maps.alphaClip = section.isAlphaClipped;
				maps.hasHairTangent = (bool)section.hairTangent;
				cstr ps = Texturing::GetSectionPixelShader(maps);
				return ps ? platform.graphics.renderer.Shaders().CreatePixelShader(ps) : ID_PIXEL_SHADER::Invalid();
			}

			// Makes this stage's own mesh of the head sub model, the Body or the Face appendage: the hair sections, and when cutBelowNeck is set the triangles below the neck,
			// collapse to a point, and the sections keep the textures of the doll file
			bool BuildCutHead(ROID entity, cstr bodyName, bool cutBelowNeck)
			{
				auto skeleton = API::ForISkeletonComponent::Get(entity);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose || subModel->GetLODCount() <= 0) return false;

				auto& doll = config.doll;
				float neckHeight = 0.0f;
				bool hasNeck = cutBelowNeck && TryGetNeckHeight(*pose, subModel->GetBoneArray(), OUT neckHeight);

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

				auto vertices = lod.GetVertexArray();
				std::vector<uint8> covered((size_t)triangleCount, 0);
				int32 t = 0;
				int32 kept = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					bool hair = SectionIsHair(bodyName, s);
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++, t++)
					{
						Geometry::Triangle tri = triangles.data[i];
						float z = (vertices.data[tri.A].position.z + vertices.data[tri.B].position.z + vertices.data[tri.C].position.z) / 3.0f;
						bool belowNeck = hasNeck && z < neckHeight;
						if (hair || belowNeck) covered[(size_t)t] = 1;
						else kept++;
					}
				}
				if (kept == 0) return false;

				std::vector<Apparel::CoveredBodyCorner> corners((size_t)cornerCapacity);
				int32 cornerCount = Apparel::BuildCoveredBodySkin(*subModel, FoldHelpersOf(bodyName), bodyName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered.data(), triangleCount, corners.data(), cornerCapacity);

				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(HAIR_HEAD_MESH));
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
				mb.SetShadowCasting(to_fstring(HAIR_HEAD_MESH), true);
				mb.SetSpecialAmbientShader(to_fstring(HAIR_HEAD_MESH), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(HAIR_HEAD_MESH), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

				ID_SYS_MESH meshId;
				AABB bounds;
				if (!mb.TryGetByName(HAIR_HEAD_MESH, OUT meshId, OUT bounds)) return false;

				// The sections of the Body, as the doll house gives them to its shared mesh, with the looks of the doll file
				int32 sectionCount = lod.GetSectionCount();
				std::vector<RAL::RALMeshSection> sections((size_t)sectionCount);
				for (int32 s = 0; s < sectionCount; s++)
				{
					RAL::RALMeshSection& section = sections[(size_t)s];
					Texturing::SectionVertexRange range = Texturing::GetSectionVertexRange(lod, s);
					section.firstVertex = (uint32)range.firstVertex;
					section.vertexCount = (uint32)range.vertexCount;
					section.isHidden = SectionIsHiddenInConfig(bodyName, s) || SectionIsHair(bodyName, s);
				}
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					auto& src = doll.sections[i];
					if (!EqI(src.subModel.c_str(), bodyName) || src.index < 0 || src.index >= sectionCount) continue;
					RAL::RALMeshSection& section = sections[(size_t)src.index];
					section.colour = LoadTextureOrNone(src.colour);
					section.normal = LoadTextureOrNone(src.normal);
					section.srmf = LoadTextureOrNone(src.srmf);
					section.hairTangent = LoadTextureOrNone(src.hairTangent);
					section.isTwoSided = src.twoSided;
					section.isAlphaClipped = src.alphaClip;
					section.psAmbientShader = ResolveSectionShader(section);
				}
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());

				auto body = API::ForIBodyComponent::Get(entity);
				if (!body) return false;
				body->SetMesh(meshId);
				return true;
			}


			// Groups the LOD 0 triangles of a hair appendage into UV islands: triangles are joined when they share an edge whose two ends match in position and UV.
			// Each island is one card of the atlas. Its UVs are then stretched onto the full 0..1 strip, keeping the authored direction, so low V stays the root.
			// Every other island has U mirrored, which cuts repetition when many cards share one atlas region. Only this stage's copy of the corners is changed.
			void RemapHairCardIslands(const Geometry::ILod& lod, cstr subName, Apparel::CoveredBodyCorner* corners, int32 cornerCount)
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
					if (SectionIsHair(subName, s)) anyHairSection = true;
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
					bool remap = !anyHairSection || SectionIsHair(subName, s);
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

			// Builds a stage-owned skinned mesh for a hair appendage with the generated hair card textures attached
			bool BuildAppliedHairMesh(int32 hairSlot, int32 appIndex)
			{
				if (appIndex < 0 || appIndex >= appendageCount) return false;
				ROID srcEntity = appendageIds[appIndex];
				cstr subName = config.doll.appendages[appIndex].c_str();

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
				int32 cornerCount = Apparel::BuildCoveredBodySkin(*subModel, FoldHelpersOf(subName), subName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered.data(), triangleCount, corners.data(), cornerCapacity);
				RemapHairCardIslands(lod, subName, corners.data(), cornerCount);

				char meshName[96];
				SafeFormat(meshName, "animatrix.hair.cards.%d", hairSlot);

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
					section.isHidden = SectionIsHiddenInConfig(subName, s);
					section.colour = cardTextures->ColourTexture();
					section.hairPalette = cardTextures->PaletteTexture();
					section.normal = cardTextures->NormalTexture();
					section.srmf = cardTextures->SrmfTexture();
					section.hairTangent = cardTextures->TangentTexture();
					section.isAlphaClipped = true;
					section.isTwoSided = true;
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
				}
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());

				ROID id = CreateBodyEntity(meshName);
				platform.world.dollHouse.BindSkinnedBody(id, dollModelId, to_fstring(subName));
				if (auto body = API::ForIBodyComponent::Get(id))
				{
					body->SetMesh(meshId);
				}
				appliedHairIds[appliedHairCount++] = id;
				return true;
			}

			void DestroyAppliedHair()
			{
				for (int32 i = 0; i < appliedHairCount; i++)
				{
					Deprecate(appliedHairIds[i]);
				}
				appliedHairCount = 0;
				isApplied = false;
			}

			void DestroyDoll()
			{
				DestroyAppliedHair();
				Deprecate(bodyId);
				for (int32 i = 0; i < appendageCount; i++)
				{
					Deprecate(appendageIds[i]);
				}
				appendageCount = 0;
				headAppendage = -1;
				headIsCutBody = false;
				hairAppendageCount = 0;
				hasDoll = false;
			}

			void CreateDoll()
			{
				DestroyDoll();
				auto& doll = config.doll;
				if (doll.path.length() == 0)
				{
					status = "No doll in config";
					return;
				}

				auto& dolls = platform.world.dollHouse;
				try
				{
					dollModelId = dolls.LoadDoll(to_fstring(doll.path));
					dollModelMatrix = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f });

					HString meshName;
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, dollModelId, to_fstring(doll.body), 0);
					}
					bodyId = CreateBodyEntity(meshName.c_str());
					dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));

					for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
					{
						auto subModelName = to_fstring(doll.appendages[i]);
						meshName = "";
						{
							HStringPopulator populator(meshName);
							dolls.AppendDollSkinnedMeshName(populator, dollModelId, subModelName, 0);
						}
						ROID id = CreateBodyEntity(meshName.c_str());
						dolls.BindSkinnedBody(id, dollModelId, subModelName);
						int32 slot = appendageCount++;
						appendageIds[slot] = id;
						if (doll.face.length() > 0 && EqI(doll.face.c_str(), doll.appendages[i].c_str()))
						{
							headAppendage = slot;
						}
						else if (AppendageHasHairSection(doll.appendages[i].c_str()))
						{
							hairAppendages[hairAppendageCount++] = slot;
						}
					}

					// Fallback: if no appendage was identified as hair, treat any non-head appendage as hair cards
					if (hairAppendageCount == 0)
					{
						for (int32 i = 0; i < appendageCount; i++)
						{
							if (i != headAppendage) hairAppendages[hairAppendageCount++] = i;
						}
					}

					if (headAppendage >= 0)
					{
						// Hair sections of the Face appendage itself, if the doll file gives it any, are collapsed on a mesh of this stage's own
						cstr faceName = doll.appendages[headAppendage].c_str();
						bool faceHasHair = false;
						for (int32 i = 0; i < doll.sectionCount; i++)
						{
							if (EqI(doll.sections[i].subModel.c_str(), faceName) && IsHairSection(doll.sections[i])) faceHasHair = true;
						}
						if (faceHasHair) headIsCutBody = BuildCutHead(appendageIds[headAppendage], faceName, false);
					}
					else
					{
						// No Face appendage: the Body holds the head, so it is cut below the neck on a mesh of this stage's own
						headIsCutBody = BuildCutHead(bodyId, doll.body.c_str(), true);
					}
					hasDoll = true;
					BuildHeadSurfaceData();
					status = showHair ? "Hair shown" : "Head: bald (hair off)";
				}
				catch (IException& ex)
				{
					char msg[512];
					SafeFormat(msg, "Hair Editor doll error: %s", ex.Message());
					status = msg;
					DestroyDoll();
				}
			}

			void ReleaseCard(PlacedHairCard& card)
			{
				if (card.entityId && platform.world.ECS.IsActive(card.entityId))
				{
					// Deprecation can be deferred, so detach the body from the mesh before freeing the mesh
					if (auto cardBody = API::ForIBodyComponent::Get(card.entityId))
					{
						cardBody->SetMesh(ID_SYS_MESH::Invalid());
						cardBody->SetTransparency(1.0f);
					}
				}
				Deprecate(card.entityId);
				if (card.meshName.length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(card.meshName));
				}
				card = PlacedHairCard{};
			}

			void DestroyPlacedCards()
			{
				for (auto& card : placedCards)
				{
					ReleaseCard(card);
				}
				placedCards.clear();
				selectedCardIndex = -1;
				selectionBeforePlanting = -1;

				ReleaseCard(previewCard);
				isPlanting = false;
				hasPreviewHit = false;
			}

			void EndPlanting(bool restoreSelection)
			{
				ReleaseCard(previewCard);
				isPlanting = false;
				hasPreviewHit = false;
				selectedCardIndex = -1;
				if (restoreSelection)
				{
					selectedCardIndex = selectionBeforePlanting;
					if (selectedCardIndex >= 0 && (size_t)selectedCardIndex < placedCards.size())
					{
						SyncDefaultsFromCard(placedCards[(size_t)selectedCardIndex]);
					}
				}
				selectionBeforePlanting = -1;
				UpdateCardEmissive();
			}

			void BuildHeadSurfaceData()
			{
				headSurface.Clear();
				ROID head = hasDoll ? HeadEntity() : ROID();
				auto body = head ? API::ForIBodyComponent::Get(head) : Ref<IBodyComponent>();
				if (!body) return;

				const Matrix4x4 model = body->Model();
				const Vec3 scale = body->Scale();
				auto skeleton = API::ForISkeletonComponent::Get(head);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || subModel->GetLODCount() <= 0) return;

				cstr subName = headAppendage >= 0 ? config.doll.appendages[headAppendage].c_str() : config.doll.body.c_str();
				auto bones = subModel->GetBoneArray();
				std::vector<Matrix4x4> skin;
				if (pose && pose->BoneCount() == (int32)bones.nElements)
				{
					skin.reserve(bones.nElements);
					for (size_t b = 0; b < bones.nElements; b++) skin.push_back(pose->GetSkinMatrix((int32)b));
				}

				float neckCutHeight = -1.0e9f;
				bool useNeckCut = headAppendage < 0 && headIsCutBody && pose && TryGetNeckHeight(*pose, bones, OUT neckCutHeight);

				const Geometry::ILod& lod = subModel->Lod(0);
				auto vertices = lod.GetVertexArray();
				headSurface.verts.resize(vertices.nElements);
				std::vector<uint8> used(vertices.nElements, 0);

				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					if (SectionIsHiddenInConfig(subName, s)) continue;
					if (headIsCutBody && SectionIsHair(subName, s)) continue;
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++)
					{
						const Geometry::Triangle& tri = triangles.data[i];
						if (tri.A < 0 || tri.B < 0 || tri.C < 0) continue;
						if ((size_t)tri.A >= vertices.nElements || (size_t)tri.B >= vertices.nElements || (size_t)tri.C >= vertices.nElements) continue;
						if (useNeckCut)
						{
							const Geometry::Vertex& va = vertices.data[tri.A];
							const Geometry::Vertex& vb = vertices.data[tri.B];
							const Geometry::Vertex& vc = vertices.data[tri.C];
							if (va.position.z < neckCutHeight && vb.position.z < neckCutHeight && vc.position.z < neckCutHeight) continue;
						}
						used[(size_t)tri.A] = 1;
						used[(size_t)tri.B] = 1;
						used[(size_t)tri.C] = 1;
					}
				}

				headSurface.bounds.Empty();
				float minMeshZ = 1.0e9f;
				float maxMeshZ = -1.0e9f;

				for (size_t i = 0; i < vertices.nElements; i++)
				{
					if (!used[i]) continue;
					const Geometry::Vertex& v = vertices.data[i];
					float skinWeight = 0.0f;
					Vec3 skinned{ 0.0f, 0.0f, 0.0f };
					if (!skin.empty())
					{
						for (int32 k = 0; k < Geometry::Vertex::MAX_INFLUENCES; k++)
						{
							const Geometry::Influence& inf = v.influences[k];
							if (inf.weight <= 0 || inf.boneId < 0 || (size_t)inf.boneId >= skin.size()) continue;
							float w = (float)inf.weight;
							skinned += TransformPosition(skin[(size_t)inf.boneId], v.position) * w;
							skinWeight += w;
						}
					}
					Vec3 p = skinWeight > 0.0f ? skinned / skinWeight : v.position;
					Vec3 scaled{ p.x * scale.x, p.y * scale.y, p.z * scale.z };
					Vec3 world = TransformPosition(model, scaled);
					headSurface.verts[i] = world;
					headSurface.bounds << world;
					if (world.z < minMeshZ) minMeshZ = world.z;
					if (world.z > maxMeshZ) maxMeshZ = world.z;
				}

				if (minMeshZ > maxMeshZ) return;

				// Use the bounding-box midpoint of the upper cranium (not unweighted vertex mean, which is pulled forward by dense face/eye/lip topology)
				float midZ = 0.5f * (minMeshZ + maxMeshZ);
				AABB upperBox;
				upperBox.Empty();
				bool hasUpper = false;
				for (size_t i = 0; i < vertices.nElements; i++)
				{
					if (!used[i]) continue;
					const Vec3& world = headSurface.verts[i];
					if (world.z >= midZ)
					{
						upperBox << world;
						hasUpper = true;
					}
				}
				Vec3 centre = (headSurface.bounds.minXYZ + headSurface.bounds.maxXYZ) * 0.5f;
				Vec3 upperMid = hasUpper ? (upperBox.minXYZ + upperBox.maxXYZ) * 0.5f : centre;
				headSurface.axisOrigin = Vec3{ upperMid.x, upperMid.y, centre.z };
				headSurface.craniumCentre = Vec3{ upperMid.x, upperMid.y, hasUpper ? upperMid.z : centre.z };
				headSurface.headFront = NormalizeOr(TransformDirection(dollModelMatrix, Vec3{ 1.0f, 0.0f, 0.0f }), Vec3{ 1.0f, 0.0f, 0.0f });
				headSurface.headFront.z = 0.0f;
				headSurface.headFront = NormalizeOr(headSurface.headFront, Vec3{ 1.0f, 0.0f, 0.0f });
				headSurface.crownZ = maxMeshZ;
				headSurface.proxyZMin = minMeshZ - 0.30f;
				headSurface.proxyZMax = maxMeshZ + 0.01f;

				for (int32 s = 0; s < HeadSurfaceData::PROXY_SLICES; s++)
				{
					for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++)
					{
						headSurface.proxyRadius[s][a] = 0.0f;
					}
				}

				for (int32 b = 0; b < HeadSurfaceData::SPHERE_BANDS; b++)
				{
					for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++)
					{
						headSurface.sphereRadius[b][a] = 0.0f;
					}
				}

				// Record each sample in its own bin only, so the hull is not dilated into neighbouring bins
				auto splatPoint = [&](cr_vec3 wp)
				{
					float dx = wp.x - headSurface.axisOrigin.x;
					float dy = wp.y - headSurface.axisOrigin.y;
					float r = hypotf(dx, dy);
					int32 sl = headSurface.SliceForZ(wp.z);
					int32 sec = headSurface.SectorForAngle(atan2f(dy, dx));
					if (r > headSurface.proxyRadius[sl][sec])
					{
						headSurface.proxyRadius[sl][sec] = r;
					}

					Vec3 v = wp - headSurface.craniumCentre;
					if (v.z >= 0.0f)
					{
						float horiz = hypotf(v.x, v.y);
						float phi = atan2f(v.z, horiz);
						int32 band = clamp((int32)floorf(phi / (0.5f * PI()) * (float)HeadSurfaceData::SPHERE_BANDS), 0, HeadSurfaceData::SPHERE_BANDS - 1);
						int32 ssec = headSurface.SectorForAngle(atan2f(v.y, v.x));
						float rho = Length(v);
						if (rho > headSurface.sphereRadius[band][ssec])
						{
							headSurface.sphereRadius[band][ssec] = rho;
						}
					}
				};

				auto splatTriangle = [&](cr_vec3 va, cr_vec3 vb, cr_vec3 vc)
				{
					float longest = max(Length(vb - va), max(Length(vc - vb), Length(va - vc)));
					int32 n = clamp((int32)ceilf(longest / 0.003f), 1, 24);
					for (int32 i = 0; i <= n; i++)
					{
						for (int32 j = 0; j <= n - i; j++)
						{
							float u = (float)i / (float)n;
							float v = (float)j / (float)n;
							splatPoint(va + (vb - va) * u + (vc - va) * v);
						}
					}
				};

				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					if (SectionIsHiddenInConfig(subName, s)) continue;
					if (headIsCutBody && SectionIsHair(subName, s)) continue;
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++)
					{
						const Geometry::Triangle& tri = triangles.data[i];
						if (tri.A < 0 || tri.B < 0 || tri.C < 0) continue;
						if ((size_t)tri.A >= vertices.nElements || (size_t)tri.B >= vertices.nElements || (size_t)tri.C >= vertices.nElements) continue;
						if (!used[(size_t)tri.A] || !used[(size_t)tri.B] || !used[(size_t)tri.C]) continue;
						const Vec3& va = headSurface.verts[(size_t)tri.A];
						const Vec3& vb = headSurface.verts[(size_t)tri.B];
						const Vec3& vc = headSurface.verts[(size_t)tri.C];
						Vec3 fn = Cross(vb - va, vc - va);
						if (LengthSq(fn) < 1.0e-12f) continue;
						HeadSurfaceData::Tri ht{};
						ht.a = (uint32)tri.A;
						ht.b = (uint32)tri.B;
						ht.c = (uint32)tri.C;
						ht.normal = NormalizeOr(fn, Vec3{ 0.0f, 0.0f, 1.0f });
						headSurface.tris.push_back(ht);
						splatTriangle(va, vb, vc);
					}
				}

				// Fill empty bins from the nearest populated neighbours so interpolation never drops to zero
				auto fillHoles = [&](float* table, int32 rows, bool wrapRows)
				{
					for (int32 pass = 0; pass < rows + HeadSurfaceData::PROXY_SECTORS; pass++)
					{
						bool anyEmpty = false;
						std::vector<float> filled(table, table + (size_t)rows * HeadSurfaceData::PROXY_SECTORS);
						for (int32 rIdx = 0; rIdx < rows; rIdx++)
						{
							for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++)
							{
								size_t at = (size_t)rIdx * HeadSurfaceData::PROXY_SECTORS + (size_t)a;
								if (table[at] > 0.0f) continue;
								float best = 0.0f;
								int32 left = (a + HeadSurfaceData::PROXY_SECTORS - 1) % HeadSurfaceData::PROXY_SECTORS;
								int32 right = (a + 1) % HeadSurfaceData::PROXY_SECTORS;
								best = max(best, table[(size_t)rIdx * HeadSurfaceData::PROXY_SECTORS + (size_t)left]);
								best = max(best, table[(size_t)rIdx * HeadSurfaceData::PROXY_SECTORS + (size_t)right]);
								if (rIdx > 0 || wrapRows) best = max(best, table[(size_t)((rIdx + rows - 1) % rows) * HeadSurfaceData::PROXY_SECTORS + (size_t)a]);
								if (rIdx + 1 < rows || wrapRows) best = max(best, table[(size_t)((rIdx + 1) % rows) * HeadSurfaceData::PROXY_SECTORS + (size_t)a]);
								if (best > 0.0f) filled[at] = best;
								else anyEmpty = true;
							}
						}
						std::copy(filled.begin(), filled.end(), table);
						if (!anyEmpty) break;
					}
				};
				fillHoles(&headSurface.proxyRadius[0][0], HeadSurfaceData::PROXY_SLICES, false);
				fillHoles(&headSurface.sphereRadius[0][0], HeadSurfaceData::SPHERE_BANDS, false);

				// Extend the lowest populated neck slice straight down so shoulder-length hair cannot enter the neck below the cut
				int32 lowestPopulated = -1;
				for (int32 sl = 0; sl < HeadSurfaceData::PROXY_SLICES; sl++)
				{
					float sumR = 0.0f;
					for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++) sumR += headSurface.proxyRadius[sl][a];
					if (sumR > 0.05f)
					{
						lowestPopulated = sl;
						break;
					}
				}
				if (lowestPopulated > 0)
				{
					for (int32 sl = 0; sl < lowestPopulated; sl++)
					{
						for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++)
						{
							headSurface.proxyRadius[sl][a] = max(headSurface.proxyRadius[sl][a], headSurface.proxyRadius[lowestPopulated][a]);
						}
					}
				}

				// Find the widest slice of the cranium (upper half of head mesh, so shoulders/clavicle do not dominate)
				float bestAvgR = -1.0f;
				int32 craniumStartSlice = max(max(0, lowestPopulated), headSurface.SliceForZ(midZ));
				int32 bestSlice = craniumStartSlice;
				for (int32 sl = craniumStartSlice; sl < HeadSurfaceData::PROXY_SLICES; sl++)
				{
					float avgR = 0.0f;
					for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++) avgR += headSurface.proxyRadius[sl][a];
					avgR /= (float)HeadSurfaceData::PROXY_SECTORS;
					if (avgR > bestAvgR)
					{
						bestAvgR = avgR;
						bestSlice = sl;
					}
				}
				headSurface.widestZ = headSurface.SliceCentreZ(bestSlice);

				// Measure along the doll's up axis. Morphs rewrite the doll's bind data; the current pose is the space of the skinned mesh.
				const Vec3 partingUp = NormalizeOr(TransformDirection(model, Vec3{ 0.0f, 0.0f, scale.z < 0.0f ? -1.0f : 1.0f }), Vec3{ 0.0f, 0.0f, 1.0f });
				headSurface.partingUp = partingUp;
				float lowH = 1.0e9f, highH = -1.0e9f;
				for (size_t i = 0; i < vertices.nElements; ++i)
				{
					if (!used[i]) continue;
					float h = Dot(headSurface.verts[i], partingUp);
					lowH = min(lowH, h);
					highH = max(highH, h);
				}

				cstr headBoneName = config.doll.gaze.headChain.c_str();
				for (cstr c = headBoneName; *c; ++c)
				{
					if (*c == ' ' || *c == ',') headBoneName = c + 1;
				}

				PartingHeightAverage configuredEyes, genericEyes, ears, otherEars;
				bool hasHeadBone = false;
				Vec3 headBonePos = headSurface.craniumCentre;

				// Look first on the head, then on the body and the other appendages for landmarks that the head skeleton does not contain.
				std::vector<ROID> featureEntities;
				featureEntities.push_back(head);
				if (bodyId && bodyId != head) featureEntities.push_back(bodyId);
				for (int32 i = 0; i < appendageCount; ++i)
				{
					ROID id = appendageIds[i];
					if (id && id != head && id != bodyId) featureEntities.push_back(id);
				}
				for (ROID entity : featureEntities)
				{
					auto featureBody = entity ? API::ForIBodyComponent::Get(entity) : Ref<IBodyComponent>();
					auto featureSkeleton = entity ? API::ForISkeletonComponent::Get(entity) : Ref<ISkeletonComponent>();
					if (!featureBody || !featureSkeleton) continue;
					auto* featureModel = featureSkeleton->DollSubModel();
					auto* featurePose = featureSkeleton->DollPose();
					if (!featureModel || !featurePose) continue;
					auto featureBones = featureModel->GetBoneArray();
					if (featurePose->BoneCount() != (int32)featureBones.nElements) continue;

					PartingHeightAverage localConfigured, localGeneric, localEars, localOtherEars;
					const Matrix4x4 featureTransform = featureBody->Model();
					const Vec3 featureScale = featureBody->Scale();
					for (size_t b = 0; b < featureBones.nElements; ++b)
					{
						cstr bn = featureBones.data[b].boneName;
						if (!bn || !*bn) continue;
						bool isHead = entity == head && *headBoneName && EqI(bn, headBoneName);
						bool configuredEye = PartingListContains(config.doll.gaze.eyes.c_str(), bn);
						bool genericEye = !configuredEye && PartingFeatureName(bn, false);
						bool numberedEar = false;
						bool ear = PartingFeatureName(bn, true, &numberedEar);
						if (!isHead && !configuredEye && !genericEye && !ear) continue;

						Vec3 bp = featurePose->GetBoneWorld((int32)b).GetPosition();
						Vec3 scaledBone{ bp.x * featureScale.x, bp.y * featureScale.y, bp.z * featureScale.z };
						Vec3 wp = TransformPosition(featureTransform, scaledBone);
						float h = Dot(wp, partingUp);
						if (!isfinite(h) || h <= lowH || h >= highH) continue;
						if (isHead)
						{
							hasHeadBone = true;
							headBonePos = wp;
						}
						if (configuredEye) localConfigured.Add(h);
						if (genericEye) localGeneric.Add(h);
						if (ear)
						{
							if (numberedEar) localOtherEars.Add(h);
							else localEars.Add(h);
						}
					}
					if (configuredEyes.count == 0) configuredEyes = localConfigured;
					if (genericEyes.count == 0) genericEyes = localGeneric;
					if (ears.count == 0) ears = localEars;
					if (otherEars.count == 0) otherEars = localOtherEars;
				}

				const PartingHeightAverage& eyes = configuredEyes.count > 0 ? configuredEyes : genericEyes;
				const PartingHeightAverage& earLevel = ears.count > 0 ? ears : otherEars;
				float frontH = 0.0f;
				if (eyes.count > 0) frontH = eyes.Value();
				else if (earLevel.count > 0) frontH = earLevel.Value();
				else if (hasHeadBone)
				{
					float baseH = Dot(headBonePos, partingUp);
					frontH = baseH + 0.37f * (highH - baseH);
				}
				else
				{
					// Base the fallback on the breadth of the upper cranium, not on how far the face mesh extends down the neck.
					Vec3 lateral = NormalizeOr(Cross(partingUp, headSurface.headFront), Vec3{ 0.0f, 1.0f, 0.0f });
					float lateralMin = 1.0e9f, lateralMax = -1.0e9f;
					for (size_t i = 0; i < vertices.nElements; ++i)
					{
						if (!used[i]) continue;
						const Vec3& wp = headSurface.verts[i];
						if (Dot(wp, partingUp) < 0.5f * (lowH + highH)) continue;
						float l = Dot(wp, lateral);
						lateralMin = min(lateralMin, l);
						lateralMax = max(lateralMax, l);
					}
					float breadth = lateralMax > lateralMin ? lateralMax - lateralMin : 0.0f;
					float depth = breadth > 0.01f ? 0.58f * breadth : 0.3f * (highH - lowH);
					frontH = max(lowH, highH - depth);
				}
				if (eyes.count > 0 && earLevel.count > 0) frontH = max(frontH, earLevel.Value());

				// The scalp at the back of the head extends down to roughly the nape hairline, well below the ears.
				float capDepth = max(0.0f, highH - frontH);
				float backH = hasHeadBone ? (Dot(headBonePos, partingUp) - 0.45f * capDepth) : (frontH - 1.05f * capDepth);
				backH = clamp(backH, max(lowH, frontH - 1.25f * capDepth), frontH);
				headSurface.partingFrontHeight = frontH;
				headSurface.partingBackHeight = backH;
				headSurface.partingCentre = hasHeadBone ? headBonePos : headSurface.craniumCentre;

				// Below the widest part of the cranium the hull never narrows as it descends, so falling hair clears the jaw, ears and neck
				for (int32 sl = bestSlice - 1; sl >= 0; sl--)
				{
					for (int32 a = 0; a < HeadSurfaceData::PROXY_SECTORS; a++)
					{
						headSurface.proxyRadius[sl][a] = max(headSurface.proxyRadius[sl][a], headSurface.proxyRadius[sl + 1][a]);
					}
				}
				headSurface.BuildPickGrid();
				headSurface.valid = !headSurface.tris.empty();
				partings->InvalidateHover();
			}

			void BuildCardMesh(PlacedHairCard& card)
			{
				if (!cardTextures) return;
				cardTextures->EnsureGenerated(cardSettings);

				const float L = clamp(card.length, HAIR_CARD_MIN_LENGTH, HAIR_CARD_MAX_LENGTH);
				const float tipW = clamp(card.tipWidth, HAIR_CARD_MIN_TIP_WIDTH, HAIR_CARD_MAX_TIP_WIDTH);
				const float rootW = min(0.028f, tipW);
				const int32 segCount = clamp((int32)roundf((float)HAIR_CARD_MIN_SEGMENTS + (float)(HAIR_CARD_MAX_SEGMENTS - HAIR_CARD_MIN_SEGMENTS) * (L - HAIR_CARD_MIN_LENGTH) / (HAIR_CARD_MAX_LENGTH - HAIR_CARD_MIN_LENGTH)), HAIR_CARD_MIN_SEGMENTS, HAIR_CARD_MAX_SEGMENTS);

				// Fine draped integration along the scalp, then falling under gravity past the widest part of the head
				const int32 fineSteps = max(16, (int32)ceilf(L / 0.004f));
				const float ds = L / (float)fineSteps;
				std::vector<Vec3> finePos((size_t)fineSteps + 1);
				std::vector<Vec3> fineNorm((size_t)fineSteps + 1);

				Vec3 rootN = NormalizeOr(card.rootNormal, Vec3{ 0.0f, 0.0f, 1.0f });
				Vec3 grav{ 0.0f, 0.0f, -1.0f };
				Vec3 dir = grav - rootN * Dot(grav, rootN);
				if (LengthSq(dir) < 0.006f)
				{
					Vec3 radial{ card.rootPos.x - headSurface.axisOrigin.x, card.rootPos.y - headSurface.axisOrigin.y, 0.0f };
					if (LengthSq(radial) < 1.0e-5f) radial = -headSurface.headFront;
					dir = radial - rootN * Dot(radial, rootN);
				}
				dir = NormalizeOr(dir, Vec3{ 0.0f, 0.0f, -1.0f });

				// The root sits exactly on the anchor. Near the root the hull is pulled in by however far it stands outside the anchor,
				// and that correction fades out over the first couple of centimetres, so the card meets the hull without lifting off the scalp.
				const float rootExcess = headSurface.valid ? max(0.0f, headSurface.HullExcess(card.rootPos)) : 0.0f;
				auto rootBlend = [&](float s) -> float
				{
					return SmoothStep01(s / HAIR_CARD_ROOT_BLEND);
				};
				auto shrinkAt = [&](float s) -> float
				{
					return rootExcess * (1.0f - rootBlend(s));
				};
				auto clearanceAt = [&](float s) -> float
				{
					return HAIR_CARD_CLEARANCE * rootBlend(s);
				};

				Vec3 p = card.rootPos;
				finePos[0] = p;
				fineNorm[0] = rootN;
				bool detached = false;
				float travelled = 0.0f;

				for (int32 i = 1; i <= fineSteps; i++)
				{
					travelled += ds;
					float clearance = clearanceAt(travelled);
					float shrink = shrinkAt(travelled);

					float proxyR = 0.0f;
					float dRdz = 0.0f;
					Vec3 surfN = rootN;
					if (headSurface.valid)
					{
						headSurface.QueryProxy(p, OUT proxyR, OUT dRdz, OUT surfN);
					}

					// Past the widest part of the head (where the local surface starts sloping inward beneath the equator), let gravity take over
					if (!detached && (p.z <= headSurface.widestZ - 0.005f || dRdz > 0.08f))
					{
						detached = true;
					}

					if (!detached)
					{
						// Follow the scalp surface smoothly toward gravity
						Vec3 gravTan = grav - surfN * Dot(grav, surfN);
						if (LengthSq(gravTan) > 1.0e-4f)
						{
							dir = NormalizeOr(dir + NormalizeOr(gravTan, dir) * 0.25f, dir);
						}
						Vec3 projDir = dir - surfN * Dot(dir, surfN);
						if (LengthSq(projDir) > 1.0e-4f) dir = NormalizeOr(projDir, dir);
					}
					else
					{
						// Hang freely under gravity, smoothly turning vertical
						dir = NormalizeOr(dir + grav * 0.35f, grav);
					}

					// Each step progresses downward, so the card never runs out sideways
					if (dir.z > -0.02f)
					{
						dir.z = -0.02f;
						dir = NormalizeOr(dir, grav);
					}

					p = p + dir * ds;

					if (headSurface.valid)
					{
						Vec3 pushN = surfN;
						headSurface.PushOutside(p, clearance, &pushN, shrink);

						// While still hugging the upper scalp dome, prevent drifting off tangentially
						if (!detached && pushN.z > 0.12f)
						{
							float dx = p.x - headSurface.axisOrigin.x;
							float dy = p.y - headSurface.axisOrigin.y;
							float r = hypotf(dx, dy);
							float curProxyR = 0.0f;
							float curDrDz = 0.0f;
							Vec3 curN = pushN;
							headSurface.QueryProxy(p, OUT curProxyR, OUT curDrDz, OUT curN);
							if (curDrDz < 0.05f && r > curProxyR + clearance + 0.002f && p.z < headSurface.crownZ - 0.005f && !headSurface.UseSphere(p))
							{
								float targetR = max(0.0f, curProxyR - shrink) + clearance;
								p.x = headSurface.axisOrigin.x + (dx / r) * targetR;
								p.y = headSurface.axisOrigin.y + (dy / r) * targetR;
							}
						}
						surfN = pushN;
					}


					finePos[(size_t)i] = p;
					fineNorm[(size_t)i] = NormalizeOr(surfN, fineNorm[(size_t)(i - 1)]);
				}

				// Resample base draped curve to segCount + 1 evenly spaced stations
				std::vector<float> arc((size_t)fineSteps + 1, 0.0f);
				for (int32 i = 1; i <= fineSteps; i++)
				{
					arc[(size_t)i] = arc[(size_t)(i - 1)] + Length(finePos[(size_t)i] - finePos[(size_t)(i - 1)]);
				}
				float totalArc = max(1.0e-4f, arc.back());

				const int32 rows = segCount + 1;
				Vec3 pos[HairCardOverlay::MAX_ROWS] = {};
				Vec3 norm[HairCardOverlay::MAX_ROWS] = {};
				Vec3 tang[HairCardOverlay::MAX_ROWS] = {};
				Vec3 side[HairCardOverlay::MAX_ROWS] = {};

				int32 cursor = 0;
				for (int32 k = 0; k < rows; k++)
				{
					float targetS = totalArc * ((float)k / (float)segCount);
					while (cursor < fineSteps - 1 && arc[(size_t)(cursor + 1)] < targetS) cursor++;
					float segLen = max(1.0e-6f, arc[(size_t)(cursor + 1)] - arc[(size_t)cursor]);
					float alpha = clamp((targetS - arc[(size_t)cursor]) / segLen, 0.0f, 1.0f);
					pos[k] = finePos[(size_t)cursor] + (finePos[(size_t)(cursor + 1)] - finePos[(size_t)cursor]) * alpha;
					norm[k] = NormalizeOr(fineNorm[(size_t)cursor] + (fineNorm[(size_t)(cursor + 1)] - fineNorm[(size_t)cursor]) * alpha, rootN);
				}

				// Compute initial tangents & sides for lateral waviness and end curl
				for (int32 k = 0; k < rows; k++)
				{
					Vec3 t = (k == 0) ? (pos[1] - pos[0]) : (k == rows - 1 ? (pos[k] - pos[k - 1]) : (pos[k + 1] - pos[k - 1]));
					tang[k] = NormalizeOr(t, Vec3{ 0.0f, 0.0f, -1.0f });
					Vec3 sVec = Cross(norm[k], tang[k]);
					if (LengthSq(sVec) < 1.0e-5f) sVec = Cross(Vec3{ 1.0f, 0.0f, 0.0f }, tang[k]);
					side[k] = NormalizeOr(sVec, Vec3{ 1.0f, 0.0f, 0.0f });
					norm[k] = NormalizeOr(Cross(tang[k], side[k]), norm[k]);
				}

				// Apply lateral waviness (Numpad 1..9, independent lateralSeed)
				if (card.lateralLevel > 1)
				{
					float latStrength = (float)(clamp(card.lateralLevel, 1, 9) - 1) / 8.0f;
					uint32 rng = SplitMix32Card(card.lateralSeed ^ 0x517CC1B7u);
					float sign = CardRand01(rng) < 0.5f ? -1.0f : 1.0f;
					float freq1 = 1.0f + 1.5f * CardRand01(rng);
					float phase1 = 2.0f * PI() * CardRand01(rng);
					float freq2 = 2.0f + 2.2f * CardRand01(rng);
					float phase2 = 2.0f * PI() * CardRand01(rng);
					float drift = (CardRand01(rng) * 2.0f - 1.0f) * 0.45f;
					float maxAmp = latStrength * min(0.048f, 0.010f + 0.12f * L);

					for (int32 k = 1; k < rows; k++)
					{
						float v = (float)k / (float)segCount;
						float env = SmoothStep01(v / 0.18f);
						float wave = sign * (0.65f * sinf(2.0f * PI() * freq1 * v + phase1) + 0.35f * sinf(2.0f * PI() * freq2 * v + phase2) + drift * v);
						pos[k] = pos[k] + side[k] * (maxAmp * env * wave);
						float s = v * L;
						headSurface.PushOutside(pos[k], clearanceAt(s), &norm[k], shrinkAt(s));
					}
				}

				// Apply end curl/bend toward the tip (Top-row 1..9, independent curlSeed)
				if (card.curlLevel > 1)
				{
					float curlStrength = (float)(clamp(card.curlLevel, 1, 9) - 1) / 8.0f;
					uint32 rng = SplitMix32Card(card.curlSeed ^ 0x2F6E2B1u);
					float outSign = CardRand01(rng) < 0.65f ? 1.0f : -1.0f; // Slightly favour outward flip so it reads clearly against the head
					float sideFlick = (CardRand01(rng) * 2.0f - 1.0f) * 0.70f;
					float curlStart = 0.32f + 0.18f * CardRand01(rng);
					float liftBias = 0.18f + 0.25f * CardRand01(rng);
					float maxCurl = curlStrength * min(0.068f, 0.010f + 0.19f * L);

					for (int32 k = 1; k < rows; k++)
					{
						float v = (float)k / (float)segCount;
						if (v <= curlStart) continue;
						float t = (v - curlStart) / max(0.05f, 1.0f - curlStart);
						float w = t * t;
						Vec3 bendDir = norm[k] * outSign + side[k] * sideFlick - tang[k] * (liftBias * t);
						pos[k] = pos[k] + bendDir * (maxCurl * w);
						float s = v * L;
						headSurface.PushOutside(pos[k], clearanceAt(s), &norm[k], shrinkAt(s));
					}
				}

				// Recompute smooth ribbon frames from final displaced centreline
				for (int32 k = 0; k < rows; k++)
				{
					Vec3 t = (k == 0) ? (pos[1] - pos[0]) : (k == rows - 1 ? (pos[k] - pos[k - 1]) : (pos[k + 1] - pos[k - 1]));
					tang[k] = NormalizeOr(t, Vec3{ 0.0f, 0.0f, -1.0f });
					if (k == 0)
					{
						Vec3 s0 = Cross(rootN, tang[0]);
						if (LengthSq(s0) < 1.0e-5f) s0 = Cross(Vec3{ 1.0f, 0.0f, 0.0f }, tang[0]);
						side[0] = NormalizeOr(s0, Vec3{ 1.0f, 0.0f, 0.0f });
						norm[0] = NormalizeOr(Cross(tang[0], side[0]), rootN);
					}
					else
					{
						// Parallel transport previous side vector so the ribbon stays twist-free
						Vec3 prevS = side[k - 1] - tang[k] * Dot(side[k - 1], tang[k]);
						if (LengthSq(prevS) < 1.0e-5f) prevS = Cross(norm[k], tang[k]);
						side[k] = NormalizeOr(prevS, side[k - 1]);
						norm[k] = NormalizeOr(Cross(tang[k], side[k]), norm[k - 1]);
					}
				}

				// Emit 3 vertices per row (2 quads across) with subtle centre arch and head/neck clearance on edges
				ObjectVertex grid[HairCardOverlay::MAX_ROWS][3] = {};
				const auto mat = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);
				card.rowCount = rows;
				card.pickBounds.Empty();

				for (int32 k = 0; k < rows; k++)
				{
					float v = (float)k / (float)segCount;
					float halfW = 0.5f * (rootW + (tipW - rootW) * SmoothStep01(v));
					float arch = min(0.0025f, halfW * 0.12f);
					float s = v * L;
					float clearance = clearanceAt(s);
					float shrink = shrinkAt(s);
					if (k == 0) arch = 0.0f;

					Vec3 pL = pos[k] - side[k] * halfW;
					Vec3 pC = pos[k] + norm[k] * arch;
					Vec3 pR = pos[k] + side[k] * halfW;

					if (headSurface.valid)
					{
						headSurface.PushOutside(pL, clearance * 0.85f, nullptr, shrink);
						headSurface.PushOutside(pC, clearance, nullptr, shrink);
						headSurface.PushOutside(pR, clearance * 0.85f, nullptr, shrink);
					}
					if (k == 0) pC = card.rootPos;

					card.leftEdge[k] = pL;
					card.centreLine[k] = pC;
					card.rightEdge[k] = pR;
					card.pickBounds << pL;
					card.pickBounds << pC;
					card.pickBounds << pR;

					Vec3 nL = NormalizeOr(norm[k] - side[k] * 0.15f, norm[k]);
					Vec3 nC = norm[k];
					Vec3 nR = NormalizeOr(norm[k] + side[k] * 0.15f, norm[k]);

					float us[3] = { 0.0f, 0.5f, 1.0f };
					Vec3 ps[3] = { pL, pC, pR };
					Vec3 ns[3] = { nL, nC, nR };
					for (int32 c = 0; c < 3; c++)
					{
						ObjectVertex ov{};
						ov.position = ps[c];
						ov.normal = ns[c];
						ov.uv = Vec2{ us[c], v };
						ov.material = mat;
						grid[k][c] = ov;
					}
				}

				auto& mb = platform.graphics.meshes;
				if (card.meshName.length() == 0)
				{
					// Serial numbers are never reused, so removing another card does not change or take over this card's name
					for (;;)
					{
						char nameBuf[64];
						SafeFormat(nameBuf, "animatrix.hair.card.%u", nextCardMeshSerial++);
						ID_SYS_MESH existingId;
						AABB existingBounds{};
						if (!mb.TryGetByName(nameBuf, OUT existingId, OUT existingBounds))
						{
							card.meshName = nameBuf;
							break;
						}
					}
				}

				card.pickTris.clear();
				card.pickTris.reserve((size_t)(segCount * HAIR_CARD_ACROSS_QUADS * 2));

				mb.Begin(to_fstring(card.meshName));
				for (int32 k = 0; k < segCount; k++)
				{
					for (int32 c = 0; c < HAIR_CARD_ACROSS_QUADS; c++)
					{
						const ObjectVertex& a = grid[k][c];
						const ObjectVertex& b = grid[k][c + 1];
						const ObjectVertex& d = grid[k + 1][c];
						const ObjectVertex& e = grid[k + 1][c + 1];
						mb.AddTriangle(a, b, e);
						mb.AddTriangle(a, e, d);
						card.pickTris.push_back(PlacedHairCard::PickTri{ a.position, b.position, e.position });
						card.pickTris.push_back(PlacedHairCard::PickTri{ a.position, e.position, d.position });
					}
				}
				mb.End(false, false);

				ID_SYS_MESH meshId;
				AABB meshBounds{};
				if (mb.TryGetByName(card.meshName.c_str(), OUT meshId, OUT meshBounds))
				{
					mb.SetShadowCasting(to_fstring(card.meshName), true);
					RAL::RALMeshSection section{};
					section.firstVertex = 0;
					section.vertexCount = (uint32)(segCount * HAIR_CARD_ACROSS_QUADS * 6);
					section.colour = cardTextures->ColourTexture();
					section.hairPalette = cardTextures->PaletteTexture();
					section.normal = cardTextures->NormalTexture();
					section.srmf = cardTextures->SrmfTexture();
					section.hairTangent = cardTextures->TangentTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					section.isHidden = false;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
				}

				if (!card.entityId || !platform.world.ECS.IsActive(card.entityId))
				{
					card.entityId = platform.world.ECS.NewROID();
					auto cardBody = API::ForIBodyComponent::Add(card.entityId);
					cardBody->SetModelMatrix(Matrix4x4::Identity());
					cardBody->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
					cardBody->SetMeshByName(to_fstring(card.meshName));
				}
				else if (auto cardBody = API::ForIBodyComponent::Get(card.entityId))
				{
					cardBody->SetMeshByName(to_fstring(card.meshName));
				}

				card.segmentCount = segCount;
				card.triangleCount = segCount * HAIR_CARD_ACROSS_QUADS * 2;
				card.hasMesh = true;
				card.dirty = false;
			}

			void UpdateCardEmissive()
			{
				for (size_t i = 0; i < placedCards.size(); i++)
				{
					if (auto cardBody = API::ForIBodyComponent::Get(placedCards[i].entityId))
					{
						cardBody->SetEmissive((int32)i == selectedCardIndex ? 0.18f : 0.0f);
					}
				}
				if (previewCard.entityId)
				{
					if (auto cardBody = API::ForIBodyComponent::Get(previewCard.entityId))
					{
						cardBody->SetEmissive(0.12f);
					}
				}
			}

			bool TryBuildScreenRay(Vec2i cursor, OUT Vec3& eye, OUT Vec3& dir)
			{
				GuiMetrics metrics{};
				platform.graphics.renderer.GetGuiMetrics(metrics);
				if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return false;
				UpdateCamera();
				Vec2 frustum;
				frustum.x = 2.0f * (cursor.x + 0.5f) / (float)metrics.screenSpan.x - 1.0f;
				frustum.y = 1.0f - 2.0f * (cursor.y + 0.5f) / (float)metrics.screenSpan.y;
				auto& camera = platform.graphics.camera;
				camera.GetPosition(OUT eye);
				camera.GetPixelDirection(frustum, OUT dir);
				return LengthSq(dir) > 1.0e-8f;
			}

			PlacedHairCard* ActiveEditableCard()
			{
				if (!isActive || showHair) return nullptr;
				if (isPlanting) return &previewCard;
				if (selectedCardIndex >= 0 && (size_t)selectedCardIndex < placedCards.size()) return &placedCards[(size_t)selectedCardIndex];
				return nullptr;
			}

			const PlacedHairCard* ActiveEditableCardConst() const
			{
				if (!isActive || showHair) return nullptr;
				if (isPlanting) return &previewCard;
				if (selectedCardIndex >= 0 && (size_t)selectedCardIndex < placedCards.size()) return &placedCards[(size_t)selectedCardIndex];
				return nullptr;
			}

			void SyncDefaultsFromCard(const PlacedHairCard& card)
			{
				activeLength = card.length;
				activeTipWidth = card.tipWidth;
				activeLateralLevel = card.lateralLevel;
				activeLateralSeed = card.lateralSeed;
				activeCurlLevel = card.curlLevel;
				activeCurlSeed = card.curlSeed;
			}

			void RebuildDirtyCards()
			{
				bool sceneChanged = false;
				for (auto& card : placedCards)
				{
					if (card.dirty)
					{
						BuildCardMesh(card);
						sceneChanged = true;
					}
				}
				if (isPlanting && hasPreviewHit && previewCard.dirty)
				{
					BuildCardMesh(previewCard);
					sceneChanged = true;
				}
				UpdateCardEmissive();
				if (sceneChanged) RebuildSceneList();
			}

			ROID HeadEntity() const
			{
				return headAppendage >= 0 ? appendageIds[headAppendage] : bodyId;
			}

			void RebuildSceneList()
			{
				if (!isActive) return;
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				ROID head = hasDoll ? HeadEntity() : ROID();
				if (head) sb.AddDynamicObject(head);
				if (hasDoll && showHair)
				{
					if (isApplied && appliedHairCount > 0)
					{
						for (int32 i = 0; i < appliedHairCount; i++)
						{
							if (appliedHairIds[i]) sb.AddDynamicObject(appliedHairIds[i]);
						}
					}
					else
					{
						for (int32 i = 0; i < hairAppendageCount; i++)
						{
							ROID hid = appendageIds[hairAppendages[i]];
							if (hid) sb.AddDynamicObject(hid);
						}
					}
				}
				if (hasDoll && !showHair)
				{
					for (const auto& card : placedCards)
					{
						if (card.hasMesh && card.entityId) sb.AddDynamicObject(card.entityId);
					}
					if (isPlanting && hasPreviewHit && previewCard.hasMesh && previewCard.entityId)
					{
						sb.AddDynamicObject(previewCard.entityId);
					}
					if (isViewingBakedModel && bakedEntityId)
					{
						sb.AddDynamicObject(bakedEntityId);
					}
					else
					{
						if (partings) partings->AppendSceneEntities(sb);
						if (buns) buns->AppendSceneEntities(sb);
					}
				}
			}

			// The visible head: the vertices of the LOD 0 triangles that are drawn, mostly weighted to the last bone of the head chain or to its children
			void ComputeHeadBounds()
			{
				Vec3 centre{ 0.0f, 0.0f, 1.5f };
				headBounds.Empty();
				headBounds << Vec3{ -0.2f, -0.2f, 1.3f };
				headBounds << Vec3{ 0.2f, 0.2f, 1.7f };

				ROID head = hasDoll ? HeadEntity() : ROID();
				auto body = head ? API::ForIBodyComponent::Get(head) : Ref<IBodyComponent>();
				if (body)
				{
					const Matrix4x4 model = body->Model();
					const Vec3 scale = body->Scale();
					bool found = false;
					AABB visible;
					visible.Empty();

					auto skeleton = API::ForISkeletonComponent::Get(head);
					auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (subModel && subModel->GetLODCount() > 0)
					{
						cstr subName = headAppendage >= 0 ? config.doll.appendages[headAppendage].c_str() : config.doll.body.c_str();
						auto bones = subModel->GetBoneArray();
						std::vector<uint8> isHeadBone(bones.nElements, 0);
						int32 headBone = -1;
						cstr chain = config.doll.gaze.headChain.c_str();
						cstr last = chain;
						for (int32 i = 0; chain[i]; i++)
						{
							if (chain[i] == ' ' || chain[i] == ',') last = chain + i + 1;
						}
						if (*last)
						{
							for (size_t b = 0; b < bones.nElements; b++)
							{
								if (Eq(bones.data[b].boneName, last))
								{
									headBone = (int32)b;
									break;
								}
							}
						}
						for (size_t b = 0; b < bones.nElements; b++)
						{
							int32 parent = bones.data[b].parentBoneId;
							if ((int32)b == headBone || (parent >= 0 && parent < (int32)b && isHeadBone[(size_t)parent]))
							{
								isHeadBone[(size_t)b] = 1;
							}
						}

						std::vector<Matrix4x4> skin;
						if (pose && pose->BoneCount() == (int32)bones.nElements)
						{
							skin.reserve(bones.nElements);
							for (size_t b = 0; b < bones.nElements; b++) skin.push_back(pose->GetSkinMatrix((int32)b));
						}

						const Geometry::ILod& lod = subModel->Lod(0);
						auto vertices = lod.GetVertexArray();
						std::vector<uint8> used(vertices.nElements, 0);
						for (int32 s = 0; s < lod.GetSectionCount(); s++)
						{
							if (SectionIsHiddenInConfig(subName, s)) continue;
							if (headIsCutBody && SectionIsHair(subName, s)) continue;
							auto triangles = lod.GetSection(s).GetTriangleArray();
							for (size_t i = 0; i < triangles.nElements; i++)
							{
								const Geometry::Triangle& tri = triangles.data[i];
								int32 corners[3] = { tri.A, tri.B, tri.C };
								for (int32 k = 0; k < 3; k++)
								{
									if (corners[k] >= 0 && (size_t)corners[k] < vertices.nElements) used[(size_t)corners[k]] = 1;
								}
							}
						}

						AABB headOnly;
						headOnly.Empty();
						bool foundHead = false;
						for (size_t i = 0; i < vertices.nElements; i++)
						{
							if (!used[i]) continue;
							const Geometry::Vertex& v = vertices.data[i];
							float totalWeight = 0.0f;
							float headWeight = 0.0f;
							float skinWeight = 0.0f;
							Vec3 skinned{ 0.0f, 0.0f, 0.0f };
							for (int32 k = 0; k < Geometry::Vertex::MAX_INFLUENCES; k++)
							{
								const Geometry::Influence& inf = v.influences[k];
								if (inf.weight <= 0) continue;
								float w = (float)inf.weight;
								totalWeight += w;
								if (inf.boneId >= 0 && (size_t)inf.boneId < bones.nElements)
								{
									if (isHeadBone[(size_t)inf.boneId]) headWeight += w;
									if (!skin.empty())
									{
										skinned += TransformPosition(skin[(size_t)inf.boneId], v.position) * w;
										skinWeight += w;
									}
								}
							}
							Vec3 p = skinWeight > 0.0f ? skinned / skinWeight : v.position;
							Vec3 scaled{ p.x * scale.x, p.y * scale.y, p.z * scale.z };
							Vec3 world = TransformPosition(model, scaled);
							visible << world;
							found = true;
							if (totalWeight > 0.0f && headWeight * 2.0f >= totalWeight)
							{
								headOnly << world;
								foundHead = true;
							}
						}
						if (foundHead) visible = headOnly;
					}

					if (!found)
					{
						visible.Empty();
						AABB meshBounds = platform.graphics.meshes.Bounds(body->Mesh());
						for (int32 c = 0; c < 8; c++)
						{
							Vec3 p{
								((c & 1) ? meshBounds.maxXYZ.x : meshBounds.minXYZ.x) * scale.x,
								((c & 2) ? meshBounds.maxXYZ.y : meshBounds.minXYZ.y) * scale.y,
								((c & 4) ? meshBounds.maxXYZ.z : meshBounds.minXYZ.z) * scale.z
							};
							visible << TransformPosition(model, p);
						}
					}
					headBounds = visible;
					centre = (visible.minXYZ + visible.maxXYZ) * 0.5f;
				}
				focusPoint = centre;
			}

			void ViewFrame(Vec2i& screen, GuiRect& visible) const
			{
				screen = viewScreen;
				visible = viewVisible;
				if (screen.x <= 0 || screen.y <= 0)
				{
					GuiMetrics metrics{};
					platform.graphics.renderer.GetGuiMetrics(metrics);
					screen = metrics.screenSpan;
					visible = GuiRect{ 0, 0, screen.x, screen.y };
				}
				if (screen.x <= 0 || screen.y <= 0)
				{
					screen = Vec2i{ 16, 9 };
					visible = GuiRect{ 0, 0, 16, 9 };
				}
				visible.left = clamp(visible.left, 0, screen.x);
				visible.right = clamp(visible.right, 0, screen.x);
				visible.top = clamp(visible.top, 0, screen.y);
				visible.bottom = clamp(visible.bottom, 0, screen.y);
				if (visible.right <= visible.left || visible.bottom <= visible.top)
				{
					visible = GuiRect{ 0, 0, screen.x, screen.y };
				}
			}

			// Places the camera at the preset angle and moves it sideways so that the head is in the middle of the part of the screen the panels leave free.
			// The distance puts every corner of the head's bounds inside that part, with a margin around the head
			void PlaceAngle(Degrees azimuthFromFront, Degrees elevation)
			{
				lastAzimuth = azimuthFromFront;
				lastElevation = elevation;
				isPresetView = true;

				Vec3 front = NormalizeOr(TransformDirection(dollModelMatrix, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
				front.z = 0.0f;
				front = NormalizeOr(front, Vec3{ 1, 0, 0 });
				Radians baseAngle{ atan2f(front.y, front.x) };
				Radians a{ baseAngle.radians + azimuthFromFront.ToRadians().radians };
				Radians e = elevation.ToRadians();
				Vec3 offset{ Cos(e) * Cos(a), Cos(e) * Sin(a), Sin(e) };
				Radians lookYaw{ 0 };
				Radians lookPitch{ 0 };
				Maths::Kinematics::GetYawPitchInFrame(-offset, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
				viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
				viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };

				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);

				Vec2i screen{ 0, 0 };
				GuiRect visible;
				ViewFrame(OUT screen, OUT visible);
				float sw = (float)screen.x;
				float sh = (float)screen.y;
				float tanX = Tan(Radians{ config.stage.cameraFov.ToRadians().radians * 0.5f });
				float tanY = tanX * sh / sw;

				// The centre and half size of the free area in the projection's -1..1 coordinates, y up
				float midX = ((float)visible.left + (float)visible.right) / sw - 1.0f;
				float midY = 1.0f - ((float)visible.top + (float)visible.bottom) / sh;
				constexpr float HEAD_FILL = 0.78f;
				float halfX = (float)(visible.right - visible.left) / sw * HEAD_FILL;
				float halfY = (float)(visible.bottom - visible.top) / sh * HEAD_FILL;

				float leftLimit = (midX - halfX) * tanX;
				float rightLimit = (midX + halfX) * tanX;
				float bottomLimit = (midY - halfY) * tanY;
				float topLimit = (midY + halfY) * tanY;

				Vec3 span = headBounds.maxXYZ - headBounds.minXYZ;
				float radius = max(0.01f, 0.5f * Length(span));
				float distance = CAMERA_NEAR_PLANE + radius;
				for (int32 c = 0; c < 8; c++)
				{
					Vec3 corner{
						(c & 1) ? headBounds.maxXYZ.x : headBounds.minXYZ.x,
						(c & 2) ? headBounds.maxXYZ.y : headBounds.minXYZ.y,
						(c & 4) ? headBounds.maxXYZ.z : headBounds.minXYZ.z
					};
					Vec3 q = corner - focusPoint;
					float x = Dot(q, right);
					float y = Dot(q, up);
					float z = Dot(q, forward);
					distance = max(distance, CAMERA_NEAR_PLANE * 2.0f - z);
					distance = max(distance, (x - rightLimit * z) / (halfX * tanX));
					distance = max(distance, (leftLimit * z - x) / (halfX * tanX));
					distance = max(distance, (y - topLimit * z) / (halfY * tanY));
					distance = max(distance, (bottomLimit * z - y) / (halfY * tanY));
				}
				defaultViewDistance = distance;
				cameraEye = focusPoint - forward * distance - right * (midX * tanX * distance) - up * (midY * tanY * distance);
				isViewPlaced = true;
			}

			void PlaceDefaultView()
			{
				ComputeHeadBounds();
				PlaceAngle(0_degrees, 6_degrees);
			}

			void UpdateCamera()
			{
				if (!isViewPlaced) PlaceDefaultView();
				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);
				Vec3 back = -forward;

				Matrix4x4 rotation = Matrix4x4::Identity();
				rotation.row0 = Vec4{ right.x, up.x, back.x, 0.0f };
				rotation.row1 = Vec4{ right.y, up.y, back.y, 0.0f };
				rotation.row2 = Vec4{ right.z, up.z, back.z, 0.0f };

				Quat q;
				Matrix4x4::GetRotationQuat(rotation, q);

				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
				camera.SetPosition(cameraEye);
				camera.SetOrientation(q);
			}

			Vec3 PlaceLight(cr_vec3 centre, Degrees azimuthFromFront, Degrees elevation, float radius) const
			{
				Vec3 front = NormalizeOr(TransformDirection(dollModelMatrix, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
				Radians base{ atan2f(front.y, front.x) };
				Radians a{ base.radians + azimuthFromFront.ToRadians().radians };
				Radians e = elevation.ToRadians();
				return centre + Vec3{ radius * Cos(e) * Cos(a), radius * Cos(e) * Sin(a), radius * Sin(e) };
			}

			void SetLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.ClearLights();
				sb.SetClearColour(0.05f, 0.06f, 0.08f, 1.0f);

				auto& li = config.lighting;
				Vec3 centre = focusPoint;
				LightSpec key{};
				key.position = PlaceLight(centre, li.keyAzimuth, li.keyElevation, 3.0f);
				key.direction = NormalizeOr(centre - key.position, Vec3{ 0, 0, -1 });
				key.fov = 45_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.16f, 0.17f, 0.19f, 1.0f);
				key.cutoffAngle = 42_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.4f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 12.0f };
				key.fogConstant = -0.02f;
				key.shadowFudge = 1.0f;

				bool isKeyOn = li.keyIntensity > 0;
				sb.SetLight(key, 0);
				sb.SetLightPriority(0, 100);
				sb.SetLightShadows(0, isKeyOn);
				sb.SetLightEnabled(0, isKeyOn);

				auto spot = [&](int32 slot, Degrees az, Degrees el, float dist, RGBA tint, float intensity, int32 priority)
				{
					SpotlightSpec spec{};
					spec.position = PlaceLight(centre, az, el, dist);
					spec.direction = centre - spec.position;
					spec.colour = tint;
					spec.intensity = intensity;
					spec.range = 10.0f;
					spec.attenuation = 0.02f;
					spec.innerAngle = 32_degrees;
					spec.outerAngle = 58_degrees;
					spec.priority = priority;
					spec.castsShadows = false;
					sb.SetSpotlight(spec, slot);
					sb.SetLightEnabled(slot, intensity > 0);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 3.0f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 3.0f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

		public:
			HairStage(Platform& _platform)
				: platform(_platform)
				, cardTextures(CreateHairCardTextures(_platform))
				, braidTextures(CreateHairBraidTextures(_platform))
				, partings(CreateHairPartingSystem(_platform))
				, buns(CreateHairBunSystem(_platform))
			{
			}

			Matrix4x4 HeadBoneWorldMatrix() const
			{
				if (hasDoll && bodyId)
				{
					auto skel = API::ForISkeletonComponent::Get(bodyId);
					auto* subModel = skel ? skel->DollSubModel() : nullptr;
					auto* pose = skel ? skel->DollPose() : nullptr;
					if (subModel && pose)
					{
						cstr headBoneName = config.doll.gaze.headChain.c_str();
						for (cstr c = headBoneName; *c; ++c)
						{
							if (*c == ' ' || *c == ',') headBoneName = c + 1;
						}
						auto bones = subModel->GetBoneArray();
						for (size_t i = 0; i < bones.nElements; i++)
						{
							if (*headBoneName && EqI(bones.data[i].boneName, headBoneName))
							{
								Matrix4x4 bodyMat = Matrix4x4::Identity();
								if (auto b = API::ForIBodyComponent::Get(bodyId)) bodyMat = b->Model();
								return bodyMat * pose->GetBoneWorld((int32)i);
							}
						}
					}
				}
				return Matrix4x4::Translate(headSurface.craniumCentre);
			}

			void ReleaseBakedView()
			{
				if (bakedEntityId && platform.world.ECS.IsActive(bakedEntityId))
				{
					if (auto b = API::ForIBodyComponent::Get(bakedEntityId))
					{
						b->SetMesh(ID_SYS_MESH::Invalid());
						b->SetTransparency(1.0f);
					}
					platform.world.ECS.Deprecate(bakedEntityId);
				}
				bakedEntityId = ROID();
				if (bakedMeshName.length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(bakedMeshName));
					bakedMeshName = "";
				}
				isViewingBakedModel = false;
				if (braidTextures) braidTextures->SetCombinedMeshDepths("animatrix.hair.baked.preview", std::vector<float>());
			}

			~HairStage()
			{
				if (isActive) Deactivate();
				if (cardTextures) cardTextures->ReleaseGpu();
			}

			void ExportCurrentHair(OUT HairEditorSnapshot& snapshot) const override
			{
				snapshot = HairEditorSnapshot{};
				if (!isActive || !hasDoll) return;

				if (isViewingBakedModel && loadedStyleName.length() > 0)
				{
					snapshot.kind = EHairEditorCarry::Baked;
					snapshot.bakedFile = loadedStyleName;
					return;
				}

				// Show hair displays the doll's own hair, or that hair with the generated strip applied. That is the current hair
				if (showHair)
				{
					snapshot.kind = EHairEditorCarry::Original;
					return;
				}

				Matrix4x4 worldToHead = InvertMatrix(HeadBoneWorldMatrix());
				HairStyleEditableData data{};
				data.cardSettings = cardSettings;
				if (partings) partings->ExportRecords(worldToHead, OUT data.partings);
				if (buns) buns->ExportRecords(worldToHead, OUT data.buns);
				for (const auto& card : placedCards)
				{
					if (!card.hasMesh) continue;
					HairStyleManualCardRecord rec{};
					rec.rootPos = TransformPosition(worldToHead, card.rootPos);
					Vec3 ln = TransformDirection(worldToHead, card.rootNormal);
					float len = Length(ln);
					rec.rootNormal = len > 1.0e-5f ? ln * (1.0f / len) : Vec3{ 0.0f, 0.0f, 1.0f };
					rec.length = card.length;
					rec.tipWidth = card.tipWidth;
					rec.lateralLevel = card.lateralLevel;
					rec.lateralSeed = card.lateralSeed;
					rec.curlLevel = card.curlLevel;
					rec.curlSeed = card.curlSeed;
					data.manualCards.push_back(rec);
				}

				bool hasGeometry = !data.manualCards.empty() || !data.buns.empty();
				for (const auto& part : data.partings)
				{
					if (part.sideGenerated[0] || part.sideGenerated[1]) hasGeometry = true;
				}
				if (!hasGeometry) return; // Nothing built in the editor: leave the locomotion hair as it is

				snapshot.kind = EHairEditorCarry::Editable;
				snapshot.editable = std::move(data);
			}

			void Free() override
			{
				delete this;
			}

			void Build(const AnimatrixConfig& newConfig) override
			{
				bool wasActive = isActive;
				if (wasActive) Deactivate();
				config = newConfig;
				if (wasActive) Activate();
			}

			void Activate() override
			{
				isActive = true;
				showHair = false;
				isApplied = false;
				Deprecate(floorId);
				BuildFloorMesh();
				floorId = CreateBodyEntity(HAIR_FLOOR_MESH);
				if (auto floor = API::ForIBodyComponent::Get(floorId)) floor->SetModelMatrix(Matrix4x4::Identity());
				CreateDoll();
				if (cardTextures) cardTextures->EnsureGenerated(cardSettings);
				isViewPlaced = false;
				PlaceDefaultView();
				RebuildSceneList();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				DestroyPlacedCards();
				if (partings) partings->Clear();
				if (buns) buns->Clear();
				ReleaseBakedView();
				headSurface.Clear();
				DestroyDoll();
				Deprecate(floorId);
				isActive = false;
				isViewPlaced = false;
			}

			bool IsActive() const override { return isActive; }

			void Update(Seconds dt) override
			{
				UNUSED(dt);
				if (!isActive) return;
				UpdateCamera();
			}

			void DragView(int32 dx, int32 dy) override
			{
				if (!isActive) return;
				isPresetView = false;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - dx * DRAG_DEGREES_PER_PIXEL });
				viewPitch = Degrees{ clamp(viewPitch.degrees - dy * DRAG_DEGREES_PER_PIXEL, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				UpdateCamera();
			}

			void MoveView(float forward, float right, float up, float speed, Seconds dt) override
			{
				if (!isActive) return;
				float step = speed * (float)dt;
				if (step <= 0.0f) return;
				isPresetView = false;
				Vec3 fwd = ViewForward();
				Vec3 rgt = NormalizeOr(Cross(fwd, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 delta = fwd * (forward * step) + rgt * (right * step) + Vec3{ 0, 0, up * step };
				cameraEye = cameraEye + delta;
				UpdateCamera();
			}

			void RotateViewBy(Degrees yaw) override
			{
				if (!isActive) return;
				isPresetView = false;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + yaw.degrees });
				UpdateCamera();
			}

			void ZoomBy(int32 clicks) override
			{
				if (!isActive || clicks == 0) return;
				isPresetView = false;
				float dist = max(0.08f, Length(focusPoint - cameraEye));
				float delta = (float)clicks * dist * 0.12f;
				cameraEye = cameraEye + ViewForward() * delta;
				UpdateCamera();
			}

			void SetViewRect(Vec2i screen, const GuiRect& visible) override
			{
				bool changed = screen.x != viewScreen.x || screen.y != viewScreen.y ||
					visible.left != viewVisible.left || visible.right != viewVisible.right ||
					visible.top != viewVisible.top || visible.bottom != viewVisible.bottom;
				if (!changed) return;
				viewScreen = screen;
				viewVisible = visible;
				if (isActive && isPresetView)
				{
					ComputeHeadBounds();
					PlaceAngle(lastAzimuth, lastElevation);
					UpdateCamera();
				}
			}

			void SetViewAngle(EHairViewAngle angle) override
			{
				if (!isActive) return;
				ComputeHeadBounds();
				switch (angle)
				{
				case EHairViewAngle::Front:            PlaceAngle(0_degrees, 6_degrees); break;
				case EHairViewAngle::Back:             PlaceAngle(180_degrees, 8_degrees); break;
				case EHairViewAngle::Left:             PlaceAngle(-90_degrees, 6_degrees); break;
				case EHairViewAngle::Right:            PlaceAngle(90_degrees, 6_degrees); break;
				case EHairViewAngle::FrontLeft:        PlaceAngle(-45_degrees, 8_degrees); break;
				case EHairViewAngle::FrontRight:       PlaceAngle(45_degrees, 8_degrees); break;
				case EHairViewAngle::BackThreeQuarter: PlaceAngle(135_degrees, 12_degrees); break;
				case EHairViewAngle::Top:              PlaceAngle(0_degrees, 76_degrees); break;
				default:                               PlaceAngle(0_degrees, 6_degrees); break;
				}
				UpdateCamera();
			}

			void ResetView() override
			{
				if (!isActive) return;
				PlaceDefaultView();
				UpdateCamera();
			}

			void SetShowHair(bool show) override
			{
				if (showHair == show) return;
				showHair = show;
				if (showHair && isPlanting)
				{
					EndPlanting(true);
				}
				if (showHair && partings && partings->IsCreatingParting())
				{
					partings->CancelNewParting();
				}
				if (showHair && partings && partings->IsDrawingFlowSpline())
				{
					partings->CancelFlowSpline();
				}
				status = showHair ? (isApplied ? "Applied hair cards shown" : "Original hair shown") : "Hair hidden (bald head)";
				RebuildSceneList();
			}

			bool ShowHair() const override { return showHair; }

			void SetCardSettings(const HairCardSettings& settings) override
			{
				cardSettings = settings;
				cardSettings.strandCount = clamp(cardSettings.strandCount, 20, 256);
				cardSettings.hairLength = clamp(cardSettings.hairLength, 0.1f, 1.0f);
				cardSettings.tangleChance = clamp(cardSettings.tangleChance, 0.0f, 1.0f);
				cardSettings.tangleAmount = clamp(cardSettings.tangleAmount, 0.0f, 1.0f);
				cardSettings.seed = clamp(cardSettings.seed, 1, 999);
				if (isActive && cardTextures)
				{
					cardTextures->EnsureGenerated(cardSettings);
					if (partings) partings->RefreshTextures(*cardTextures);
					if (buns) buns->RefreshTextures(*cardTextures);
				}
			}

			const HairCardSettings& CardSettings() const override { return cardSettings; }

			void ApplyToHairCards() override
			{
				if (!isActive || !hasDoll || !cardTextures) return;
				cardTextures->EnsureGenerated(cardSettings);
				if (partings) partings->RefreshTextures(*cardTextures);
				if (!isApplied)
				{
					DestroyAppliedHair();
					for (int32 i = 0; i < hairAppendageCount; i++)
					{
						BuildAppliedHairMesh(i, hairAppendages[i]);
					}
					isApplied = appliedHairCount > 0;
				}
				if (isApplied)
				{
					if (isPlanting) EndPlanting(true);
					showHair = true;
					status = "Generated 256x2048 hair strip applied to hair cards";
				}
				else
				{
					status = "No hair card mesh found on doll";
				}
				RebuildSceneList();
			}

			void BeginPlantingCard() override
			{
				if (!isActive || !hasDoll) return;
				if (showHair)
				{
					showHair = false;
				}
				if (partings && partings->IsCreatingParting())
				{
					partings->CancelNewParting();
				}
				if (partings && partings->IsDrawingFlowSpline())
				{
					partings->CancelFlowSpline();
				}
				if (isPlanting)
				{
					CancelPlantingCard();
					return;
				}
				ReleaseCard(previewCard);
				selectionBeforePlanting = selectedCardIndex;
				selectedCardIndex = -1;
				isPlanting = true;
				hasPreviewHit = false;
				previewCard.length = activeLength;
				previewCard.tipWidth = activeTipWidth;
				previewCard.lateralLevel = activeLateralLevel;
				previewCard.lateralSeed = activeLateralSeed;
				previewCard.curlLevel = activeCurlLevel;
				previewCard.curlSeed = activeCurlSeed;
				previewCard.dirty = true;
				status = "Move mouse over scalp; left-click or Enter to plant, Esc to cancel";
				UpdateCardEmissive();
				RebuildSceneList();
			}

			void CancelPlantingCard() override
			{
				if (!isPlanting) return;
				EndPlanting(true);
				status = "Card planting cancelled";
				RebuildSceneList();
			}

			bool IsPlantingCard() const override
			{
				return isPlanting;
			}

			bool ConfirmPlantCard() override
			{
				if (!isActive || !isPlanting || !hasPreviewHit) return false;

				// The preview already has its own mesh and entity: transfer both to the new card
				placedCards.emplace_back();
				PlacedHairCard& card = placedCards.back();
				std::swap(card, previewCard);
				selectedCardIndex = (int32)placedCards.size() - 1;
				selectionBeforePlanting = -1;

				isPlanting = false;
				hasPreviewHit = false;
				SyncDefaultsFromCard(card);
				RebuildDirtyCards();
				RebuildSceneList();
				const PlacedHairCard& planted = placedCards[(size_t)selectedCardIndex];
				char buf[160];
				SafeFormat(buf, "Card %d planted (%d segs, %d tris). Wheel rotates, arrows resize, 1-9/Num 1-9 curve", selectedCardIndex + 1, planted.segmentCount, planted.triangleCount);
				status = buf;
				return true;
			}

			void RemoveSelectedCard() override
			{
				if (!isActive || showHair || isPlanting) return;
				int32 idx = selectedCardIndex;
				if (idx < 0 || (size_t)idx >= placedCards.size()) return;

				ReleaseCard(placedCards[(size_t)idx]);
				placedCards.erase(placedCards.begin() + idx);
				selectedCardIndex = -1;
				status = "Hair card removed";
				RebuildSceneList();
			}

			HairPartingDebug& PartingDebug() override
			{
				return partings->Debug();
			}

			void HoverAt(Vec2i cursor) override
			{
				HairPartingDebug& dbg = partings->Debug();
				dbg.hoverSkipped = false;
				PartingTimerScope timer(&dbg.hoverMs);
				timer.skipped = &dbg.hoverSkipped;
				if (!isActive || showHair || !headSurface.valid)
				{
					partings->InvalidateHover();
					dbg.hasSpot = false;
					dbg.hasDistance = false;
					dbg.previewMs = -1.0f;
					SafeFormat(dbg.spot, !isActive ? "rejected - stage inactive" : showHair ? "rejected - hair is shown" : "rejected - no head surface");
					return;
				}
				Vec3 eye, dir;
				if (!TryBuildScreenRay(cursor, OUT eye, OUT dir))
				{
					partings->InvalidateHover();
					dbg.hasSpot = false;
					dbg.hasDistance = false;
					dbg.previewMs = -1.0f;
					SafeFormat(dbg.spot, "rejected - no ray");
					return;
				}
				if (isPlanting)
				{
					partings->InvalidateHover();
					dbg.hasSpot = false;
					dbg.hasDistance = false;
					dbg.previewMs = -1.0f;
					SafeFormat(dbg.spot, "rejected - planting a hair card");
					Vec3 hitPos, hitNormal;
					if (headSurface.RayPick(eye, dir, OUT hitPos, OUT hitNormal))
					{
						bool moved = !hasPreviewHit || LengthSq(hitPos - previewCard.rootPos) > 1.0e-7f;
						hasPreviewHit = true;
						if (moved)
						{
							previewCard.rootPos = hitPos;
							previewCard.rootNormal = hitNormal;
							previewCard.dirty = true;
							RebuildDirtyCards();
						}
					}
					else if (hasPreviewHit)
					{
						hasPreviewHit = false;
						RebuildSceneList();
					}
					return;
				}
				if (buns && buns->PickMode() != 0)
				{
					buns->HoverAt(eye, dir, headSurface);
					return;
				}
				if (partings)
				{
					try
					{
						Matrix4x4 worldToScreen, world, proj;
						Vec4 camEye, viewDir;
						platform.graphics.scene.GetCamera(OUT worldToScreen, OUT world, OUT proj, OUT camEye, OUT viewDir);
						Vec3 camForward{ 0.0f, 1.0f, 0.0f };
						platform.graphics.camera.GetPixelDirection(Vec2{ 0.0f, 0.0f }, OUT camForward);
						GuiMetrics metrics{};
						platform.graphics.renderer.GetGuiMetrics(metrics);
						partings->HoverAt(cursor, eye, dir, camForward, worldToScreen, metrics.screenSpan, headSurface);
					}
					catch (IException& ex)
					{
						SafeFormat(dbg.spot, "error - %.110s", ex.Message());
						throw;
					}
					catch (const std::exception& ex)
					{
						SafeFormat(dbg.spot, "error - %.110s", ex.what());
						throw;
					}
				}
			}

			void ClickAt(Vec2i cursor) override
			{
				HairPartingDebug& dbg = partings->Debug();
				if (!isActive || showHair)
				{
					SafeFormat(dbg.click, !isActive ? "ignored - stage inactive" : "ignored - hair is shown");
					return;
				}
				if (isPlanting)
				{
					SafeFormat(dbg.click, "ignored - planting a hair card");
					HoverAt(cursor);
					if (hasPreviewHit)
					{
						ConfirmPlantCard();
					}
					return;
				}
				if (buns && buns->PickMode() != 0 && cardTextures)
				{
					Vec3 eye, dir;
					if (TryBuildScreenRay(cursor, OUT eye, OUT dir))
					{
						HString msg;
						if (buns->ClickAt(eye, dir, headSurface, *cardTextures, cardSettings, OUT msg))
						{
							if (msg.length() > 0) status = msg;
							RebuildSceneList();
						}
					}
					return;
				}
				if (partings && (partings->IsCreatingParting() || partings->IsDrawingFlowSpline()))
				{
					Vec3 eye, dir;
					if (TryBuildScreenRay(cursor, OUT eye, OUT dir))
					{
						Vec3 camForward{ 0.0f, 1.0f, 0.0f };
						platform.graphics.camera.GetPixelDirection(Vec2{ 0.0f, 0.0f }, OUT camForward);
						HString msg;
						try
						{
							if (partings->ClickAt(eye, dir, camForward, headSurface, OUT msg))
							{
								if (msg.length() > 0) status = msg;
							}
						}
						catch (IException& ex)
						{
							SafeFormat(dbg.click, "error - %.110s", ex.Message());
							throw;
						}
						catch (const std::exception& ex)
						{
							SafeFormat(dbg.click, "error - %.110s", ex.what());
							throw;
						}
					}
					else
					{
						SafeFormat(dbg.click, "ignored - no ray");
					}
					return;
				}

				SafeFormat(dbg.click, "ignored - not creating a parting");
				Vec3 eye, dir;
				if (!TryBuildScreenRay(cursor, OUT eye, OUT dir)) return;

				float bestT = 1.0e30f;
				int32 bestIdx = -1;
				// Cards behind the head are hidden by it and cannot be picked through it
				Vec3 headHit{ 0.0f, 0.0f, 0.0f };
				Vec3 headHitNormal{ 0.0f, 0.0f, 1.0f };
				constexpr float HEAD_OCCLUSION_TOLERANCE = 0.005f;
				float visibleLimit = 1.0e30f;
				if (headSurface.RayPick(eye, dir, OUT headHit, OUT headHitNormal))
				{
					visibleLimit = Length(headHit - eye) / max(1.0e-6f, Length(dir)) + HEAD_OCCLUSION_TOLERANCE;
				}
				for (size_t i = 0; i < placedCards.size(); i++)
				{
					const auto& card = placedCards[i];
					if (!card.hasMesh || card.pickTris.empty()) continue;
					if (!IntersectRayAABB(eye, dir, card.pickBounds)) continue;
					for (const auto& tri : card.pickTris)
					{
						float t = 0.0f;
						if (IntersectRayTriangle(eye, dir, tri.a, tri.b, tri.c, true, OUT t) && t < bestT && t <= visibleLimit)
						{
							bestT = t;
							bestIdx = (int32)i;
						}
					}
				}

				selectedCardIndex = bestIdx;
				UpdateCardEmissive();
				if (selectedCardIndex >= 0)
				{
					SyncDefaultsFromCard(placedCards[(size_t)selectedCardIndex]);
					status = "Card selected: wheel rotates around head, arrows resize, 1-9/Num 1-9 curve";
				}
				else
				{
					status = "Card deselected";
				}
			}

			void DeselectCard() override
			{
				if (selectedCardIndex < 0) return;
				selectedCardIndex = -1;
				UpdateCardEmissive();
				status = "Card deselected";
			}

			bool HasSelectedCard() const override
			{
				return !showHair && selectedCardIndex >= 0 && (size_t)selectedCardIndex < placedCards.size();
			}

			bool RotateSelectedCardBy(int32 wheelClicks) override
			{
				if (!HasSelectedCard() || wheelClicks == 0 || !headSurface.valid) return false;
				PlacedHairCard& card = placedCards[(size_t)selectedCardIndex];
				float deltaRadians = (float)wheelClicks * HAIR_CARD_WHEEL_DEGREES * (PI() / 180.0f);
				Vec3 newRoot, newNormal;
				if (!headSurface.ReseatPointAtAngle(card.rootPos, deltaRadians, OUT newRoot, OUT newNormal))
				{
					return false;
				}
				card.rootPos = newRoot;
				card.rootNormal = newNormal;
				card.dirty = true;
				RebuildDirtyCards();
				return true;
			}

			void SetActiveCardLength(float metres) override
			{
				if (auto* card = ActiveEditableCard())
				{
					activeLength = clamp(metres, HAIR_CARD_MIN_LENGTH, HAIR_CARD_MAX_LENGTH);
					if (fabsf(card->length - activeLength) > 1.0e-5f)
					{
						card->length = activeLength;
						card->dirty = true;
						RebuildDirtyCards();
					}
				}
			}

			void AdjustActiveCardLength(float deltaMetres) override
			{
				if (auto* card = ActiveEditableCard()) SetActiveCardLength(card->length + deltaMetres);
			}

			void SetActiveCardTipWidth(float metres) override
			{
				if (auto* card = ActiveEditableCard())
				{
					activeTipWidth = clamp(metres, HAIR_CARD_MIN_TIP_WIDTH, HAIR_CARD_MAX_TIP_WIDTH);
					if (fabsf(card->tipWidth - activeTipWidth) > 1.0e-5f)
					{
						card->tipWidth = activeTipWidth;
						card->dirty = true;
						RebuildDirtyCards();
					}
				}
			}

			void AdjustActiveCardTipWidth(float deltaMetres) override
			{
				if (auto* card = ActiveEditableCard()) SetActiveCardTipWidth(card->tipWidth + deltaMetres);
			}

			void SetActiveCardLateralCurve(int32 level) override
			{
				if (auto* card = ActiveEditableCard())
				{
					activeLateralLevel = clamp(level, 1, 9);
					activeLateralSeed = SplitMix32Card(nextCardSeed++);
					card->lateralLevel = activeLateralLevel;
					card->lateralSeed = activeLateralSeed;
					card->dirty = true;
					RebuildDirtyCards();
					char buf[128];
					SafeFormat(buf, "Lateral waviness level %d (seed %u)", activeLateralLevel, activeLateralSeed & 0xFFFFu);
					status = buf;
				}
			}

			void SetActiveCardEndCurl(int32 level) override
			{
				if (auto* card = ActiveEditableCard())
				{
					activeCurlLevel = clamp(level, 1, 9);
					activeCurlSeed = SplitMix32Card(nextCardSeed++ ^ 0xA5A55A5Au);
					card->curlLevel = activeCurlLevel;
					card->curlSeed = activeCurlSeed;
					card->dirty = true;
					RebuildDirtyCards();
					char buf[128];
					SafeFormat(buf, "End curl level %d (seed %u)", activeCurlLevel, activeCurlSeed & 0xFFFFu);
					status = buf;
				}
			}

			void GetCardOverlay(OUT HairCardOverlay& overlay) const override
			{
				overlay = HairCardOverlay{};
				if (!isActive || showHair) return;

				const PlacedHairCard* card = nullptr;
				if (isPlanting && hasPreviewHit && previewCard.hasMesh)
				{
					card = &previewCard;
					overlay.isPreview = true;
				}
				else if (selectedCardIndex >= 0 && (size_t)selectedCardIndex < placedCards.size() && placedCards[(size_t)selectedCardIndex].hasMesh)
				{
					card = &placedCards[(size_t)selectedCardIndex];
					overlay.isPreview = false;
				}
				if (!card || card->rowCount <= 1) return;

				overlay.hasOutline = true;
				overlay.rowCount = min(card->rowCount, HairCardOverlay::MAX_ROWS);
				overlay.rootPos = card->rootPos;
				overlay.rootNormal = card->rootNormal;
				for (int32 i = 0; i < overlay.rowCount; i++)
				{
					overlay.leftEdge[i] = card->leftEdge[i];
					overlay.centreLine[i] = card->centreLine[i];
					overlay.rightEdge[i] = card->rightEdge[i];
				}
			}

			void BeginNewParting() override
			{
				if (!isActive || !hasDoll || !partings) return;
				if (showHair)
				{
					showHair = false;
				}
				if (isPlanting)
				{
					EndPlanting(true);
				}
				if (partings->IsDrawingFlowSpline())
				{
					partings->CancelFlowSpline();
				}
				if (partings->IsCreatingParting())
				{
					CancelNewParting();
					return;
				}
				partings->BeginNewParting();
				status = "New parting: click start point on scalp above eye and ear level (Esc cancels)";
				RebuildSceneList();
			}

			void CancelNewParting() override
			{
				if (!partings || !partings->IsCreatingParting()) return;
				partings->CancelNewParting();
				status = "New parting cancelled";
			}

			bool IsCreatingParting() const override
			{
				return partings && partings->IsCreatingParting();
			}

			void SelectParting(int32 index) override
			{
				if (!partings) return;
				partings->SelectParting(index);
			}

			void GenerateSelectedPartingSide(int32 side) override
			{
				if (!isActive || !hasDoll || !headSurface.valid)
				{
					status = "Cannot generate: Hair Editor has no active head";
					return;
				}
				if (partings->IsCreatingParting())
				{
					status = "Finish or cancel the new parting before generating cards";
					return;
				}
				if (partings->IsDrawingFlowSpline())
				{
					status = "Finish (Enter) or cancel (Esc) the flow spline before generating cards";
					return;
				}
				if (!cardTextures)
				{
					status = "Cannot generate: hair card textures unavailable";
					return;
				}
				try
				{
					if (!partings->GenerateSelectedSide(side, headSurface, *cardTextures, cardSettings))
					{
						status = "Select a parting curve before pressing Generate";
						return;
					}
				}
				catch (...)
				{
					RebuildSceneList();
					throw;
				}
				UpdateCardEmissive();
				RebuildSceneList();
				HairCardTelemetry t{};
				partings->FillTelemetry(OUT t);
				char msg[192];
				SafeFormat(msg, "%s cards: %s", side == 1 ? "Right" : "Left", t.partingDebug.mesh);
				status = msg;
			}

			void ToggleSelectedPartingMirror() override
			{
				if (!partings) return;
				if (!isActive || !hasDoll || !headSurface.valid)
				{
					status = "Cannot mirror: Hair Editor has no active head";
					return;
				}
				if (!cardTextures)
				{
					status = "Cannot mirror: hair card textures unavailable";
					return;
				}
				HString msg;
				partings->ToggleSelectedMirror(headSurface, *cardTextures, cardSettings, OUT msg);
				RebuildSceneList();
				status = msg;
			}

			void DeleteSelectedParting() override
			{
				if (!partings) return;
				partings->DeleteSelectedParting();
				RebuildDirtyCards();
				RebuildSceneList();
				status = "Parting deleted";
			}

			void MoveSelectedPartingUp() override
			{
				if (!partings) return;
				partings->MoveSelectedPartingUp();
				RebuildDirtyCards();
			}

			void MoveSelectedPartingDown() override
			{
				if (!partings) return;
				partings->MoveSelectedPartingDown();
				RebuildDirtyCards();
			}

			void ClearSelectedPartingSide(int32 side) override
			{
				if (!partings) return;
				if (!partings->ClearSelectedSide(side))
				{
					status = "Select a parting before pressing Clear";
					return;
				}
				RebuildSceneList();
				status = side == 1 ? "Right parting cards cleared" : "Left parting cards cleared";
			}

			void SetPartingSideSettings(int32 side, const HairPartingSideSettings& settings) override
			{
				if (!partings) return;
				partings->SetSideSettings(side, settings);
			}

			HairPartingSideSettings PartingSideSettings(int32 side) const override
			{
				return partings ? partings->SideSettings(side) : HairPartingSideSettings{};
			}

			bool BeginPartingVertexDrag(Vec2i cursor) override
			{
				if (!isActive || showHair || isPlanting || !partings || !headSurface.valid) return false;
				Matrix4x4 worldToScreen, world, proj;
				Vec4 camEye, viewDir;
				platform.graphics.scene.GetCamera(OUT worldToScreen, OUT world, OUT proj, OUT camEye, OUT viewDir);
				Vec3 camForward{ 0.0f, 1.0f, 0.0f };
				platform.graphics.camera.GetPixelDirection(Vec2{ 0.0f, 0.0f }, OUT camForward);
				GuiMetrics metrics{};
				platform.graphics.renderer.GetGuiMetrics(metrics);
				return partings->BeginVertexDrag(cursor, Vec3{ camEye.x, camEye.y, camEye.z }, camForward, worldToScreen, metrics.screenSpan, headSurface);
			}

			void DragPartingVertex(Vec2i cursor) override
			{
				HairPartingDebug& dbg = partings->Debug();
				dbg.hoverSkipped = false;
				PartingTimerScope timer(&dbg.hoverMs);
				timer.skipped = &dbg.hoverSkipped;
				if (!isActive || showHair || !headSurface.valid)
				{
					partings->InvalidateHover();
					dbg.previewMs = -1.0f;
					dbg.hasSpot = false;
					dbg.hasDistance = false;
					SafeFormat(dbg.spot, !isActive ? "rejected - stage inactive" : showHair ? "rejected - hair is shown" : "rejected - no head surface");
					return;
				}
				Vec3 eye, dir;
				if (!TryBuildScreenRay(cursor, OUT eye, OUT dir))
				{
					partings->InvalidateHover();
					dbg.previewMs = -1.0f;
					dbg.hasSpot = false;
					dbg.hasDistance = false;
					SafeFormat(dbg.spot, "rejected - no ray");
					return;
				}
				Vec3 camForward{ 0.0f, 1.0f, 0.0f };
				platform.graphics.camera.GetPixelDirection(Vec2{ 0.0f, 0.0f }, OUT camForward);
				HString msg;
				partings->DragVertexAt(cursor, eye, dir, camForward, headSurface, OUT msg);
				if (msg.length() > 0) status = msg;
			}

			void EndPartingVertexDrag() override
			{
				if (!partings) return;
				partings->EndVertexDrag();
				RebuildDirtyCards();
			}

			bool IsDraggingPartingVertex() const override
			{
				return partings && partings->IsDraggingVertex();
			}

			void BeginFlowSpline(int32 side) override
			{
				if (!isActive || !hasDoll || !partings) return;
				if (showHair) showHair = false;
				if (isPlanting) EndPlanting(true);
				if (partings->IsCreatingParting()) partings->CancelNewParting();
				partings->BeginFlowSpline(side);
				if (partings->IsDrawingFlowSpline())
				{
					status = side == 1 ? "Right flow spline: click on the parting curve to start (Enter finishes, Backspace undoes, Esc cancels)"
						: "Left flow spline: click on the parting curve to start (Enter finishes, Backspace undoes, Esc cancels)";
				}
				else
				{
					status = "Select or create a parting before drawing a flow spline";
				}
			}

			void ClearFlowSpline(int32 side) override
			{
				if (!partings) return;
				partings->ClearFlowSpline(side);
				status = side == 1 ? "Right flow spline cleared (press Generate to rebuild cards)" : "Left flow spline cleared (press Generate to rebuild cards)";
			}

			void FinishFlowSpline() override
			{
				if (!partings || !partings->IsDrawingFlowSpline()) return;
				HString msg;
				partings->FinishFlowSpline(OUT msg);
				if (msg.length() > 0) status = msg;
			}

			void UndoFlowSplinePoint() override
			{
				if (!partings || !partings->IsDrawingFlowSpline()) return;
				HString msg;
				partings->UndoFlowSplinePoint(OUT msg);
				if (msg.length() > 0) status = msg;
			}

			void CancelFlowSpline() override
			{
				if (!partings || !partings->IsDrawingFlowSpline()) return;
				partings->CancelFlowSpline();
				status = "Flow spline cancelled";
			}

			bool IsDrawingFlowSpline() const override
			{
				return partings && partings->IsDrawingFlowSpline();
			}

			void BeginNewBun() override
			{
				if (!isActive || !hasDoll || !buns) return;
				if (showHair) showHair = false;
				if (isViewingBakedModel) ReleaseBakedView();
				if (isPlanting) EndPlanting(true);
				if (partings && partings->IsCreatingParting()) partings->CancelNewParting();
				if (partings && partings->IsDrawingFlowSpline()) partings->CancelFlowSpline();
				buns->BeginNewBun();
				status = buns->PickMode() == 1 ? "New bun: click anywhere on the head to attach (Esc cancels)" : "New bun cancelled";
				RebuildSceneList();
			}

			void BeginMoveBun() override
			{
				if (!isActive || !hasDoll || !buns) return;
				if (showHair) showHair = false;
				if (isViewingBakedModel) ReleaseBakedView();
				if (isPlanting) EndPlanting(true);
				if (partings && partings->IsCreatingParting()) partings->CancelNewParting();
				if (partings && partings->IsDrawingFlowSpline()) partings->CancelFlowSpline();
				buns->BeginMoveBun();
				status = buns->PickMode() == 2 ? "Move bun: click new spot on the head (Esc cancels)" : "Move bun cancelled";
				RebuildSceneList();
			}

			void CancelBunPick() override
			{
				if (buns && buns->PickMode() != 0)
				{
					buns->CancelPick();
					status = "Bun placement cancelled";
				}
			}

			void SelectBun(int32 index) override
			{
				if (buns) buns->SelectBun(index);
			}

			void DeleteSelectedBun() override
			{
				if (!buns) return;
				buns->DeleteSelectedBun();
				RebuildSceneList();
				status = "Selected bun deleted";
			}

			void GenerateSelectedBun() override
			{
				if (!buns || !cardTextures) return;
				if (isViewingBakedModel) ReleaseBakedView();
				if (buns->GenerateSelected(headSurface, *cardTextures, cardSettings))
				{
					RebuildSceneList();
					status = "Bun regenerated";
				}
			}

			void SetBunSettings(const HairBunSettings& settings) override
			{
				if (buns) buns->SetSelectedSettings(settings);
			}

			void ToggleSelectedPartingShown() override
			{
				if (!partings) return;
				HString msg;
				if (!partings->ToggleSelectedHidden(OUT msg))
				{
					status = msg;
					return;
				}
				RebuildSceneList();
				status = msg;
			}

			HairBunSettings BunSettings() const override
			{
				return buns ? buns->SelectedSettings() : HairBunSettings{};
			}

			bool SaveBunSpec(cstr name) override
			{
				if (!buns) return false;
				char err[256] = {};
				if (!SaveBunSpecSEXML(platform, name, buns->SelectedSettings(), OUT err, sizeof(err)))
				{
					status = err;
					return false;
				}
				char msg[160] = {};
				SafeFormat(msg, "Saved bun spec '%s' to content/animatrix/buns/", name && *name ? name : "bun_001");
				status = msg;
				return true;
			}

			bool LoadBunSpec(cstr fileName) override
			{
				if (!buns) return false;
				HairBunSettings loaded{};
				char err[256] = {};
				if (!LoadBunSpecSEXML(platform, fileName, OUT loaded, OUT err, sizeof(err)))
				{
					status = err;
					return false;
				}
				buns->SetSelectedSettings(loaded);
				if (cardTextures) buns->GenerateSelected(headSurface, *cardTextures, cardSettings);
				RebuildSceneList();
				char msg[160] = {};
				SafeFormat(msg, "Loaded bun spec '%s'", fileName);
				status = msg;
				return true;
			}

			bool SaveEditableHairStyle(cstr name) override
			{
				if (!hasDoll) { status = "No active head to save hairstyle from"; return false; }
				Matrix4x4 worldToHead = InvertMatrix(HeadBoneWorldMatrix());
				HairStyleEditableData data{};
				data.cardSettings = cardSettings;
				if (partings) partings->ExportRecords(worldToHead, OUT data.partings);
				if (buns) buns->ExportRecords(worldToHead, OUT data.buns);
				for (const auto& card : placedCards)
				{
					HairStyleManualCardRecord rec{};
					rec.rootPos = TransformPosition(worldToHead, card.rootPos);
					Vec3 ln = TransformDirection(worldToHead, card.rootNormal);
					float len = Length(ln);
					rec.rootNormal = len > 1.0e-5f ? ln * (1.0f / len) : Vec3{ 0.0f, 0.0f, 1.0f };
					rec.length = card.length;
					rec.tipWidth = card.tipWidth;
					rec.lateralLevel = card.lateralLevel;
					rec.lateralSeed = card.lateralSeed;
					rec.curlLevel = card.curlLevel;
					rec.curlSeed = card.curlSeed;
					data.manualCards.push_back(rec);
				}
				char err[256] = {};
				if (!SaveEditableHairStyleSEXML(platform, name, data, OUT err, sizeof(err)))
				{
					status = err;
					return false;
				}
				char msg[192] = {};
				SafeFormat(msg, "Saved SEXML hairstyle '%s' (%d partings, %d buns, %d cards)", name && *name ? name : "hairstyle_001", (int)data.partings.size(), (int)data.buns.size(), (int)data.manualCards.size());
				status = msg;
				return true;
			}

			bool SaveBakedHairStyle(cstr name) override
			{
				if (!hasDoll) { status = "No active head to bake hairstyle from"; return false; }
				Matrix4x4 worldToHead = InvertMatrix(HeadBoneWorldMatrix());
				std::vector<ObjectVertex> verts;
				if (partings) partings->AppendAllVertices(worldToHead, headSurface, OUT verts);
				std::vector<HairBunVertexRange> bunRanges;
				if (buns) buns->AppendAllVertices(worldToHead, headSurface, OUT verts, OUT bunRanges);
				for (const auto& card : placedCards)
				{
					if (!card.hasMesh) continue;
					HairStyleManualCardRecord rec{};
					rec.rootPos = card.rootPos;
					rec.rootNormal = card.rootNormal;
					rec.length = card.length;
					rec.tipWidth = card.tipWidth;
					rec.lateralLevel = card.lateralLevel;
					rec.lateralSeed = card.lateralSeed;
					rec.curlLevel = card.curlLevel;
					rec.curlSeed = card.curlSeed;
					std::vector<ObjectVertex> cVerts;
					EmitManualHairCardVertices(headSurface, rec, OUT cVerts);
					for (auto v : cVerts)
					{
						v.position = TransformPosition(worldToHead, v.position);
						Vec3 ln = TransformDirection(worldToHead, v.normal);
						float len = Length(ln);
						v.normal = len > 1.0e-5f ? ln * (1.0f / len) : Vec3{ 0.0f, 0.0f, 1.0f };
						verts.push_back(v);
					}
				}
				char err[256] = {};
				if (!SaveBakedHairStyleModel(platform, name, cardSettings, verts, bunRanges, OUT err, sizeof(err)))
				{
					status = err;
					return false;
				}
				char msg[192] = {};
				SafeFormat(msg, "Saved baked model '%s' (%d tris) to content/animatrix/hairstyles/", name && *name ? name : "hairstyle_001", (int)(verts.size() / 3));
				status = msg;
				return true;
			}

			bool LoadHairStyle(cstr fileName) override
			{
				if (!hasDoll || !cardTextures) { status = "Hair Editor has no active head"; return false; }
				if (!fileName || !*fileName) { status = "Select a saved hairstyle first"; return false; }
				if (showHair) showHair = false;
				if (isPlanting) EndPlanting(true);
				if (partings && partings->IsCreatingParting()) partings->CancelNewParting();
				if (partings && partings->IsDrawingFlowSpline()) partings->CancelFlowSpline();
				if (buns && buns->PickMode() != 0) buns->CancelPick();

				Matrix4x4 headWorld = HeadBoneWorldMatrix();
				char err[256] = {};
				if (IsBakedHairStyleFileName(fileName))
				{
					HairCardSettings loadedSettings{};
					std::vector<ObjectVertex> verts;
					std::vector<HairBunVertexRange> bakedBunRanges;
					if (!LoadBakedHairStyleModel(platform, fileName, OUT loadedSettings, OUT verts, OUT bakedBunRanges, OUT err, sizeof(err)))
					{
						status = err;
						return false;
					}
					ReleaseBakedView();
					cardSettings = loadedSettings;
					cardTextures->EnsureGenerated(cardSettings);
					bakedMeshName = "animatrix.hair.baked.preview";
					auto& mb = platform.graphics.meshes;
					mb.Delete(to_fstring(bakedMeshName));
					mb.Begin(to_fstring(bakedMeshName));
					for (size_t i = 0; i + 2 < verts.size(); i += 3)
					{
						mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
					}
					mb.End(false, false);
					ID_SYS_MESH meshId;
					AABB bounds{};
					if (mb.TryGetByName(bakedMeshName.c_str(), OUT meshId, OUT bounds))
					{
						mb.SetShadowCasting(to_fstring(bakedMeshName), true);
						std::vector<RAL::RALMeshSection> sections;
						AppendHairStyleSections(platform, *cardTextures, *braidTextures, (uint32)verts.size(), bakedBunRanges, OUT sections);
						platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());
						std::vector<float> boundDepths;
						for (const auto& range : bakedBunRanges) boundDepths.push_back(range.depthStrength);
						braidTextures->SetCombinedMeshDepths("animatrix.hair.baked.preview", boundDepths);

						bakedEntityId = platform.world.ECS.NewROID();
						auto body = API::ForIBodyComponent::Add(bakedEntityId);
						body->SetMesh(meshId);
						body->SetModelMatrix(headWorld);
						body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
						body->SetTransparency(0.0f);
						isViewingBakedModel = true;
						loadedStyleName = fileName;
						RebuildSceneList();
						char msg[192] = {};
						SafeFormat(msg, "Viewing baked model '%s' (%d tris, read-only)", fileName, (int)(verts.size() / 3));
						status = msg;
						return true;
					}
					status = "Failed to register baked hairstyle mesh";
					return false;
				}

				HairStyleEditableData data{};
				if (!LoadEditableHairStyleSEXML(platform, fileName, OUT data, OUT err, sizeof(err)))
				{
					status = err;
					return false;
				}
				ReleaseBakedView();
				cardSettings = data.cardSettings;
				cardTextures->EnsureGenerated(cardSettings);
				if (partings) partings->ImportRecords(data.partings, headWorld, headSurface, *cardTextures, cardSettings);
				if (buns) buns->ImportRecords(data.buns, headWorld, headSurface, *cardTextures, cardSettings);

				for (auto& c : placedCards) ReleaseCard(c);
				placedCards.clear();
				selectedCardIndex = -1;
				for (const auto& mc : data.manualCards)
				{
					PlacedHairCard card;
					card.rootPos = TransformPosition(headWorld, mc.rootPos);
					Vec3 wn = TransformDirection(headWorld, mc.rootNormal);
					float len = Length(wn);
					card.rootNormal = len > 1.0e-5f ? wn * (1.0f / len) : Vec3{ 0.0f, 0.0f, 1.0f };
					if (headSurface.IsValid()) headSurface.ProjectToScalp(card.rootPos, OUT card.rootNormal);
					card.length = mc.length;
					card.tipWidth = mc.tipWidth;
					card.lateralLevel = mc.lateralLevel;
					card.lateralSeed = mc.lateralSeed;
					card.curlLevel = mc.curlLevel;
					card.curlSeed = mc.curlSeed;
					card.dirty = true;
					placedCards.push_back(std::move(card));
				}
				RebuildDirtyCards();
				loadedStyleName = fileName;
				RebuildSceneList();
				char msg[192] = {};
				SafeFormat(msg, "Loaded SEXML hairstyle '%s' (%d partings, %d buns, %d cards)", fileName, (int)data.partings.size(), (int)data.buns.size(), (int)data.manualCards.size());
				status = msg;
				return true;
			}

			void ClearBakedView() override
			{
				if (!isViewingBakedModel) return;
				ReleaseBakedView();
				loadedStyleName = "";
				RebuildSceneList();
				status = "Returned to editable hairstyle";
			}

			void GetPartingOverlay(OUT HairPartingOverlay& overlay) const override
			{
				overlay = HairPartingOverlay{};
				if (!isActive || showHair || isViewingBakedModel) return;
				if (partings)
				{
					partings->RememberMirrorPlane(headSurface);
					partings->GetOverlay(OUT overlay);
				}
				if (buns) buns->GetOverlay(OUT overlay);
			}

			int32 braidChannel = 0;
			int32 braidZoom = 0;

			void SetBraidChannel(int32 channel) override { braidChannel = clamp(channel, 0, 4); }
			int32 BraidChannel() const override { return braidChannel; }
			void SetBraidZoom(int32 zoom) override { braidZoom = clamp(zoom, 0, 4); }
			int32 BraidZoom() const override { return braidZoom; }

			void GetLiveBraidTextures(OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent, OUT bool& isStraight, OUT float& depthStrength) override
			{
				scales = ID_TEXTURE();
				normal = ID_TEXTURE();
				srmf = ID_TEXTURE();
				tangent = ID_TEXTURE();
				isStraight = true;
				depthStrength = 1.0f;
				if (buns)
				{
					buns->GetLiveBraidTextures(OUT scales, OUT normal, OUT srmf, OUT tangent, OUT isStraight, OUT depthStrength);
				}
			}

			ID_TEXTURE PreviewStripTexture() override
			{
				if (!cardTextures) return ID_TEXTURE::Invalid();
				cardTextures->EnsureGenerated(cardSettings);
				return cardTextures->PreviewTexture(cardSettings.previewMap);
			}

			HairCardTelemetry Telemetry() const override
			{
				HairCardTelemetry t{};
				t.settings = cardSettings;
				t.showHair = showHair;
				t.isApplied = isApplied;
				t.isPlanting = isPlanting;
				t.hasSelectedCard = HasSelectedCard();
				t.placedCardCount = (int32)placedCards.size();
				t.activeCardLength = activeLength;
				t.activeCardTipWidth = activeTipWidth;
				t.activeCardLateralLevel = activeLateralLevel;
				t.activeCardCurlLevel = activeCurlLevel;
				if (const auto* card = ActiveEditableCardConst())
				{
					t.activeCardLength = card->length;
					t.activeCardTipWidth = card->tipWidth;
					t.activeCardLateralLevel = card->lateralLevel;
					t.activeCardCurlLevel = card->curlLevel;
					t.activeCardSegments = card->segmentCount;
					t.activeCardTriangles = card->triangleCount;
				}
				if (partings) partings->FillTelemetry(OUT t);
				if (buns) buns->FillTelemetry(OUT t);
				t.braidChannel = braidChannel;
				t.braidZoom = braidZoom;
				t.isViewingBakedModel = isViewingBakedModel;
				t.loadedStyleName = loadedStyleName;
				if (!cardTextures && t.selectedPartingIndex >= 0 && t.partingCardsState >= 2)
				{
					SafeFormat(t.partingDebug.mesh, "failed - hair card textures unavailable");
				}
				t.status = status;
				return t;
			}

			cstr Status() const override
			{
				return status.c_str();
			}
		};
	}

	void EmitManualHairCardVertices(
		const IHairHeadSurface& surface,
		const HairStyleManualCardRecord& cardRec,
		OUT std::vector<Graphics::ObjectVertex>& outVerts)
	{
		const float L = clamp(cardRec.length, 0.0127f, 0.45f);
		const float tipW = clamp(cardRec.tipWidth, 0.01f, 0.18f);
		const float rootW = min(0.025f, tipW);
		const int32 segs = clamp((int32)roundf(8.0f + 10.0f * (L - 0.0127f) / (0.45f - 0.0127f)), 8, 18);
		Vec3 rootN = LengthSq(cardRec.rootNormal) > 1.0e-8f ? cardRec.rootNormal * (1.0f / Length(cardRec.rootNormal)) : Vec3{ 0.0f, 0.0f, 1.0f };
		Vec3 p = cardRec.rootPos;
		Vec3 grav{ 0.0f, 0.0f, -1.0f };
		Vec3 dir = grav - rootN * Dot(grav, rootN);
		if (LengthSq(dir) < 1.0e-5f) dir = Vec3{ 0.0f, -1.0f, 0.0f };
		else dir = dir * (1.0f / Length(dir));

		const float ds = L / (float)segs;
		std::vector<Vec3> pos((size_t)segs + 1);
		std::vector<Vec3> norm((size_t)segs + 1);
		pos[0] = p;
		norm[0] = rootN;
		for (int32 k = 1; k <= segs; k++)
		{
			dir = dir + grav * 0.25f;
			float dl = Length(dir);
			if (dl > 1.0e-5f) dir = dir * (1.0f / dl);
			p = p + dir * ds;
			Vec3 n = norm[(size_t)(k - 1)];
			if (surface.IsValid()) surface.PushOutside(p, 0.002f, &n, 0.0f);
			pos[(size_t)k] = p;
			norm[(size_t)k] = LengthSq(n) > 1.0e-8f ? n * (1.0f / Length(n)) : rootN;
		}
		const auto mat = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);
		std::vector<ObjectVertex> prev(3), cur(3);
		for (int32 k = 0; k <= segs; k++)
		{
			float v = (float)k / (float)segs;
			Vec3 t = (k == 0) ? (pos[1] - pos[0]) : (pos[(size_t)k] - pos[(size_t)(k - 1)]);
			float tl = Length(t);
			Vec3 tang = tl > 1.0e-5f ? t * (1.0f / tl) : grav;
			Vec3 sVec = Cross(norm[(size_t)k], tang);
			float sl = Length(sVec);
			if (sl < 1.0e-5f) sVec = Vec3{ 1.0f, 0.0f, 0.0f };
			else sVec = sVec * (1.0f / sl);
			float halfW = 0.5f * (rootW + (tipW - rootW) * v);
			Vec3 ps[3] = { pos[(size_t)k] - sVec * halfW, pos[(size_t)k], pos[(size_t)k] + sVec * halfW };
			float us[3] = { 0.0f, 0.5f, 1.0f };
			for (int32 c = 0; c < 3; c++)
			{
				ObjectVertex ov{};
				ov.position = ps[c];
				ov.normal = norm[(size_t)k];
				ov.uv = Vec2{ us[c], v };
				ov.material = mat;
				cur[(size_t)c] = ov;
			}
			if (k > 0)
			{
				for (int32 c = 0; c < 2; c++)
				{
					outVerts.push_back(prev[(size_t)c]);
					outVerts.push_back(prev[(size_t)(c + 1)]);
					outVerts.push_back(cur[(size_t)(c + 1)]);
					outVerts.push_back(prev[(size_t)c]);
					outVerts.push_back(cur[(size_t)(c + 1)]);
					outVerts.push_back(cur[(size_t)c]);
				}
			}
			prev = cur;
		}
	}

	IHairStage* CreateHairStage(Platform& platform)
	{
		return new HairStage(platform);
	}
}
