// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned trousers of rococo.apparel, behind ISkinnedTrousersGeometry (rococo.apparel.h):
// builds mirror-symmetric structured rows-and-rings tailored trousers around the doll's bind body mesh (like Wellington boots),
// with four panels (front/back x left/right) plus a waistband ring, non-smoothed split normals and subtle edge darkening
// along the seams (as on boned shirts), per-panel outward winding, body-region skin weight transfer, and posing by skinning the settled cloth.
#include <rococo.apparel.trousers.h>
#include <rococo.apparel.footwear.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include "rococo.apparel.internal.h"
#include <rococo.mplat.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.weapons.h>

#include <vector>
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cfloat>

namespace Rococo::Apparel
{
	namespace
	{
		static constexpr float TROUSER_TWO_PI = 6.28318530718f;

		struct TrouserSliceSegment
		{
			Vec2 a{ 0, 0 }; // (front, left)
			Vec2 b{ 0, 0 };
		};

		static RGBAb ScaleRGBAb(RGBAb c, float factor)
		{
			auto ch = [factor](uint8 v) -> uint8
			{
				int32 scaled = (int32)floorf((float)v * factor + 0.5f);
				return (uint8)clamp(scaled, 0, 255);
			};
			return RGBAb(ch(c.red), ch(c.green), ch(c.blue), c.alpha);
		}

		// Horizontal slice of local-frame (f, l, h) body triangles at height h using half-open edge straddling
		// so triangles with a vertex exactly on z == h always produce one clean segment instead of a duplicate vertex
		static void SliceBodyAtHeight(
			const std::vector<Vec3>& localVerts,
			const std::vector<Maths::Triangulation::IndexTriangle>& tris,
			const std::vector<uint32>& triRegions,
			uint32 regionMask,
			float sideSign,
			float h,
			std::vector<TrouserSliceSegment>& outSegs)
		{
			const size_t nTris = tris.size();
			for (size_t t = 0; t < nTris; t++)
			{
				if (regionMask != Tailor::BodyRegionMask::Any && t < triRegions.size() && (triRegions[t] & regionMask) == 0) continue;
				const auto& tri = tris[t];
				const Vec3& v0 = localVerts[(size_t)tri.a];
				const Vec3& v1 = localVerts[(size_t)tri.b];
				const Vec3& v2 = localVerts[(size_t)tri.c];
				float minH = min(v0.z, min(v1.z, v2.z));
				float maxH = max(v0.z, max(v1.z, v2.z));
				if (h < minH || h >= maxH) continue;

				const Vec3* v[3] = { &v0, &v1, &v2 };
				Vec2 hit[2] = { Vec2{ 0, 0 }, Vec2{ 0, 0 } };
				int32 hitCount = 0;
				for (int32 e = 0; e < 3 && hitCount < 2; e++)
				{
					const Vec3& p0 = *v[e];
					const Vec3& p1 = *v[(e + 1) % 3];
					bool straddles = (p0.z <= h && p1.z > h) || (p1.z <= h && p0.z > h);
					if (!straddles) continue;
					float frac = (h - p0.z) / (p1.z - p0.z);
					hit[hitCount++] = Vec2{ p0.x + (p1.x - p0.x) * frac, p0.y + (p1.y - p0.y) * frac };
				}
				if (hitCount == 2)
				{
					if (sideSign != 0.0f)
					{
						float midL = 0.5f * (hit[0].y + hit[1].y);
						if (midL * sideSign < 0.0f) continue;
					}
					outSegs.push_back(TrouserSliceSegment{ hit[0], hit[1] });
				}
			}
		}

		// Farthest ray hit along each direction on a horizontal body slice (outer skin envelope), updating bestR with the maximum across nearby slices
		static void AccumulateBodyRayRadii(
			const TrouserSliceSegment* segs,
			size_t segCount,
			const Vec2& centre,
			const Vec2* dirs,
			size_t dirCount,
			float maxRadius,
			float* bestR,
			std::vector<float>& maxT)
		{
			if (segCount == 0 || dirCount == 0) return;
			maxT.assign(dirCount, -1.0f);
			for (size_t i = 0; i < segCount; i++)
			{
				double ax = (double)segs[i].a.x;
				double ay = (double)segs[i].a.y;
				double bx = (double)segs[i].b.x;
				double by = (double)segs[i].b.y;
				double ex = bx - ax;
				double ey = by - ay;
				double qx = ax - (double)centre.x;
				double qy = ay - (double)centre.y;
				double qCrossE = qx * ey - qy * ex;
				for (size_t k = 0; k < dirCount; k++)
				{
					double dx = (double)dirs[k].x;
					double dy = (double)dirs[k].y;
					double den = dx * ey - dy * ex;
					if (fabs(den) <= 1.0e-12) continue;
					double t = qCrossE / den;
					if (t <= 1.0e-5 || t >= (double)maxRadius) continue;
					double sParam = (dx * qy - dy * qx) / den;
					if (sParam < -1.0e-6 || sParam > 1.0 + 1.0e-6) continue;
					if ((float)t > maxT[k]) maxT[k] = (float)t;
				}
			}
			for (size_t k = 0; k < dirCount; k++)
			{
				if (maxT[k] > 0.0f && maxT[k] > bestR[k]) bestR[k] = maxT[k];
			}
		}

		static void FillMissedCircularRadii(float* radii, size_t n, float fallback)
		{
			size_t validCount = 0;
			for (size_t k = 0; k < n; k++) if (radii[k] > 0.0f) validCount++;
			if (validCount == 0)
			{
				for (size_t k = 0; k < n; k++) radii[k] = fallback;
				return;
			}
			if (validCount == n) return;
			for (size_t k = 0; k < n; k++)
			{
				if (radii[k] > 0.0f) continue;
				size_t leftStep = 1;
				size_t rightStep = 1;
				while (leftStep < n && radii[(k + n - leftStep) % n] <= 0.0f) leftStep++;
				while (rightStep < n && radii[(k + rightStep) % n] <= 0.0f) rightStep++;
				float rL = radii[(k + n - leftStep) % n];
				float rR = radii[(k + rightStep) % n];
				float denom = (float)(leftStep + rightStep);
				radii[k] = denom > 0.0f ? (rL * (float)rightStep + rR * (float)leftStep) / denom : fallback;
			}
		}

		static void SmoothRingCircular(float* ring, size_t n, int32 passes)
		{
			if (n < 3 || passes <= 0) return;
			std::vector<float> tmp(n, 0.0f);
			for (int32 p = 0; p < passes; p++)
			{
				for (size_t k = 0; k < n; k++)
				{
					size_t kL = (k + n - 1) % n;
					size_t kR = (k + 1) % n;
					tmp[k] = 0.50f * ring[k] + 0.25f * (ring[kL] + ring[kR]);
				}
				for (size_t k = 0; k < n; k++) ring[k] = tmp[k];
			}
		}

		static void SmoothGridVertical(std::vector<float>& grid, int32 nRows, int32 nCols, int32 passes)
		{
			if (nRows < 3 || passes <= 0) return;
			std::vector<float> tmp(grid.size(), 0.0f);
			for (int32 p = 0; p < passes; p++)
			{
				tmp = grid;
				for (int32 r = 1; r < nRows - 1; r++)
				{
					for (int32 c = 0; c < nCols; c++)
					{
						float prev = grid[(size_t)(r - 1) * (size_t)nCols + (size_t)c];
						float curr = grid[(size_t)r * (size_t)nCols + (size_t)c];
						float next = grid[(size_t)(r + 1) * (size_t)nCols + (size_t)c];
						tmp[(size_t)r * (size_t)nCols + (size_t)c] = 0.25f * prev + 0.50f * curr + 0.25f * next;
					}
				}
				grid.swap(tmp);
			}
		}
	}

	static bool SameBootOpening(const BootOpening& a, const BootOpening& b)
	{
		if (a.active != b.active) return false;
		if (!a.active) return true;
		if (fabsf(a.centre.x - b.centre.x) > 1.0e-5f || fabsf(a.centre.y - b.centre.y) > 1.0e-5f || fabsf(a.centre.z - b.centre.z) > 1.0e-5f) return false;
		if (fabsf(a.rimZ - b.rimZ) > 1.0e-5f || fabsf(a.shoulderTopZ - b.shoulderTopZ) > 1.0e-5f || fabsf(a.innerLipZ - b.innerLipZ) > 1.0e-5f) return false;
		for (int32 i = 0; i < BootOpening::SAMPLE_COUNT; i++)
		{
			if (fabsf(a.outerRadius[i] - b.outerRadius[i]) > 1.0e-5f) return false;
		}
		return true;
	}

	static float SampleBootOuterRadius(const BootOpening& boot, float theta)
	{
		constexpr int32 N = BootOpening::SAMPLE_COUNT;
		float wrapped = theta;
		while (wrapped < 0.0f) wrapped += TROUSER_TWO_PI;
		while (wrapped >= TROUSER_TWO_PI) wrapped -= TROUSER_TWO_PI;
		float f = (wrapped / TROUSER_TWO_PI) * (float)N;
		int32 i0 = ((int32)floorf(f)) % N;
		if (i0 < 0) i0 += N;
		int32 i1 = (i0 + 1) % N;
		float frac = f - floorf(f);
		return boot.outerRadius[i0] * (1.0f - frac) + boot.outerRadius[i1] * frac;
	}

	class SkinnedTrousersGeometry final : public ISkinnedTrousersGeometry
	{
		static constexpr float TROUSER_UV_METRES = 0.5f;
		static constexpr float RING_SPACING = 0.015f;       // Vertical spacing of rings, metres (matches BOOT_RING_SPACING)
		static constexpr float MIN_CLEARANCE = 0.012f;      // Minimum clearance from body skin (absorbs chord sag and bind-to-pose skinning)
		static constexpr float SEAM_RIDGE_HEIGHT = 0.0009f; // Subtle 0.9 mm outward ridge along panel seams so split normals catch light
		static constexpr float POCKET_RIDGE_HEIGHT = 0.0012f; // Subtle 1.2 mm outward ridge along forward/rear pocket outlines
		static constexpr float POCKET_FILL_HEIGHT = 0.0004f;  // Subtle 0.4 mm patch-pocket thickness inside pocket panels
		static constexpr float BACK_FACE_OFFSET = 0.0005f;  // 0.5 mm inward offset on back faces to avoid grazing z-fighting
		static constexpr float SEAM_EDGE_SHADE = 0.88f;     // Subtle darkening along stitched seam edges
		static constexpr float HEM_EDGE_SHADE = 0.93f;      // Subtle darkening along hem and waist top edge
		static constexpr int32 N_HALF = 16;                 // Columns per half-leg panel (front or back)
		static constexpr int32 N_LEG = 2 * N_HALF;          // 32 columns per leg ring; 64 columns around the pelvis ring
		static constexpr int32 SMOOTH_GROUP_COUNT = 12;     // 4 body panels + 4 waistband panels + 4 pocket panels (FL, FR, BL, BR)
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr float TROUSER_PARTICLE_RADIUS = 0.006f;
		static constexpr float TROUSER_MESH_CLEARANCE = 0.006f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;

		bool isBuilt = false;
		Graphics::IGPUClothSolver* gpuSolver = nullptr;

		std::vector<Vec3> bindPositions;
		std::vector<Vec3> baseSettledPositions;             // Faired settled particles before boning ridges and waistband flare
		std::vector<Vec3> baseContinuousNormals;            // Continuous outward normals on baseSettledPositions
		std::vector<Vec3> settledBindPositions;             // Bind particles with boning ridges, before waistband flare
		std::vector<Tailor::GarmentSkinWeights> skinWeights;
		std::vector<int32> paletteBones;
		std::vector<Matrix4x4> skinPalette;
		std::vector<Vec3> skinnedPositions;

		// Structured mesh topology: oriented triangles (outward Cross(b-a, c-a)), front-face corners, smooth groups, UVs and seam shading
		std::vector<Maths::Physics::ParticleTriangle> orientedTris;
		std::vector<int32> corners;                         // 3 particle indices per front triangle, CW from outside
		std::vector<uint8> triSmoothGroup;                  // 0..11 per front triangle (split normals across active boning seams/pockets)
		std::vector<uint8> triPanelIdx;                     // 0..3 panel index per front triangle (FL, FR, BL, BR)
		std::vector<int32> triRowIdx;                       // Ring row index r per front triangle
		std::vector<uint8> triIsWaistband;                  // 1 if front triangle lies on the waistband (r >= rWaistband)
		std::vector<uint8> triIsPocket;                     // 1 if front triangle lies inside a forward or rear pocket region
		std::vector<Vec2> baseCornerUVs;                    // 3 original pattern UVs per front triangle (before boot-cut adjustment)
		std::vector<float> bootVDelta;                     // Per draw corner, settled v minus rest v, added back when the boot cut rewrites v
		std::vector<Vec2> cornerUVs;                        // 3 pattern UVs per front triangle
		std::vector<float> cornerShades;                    // 3 subtle edge shade multipliers per front triangle
		std::vector<uint8> particleOnSeam;                  // 1 if particle lies on a panel or waistband seam
		std::vector<uint8> particleOnHemOrWaist;            // 1 if particle lies on the hem or waist top edge
		std::vector<uint8> particleOnPocketEdge;            // 1 if particle lies on a forward or rear pocket outline
		std::vector<uint8> particleInPocket;                // 1 if particle lies strictly inside a forward or rear pocket

		// Per-frame normal scratch buffers (continuous for back-face offset, split per smooth group for boned-style seam shading)
		std::vector<Vec3> continuousNormals;
		std::vector<Vec3> groupNormals;                     // SMOOTH_GROUP_COUNT * nParticles

		std::vector<uint8> coveredBodyTriangles;


		// The skin link debug draw
		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> bodyBindPositions;
		std::vector<Tailor::GarmentSkinWeights> bodyBindWeights;
		std::vector<Maths::Triangulation::IndexTriangle> bodyTriangles;
		std::vector<Vec3> skinnedBodyPositions;
		TrousersSettings settings;
		float waistHeight = 0.0f;                           // Of the trouser waist, along the body up axis
		float waistbandFlare = 0.0f;                        // Metres the top of the waistband is flared out, while a tucked shirt is shown
		float savedHemHeight = 0.0f;                        // Bind-pose hem height along body up axis
		float savedCrotchHeight = 0.0f;                     // Bind-pose crotch height along body up axis
		int32 savedLegRings = 0;                            // Number of leg rings below crotch
		std::vector<int32> savedLegGridIdx[2];              // (savedLegRings + 1) * N_LEG particle indices per leg (0 = left, 1 = right)
		BootOpening bootOpenings[2];                        // Active bind-pose boot top openings per leg (0 = left, 1 = right)
		std::vector<uint8> triHiddenByBoot;                 // 1 if front triangle lies strictly below its leg's boot rim cut

		// Draw arrays (both sides of every triangle: front pass then back pass)
		std::vector<Vec3> drawPositions;
		std::vector<Vec3> drawNormals;
		std::vector<Vec2> drawUVs;
		std::vector<float> drawShades;
		std::vector<int32> drawFrontTriSourceIdx;           // Original front triangle index for each emitted front draw triangle

		bool IsBuilt() const override { return isBuilt; }

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = isBuilt ? (int32)coveredBodyTriangles.size() : 0;
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		void ComputeSmoothAndSplitNormals(const Vec3* pos)
		{
			const size_t nParticles = bindPositions.size();
			continuousNormals.assign(nParticles, Vec3{ 0, 0, 0 });
			groupNormals.assign((size_t)SMOOTH_GROUP_COUNT * nParticles, Vec3{ 0, 0, 0 });

			const size_t nTris = orientedTris.size();
			for (size_t t = 0; t < nTris; t++)
			{
				if (t < triHiddenByBoot.size() && triHiddenByBoot[t]) continue;
				const auto& tri = orientedTris[t];
				const Vec3& pa = pos[(size_t)tri.a];
				const Vec3& pb = pos[(size_t)tri.b];
				const Vec3& pc = pos[(size_t)tri.c];
				Vec3 fn = Cross(pb - pa, pc - pa); // Area-weighted outward normal
				continuousNormals[(size_t)tri.a] = continuousNormals[(size_t)tri.a] + fn;
				continuousNormals[(size_t)tri.b] = continuousNormals[(size_t)tri.b] + fn;
				continuousNormals[(size_t)tri.c] = continuousNormals[(size_t)tri.c] + fn;

				size_t gOff = (size_t)triSmoothGroup[t] * nParticles;
				groupNormals[gOff + (size_t)tri.a] = groupNormals[gOff + (size_t)tri.a] + fn;
				groupNormals[gOff + (size_t)tri.b] = groupNormals[gOff + (size_t)tri.b] + fn;
				groupNormals[gOff + (size_t)tri.c] = groupNormals[gOff + (size_t)tri.c] + fn;
			}

			for (size_t i = 0; i < nParticles; i++)
			{
				continuousNormals[i] = NormalizeOr(continuousNormals[i], Vec3{ 0, 0, 1 }, 0.0f);
			}
			for (int32 g = 0; g < SMOOTH_GROUP_COUNT; g++)
			{
				size_t gOff = (size_t)g * nParticles;
				for (size_t i = 0; i < nParticles; i++)
				{
					const Vec3& gn = groupNormals[gOff + i];
					if (LengthSq(gn) > 0.0f)
					{
						groupNormals[gOff + i] = NormalizeOr(gn, continuousNormals[i], 0.0f);
					}
					else
					{
						groupNormals[gOff + i] = continuousNormals[i];
					}
				}
			}
		}

		void WriteDrawArrays()
		{
			drawPositions.clear();
			drawNormals.clear();
			drawUVs.clear();
			drawShades.clear();
			drawFrontTriSourceIdx.clear();
			if (corners.empty() || bindPositions.empty()) return;

			const Vec3* pos = skinnedPositions.empty() ? bindPositions.data() : skinnedPositions.data();
			ComputeSmoothAndSplitNormals(pos);

			const size_t nParticles = bindPositions.size();
			const size_t nTris = corners.size() / 3;
			drawPositions.reserve(2 * nTris * 3);
			drawNormals.reserve(2 * nTris * 3);
			drawUVs.reserve(2 * nTris * 3);
			drawShades.reserve(2 * nTris * 3);
			drawFrontTriSourceIdx.reserve(nTris);

			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t t = 0; t < nTris; t++)
				{
					if (t < triHiddenByBoot.size() && triHiddenByBoot[t]) continue;
					if (pass == 0) drawFrontTriSourceIdx.push_back((int32)t);
					const size_t gOff = (size_t)triSmoothGroup[t] * nParticles;
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						int32 k = order[j];
						int32 q = corners[3 * t + (size_t)k];
						Vec3 p = pos[(size_t)q];
						if (pass == 1)
						{
							p = p - continuousNormals[(size_t)q] * BACK_FACE_OFFSET;
						}
						const Vec3& sn = groupNormals[gOff + (size_t)q];
						drawPositions.push_back(p);
						drawNormals.push_back(pass == 0 ? sn : -sn);
						drawUVs.push_back(cornerUVs[3 * t + (size_t)k]);
						drawShades.push_back(cornerShades[3 * t + (size_t)k]);
					}
				}
			}
		}

		void ComputeBodyCoverage(const Dolls::Geometry::ISubModel& subModel, const Tailor::ITailoringBody& bindBody, const Tailor::TailorMeasurements& measurements, const Tailor::TrousersMeasurements& tm, const std::vector<Maths::Physics::ParticleTriangle>& clothTriangles)
		{
			coveredBodyTriangles.clear();
			if (subModel.GetLODCount() <= 0 || bindPositions.empty() || clothTriangles.empty()) return;
			auto& lod = subModel.Lod(0);
			auto vertices = lod.GetVertexArray();
			std::vector<Vec3> bodyVerts;
			for (size_t i = 0; i < vertices.nElements; i++) bodyVerts.push_back(vertices.data[i].position);
			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto sectionTris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < sectionTris.nElements; t++)
				{
					const auto& tri = sectionTris.data[t];
					Maths::Triangulation::IndexTriangle it;
					it.a = tri.A;
					it.b = tri.B;
					it.c = tri.C;
					bodyTris.push_back(it);
				}
			}
			if (bodyTris.empty()) return;
			std::vector<uint32> regions(bodyTris.size(), Tailor::BodyRegionMask::Any);
			Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data());
			coveredBodyTriangles.assign(bodyTris.size(), 0);
			const uint32 trouserRegions = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
			Tailor::ComputeCoveredBodyTriangles(bindPositions.data(), (int32)bindPositions.size(), clothTriangles.data(), (int32)clothTriangles.size(),
				bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data(), 0.025f, coveredBodyTriangles.data(), trouserRegions);

			// Hide covered pelvis, groin, and leg triangles between hem + margin and waist - margin so skin never peeks through under stride
			const auto& m = tm.body;
			auto heightOf = [&m](cr_vec3 q) { return Dot(q, m.up); };
			float kneeH = min(heightOf(tm.legs[0].knee), heightOf(tm.legs[1].knee));
			float ankleH = min(heightOf(tm.legs[0].ankle), heightOf(tm.legs[1].ankle));
			float hemH = ankleH + 0.03f;
			switch (settings.length)
			{
			case ETrousersLength::Shorts: hemH = tm.crotchHeight - 0.45f * (tm.crotchHeight - kneeH); break;
			case ETrousersLength::Knee:   hemH = kneeH - 0.05f; break;
			case ETrousersLength::Capri:  hemH = 0.5f * (kneeH + ankleH); break;
			default: break;
			}
			hemH = min(hemH, tm.crotchHeight - 0.05f);

			constexpr float WAIST_MARGIN = 0.025f;
			constexpr float HEM_MARGIN = 0.03f;
			float top = tm.waistHeight - WAIST_MARGIN;
			float bottom = hemH + HEM_MARGIN;
			for (size_t t = 0; t < bodyTris.size() && t < coveredBodyTriangles.size(); t++)
			{
				if (coveredBodyTriangles[t]) continue;
				const auto& tri = bodyTris[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= (int32)bodyVerts.size() || tri.b >= (int32)bodyVerts.size() || tri.c >= (int32)bodyVerts.size()) continue;
				if ((regions[t] & trouserRegions) == 0) continue;
				float h = heightOf((bodyVerts[(size_t)tri.a] + bodyVerts[(size_t)tri.b] + bodyVerts[(size_t)tri.c]) * (1.0f / 3.0f));
				if (h > top || h < bottom) continue;
				coveredBodyTriangles[t] = 1;
			}
		}


		void Build(const DollApparelSource& doll, const TrousersSettings& trousersSettings) override
		{
			Clear();
			if (!doll.body)
			{
				Throw(0, "ISkinnedTrousersGeometry::Build: the trousers cannot be made because the doll has no body sub model. Give DollApparelSource::body the doll's body");
			}
			if (!doll.pose)
			{
				Throw(0, "ISkinnedTrousersGeometry::Build: the trousers cannot be made because the body %s has no pose. Give DollApparelSource::pose the pose the body is bound to", doll.body->Name());
			}
			settings = trousersSettings;

			auto* subModel = doll.body;
			auto* pose = doll.pose;

			try
			{
				ApparelProfileScope trousersBuildScope(EApparelProfileSlot::GenTrousers);
				ApparelProfilePhase trousersPhase;
				auto bones = subModel->GetBoneArray();
				BindDollTailoring bindBody;
				for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
				{
					auto& c = doll.capsules[i];
					int32 from = FindBoneByName(bones, c.from.c_str());
					int32 to = FindBoneByName(bones, c.to.c_str());
					if (from < 0 || to < 0)
					{
						Throw(0, "The trousers of the body %s: (BodyCapsule (Name %s) ...): her skeleton has no bone %s. Correct the capsule's bones in the doll file", subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
					}
					Tailor::TailorCapsule cap;
					cap.a = pose->GetBindWorld(from).GetPosition() + c.fromOffset;
					cap.b = pose->GetBindWorld(to).GetPosition() + c.toOffset;
					cap.radius = c.radius;
					cap.part = ToTailorPart(c.part);
					bindBody.capsules.push_back(cap);
				}
				bindBody.forward = NormalizeOr(doll.modelForward, Vec3{ 1, 0, 0 });
				bindBody.up = Vec3{ 0, 0, 1 };

				AutoFree<Tailor::ITailorSupervisor> tailor(Tailor::CreateTailor());
				Tailor::TailorMeasurements measurements;
				if (!tailor->TryMeasure(bindBody, measurements))
				{
					Throw(0, "The trousers of the body %s: her doll file has no Torso capsule to measure. Add a (BodyCapsule ...) of part Torso to the doll file", subModel->Name());
				}
				Tailor::TrousersMeasurements trouserMeasurements;
				if (!Tailor::TryMeasureTrousers(bindBody, measurements, trouserMeasurements))
				{
					Throw(0, "The trousers of the body %s: her doll file has no Thigh capsules on both sides, so the trousers have no legs to go on. Add a (BodyCapsule ...) of part Thigh for each leg to the doll file", subModel->Name());
				}
				waistHeight = trouserMeasurements.waistHeight;

				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);
				int32 bodyTriangleCount = (int32)colliderTris.size();
				for (int32 i = 0; doll.appendages && i < doll.appendageCount; i++)
				{
					auto* appendageModel = doll.appendages[i];
					if (!appendageModel) continue;
					auto appendageBones = appendageModel->GetBoneArray();
					std::vector<int32> boneMap(appendageBones.nElements, -1);
					if (!boneMap.empty()) Dolls::IK::MapBonesByName(bones, appendageBones, boneMap.data(), (int32)boneMap.size());
					AppendSkinnedCollider(*appendageModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}
				if (bodyTriangleCount > 0 && (int32)colliderTris.size() > bodyTriangleCount)
				{
					int32 kept = Tailor::RemoveAppendageTrianglesInsideBody(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyTriangleCount);
					colliderTris.resize((size_t)kept);
				}
				if (colliderTris.empty())
				{
					Throw(0, "The trousers of the body %s: the body has no triangles to fit the trousers against. Give the body's finest LOD a mesh with triangles", subModel->Name());
				}

				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				// Orthonormal body frame: (front, left, up) with origin on torsoAxis at h = 0
				const Vec3 up = NormalizeOr(measurements.up, Vec3{ 0, 0, 1 });
				const Vec3 front = NormalizeOr(measurements.forward - up * Dot(measurements.forward, up), Vec3{ 1, 0, 0 });
				const Vec3 left = NormalizeOr(measurements.left - up * Dot(measurements.left, up) - front * Dot(measurements.left, front), Cross(up, front));
				const Vec3 origin = measurements.torsoAxis - up * Dot(measurements.torsoAxis, up);

				auto toLocal = [&](cr_vec3 p) -> Vec3
				{
					Vec3 d = p - origin;
					return Vec3{ Dot(d, front), Dot(d, left), Dot(p, up) };
				};
				auto fromLocal = [&](float f, float l, float h) -> Vec3
				{
					return origin + front * f + left * l + up * h;
				};

				std::vector<Vec3> localVerts(colliderVerts.size(), Vec3{ 0, 0, 0 });
				for (size_t i = 0; i < colliderVerts.size(); i++) localVerts[i] = toLocal(colliderVerts[i]);

				// Track which body vertices belong to Pelvis/Legs (for direct vertex-clearance guarantees)
				const uint32 trouserBodyMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
				std::vector<uint32> vertRegions(colliderVerts.size(), 0);
				for (size_t t = 0; t < colliderTris.size(); t++)
				{
					uint32 rMask = bodyRegions[t];
					const auto& tri = colliderTris[t];
					vertRegions[(size_t)tri.a] |= rMask;
					vertRegions[(size_t)tri.b] |= rMask;
					vertRegions[(size_t)tri.c] |= rMask;
				}

				// Heights for hem, crotch bifurcation, waistband seam and waist top
				const float waistH = trouserMeasurements.waistHeight;
				const float kneeH = min(Dot(trouserMeasurements.legs[0].knee, up), Dot(trouserMeasurements.legs[1].knee, up));
				const float ankleH = min(Dot(trouserMeasurements.legs[0].ankle, up), Dot(trouserMeasurements.legs[1].ankle, up));
				float hemH = ankleH + 0.03f;
				switch (settings.length)
				{
				case ETrousersLength::Shorts: hemH = trouserMeasurements.crotchHeight - 0.45f * (trouserMeasurements.crotchHeight - kneeH); break;
				case ETrousersLength::Knee:   hemH = kneeH - 0.05f; break;
				case ETrousersLength::Capri:  hemH = 0.5f * (kneeH + ankleH); break;
				default: break;
				}
				hemH = min(hemH, trouserMeasurements.crotchHeight - 0.05f);

				// Anatomical crotch: the lowest place the body surface crosses the sagittal midline,
				// between the knees and the waist. Taking the lowest vertex merely near the midline
				// also caught the inner thighs well below the groin and dropped the saddle, so the
				// trouser legs stayed joined below the groin.
				float crotchH = trouserMeasurements.crotchHeight;
				float lowestMidlineCross = FLT_MAX;
				for (size_t t = 0; t < colliderTris.size(); t++)
				{
					if (t < bodyRegions.size() && (bodyRegions[t] & trouserBodyMask) == 0) continue;
					const auto& tri = colliderTris[t];
					const int32 idx[3] = { tri.a, tri.b, tri.c };
					for (int32 e = 0; e < 3; e++)
					{
						const Vec3& p0 = localVerts[(size_t)idx[e]];
						const Vec3& p1 = localVerts[(size_t)idx[(e + 1) % 3]];
						float zCross = FLT_MAX;
						if (fabsf(p0.y) <= 0.0005f) zCross = p0.z;
						else if (fabsf(p1.y) <= 0.0005f) zCross = p1.z;
						else if (p0.y * p1.y < 0.0f)
						{
							float frac = p0.y / (p0.y - p1.y);
							zCross = p0.z + (p1.z - p0.z) * frac;
						}
						if (zCross < FLT_MAX && zCross > kneeH && zCross < waistH && zCross < lowestMidlineCross)
						{
							lowestMidlineCross = zCross;
						}
					}
				}
				if (lowestMidlineCross < FLT_MAX)
				{
					crotchH = clamp(lowestMidlineCross - 0.006f, hemH + 0.04f, waistH - 0.06f);
				}

				// Below the anatomical groin, keep pelvis-classified inner-thigh triangles on their own leg's side
				// so neither leg ray-slicing nor skin-weight transfer can reach across the midline onto the opposite thigh.
				for (size_t t = 0; t < colliderTris.size() && t < bodyRegions.size(); t++)
				{
					if (bodyRegions[t] != Tailor::BodyRegionMask::Pelvis) continue;
					const auto& tri = colliderTris[t];
					Vec3 cent = (localVerts[(size_t)tri.a] + localVerts[(size_t)tri.b] + localVerts[(size_t)tri.c]) * (1.0f / 3.0f);
					if (cent.z < crotchH + 0.01f && fabsf(cent.y) > 0.002f)
					{
						bodyRegions[t] = cent.y >= 0.0f ? Tailor::BodyRegionMask::LeftLeg : Tailor::BodyRegionMask::RightLeg;
					}
				}

				const float fit = clamp(settings.fit, -1.0f, 1.0f);
				const float ease = max(0.012f, 0.022f + (fit >= 0.0f ? -0.010f * fit : -0.030f * fit));

				const int32 nLegRings = clamp((int32)ceilf((crotchH - hemH) / RING_SPACING), 6, 80);
				const int32 nPelvisRings = clamp((int32)ceilf((waistH - crotchH) / RING_SPACING), 8, 32);
				const int32 nTotalRings = nLegRings + nPelvisRings;
				const float waistbandDepth = min(0.038f, 0.25f * (waistH - crotchH));
				const int32 nWaistbandRings = clamp((int32)floorf(waistbandDepth / RING_SPACING + 0.5f), 2, max(2, nPelvisRings - 2));
				const int32 rWaistband = nTotalRings - nWaistbandRings;

				std::vector<float> ringH((size_t)(nTotalRings + 1), 0.0f);
				for (int32 r = 0; r <= nLegRings; r++)
				{
					ringH[(size_t)r] = hemH + (crotchH - hemH) * ((float)r / (float)nLegRings);
				}
				for (int32 r = 1; r <= nPelvisRings; r++)
				{
					ringH[(size_t)(nLegRings + r)] = crotchH + (waistH - crotchH) * ((float)r / (float)nPelvisRings);
				}

				// Leg capsule axis and fallback radius at height h
				auto legAxisAndFallback = [&](int32 leg, float h, OUT Vec2& outCentre, OUT float& outRadius)
				{
					const auto& L = trouserMeasurements.legs[leg];
					Vec3 lHip = toLocal(L.hip);
					Vec3 lKnee = toLocal(L.knee);
					Vec3 lAnkle = toLocal(L.ankle);
					if (h >= lKnee.z)
					{
						float u = clamp((lHip.z - h) / max(lHip.z - lKnee.z, 0.01f), 0.0f, 1.0f);
						outCentre = Vec2{ lHip.x + (lKnee.x - lHip.x) * u, lHip.y + (lKnee.y - lHip.y) * u };
						outRadius = L.thighRadius + (L.kneeRadius - L.thighRadius) * u;
					}
					else
					{
						float u = clamp((lKnee.z - h) / max(lKnee.z - lAnkle.z, 0.01f), 0.0f, 1.0f);
						outCentre = Vec2{ lKnee.x + (lAnkle.x - lKnee.x) * u, lKnee.y + (lAnkle.y - lKnee.y) * u };
						outRadius = L.kneeRadius + (L.ankleRadius - L.kneeRadius) * u;
					}
				};

				trousersPhase.Next(EApparelProfileSlot::GenTrousersCollider);
				AddApparelProfileCount(EApparelProfileSlot::GenTrousersCollider, (int32)colliderTris.size());
				// 1. Sample leg rings (r = 0 .. nLegRings) for Left (0) and Right (1), then enforce exact mirror symmetry
				std::vector<Vec2> legDirs[2];
				for (int32 leg = 0; leg < 2; leg++)
				{
					float sideSign = leg == 0 ? 1.0f : -1.0f;
					legDirs[leg].resize((size_t)N_LEG);
					for (int32 c = 0; c < N_LEG; c++)
					{
						float phi = TROUSER_TWO_PI * ((float)c / (float)N_LEG);
						legDirs[leg][(size_t)c] = Vec2{ sinf(phi), sideSign * cosf(phi) };
					}
				}

				std::vector<Vec2> legCentres[2];
				std::vector<float> legBodyR[2];
				std::vector<float> legClothR[2];
				std::vector<TrouserSliceSegment> sliceSegs;
				std::vector<float> maxT;
				sliceSegs.reserve(256);

				for (int32 leg = 0; leg < 2; leg++)
				{
					const float sideSign = leg == 0 ? 1.0f : -1.0f;
					const uint32 legMask = (leg == 0 ? Tailor::BodyRegionMask::LeftLeg : Tailor::BodyRegionMask::RightLeg) | Tailor::BodyRegionMask::Pelvis;
					legCentres[leg].assign((size_t)(nLegRings + 1), Vec2{ 0, 0 });
					legBodyR[leg].assign((size_t)(nLegRings + 1) * (size_t)N_LEG, 0.05f);
					legClothR[leg].assign((size_t)(nLegRings + 1) * (size_t)N_LEG, 0.05f);

					for (int32 r = 0; r <= nLegRings; r++)
					{
						float h = ringH[(size_t)r];
						Vec2 axisC{ 0, 0 };
						float fallbackR = 0.06f;
						legAxisAndFallback(leg, h, axisC, fallbackR);

						sliceSegs.clear();
						SliceBodyAtHeight(localVerts, colliderTris, bodyRegions, legMask, sideSign, h, sliceSegs);
						Vec2 centre = axisC;
						if (!sliceSegs.empty())
						{
							Vec2 sumC{ 0, 0 };
							for (const auto& s : sliceSegs) sumC = sumC + (s.a + s.b) * 0.5f;
							Vec2 sliceC = sumC * (1.0f / (float)sliceSegs.size());
							centre = axisC * 0.45f + sliceC * 0.55f;
						}
						legCentres[leg][(size_t)r] = centre;

						float* rowBody = &legBodyR[leg][(size_t)r * (size_t)N_LEG];
						for (int32 c = 0; c < N_LEG; c++) rowBody[c] = -1.0f;

						// Sample 5 slices across [h - 8mm, h + 8mm] so no bulge between rings is missed
						for (int32 d = -2; d <= 2; d++)
						{
							sliceSegs.clear();
							SliceBodyAtHeight(localVerts, colliderTris, bodyRegions, legMask, sideSign, h + (float)d * 0.004f, sliceSegs);
							AccumulateBodyRayRadii(sliceSegs.data(), sliceSegs.size(), centre, legDirs[leg].data(), (size_t)N_LEG, 0.25f, rowBody, maxT);
						}
						FillMissedCircularRadii(rowBody, (size_t)N_LEG, fallbackR);
					}
				}

				// Direct body-vertex clearance pass for leg rings (guarantees no leg skin vertex lies outside legBodyR)
				for (size_t i = 0; i < localVerts.size(); i++)
				{
					if ((vertRegions[i] & trouserBodyMask) == 0) continue;
					const Vec3& lv = localVerts[i];
					if (lv.z < hemH - 0.01f || lv.z > crotchH + 0.01f) continue;
					int32 leg = lv.y >= 0.0f ? 0 : 1;
					float sideSign = leg == 0 ? 1.0f : -1.0f;
					int32 r = clamp((int32)floorf((lv.z - hemH) / max(crotchH - hemH, 0.01f) * (float)nLegRings + 0.5f), 0, nLegRings);
					Vec2 d{ lv.x - legCentres[leg][(size_t)r].x, (lv.y - legCentres[leg][(size_t)r].y) * sideSign };
					float rVert = Length(d);
					if (rVert < 1.0e-4f || rVert > 0.25f) continue;
					float phi = atan2f(d.x, d.y);
					if (phi < 0.0f) phi += TROUSER_TWO_PI;
					int32 c = ((int32)floorf(phi / TROUSER_TWO_PI * (float)N_LEG + 0.5f)) % N_LEG;
					float& slot = legBodyR[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
					if (rVert > slot) slot = rVert;
				}

				// Enforce exact left/right mirror symmetry on leg centres and leg body radii
				for (int32 r = 0; r <= nLegRings; r++)
				{
					float symF = 0.5f * (legCentres[0][(size_t)r].x + legCentres[1][(size_t)r].x);
					float symL = 0.5f * (fabsf(legCentres[0][(size_t)r].y) + fabsf(legCentres[1][(size_t)r].y));
					legCentres[0][(size_t)r] = Vec2{ symF,  symL };
					legCentres[1][(size_t)r] = Vec2{ symF, -symL };
					for (int32 c = 0; c < N_LEG; c++)
					{
						size_t idx = (size_t)r * (size_t)N_LEG + (size_t)c;
						float symR = max(legBodyR[0][idx], legBodyR[1][idx]);
						legBodyR[0][idx] = symR;
						legBodyR[1][idx] = symR;
					}
				}

				// Smooth symmetric leg centres vertically
				for (int32 pass = 0; pass < 6; pass++)
				{
					std::vector<Vec2> tmpC = legCentres[0];
					for (int32 r = 1; r < nLegRings; r++)
					{
						tmpC[(size_t)r] = legCentres[0][(size_t)(r - 1)] * 0.25f + legCentres[0][(size_t)r] * 0.50f + legCentres[0][(size_t)(r + 1)] * 0.25f;
					}
					legCentres[0].swap(tmpC);
				}
				for (int32 r = 0; r <= nLegRings; r++)
				{
					legCentres[1][(size_t)r] = Vec2{ legCentres[0][(size_t)r].x, -legCentres[0][(size_t)r].y };
				}

				// Build smooth, non-tapering trouser leg envelope:
				// Below the upper thigh, tailored trousers hang straight rather than tapering inward toward the knee/calf.
				// Only close-fitting (fit > 0) gradually hugs closer to the leg.
				// On inward-facing columns near the midline, taper ease and minimum clearance smoothly to the available
				// room between the sliced body surface and the sagittal midline so the inner thigh stays curved and outside
				// the skin without crossing into the opposite leg.
				std::vector<float> legMinClear((size_t)(nLegRings + 1) * (size_t)N_LEG, MIN_CLEARANCE);
				for (int32 r = 0; r <= nLegRings; r++)
				{
					const float centreL = legCentres[0][(size_t)r].y;
					const float* rowBody = &legBodyR[0][(size_t)r * (size_t)N_LEG];
					float* rowCloth = &legClothR[0][(size_t)r * (size_t)N_LEG];
					float* rowMinC = &legMinClear[(size_t)r * (size_t)N_LEG];
					for (int32 c = 0; c < N_LEG; c++)
					{
						const float dy = legDirs[0][(size_t)c].y;
						float colEase = ease;
						float colMinC = MIN_CLEARANCE;
						if (dy < -0.05f)
						{
							const float bodyY = centreL + dy * rowBody[c];
							const float minY = max(0.0015f, min(bodyY - 0.0015f, 0.55f * bodyY));
							const float maxClearR = (bodyY - minY) / (-dy);
							colMinC = clamp(maxClearR, 0.0015f, MIN_CLEARANCE);
							colEase = clamp(maxClearR, colMinC, ease);
						}
						rowMinC[c] = colMinC;
						rowCloth[c] = rowBody[c] + colEase;
					}
					SmoothRingCircular(rowCloth, (size_t)N_LEG, 6);
				}
				SmoothGridVertical(legClothR[0], nLegRings + 1, N_LEG, 8);

				// Straight-leg hang from the upper thigh down to the hem (no inward taper underneath the thigh)
				const float straightness = clamp(1.0f - max(fit, 0.0f) * 0.85f, 0.15f, 1.0f);
				// Reference the upper thigh, about 19 cm below the crotch, rather than the crotch ring itself.
				// At the groin the leg section flares into the hips, and copying that radius down widened the leg.
				int32 rUpperThigh = max(0, nLegRings - 2);
				{
					const float hangRefH = crotchH - 0.19f;
					float best = FLT_MAX;
					for (int32 r = 0; r <= nLegRings; r++)
					{
						float d = fabsf(ringH[(size_t)r] - hangRefH);
						if (d < best)
						{
							best = d;
							rUpperThigh = r;
						}
					}
					rUpperThigh = min(rUpperThigh, max(0, nLegRings - 2));
				}
				for (int32 c = 0; c < N_LEG; c++)
				{
					int32 distFromInseam = abs(c - N_HALF);
					distFromInseam = min(distFromInseam, N_LEG - distFromInseam);
					if (distFromInseam <= 6) continue; // Inner columns follow the inner thigh, they are not hung straight from the upper thigh
					float thighR = legClothR[0][(size_t)rUpperThigh * (size_t)N_LEG + (size_t)c];
					for (int32 r = 0; r < rUpperThigh; r++)
					{
						float tDown = (float)(rUpperThigh - r) / (float)max(rUpperThigh, 1); // 0 at upper thigh, 1 at hem
						// Maintain full thigh width down through the knee, with at most a very gentle 8% drape at the ankle hem
						float straightTarget = thighR * (1.0f - 0.08f * tDown * tDown);
						float& cr = legClothR[0][(size_t)r * (size_t)N_LEG + (size_t)c];
						if (cr < straightTarget)
						{
							cr = cr + (straightTarget - cr) * straightness;
						}
					}
				}
				// Re-smooth and strictly enforce body clearance on every leg vertex
				for (int32 r = 0; r <= nLegRings; r++) SmoothRingCircular(&legClothR[0][(size_t)r * (size_t)N_LEG], (size_t)N_LEG, 4);
				SmoothGridVertical(legClothR[0], nLegRings + 1, N_LEG, 6);
				for (size_t i = 0; i < legClothR[0].size(); i++)
				{
					legClothR[0][i] = max(legClothR[0][i], legBodyR[0][i] + legMinClear[i]);
				}
				legClothR[1] = legClothR[0];

				// Build tailored leg rest radii from the body-following radii: close-fitting hugs the leg,
				// while loose trousers keep generous circumferential ease so the fabric stays extruded off the legs.
				const float looseness = clamp(-fit, 0.0f, 1.0f);
				const float restEase = max(0.006f, 0.010f + (fit >= 0.0f ? -0.004f * fit : -0.032f * fit));
				std::vector<float> legRestR[2];
				legRestR[0].assign((size_t)(nLegRings + 1) * (size_t)N_LEG, 0.05f);
				for (int32 r = 0; r <= nLegRings; r++)
				{
					const float* rowBody = &legBodyR[0][(size_t)r * (size_t)N_LEG];
					const float* rowMinC = &legMinClear[(size_t)r * (size_t)N_LEG];
					float* rowRest = &legRestR[0][(size_t)r * (size_t)N_LEG];
					for (int32 c = 0; c < N_LEG; c++)
					{
						float colRestEase = rowMinC[c] < MIN_CLEARANCE ? min(restEase, rowMinC[c]) : restEase;
						rowRest[c] = rowBody[c] + colRestEase;
					}
					SmoothRingCircular(rowRest, (size_t)N_LEG, 2);
				}
				SmoothGridVertical(legRestR[0], nLegRings + 1, N_LEG, 4);
				{
					// Gentle straight-cut floor below upper thigh so regular/loose trousers drape straight rather than pinching to leggings at the ankle,
					// without ever ballooning wider than the tailored upper thigh.
					const float restStraight = clamp(0.55f * (1.0f - max(fit, 0.0f)) + 0.35f * looseness, 0.0f, 0.90f);
					const float lowerLegTaper = 0.30f - 0.20f * looseness;
					for (int32 c = 0; c < N_LEG; c++)
					{
						int32 distFromInseam = abs(c - N_HALF);
						distFromInseam = min(distFromInseam, N_LEG - distFromInseam);
						if (distFromInseam <= 6) continue;
						float thighRestR = legRestR[0][(size_t)rUpperThigh * (size_t)N_LEG + (size_t)c];
						for (int32 r = 0; r < rUpperThigh; r++)
						{
							float tDown = (float)(rUpperThigh - r) / (float)max(rUpperThigh, 1);
							float targetR = thighRestR * (1.0f - lowerLegTaper * tDown);
							float& cr = legRestR[0][(size_t)r * (size_t)N_LEG + (size_t)c];
							if (cr < targetR) cr = cr + (targetR - cr) * restStraight;
						}
					}
					for (int32 r = 0; r <= nLegRings; r++) SmoothRingCircular(&legRestR[0][(size_t)r * (size_t)N_LEG], (size_t)N_LEG, 2);
					SmoothGridVertical(legRestR[0], nLegRings + 1, N_LEG, 3);
				}
				for (size_t i = 0; i < legRestR[0].size(); i++)
				{
					legRestR[0][i] = max(legRestR[0][i], legBodyR[0][i] + min(legMinClear[i], TROUSER_MESH_CLEARANCE));
				}
				legRestR[1] = legRestR[0];

				trousersPhase.Next(EApparelProfileSlot::GenTrousersLegRings);
				// 2. Sample pelvis rings (pr = 0 .. nPelvisRings) around the whole torso/hips, then enforce exact mirror symmetry
				constexpr int32 N_PELVIS = 4 * N_HALF;
				std::vector<Vec2> pelvisDirs((size_t)N_PELVIS, Vec2{ 1, 0 });
				for (int32 k = 0; k < N_PELVIS; k++)
				{
					float phi = TROUSER_TWO_PI * ((float)k / (float)N_PELVIS);
					pelvisDirs[(size_t)k] = Vec2{ sinf(phi), cosf(phi) };
				}

				std::vector<Vec2> pelvisCentres((size_t)(nPelvisRings + 1), Vec2{ 0, 0 });
				std::vector<float> pelvisBodyR((size_t)(nPelvisRings + 1) * (size_t)N_PELVIS, trouserMeasurements.hipRadius);
				std::vector<float> pelvisClothR((size_t)(nPelvisRings + 1) * (size_t)N_PELVIS, trouserMeasurements.hipRadius + ease);
				const uint32 pelvisMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg | Tailor::BodyRegionMask::Torso;

				for (int32 pr = 0; pr <= nPelvisRings; pr++)
				{
					float h = ringH[(size_t)(nLegRings + pr)];
					sliceSegs.clear();
					SliceBodyAtHeight(localVerts, colliderTris, bodyRegions, pelvisMask, 0.0f, h, sliceSegs);
					float centreF = 0.0f;
					if (!sliceSegs.empty())
					{
						float minF = FLT_MAX;
						float maxF = -FLT_MAX;
						for (const auto& s : sliceSegs)
						{
							minF = min(minF, min(s.a.x, s.b.x));
							maxF = max(maxF, max(s.a.x, s.b.x));
						}
						centreF = 0.5f * (minF + maxF);
					}
					Vec2 centre{ centreF, 0.0f };
					pelvisCentres[(size_t)pr] = centre;

					float* rowBody = &pelvisBodyR[(size_t)pr * (size_t)N_PELVIS];
					for (int32 k = 0; k < N_PELVIS; k++) rowBody[k] = -1.0f;

					for (int32 d = -2; d <= 2; d++)
					{
						sliceSegs.clear();
						SliceBodyAtHeight(localVerts, colliderTris, bodyRegions, pelvisMask, 0.0f, h + (float)d * 0.004f, sliceSegs);
						AccumulateBodyRayRadii(sliceSegs.data(), sliceSegs.size(), centre, pelvisDirs.data(), (size_t)N_PELVIS, 0.45f, rowBody, maxT);
					}
					FillMissedCircularRadii(rowBody, (size_t)N_PELVIS, trouserMeasurements.hipRadius);
				}

				for (int32 pass = 0; pass < 6; pass++)
				{
					std::vector<Vec2> tmpC = pelvisCentres;
					for (int32 pr = 1; pr < nPelvisRings; pr++)
					{
						tmpC[(size_t)pr].x = 0.25f * pelvisCentres[(size_t)(pr - 1)].x + 0.50f * pelvisCentres[(size_t)pr].x + 0.25f * pelvisCentres[(size_t)(pr + 1)].x;
					}
					pelvisCentres.swap(tmpC);
				}

				// Direct body-vertex clearance pass for pelvis rings (eliminates any skin poke-through holes on hips/buttocks/front)
				for (size_t i = 0; i < localVerts.size(); i++)
				{
					if ((vertRegions[i] & pelvisMask) == 0) continue;
					const Vec3& lv = localVerts[i];
					if (lv.z < crotchH - 0.01f || lv.z > waistH + 0.01f) continue;
					int32 pr = clamp((int32)floorf((lv.z - crotchH) / max(waistH - crotchH, 0.01f) * (float)nPelvisRings + 0.5f), 0, nPelvisRings);
					Vec2 d{ lv.x - pelvisCentres[(size_t)pr].x, lv.y };
					float rVert = Length(d);
					if (rVert < 1.0e-4f || rVert > 0.45f) continue;
					float phi = atan2f(d.x, d.y);
					if (phi < 0.0f) phi += TROUSER_TWO_PI;
					int32 k = ((int32)floorf(phi / TROUSER_TWO_PI * (float)N_PELVIS + 0.5f)) % N_PELVIS;
					// Spread vertex clearance to immediate neighbouring ring/column so chord sag never clips the bulge
					for (int32 dr = -1; dr <= 1; dr++)
					{
						int32 rr = pr + dr;
						if (rr < 0 || rr > nPelvisRings) continue;
						float factor = (dr == 0) ? 1.0f : 0.985f;
						for (int32 dk = -1; dk <= 1; dk++)
						{
							int32 kk = (k + dk + N_PELVIS) % N_PELVIS;
							float& slot = pelvisBodyR[(size_t)rr * (size_t)N_PELVIS + (size_t)kk];
							float needed = rVert * (dk == 0 ? factor : factor * 0.99f);
							if (needed > slot) slot = needed;
						}
					}
				}

				// Enforce exact left/right mirror symmetry on pelvisBodyR (mirror of k is (N_PELVIS/2 - k + N_PELVIS) % N_PELVIS)
				for (int32 pr = 0; pr <= nPelvisRings; pr++)
				{
					float* row = &pelvisBodyR[(size_t)pr * (size_t)N_PELVIS];
					for (int32 k = 0; k < N_PELVIS; k++)
					{
						int32 km = (N_PELVIS / 2 - k + N_PELVIS) % N_PELVIS;
						float symR = max(row[k], row[km]);
						row[k] = symR;
						row[km] = symR;
					}
				}

				// Smooth pelvis cloth rings circularly (bridges gluteal cleft) and vertically (eliminates scalloped outer hips), then enforce clearance
				for (int32 pr = 0; pr <= nPelvisRings; pr++)
				{
					const float* rowBody = &pelvisBodyR[(size_t)pr * (size_t)N_PELVIS];
					float* rowCloth = &pelvisClothR[(size_t)pr * (size_t)N_PELVIS];
					float tWaist = (float)pr / (float)max(nPelvisRings, 1);
					float ringEase = ease * (1.0f - 0.25f * tWaist * tWaist);
					for (int32 k = 0; k < N_PELVIS; k++) rowCloth[k] = rowBody[k] + ringEase;
					SmoothRingCircular(rowCloth, (size_t)N_PELVIS, 8);
				}
				SmoothGridVertical(pelvisClothR, nPelvisRings + 1, N_PELVIS, 8);
				for (size_t i = 0; i < pelvisClothR.size(); i++)
				{
					pelvisClothR[i] = max(pelvisClothR[i], pelvisBodyR[i] + MIN_CLEARANCE);
				}
				// Final smoothing pass while preserving strict clearance (removes any residual scallops)
				for (int32 pass = 0; pass < 3; pass++)
				{
					for (int32 pr = 0; pr <= nPelvisRings; pr++) SmoothRingCircular(&pelvisClothR[(size_t)pr * (size_t)N_PELVIS], (size_t)N_PELVIS, 2);
					SmoothGridVertical(pelvisClothR, nPelvisRings + 1, N_PELVIS, 2);
					for (size_t i = 0; i < pelvisClothR.size(); i++)
					{
						pelvisClothR[i] = max(pelvisClothR[i], pelvisBodyR[i] + MIN_CLEARANCE);
					}
				}

				// Fit the waistband to the waist. The pelvis ease, the 12 mm minimum clearance and the circular
				// smoothing of the radial profile all stand the band off the waist, most of all at the front and back,
				// where the radial profile is smallest and smoothing pulls it out toward the sides. From two rings
				// below the waistband seam up to the top ring, draw each cloth radius toward the body envelope plus a
				// smaller waist clearance, fully at the top ring, so the band follows the waist without touching it.
				{
					constexpr float WAIST_CLEARANCE = 0.005f;
					const int32 prFitStart = max(1, nPelvisRings - nWaistbandRings - 2);
					for (int32 pr = prFitStart + 1; pr <= nPelvisRings; pr++)
					{
						float t = (float)(pr - prFitStart) / (float)(nPelvisRings - prFitStart);
						t = t * t * (3.0f - 2.0f * t);
						const float clear = MIN_CLEARANCE + (WAIST_CLEARANCE - MIN_CLEARANCE) * t;
						for (int32 k = 0; k < N_PELVIS; k++)
						{
							const size_t i = (size_t)pr * (size_t)N_PELVIS + (size_t)k;
							const float target = pelvisBodyR[i] + clear;
							const float fitted = pelvisClothR[i] + (target - pelvisClothR[i]) * t;
							pelvisClothR[i] = max(fitted, target);
						}
					}
				}

				// Tailored pelvis rest radii: body-following with restEase and light smoothing (bridges gluteal cleft without
				// inflating front/back toward hip width), smoothly matching the fitted waistband at the top.
				std::vector<float> pelvisRestR((size_t)(nPelvisRings + 1) * (size_t)N_PELVIS, trouserMeasurements.hipRadius + restEase);
				{
					constexpr float WAIST_REST_CLEARANCE = 0.005f;
					for (int32 pr = 0; pr <= nPelvisRings; pr++)
					{
						const float* rowBody = &pelvisBodyR[(size_t)pr * (size_t)N_PELVIS];
						float* rowRest = &pelvisRestR[(size_t)pr * (size_t)N_PELVIS];
						float tWaist = (float)pr / (float)max(nPelvisRings, 1);
						float ringRestEase = restEase * (1.0f - 0.35f * tWaist * tWaist);
						for (int32 k = 0; k < N_PELVIS; k++) rowRest[k] = rowBody[k] + ringRestEase;
						SmoothRingCircular(rowRest, (size_t)N_PELVIS, 2);
					}
					SmoothGridVertical(pelvisRestR, nPelvisRings + 1, N_PELVIS, 3);
					for (size_t i = 0; i < pelvisRestR.size(); i++)
					{
						pelvisRestR[i] = max(pelvisRestR[i], pelvisBodyR[i] + WAIST_REST_CLEARANCE);
					}
					const int32 prFitStart = max(1, nPelvisRings - nWaistbandRings - 2);
					for (int32 pr = prFitStart + 1; pr <= nPelvisRings; pr++)
					{
						float t = (float)(pr - prFitStart) / (float)(nPelvisRings - prFitStart);
						t = t * t * (3.0f - 2.0f * t);
						for (int32 k = 0; k < N_PELVIS; k++)
						{
							const size_t i = (size_t)pr * (size_t)N_PELVIS + (size_t)k;
							pelvisRestR[i] = pelvisRestR[i] + (pelvisClothR[i] - pelvisRestR[i]) * t;
						}
					}
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersPelvisRings);
				// 3. Allocate unique manifold particle indices across legs, crotch saddle, and pelvis rings
				const uint32 leftMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg;
				const uint32 rightMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::RightLeg;
				const uint32 midMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;

				std::vector<uint32> particleRegions;
				std::vector<int32> legGridIdx[2];
				legGridIdx[0].assign((size_t)(nLegRings + 1) * (size_t)N_LEG, -1);
				legGridIdx[1].assign((size_t)(nLegRings + 1) * (size_t)N_LEG, -1);
				std::vector<int32> pelvisGridIdx((size_t)(nPelvisRings + 1) * (size_t)N_PELVIS, -1);

				std::vector<Vec3> restPositions;
				auto addParticle = [&](cr_vec3 worldPos, cr_vec3 restWorldPos, uint32 region, bool isSeam, bool isRim) -> int32
				{
					int32 idx = (int32)bindPositions.size();
					bindPositions.push_back(worldPos);
					restPositions.push_back(restWorldPos);
					particleRegions.push_back(region);
					particleOnSeam.push_back(isSeam ? 1 : 0);
					particleOnHemOrWaist.push_back(isRim ? 1 : 0);
					return idx;
				};

				// Leg rings strictly below crotch (r = 0 .. nLegRings - 1)
				for (int32 r = 0; r < nLegRings; r++)
				{
					float h = ringH[(size_t)r];
					for (int32 leg = 0; leg < 2; leg++)
					{
						const uint32 reg = leg == 0 ? leftMask : rightMask;
						const Vec2 centre = legCentres[leg][(size_t)r];
						const float* rowR = &legClothR[leg][(size_t)r * (size_t)N_LEG];
						const float* rowRestR = &legRestR[leg][(size_t)r * (size_t)N_LEG];
						for (int32 c = 0; c < N_LEG; c++)
						{
							Vec2 p2 = centre + legDirs[leg][(size_t)c] * rowR[c];
							Vec2 r2 = centre + legDirs[leg][(size_t)c] * rowRestR[c];
							bool isSeam = (c == 0 || c == N_HALF);
							bool isRim = (r == 0);
							legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c] = addParticle(fromLocal(p2.x, p2.y, h), fromLocal(r2.x, r2.y, h), reg, isSeam, isRim);
						}
					}
				}

				// Crotch ring (r = nLegRings): shared crotch saddle vertex at c = N_HALF for both legs and all 4 panels
				Vec3 crotchWorld = fromLocal(pelvisCentres[0].x, 0.0f, crotchH - 0.004f);
				int32 idxCrotch = addParticle(crotchWorld, crotchWorld, midMask, true, false);
				for (int32 leg = 0; leg < 2; leg++)
				{
					const uint32 reg = leg == 0 ? leftMask : rightMask;
					const Vec2 centre = legCentres[leg][(size_t)nLegRings];
					const float* rowR = &legClothR[leg][(size_t)nLegRings * (size_t)N_LEG];
					const float* rowRestR = &legRestR[leg][(size_t)nLegRings * (size_t)N_LEG];
					legGridIdx[leg][(size_t)nLegRings * (size_t)N_LEG + (size_t)N_HALF] = idxCrotch;
					for (int32 c = 0; c < N_LEG; c++)
					{
						if (c == N_HALF) continue;
						Vec2 p2 = centre + legDirs[leg][(size_t)c] * rowR[c];
						Vec2 r2 = centre + legDirs[leg][(size_t)c] * rowRestR[c];
						int32 distFromInseam = abs(c - N_HALF);
						float hVert = crotchH;
						if (distFromInseam <= 2)
						{
							float blend = distFromInseam == 1 ? 0.35f : 0.12f;
							p2.x = p2.x + (pelvisCentres[0].x - p2.x) * blend;
							p2.y = p2.y * (1.0f - blend);
							r2.x = r2.x + (pelvisCentres[0].x - r2.x) * blend;
							r2.y = r2.y * (1.0f - blend);
							hVert = crotchH - 0.004f * blend;
						}
						bool isSeam = (c == 0);
						legGridIdx[leg][(size_t)nLegRings * (size_t)N_LEG + (size_t)c] = addParticle(fromLocal(p2.x, p2.y, hVert), fromLocal(r2.x, r2.y, hVert), reg, isSeam, false);
					}
				}

				// Pelvis rings strictly above crotch (pr = 1 .. nPelvisRings -> r = nLegRings + pr)
				for (int32 pr = 1; pr <= nPelvisRings; pr++)
				{
					int32 r = nLegRings + pr;
					float h = ringH[(size_t)r];
					const Vec2 centre = pelvisCentres[(size_t)pr];
					const float* rowR = &pelvisClothR[(size_t)pr * (size_t)N_PELVIS];
					const float* rowRestR = &pelvisRestR[(size_t)pr * (size_t)N_PELVIS];
					for (int32 k = 0; k < N_PELVIS; k++)
					{
						Vec2 p2 = centre + pelvisDirs[(size_t)k] * rowR[k];
						Vec2 r2 = centre + pelvisDirs[(size_t)k] * rowRestR[k];
						uint32 reg = midMask;
						if (k == N_HALF || k == 3 * N_HALF)
						{
							p2.y = 0.0f;
							r2.y = 0.0f;
							reg = midMask;
						}
						else if (k < N_HALF || k > 3 * N_HALF)
						{
							reg = leftMask;
						}
						else
						{
							reg = rightMask;
						}
						bool isSeam = (k == 0 || k == N_HALF || k == 2 * N_HALF || k == 3 * N_HALF || r == rWaistband);
						bool isRim = (r == nTotalRings);
						pelvisGridIdx[(size_t)pr * (size_t)N_PELVIS + (size_t)k] = addParticle(fromLocal(p2.x, p2.y, h), fromLocal(r2.x, r2.y, h), reg, isSeam, isRim);
					}
				}

				// Panel grid lookup: (panel 0..3, r 0..nTotalRings, u 0..N_HALF) -> unique particle index
				// Future pockets map directly to (panel, r, u) rectangles:
				//   Front side/slash pockets: panel 0/1, r in [nLegRings + 2, rWaistband], u in [0, 7]
				//   Back welt/patch pockets:  panel 2/3, r in [nLegRings + 3, rWaistband - 1], u in [4, 12]
				auto panelParticle = [&](int32 panel, int32 r, int32 u) -> int32
				{
					const int32 leg = (panel == 0 || panel == 2) ? 0 : 1;
					const bool isFront = (panel == 0 || panel == 1);
					if (r <= nLegRings)
					{
						int32 c = isFront ? u : (u == 0 ? 0 : N_LEG - u);
						return legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
					}
					int32 pr = r - nLegRings;
					int32 k = 0;
					if (panel == 0)      k = u;
					else if (panel == 1) k = 2 * N_HALF - u;
					else if (panel == 2) k = (u == 0) ? 0 : N_PELVIS - u;
					else                 k = 2 * N_HALF + u;
					return pelvisGridIdx[(size_t)pr * (size_t)N_PELVIS + (size_t)k];
				};

				// 4. Smooth the leg-to-pelvis transition across r = nLegRings (eliminates the horizontal crease under the hips/buttocks and crotch pinch)
				// Smooths (f, l) vertically across [nLegRings - 6, nLegRings + 6] for every column, preserving midline symmetry and strict body clearance
				auto smoothTransitionAndMidline = [&](std::vector<Vec3>& posVec, float pelvisClear, float legClearCap, int32 nPasses)
				{
					const int32 rBandLo = max(1, nLegRings - 6);
					const int32 rBandHi = min(nTotalRings - 1, nLegRings + 6);
					for (int32 pass = 0; pass < nPasses; pass++)
					{
						std::vector<Vec3> nextPos = posVec;
						for (int32 panel = 0; panel < 4; panel++)
						{
							for (int32 u = 0; u <= N_HALF; u++)
							{
								// Avoid double-updating shared seam columns (u == 0 shared by 0/2 and 1/3; u == N_HALF shared by 0/1 and 2/3 above crotch)
								if (u == 0 && (panel == 2 || panel == 3)) continue;
								if (u == N_HALF && (panel == 1 || panel == 3)) continue;
								for (int32 r = rBandLo; r <= rBandHi; r++)
								{
									if (r == nLegRings && u == N_HALF) continue; // Keep crotch saddle anchored
									int32 iPrev = panelParticle(panel, r - 1, u);
									int32 iCurr = panelParticle(panel, r, u);
									int32 iNext = panelParticle(panel, r + 1, u);
									Vec3 lpPrev = toLocal(posVec[(size_t)iPrev]);
									Vec3 lpCurr = toLocal(posVec[(size_t)iCurr]);
									Vec3 lpNext = toLocal(posVec[(size_t)iNext]);
									float fNew = 0.25f * lpPrev.x + 0.50f * lpCurr.x + 0.25f * lpNext.x;
									float lNew = 0.25f * lpPrev.y + 0.50f * lpCurr.y + 0.25f * lpNext.y;
									float hNew = lpCurr.z;
									if (u == N_HALF && r > nLegRings)
									{
										lNew = 0.0f; // Midline stays strictly on l = 0
									}
									// Never let smoothing pull a pelvis or leg vertex inside its body clearance envelope
									if (r > nLegRings)
									{
										int32 pr = r - nLegRings;
										int32 k = 0;
										if (panel == 0)      k = u;
										else if (panel == 1) k = 2 * N_HALF - u;
										else if (panel == 2) k = (u == 0) ? 0 : N_PELVIS - u;
										else                 k = 2 * N_HALF + u;
										Vec2 rel{ fNew - pelvisCentres[(size_t)pr].x, lNew };
										float curR = Length(rel);
										float minR = pelvisBodyR[(size_t)pr * (size_t)N_PELVIS + (size_t)k] + pelvisClear;
										if (curR > 1.0e-5f && curR < minR)
										{
											float s = minR / curR;
											fNew = pelvisCentres[(size_t)pr].x + rel.x * s;
											lNew = rel.y * s;
											if (u == N_HALF) lNew = 0.0f;
										}
									}
									else
									{
										int32 leg = (panel == 0 || panel == 2) ? 0 : 1;
										int32 c = (panel == 0 || panel == 1) ? u : (u == 0 ? 0 : N_LEG - u);
										Vec2 rel{ fNew - legCentres[leg][(size_t)r].x, lNew - legCentres[leg][(size_t)r].y };
										float curR = Length(rel);
										float minR = legBodyR[leg][(size_t)r * (size_t)N_LEG + (size_t)c] + min(legMinClear[(size_t)r * (size_t)N_LEG + (size_t)c], legClearCap);
										if (curR > 1.0e-5f && curR < minR && !(r == nLegRings && abs(c - N_HALF) <= 2))
										{
											float s = minR / curR;
											fNew = legCentres[leg][(size_t)r].x + rel.x * s;
											lNew = legCentres[leg][(size_t)r].y + rel.y * s;
										}
									}
									nextPos[(size_t)iCurr] = fromLocal(fNew, lNew, hNew);
								}
							}
						}
						posVec.swap(nextPos);
					}

					// Re-enforce exact mirror symmetry in local (f, l, h) across Left (panels 0,2) and Right (panels 1,3)
					for (int32 r = 0; r <= nTotalRings; r++)
					{
						for (int32 u = 0; u <= N_HALF; u++)
						{
							for (int32 sidePair = 0; sidePair < 2; sidePair++)
							{
								int32 pL = sidePair == 0 ? 0 : 2;
								int32 pR = sidePair == 0 ? 1 : 3;
								int32 iL = panelParticle(pL, r, u);
								int32 iR = panelParticle(pR, r, u);
								if (iL == iR) continue;
								Vec3 vL = toLocal(posVec[(size_t)iL]);
								Vec3 vR = toLocal(posVec[(size_t)iR]);
								float avgF = 0.5f * (vL.x + vR.x);
								float avgL = 0.5f * (fabsf(vL.y) + fabsf(vR.y));
								float avgH = 0.5f * (vL.z + vR.z);
								posVec[(size_t)iL] = fromLocal(avgF,  avgL, avgH);
								posVec[(size_t)iR] = fromLocal(avgF, -avgL, avgH);
							}
						}
					}

					// Inner columns can cross the midline near the groin. Clamping each of them to the
					// same 2 mm plane flattens the inner thigh into a vertical fold. If a ring's innermost
					// cloth has crossed, shrink that ring's inward radii about the leg centre so the
					// innermost point returns to a small gap and the other columns keep their curve.
					for (int32 r = 0; r <= nLegRings; r++)
					{
						for (int32 leg = 0; leg < 2; leg++)
						{
							const float sideSign = leg == 0 ? 1.0f : -1.0f;
							float minLateral = FLT_MAX;
							for (int32 c = 0; c < N_LEG; c++)
							{
								if (legDirs[leg][(size_t)c].y * sideSign >= -0.20f) continue;
								if (r == nLegRings && c == N_HALF) continue;
								int32 pi = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
								if (pi < 0) continue;
								Vec3 lp = toLocal(posVec[(size_t)pi]);
								minLateral = min(minLateral, sideSign * lp.y);
							}
							const float gap = 0.0015f;
							if (minLateral >= gap || minLateral >= FLT_MAX) continue;
							const float centreL = sideSign * legCentres[leg][(size_t)r].y;
							const float denom = minLateral - centreL;
							if (fabsf(denom) < 1.0e-5f) continue;
							const float s = (gap - centreL) / denom;
							if (s <= 0.35f || s >= 1.0f) continue;
							const Vec2 centre = legCentres[leg][(size_t)r];
							for (int32 c = 0; c < N_LEG; c++)
							{
								if (legDirs[leg][(size_t)c].y * sideSign >= -0.20f) continue;
								if (r == nLegRings && c == N_HALF) continue;
								int32 pi = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
								if (pi < 0) continue;
								Vec3 lp = toLocal(posVec[(size_t)pi]);
								lp.x = centre.x + (lp.x - centre.x) * s;
								lp.y = centre.y + (lp.y - centre.y) * s;
								posVec[(size_t)pi] = fromLocal(lp.x, lp.y, lp.z);
							}
						}
					}
				};
				smoothTransitionAndMidline(bindPositions, MIN_CLEARANCE, MIN_CLEARANCE, 10);
				smoothTransitionAndMidline(restPositions, 0.005f, TROUSER_MESH_CLEARANCE, 6);

				// Mark forward and rear pocket particles on the structured (panel, r, u) grid
				const int32 rFrontPocketLo = clamp(nLegRings + 2, 0, max(0, rWaistband - 1));
				const int32 rFrontPocketHi = clamp(rWaistband, 0, nTotalRings);
				const int32 rBackPocketLo = clamp(nLegRings + 3, 0, max(0, rWaistband - 2));
				const int32 rBackPocketHi = clamp(rWaistband - 1, rBackPocketLo, nTotalRings);
				const bool hasFrontPocket = rFrontPocketLo < rFrontPocketHi;
				const bool hasBackPocket = rBackPocketLo < rBackPocketHi;
				particleOnPocketEdge.assign(bindPositions.size(), 0);
				particleInPocket.assign(bindPositions.size(), 0);
				for (int32 panel = 0; panel < 4; panel++)
				{
					const bool isFront = (panel == 0 || panel == 1);
					const bool hasPocket = isFront ? hasFrontPocket : hasBackPocket;
					if (!hasPocket) continue;
					const int32 rLo = isFront ? rFrontPocketLo : rBackPocketLo;
					const int32 rHi = isFront ? rFrontPocketHi : rBackPocketHi;
					const int32 uLo = isFront ? 0 : 4;
					const int32 uHi = isFront ? 7 : 12;
					for (int32 r = rLo; r <= rHi; r++)
					{
						for (int32 u = uLo; u <= uHi; u++)
						{
							int32 pi = panelParticle(panel, r, u);
							if (pi < 0 || (size_t)pi >= bindPositions.size()) continue;
							bool onEdge = (r == rLo || r == rHi || u == uLo || u == uHi);
							if (onEdge) particleOnPocketEdge[(size_t)pi] = 1;
							else particleInPocket[(size_t)pi] = 1;
						}
					}
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersParticles);
				// 5. Emit structured quads for all 4 panels (rows r = 0..nTotalRings-1, cols u = 0..N_HALF-1)
				const int32 totalFrontTris = 4 * nTotalRings * N_HALF * 2;
				orientedTris.clear();
				orientedTris.reserve((size_t)totalFrontTris);
				triPanelIdx.clear();
				triPanelIdx.reserve((size_t)totalFrontTris);
				triRowIdx.clear();
				triRowIdx.reserve((size_t)totalFrontTris);
				triIsWaistband.clear();
				triIsWaistband.reserve((size_t)totalFrontTris);
				triIsPocket.clear();
				triIsPocket.reserve((size_t)totalFrontTris);
				triSmoothGroup.clear();
				triSmoothGroup.reserve((size_t)totalFrontTris);
				std::vector<Vec2> rawCornerUVs;
				rawCornerUVs.reserve((size_t)totalFrontTris * 3);

				std::vector<float> panelColU((size_t)(4 * (nTotalRings + 1) * (N_HALF + 1)), 0.0f);
				for (int32 panel = 0; panel < 4; panel++)
				{
					for (int32 r = 0; r <= nTotalRings; r++)
					{
						float accum = 0.0f;
						size_t rowOff = ((size_t)panel * (size_t)(nTotalRings + 1) + (size_t)r) * (size_t)(N_HALF + 1);
						panelColU[rowOff] = 0.0f;
						for (int32 u = 1; u <= N_HALF; u++)
						{
							Vec3 pPrev = restPositions[(size_t)panelParticle(panel, r, u - 1)];
							Vec3 pCurr = restPositions[(size_t)panelParticle(panel, r, u)];
							accum += Length(pCurr - pPrev);
							panelColU[rowOff + (size_t)u] = accum / TROUSER_UV_METRES;
						}
					}
				}

				for (int32 panel = 0; panel < 4; panel++)
				{
					for (int32 r = 0; r < nTotalRings; r++)
					{
						const bool isFront = (panel == 0 || panel == 1);
						const uint8 isWaist = r >= rWaistband ? 1 : 0;
						uint8 smoothGrp = (uint8)(panel + (isWaist ? 4 : 0));
						float v0 = (ringH[(size_t)r] - hemH) / TROUSER_UV_METRES;
						float v1 = (ringH[(size_t)(r + 1)] - hemH) / TROUSER_UV_METRES;
						size_t rowOff0 = ((size_t)panel * (size_t)(nTotalRings + 1) + (size_t)r) * (size_t)(N_HALF + 1);
						size_t rowOff1 = ((size_t)panel * (size_t)(nTotalRings + 1) + (size_t)(r + 1)) * (size_t)(N_HALF + 1);

						for (int32 u = 0; u < N_HALF; u++)
						{
							int32 p00 = panelParticle(panel, r, u);
							int32 p10 = panelParticle(panel, r, u + 1);
							int32 p11 = panelParticle(panel, r + 1, u + 1);
							int32 p01 = panelParticle(panel, r + 1, u);
							uint8 isPocketQuad = 0;
							if (isFront && hasFrontPocket && r >= rFrontPocketLo && r < rFrontPocketHi && u >= 0 && u < 7) isPocketQuad = 1;
							if (!isFront && hasBackPocket && r >= rBackPocketLo && r < rBackPocketHi && u >= 4 && u < 12) isPocketQuad = 1;

							Vec2 uv00{ panelColU[rowOff0 + (size_t)u],       v0 };
							Vec2 uv10{ panelColU[rowOff0 + (size_t)(u + 1)], v0 };
							Vec2 uv11{ panelColU[rowOff1 + (size_t)(u + 1)], v1 };
							Vec2 uv01{ panelColU[rowOff1 + (size_t)u],       v1 };

							auto emitTri = [&](int32 ia, int32 ib, int32 ic, const Vec2& uva, const Vec2& uvb, const Vec2& uvc)
							{
								if (ia == ib || ib == ic || ic == ia) return;
								Maths::Physics::ParticleTriangle tri;
								tri.a = ia;
								tri.b = ib;
								tri.c = ic;
								orientedTris.push_back(tri);
								triPanelIdx.push_back((uint8)panel);
								triRowIdx.push_back(r);
								triIsWaistband.push_back(isWaist);
								triIsPocket.push_back(isPocketQuad);
								triSmoothGroup.push_back(smoothGrp);
								rawCornerUVs.push_back(uva);
								rawCornerUVs.push_back(uvb);
								rawCornerUVs.push_back(uvc);
							};

							emitTri(p00, p10, p11, uv00, uv10, uv11);
							emitTri(p00, p11, p01, uv00, uv11, uv01);
						}
					}
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersTriangulate);
				// 6. Orient each panel as a whole by summed outward projection (preserves per-panel outward winding from 7d91f167b)
				double panelOutwardVote[4] = { 0.0, 0.0, 0.0, 0.0 };
				const int32 nTris = (int32)orientedTris.size();
				for (int32 t = 0; t < nTris; t++)
				{
					const auto& tri = orientedTris[(size_t)t];
					Vec3 a = bindPositions[(size_t)tri.a];
					Vec3 n = Cross(bindPositions[(size_t)tri.b] - a, bindPositions[(size_t)tri.c] - a);
					Vec3 c = (a + bindPositions[(size_t)tri.b] + bindPositions[(size_t)tri.c]) * (1.0f / 3.0f);
					float h = Dot(c, up);
					Vec3 axisPoint = measurements.torsoAxis + up * (h - Dot(measurements.torsoAxis, up));
					if (h < crotchH)
					{
						int32 leg = (triPanelIdx[(size_t)t] == 0 || triPanelIdx[(size_t)t] == 2) ? 0 : 1;
						Vec2 lc{ 0, 0 };
						float lr = 0.0f;
						legAxisAndFallback(leg, h, lc, lr);
						axisPoint = fromLocal(lc.x, lc.y, h);
					}
					Vec3 outward = c - axisPoint;
					outward = outward - up * Dot(outward, up);
					panelOutwardVote[triPanelIdx[(size_t)t]] += (double)Dot(n, outward);
				}
				for (int32 t = 0; t < nTris; t++)
				{
					if (panelOutwardVote[triPanelIdx[(size_t)t]] < 0.0)
					{
						std::swap(orientedTris[(size_t)t].b, orientedTris[(size_t)t].c);
						std::swap(rawCornerUVs[3 * (size_t)t + 1], rawCornerUVs[3 * (size_t)t + 2]);
					}
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersOrient);
				Time::ticks drapeSetupStart = Time::TickCount();
				// 6b. Drape the rows-and-rings mesh below the waistband with Tailor::IClothPhysics:
				// the fitted waistband rings (r >= rWaistband) stay pinned, while the pelvis and legs settle under gravity
				// from the body-clear bindPositions toward the tailored cut-cloth rest lengths (restPositions),
				// colliding against the body mesh and backstop capsules with a sagittal midline plane keeping the two legs apart.
				{
					const int32 particleCount = (int32)bindPositions.size();
					std::vector<uint8> pinnedFlags((size_t)particleCount, 0);
					for (int32 panel = 0; panel < 4; panel++)
					{
						for (int32 r = rWaistband; r <= nTotalRings; r++)
						{
							for (int32 u = 0; u <= N_HALF; u++)
							{
								int32 pi = panelParticle(panel, r, u);
								if (pi >= 0 && pi < particleCount) pinnedFlags[(size_t)pi] = 1;
							}
						}
					}

					std::vector<int8> legSides((size_t)particleCount, 0);
					for (int32 r = 0; r <= nLegRings; r++)
					{
						for (int32 leg = 0; leg < 2; leg++)
						{
							const int8 side = leg == 0 ? 1 : -1;
							for (int32 c = 0; c < N_LEG; c++)
							{
								int32 pi = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
								if (pi >= 0 && pi < particleCount && pi != idxCrotch) legSides[(size_t)pi] = side;
							}
						}
					}

					auto collectLinkKey = [particleCount](std::vector<uint64>& keys, int32 a, int32 b)
					{
						if (a == b || a < 0 || b < 0 || a >= particleCount || b >= particleCount) return;
						uint32 lo = (uint32)min(a, b);
						uint32 hi = (uint32)max(a, b);
						keys.push_back(((uint64)lo << 32) | (uint64)hi);
					};
					auto buildLinks = [&](std::vector<uint64>& keys, std::vector<Maths::Physics::ParticleLink>& out)
					{
						std::sort(keys.begin(), keys.end());
						keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
						out.reserve(keys.size());
						for (uint64 key : keys)
						{
							int32 a = (int32)(key >> 32);
							int32 b = (int32)(key & 0xFFFFFFFFull);
							float rest = Length(restPositions[(size_t)b] - restPositions[(size_t)a]);
							if (rest > 1.0e-5f) out.push_back(Maths::Physics::ParticleLink{ a, b, rest });
						}
					};

					std::vector<uint64> stretchKeys, shearKeys, bendKeys;
					stretchKeys.reserve((size_t)particleCount * 4);
					shearKeys.reserve((size_t)particleCount * 4);
					bendKeys.reserve((size_t)particleCount * 4);

					for (int32 panel = 0; panel < 4; panel++)
					{
						for (int32 r = 0; r <= nTotalRings; r++)
						{
							for (int32 u = 0; u <= N_HALF; u++)
							{
								int32 p00 = panelParticle(panel, r, u);
								if (u < N_HALF) collectLinkKey(stretchKeys, p00, panelParticle(panel, r, u + 1));
								if (r < nTotalRings) collectLinkKey(stretchKeys, p00, panelParticle(panel, r + 1, u));
								if (r < nTotalRings && u < N_HALF)
								{
									int32 p10 = panelParticle(panel, r, u + 1);
									int32 p11 = panelParticle(panel, r + 1, u + 1);
									int32 p01 = panelParticle(panel, r + 1, u);
									collectLinkKey(shearKeys, p00, p11);
									collectLinkKey(shearKeys, p10, p01);
								}
								if (r + 2 <= nTotalRings) collectLinkKey(bendKeys, p00, panelParticle(panel, r + 2, u));
							}
						}
					}
					for (int32 r = 0; r <= nLegRings; r++)
					{
						for (int32 leg = 0; leg < 2; leg++)
						{
							for (int32 c = 0; c < N_LEG; c++)
							{
								int32 a = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
								int32 b = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)((c + 2) % N_LEG)];
								collectLinkKey(bendKeys, a, b);
							}
						}
					}
					for (int32 pr = 1; pr <= nPelvisRings; pr++)
					{
						for (int32 k = 0; k < N_PELVIS; k++)
						{
							int32 a = pelvisGridIdx[(size_t)pr * (size_t)N_PELVIS + (size_t)k];
							int32 b = pelvisGridIdx[(size_t)pr * (size_t)N_PELVIS + (size_t)((k + 2) % N_PELVIS)];
							collectLinkKey(bendKeys, a, b);
						}
					}

					std::vector<Maths::Physics::ParticleLink> stretchLinks, shearLinks, bendLinks;
					buildLinks(stretchKeys, stretchLinks);
					buildLinks(shearKeys, shearLinks);
					buildLinks(bendKeys, bendLinks);

					AutoFree<Tailor::IClothPhysicsSupervisor> settlePhysics = Tailor::CreateClothPhysics();
					settlePhysics->SetGPUSolver(gpuSolver);
					settlePhysics->LoadMesh(
						bindPositions.data(), pinnedFlags.data(), particleCount,
						orientedTris.data(), nTris,
						stretchLinks.data(), (int32)stretchLinks.size(),
						shearLinks.data(), (int32)shearLinks.size(),
						bendLinks.data(), (int32)bendLinks.size());

					Tailor::ClothPhysicsSettings physSettings;
					physSettings.particleRadius = TROUSER_PARTICLE_RADIUS;
					physSettings.bendStiffness = 0.16f + 0.19f * clamp(0.5f * (fit + 1.0f), 0.0f, 1.0f);
					physSettings.damping = 0.45f;
					physSettings.friction = 0.20f;
					physSettings.substeps = 16;
					physSettings.structuralPasses = 20;
					physSettings.hasFloor = true;
					physSettings.floorHeight = 0.0f;
					physSettings.skipPinnedSnap = true;
					settlePhysics->SetSettings(physSettings);

					Maths::Physics::GustingWind noWind;
					noWind.speed = 0.0f;
					settlePhysics->SetWind(noWind, false);

					Maths::Physics::ParticleCapsule colliders[MAX_GARMENT_COLLIDERS];
					int32 colliderCount = tailor->GetGarmentColliders(bindBody, measurements, colliders, MAX_GARMENT_COLLIDERS);
					for (int32 ci = 0; ci < colliderCount; ci++) colliders[ci].radius *= MESH_CAPSULE_BACKSTOP;
					settlePhysics->SetColliders(colliders, colliderCount);
					settlePhysics->SetPartitionPlane(origin, left, legSides.data(), particleCount, 0.0015f);
					settlePhysics->SetColliderMesh(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), TROUSER_MESH_CLEARANCE);

					Time::ticks drapeSetupTotal = Time::TickCount() - drapeSetupStart;
					trousersPhase.Next(EApparelProfileSlot::GenTrousersDrapeSetup);
					AddApparelProfileCount(EApparelProfileSlot::GenTrousersDrapeSetup, (int32)colliderTris.size());
					Tailor::IClothPhysics::ColliderSetupTimings colTimings;
					settlePhysics->GetLastColliderSetupTimings(OUT colTimings);
					AddApparelProfileTime(EApparelProfileSlot::GenTrousersDrapeWeldGrid, colTimings.weldAndGridTicks);
					AddApparelProfileCount(EApparelProfileSlot::GenTrousersDrapeWeldGrid, colTimings.keptTriangles);
					EApparelProfileSlot sdfSlot = colTimings.sdfBuiltOnGpu ? EApparelProfileSlot::GenTrousersDrapeSdfGpu : EApparelProfileSlot::GenTrousersDrapeSdfCpu;
					AddApparelProfileTime(sdfSlot, colTimings.sdfBuildTicks);
					AddApparelProfileCount(sdfSlot, colTimings.sdfVoxels);
					if (colTimings.sdfUploadTicks > 0) AddApparelProfileTime(EApparelProfileSlot::GenTrousersDrapeSdfUpload, colTimings.sdfUploadTicks);
					EApparelProfileSlot projSlot = colTimings.projectOutOnGpu ? EApparelProfileSlot::GenTrousersDrapeProjectGpu : EApparelProfileSlot::GenTrousersDrapeProjectCpu;
					AddApparelProfileTime(projSlot, colTimings.projectOutTicks);
					Time::ticks accountedTicks = colTimings.weldAndGridTicks + colTimings.sdfBuildTicks + colTimings.sdfUploadTicks + colTimings.projectOutTicks;
					AddApparelProfileTime(EApparelProfileSlot::GenTrousersDrapeLinksLoad, drapeSetupTotal > accountedTicks ? (drapeSetupTotal - accountedTicks) : 0);
					const bool usedGpuSettle = settlePhysics->IsUsingGPU();
					for (int32 frame = 0; frame < SETTLE_FRAMES; frame++)
					{
						settlePhysics->Advance(physSettings.stepSeconds);
					}

					EApparelProfileSlot settleSlot = usedGpuSettle ? EApparelProfileSlot::GenTrousersSettleGpu : EApparelProfileSlot::GenTrousersSettleCpu;
					trousersPhase.Next(settleSlot);
					AddApparelProfileCount(settleSlot, SETTLE_FRAMES);

					const int32 settledCount = settlePhysics->ParticleCount();
					const auto* settledParticles = settlePhysics->Particles();
					if (settledParticles && settledCount == particleCount)
					{
						for (int32 pi = 0; pi < particleCount; pi++)
						{
							bindPositions[(size_t)pi] = settledParticles[pi].position;
						}
					}
					trousersPhase.Next(EApparelProfileSlot::GenTrousersSettleReadback);
					AddApparelProfileCount(EApparelProfileSlot::GenTrousersSettleReadback, particleCount);

					// 6c. Volume-preserving Taubin fairing of the settled cloth below the waistband: removes 1-3 mm
					// facet dimples and buckling ripples from the LOD 1 collider without shrinking the drape,
					// while preserving body clearance, the sagittal midline gap, and left/right mirror symmetry.
					std::vector<std::vector<int32>> gridAdj((size_t)particleCount);
					auto addAdj = [&](int32 a, int32 b)
					{
						if (a == b || a < 0 || b < 0 || a >= particleCount || b >= particleCount) return;
						auto& la = gridAdj[(size_t)a];
						if (std::find(la.begin(), la.end(), b) == la.end()) la.push_back(b);
						auto& lb = gridAdj[(size_t)b];
						if (std::find(lb.begin(), lb.end(), a) == lb.end()) lb.push_back(a);
					};
					for (int32 panel = 0; panel < 4; panel++)
					{
						for (int32 r = 0; r <= nTotalRings; r++)
						{
							for (int32 u = 0; u <= N_HALF; u++)
							{
								int32 p00 = panelParticle(panel, r, u);
								if (u < N_HALF) addAdj(p00, panelParticle(panel, r, u + 1));
								if (r < nTotalRings) addAdj(p00, panelParticle(panel, r + 1, u));
							}
						}
					}

					auto enforceSettledConstraints = [&](std::vector<Vec3>& posVec)
					{
						constexpr float PELVIS_CLEAR = 0.005f;
						constexpr float MIDLINE_GAP = 0.0015f;
						for (int32 pr = 1; pr < nPelvisRings - nWaistbandRings; pr++)
						{
							const Vec2 centre = pelvisCentres[(size_t)pr];
							for (int32 k = 0; k < N_PELVIS; k++)
							{
								int32 pi = pelvisGridIdx[(size_t)pr * (size_t)N_PELVIS + (size_t)k];
								if (pi < 0 || pinnedFlags[(size_t)pi]) continue;
								Vec3 lp = toLocal(posVec[(size_t)pi]);
								if (k == N_HALF || k == 3 * N_HALF) lp.y = 0.0f;
								Vec2 rel{ lp.x - centre.x, lp.y };
								float curR = Length(rel);
								float minR = pelvisBodyR[(size_t)pr * (size_t)N_PELVIS + (size_t)k] + PELVIS_CLEAR;
								if (curR > 1.0e-5f && curR < minR)
								{
									float s = minR / curR;
									lp.x = centre.x + rel.x * s;
									lp.y = rel.y * s;
									if (k == N_HALF || k == 3 * N_HALF) lp.y = 0.0f;
								}
								posVec[(size_t)pi] = fromLocal(lp.x, lp.y, lp.z);
							}
						}
						for (int32 r = 0; r <= nLegRings; r++)
						{
							for (int32 leg = 0; leg < 2; leg++)
							{
								const float sideSign = leg == 0 ? 1.0f : -1.0f;
								const Vec2 centre = legCentres[leg][(size_t)r];
								for (int32 c = 0; c < N_LEG; c++)
								{
									int32 pi = legGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
									if (pi < 0 || pi == idxCrotch || pinnedFlags[(size_t)pi]) continue;
									Vec3 lp = toLocal(posVec[(size_t)pi]);
									Vec2 rel{ lp.x - centre.x, lp.y - centre.y };
									float curR = Length(rel);
									float minR = legBodyR[leg][(size_t)r * (size_t)N_LEG + (size_t)c] + min(legMinClear[(size_t)r * (size_t)N_LEG + (size_t)c], TROUSER_MESH_CLEARANCE);
									if (curR > 1.0e-5f && curR < minR && !(r == nLegRings && abs(c - N_HALF) <= 2))
									{
										float s = minR / curR;
										lp.x = centre.x + rel.x * s;
										lp.y = centre.y + rel.y * s;
									}
									if (lp.y * sideSign < MIDLINE_GAP) lp.y = sideSign * MIDLINE_GAP;
									posVec[(size_t)pi] = fromLocal(lp.x, lp.y, lp.z);
								}
							}
						}
					};

					std::vector<Vec3> nextPos((size_t)particleCount);
					const float taubinWeights[2] = { 0.35f, -0.33f };
					for (int32 iter = 0; iter < 6; iter++)
					{
						for (int32 step = 0; step < 2; step++)
						{
							const float w = taubinWeights[step];
							for (int32 pi = 0; pi < particleCount; pi++)
							{
								const auto& nbrs = gridAdj[(size_t)pi];
								if (pinnedFlags[(size_t)pi] || pi == idxCrotch || nbrs.empty())
								{
									nextPos[(size_t)pi] = bindPositions[(size_t)pi];
									continue;
								}
								Vec3 avg{ 0, 0, 0 };
								for (int32 nb : nbrs) avg = avg + bindPositions[(size_t)nb];
								avg = avg * (1.0f / (float)nbrs.size());
								nextPos[(size_t)pi] = bindPositions[(size_t)pi] + (avg - bindPositions[(size_t)pi]) * w;
							}
							bindPositions.swap(nextPos);
							enforceSettledConstraints(bindPositions);
						}
					}

					// Re-enforce exact mirror symmetry in local (f, l, h) after cloth settle and fairing
					for (int32 r = 0; r < rWaistband; r++)
					{
						for (int32 u = 0; u <= N_HALF; u++)
						{
							for (int32 sidePair = 0; sidePair < 2; sidePair++)
							{
								int32 pL = sidePair == 0 ? 0 : 2;
								int32 pR = sidePair == 0 ? 1 : 3;
								int32 iL = panelParticle(pL, r, u);
								int32 iR = panelParticle(pR, r, u);
								if (iL == iR) continue;
								Vec3 vL = toLocal(bindPositions[(size_t)iL]);
								Vec3 vR = toLocal(bindPositions[(size_t)iR]);
								float avgF = 0.5f * (vL.x + vR.x);
								float avgL = 0.5f * (fabsf(vL.y) + fabsf(vR.y));
								float avgH = 0.5f * (vL.z + vR.z);
								bindPositions[(size_t)iL] = fromLocal(avgF,  avgL, avgH);
								bindPositions[(size_t)iR] = fromLocal(avgF, -avgL, avgH);
							}
						}
					}
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersFairing);
				std::vector<Vec2> restRawUVs;
				// Rebuild leg pattern UVs from the settled bind positions, so the weave follows the cloth as settled rather than the rest pattern
				{
					const size_t stride = (size_t)(nTotalRings + 1) * (size_t)(N_HALF + 1);
					std::vector<float> settledU(4 * stride, 0.0f), settledV(4 * stride, 0.0f);
					for (int32 panel = 0; panel < 4; panel++)
					{
						for (int32 r = 0; r <= nTotalRings; r++)
						{
							float accum = 0.0f;
							size_t off = (size_t)panel * stride + (size_t)r * (size_t)(N_HALF + 1);
							for (int32 u = 1; u <= N_HALF; u++)
							{
								int32 a = panelParticle(panel, r, u - 1), b = panelParticle(panel, r, u);
								if (a >= 0 && b >= 0) accum += Length(bindPositions[(size_t)b] - bindPositions[(size_t)a]);
								settledU[off + (size_t)u] = accum / TROUSER_UV_METRES;
							}
						}
						for (int32 u = 0; u <= N_HALF; u++)
						{
							float accum = 0.0f;
							for (int32 r = 1; r <= nTotalRings; r++)
							{
								int32 a = panelParticle(panel, r - 1, u), b = panelParticle(panel, r, u);
								if (a >= 0 && b >= 0) accum += Length(bindPositions[(size_t)b] - bindPositions[(size_t)a]);
								settledV[(size_t)panel * stride + (size_t)r * (size_t)(N_HALF + 1) + (size_t)u] = accum / TROUSER_UV_METRES;
							}
						}
						for (int32 pass = 0; pass < 4; pass++)
						{
							std::vector<float> src(settledV.begin() + (size_t)panel * stride, settledV.begin() + (size_t)(panel + 1) * stride);
							for (int32 r = 1; r <= nTotalRings; r++)
							{
								for (int32 u = 0; u <= N_HALF; u++)
								{
									float sum = 0.0f; int32 n = 0;
									for (int32 k = -1; k <= 1; k++)
									{
										int32 uu = u + k;
										if (uu < 0 || uu > N_HALF) continue;
										sum += src[(size_t)r * (size_t)(N_HALF + 1) + (size_t)uu]; n++;
									}
									settledV[(size_t)panel * stride + (size_t)r * (size_t)(N_HALF + 1) + (size_t)u] = sum / (float)n;
								}
							}
						}
					}
					auto uvOf = [&](int32 panel, int32 r, int32 pi) -> Vec2
					{
						for (int32 u = 0; u <= N_HALF; u++)
						{
							if (panelParticle(panel, r, u) == pi)
							{
								size_t k = (size_t)panel * stride + (size_t)r * (size_t)(N_HALF + 1) + (size_t)u;
								return Vec2{ settledU[k], settledV[k] };
							}
						}
						for (int32 rr = 0; rr <= nTotalRings; rr++)
						{
							for (int32 u = 0; u <= N_HALF; u++)
							{
								if (panelParticle(panel, rr, u) == pi)
								{
									size_t k = (size_t)panel * stride + (size_t)rr * (size_t)(N_HALF + 1) + (size_t)u;
									return Vec2{ settledU[k], settledV[k] };
								}
							}
						}
						return Vec2{ 0, 0 };
					};
					// Join the settled leg UVs to the unchanged crotch ring, per column
					const float crotchV = (ringH[(size_t)nLegRings] - hemH) / TROUSER_UV_METRES;
					for (int32 panel = 0; panel < 4; panel++)
					{
						for (int32 u = 0; u <= N_HALF; u++)
						{
							const size_t kc = (size_t)panel * stride + (size_t)nLegRings * (size_t)(N_HALF + 1) + (size_t)u;
							const float shift = crotchV - settledV[kc];
							for (int32 r = 0; r <= nLegRings; r++)
							{
								settledV[(size_t)panel * stride + (size_t)r * (size_t)(N_HALF + 1) + (size_t)u] += shift;
							}
						}
					}
					restRawUVs = rawCornerUVs;
					for (int32 t = 0; t < nTris; t++)
					{
						const auto& tri = orientedTris[(size_t)t];
						int32 panel = triPanelIdx[(size_t)t];
						int32 row = triRowIdx[(size_t)t];
						const int32 triVerts[3] = { tri.a, tri.b, tri.c };
						for (int32 k = 0; k < 3; k++)
						{
							bool onCrotchRing = false;
							for (int32 u = 0; u <= N_HALF && !onCrotchRing; u++)
							{
								if (panelParticle(panel, nLegRings, u) == triVerts[k]) onCrotchRing = true;
							}
							rawCornerUVs[3 * (size_t)t + (size_t)k] = (row < nLegRings && onCrotchRing) ? restRawUVs[3 * (size_t)t + (size_t)k] : uvOf(panel, row, triVerts[k]);
						}
						if (row >= nLegRings)
						{
							rawCornerUVs[3 * (size_t)t] = restRawUVs[3 * (size_t)t];
							rawCornerUVs[3 * (size_t)t + 1] = restRawUVs[3 * (size_t)t + 1];
							rawCornerUVs[3 * (size_t)t + 2] = restRawUVs[3 * (size_t)t + 2];
						}
					}
				}
				bootVDelta.assign(rawCornerUVs.size(), 0.0f);
				if (restRawUVs.size() == rawCornerUVs.size())
				{
					const int32 idxMap[3] = { 0, 2, 1 };
					for (size_t t = 0; t < rawCornerUVs.size() / 3; t++)
					{
						for (int32 k = 0; k < 3; k++)
						{
							size_t src = 3 * t + (size_t)idxMap[k];
							bootVDelta[3 * t + (size_t)k] = rawCornerUVs[src].y - restRawUVs[src].y;
						}
					}
				}
				// 7. Build front-face draw corners (CW seen from outside: { a, c, b }), then apply boning seams/pockets and waistband flare
				corners.clear();
				cornerUVs.clear();
				corners.reserve((size_t)nTris * 3);
				cornerUVs.reserve((size_t)nTris * 3);
				for (int32 t = 0; t < nTris; t++)
				{
					const auto& tri = orientedTris[(size_t)t];
					const int32 idxMap[3] = { 0, 2, 1 };
					const int32 frontVerts[3] = { tri.a, tri.c, tri.b };
					for (int32 k = 0; k < 3; k++)
					{
						corners.push_back(frontVerts[k]);
						cornerUVs.push_back(rawCornerUVs[3 * (size_t)t + (size_t)idxMap[k]]);
					}
				}

				savedHemHeight = hemH;
				savedCrotchHeight = crotchH;
				savedLegRings = nLegRings;
				savedLegGridIdx[0] = legGridIdx[0];
				savedLegGridIdx[1] = legGridIdx[1];
				baseCornerUVs = cornerUVs;
				triHiddenByBoot.assign(orientedTris.size(), 0);

				trousersPhase.Next(EApparelProfileSlot::GenTrousersUVs);
				const size_t nParticles = bindPositions.size();
				baseSettledPositions = bindPositions;
				ComputeSmoothAndSplitNormals(baseSettledPositions.data());
				baseContinuousNormals = continuousNormals;
				ApplyBoningState();

				trousersPhase.Next(EApparelProfileSlot::GenTrousersDrawCorners);
				// 8. Transfer skin weights from the body collider, keeping each leg's panels to the pelvis and that leg
				std::vector<Tailor::GarmentSkinWeights> rawWeights(nParticles);
				debugLinks.assign(nParticles, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferParams transferSettings;
				transferSettings.smoothingPasses = 3;
				transferSettings.smoothingFactor = 0.5f;
				Tailor::TransferSkinWeights(bindPositions.data(), (int32)nParticles, orientedTris.data(), nTris,
					colliderVerts.data(), colliderWeights.data(), (int32)colliderVerts.size(),
					colliderTris.data(), (int32)colliderTris.size(), transferSettings, rawWeights.data(),
					particleRegions.data(), bodyRegions.data(), debugLinks.data());
				bodyBindPositions = colliderVerts;
				bodyBindWeights = colliderWeights;
				bodyTriangles = colliderTris;
				skinnedBodyPositions = colliderVerts;

				std::unordered_map<int32, int32> boneToPalette;
				paletteBones.clear();
				int32 bodyBoneCount = pose->BoneCount();
				skinWeights.resize(nParticles);
				for (size_t i = 0; i < nParticles; i++)
				{
					Tailor::GarmentSkinWeights mapped = rawWeights[i];
					for (int32 k = 0; k < 4; k++)
					{
						int32 b = mapped.bone[k];
						if (b < 0 || b >= bodyBoneCount) b = 0;
						auto it = boneToPalette.find(b);
						if (it == boneToPalette.end())
						{
							int32 slot = (int32)paletteBones.size();
							boneToPalette.emplace(b, slot);
							paletteBones.push_back(b);
							mapped.bone[k] = slot;
						}
						else
						{
							mapped.bone[k] = it->second;
						}
					}
					skinWeights[i] = mapped;
				}
				skinPalette.resize(paletteBones.size(), Matrix4x4::Identity());

				skinnedPositions.clear();
				if (corners.empty())
				{
					Throw(0, "The trousers of the body %s: the built trousers have no triangles", subModel->Name());
				}

				trousersPhase.Next(EApparelProfileSlot::GenTrousersSkinWeights);
				ComputeBodyCoverage(*subModel, bindBody, measurements, trouserMeasurements, orientedTris);

				trousersPhase.Next(EApparelProfileSlot::GenTrousersCoverage);
				isBuilt = true;
				WriteDrawArrays();
				trousersPhase.Next(EApparelProfileSlot::GenTrousersDrawArrays);
			}
			catch (IException&)
			{
				Clear();
				throw;
			}
		}

		// Skins the settled cloth (bind-pose drape, fairing, boning ridges and waistband flare) by the body skin weights, as before the live cloth simulation
		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt || paletteBones.empty()) return;
			pose.ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

			const size_t nParticles = bindPositions.size();
			skinnedPositions.resize(nParticles);
			for (size_t i = 0; i < nParticles; i++)
			{
				const auto& sw = skinWeights[i];
				Vec3 bp = bindPositions[i];
				Vec3 p{ 0, 0, 0 };
				for (int32 k = 0; k < 4; k++)
				{
					float w = sw.weight[k];
					if (w <= 0.0f) continue;
					const Matrix4x4& mtx = skinPalette[(size_t)sw.bone[k]];
					p = p + TransformPosition(mtx, bp) * w;
				}
				skinnedPositions[i] = p;
			}
			WriteDrawArrays();
		}

		// The live trouser cloth simulation is dropped: the trousers follow the pose by skinning the settled cloth. dt and dollModel are not used
		void Advance(Dolls::Skinning::ISkeletonPose& pose, float dt, const Matrix4x4* dollModel) override
		{
			UNUSED(dt);
			UNUSED(dollModel);
			Pose(pose);
		}

		void SetGPUSolver(Graphics::IGPUClothSolver* solver) override { gpuSolver = solver; }

		// Kept for the renderer interface. The settled trousers have no live simulation for wind to move
		void SetWind(const Maths::Physics::GustingWind& wind, bool isOn) override
		{
			UNUSED(wind);
			UNUSED(isOn);
		}

		// Kept for the renderer interface. There is no live simulation to reset
		void ResetSimulation() override
		{
		}

		// Puts the draw mesh back in the bind pose, for a renderer mesh made again, as when the colour or weave changes. The next Pose poses it again
		void ResetDrawMeshToBindPose() override
		{
			if (!isBuilt) return;
			skinnedPositions.clear();
			WriteDrawArrays();
		}

		void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const override
		{
			positions = drawPositions.empty() ? nullptr : drawPositions.data();
			normals = drawNormals.empty() ? nullptr : drawNormals.data();
			count = (int32)drawPositions.size();
		}

		std::unordered_map<int32, RGBAb> paintedTriangles;

		void ApplyBoningState()
		{
			const size_t nTris = orientedTris.size();
			triSmoothGroup.resize(nTris);
			for (size_t t = 0; t < nTris; t++)
			{
				if (settings.boningPockets && t < triIsPocket.size() && triIsPocket[t])
				{
					triSmoothGroup[t] = (uint8)(8 + triPanelIdx[t]);
				}
				else if (settings.boningSeams)
				{
					triSmoothGroup[t] = (uint8)(triPanelIdx[t] + (triIsWaistband[t] ? 4 : 0));
				}
				else
				{
					triSmoothGroup[t] = 0;
				}
			}

			cornerShades.resize(corners.size());
			for (size_t k = 0; k < corners.size(); k++)
			{
				size_t pIdx = (size_t)corners[k];
				float shade = 1.0f;
				if ((settings.boningSeams && pIdx < particleOnSeam.size() && particleOnSeam[pIdx]) ||
					(settings.boningPockets && pIdx < particleOnPocketEdge.size() && particleOnPocketEdge[pIdx]))
				{
					shade = SEAM_EDGE_SHADE;
				}
				else if (pIdx < particleOnHemOrWaist.size() && particleOnHemOrWaist[pIdx])
				{
					shade = HEM_EDGE_SHADE;
				}
				cornerShades[k] = shade;
			}

			const size_t nParticles = baseSettledPositions.size();
			settledBindPositions.resize(nParticles);
			for (size_t i = 0; i < nParticles; i++)
			{
				float ridge = 0.0f;
				if (settings.boningSeams && i < particleOnSeam.size() && particleOnSeam[i])
				{
					ridge = max(ridge, SEAM_RIDGE_HEIGHT);
				}
				if (settings.boningPockets)
				{
					if (i < particleOnPocketEdge.size() && particleOnPocketEdge[i]) ridge = max(ridge, POCKET_RIDGE_HEIGHT);
					else if (i < particleInPocket.size() && particleInPocket[i]) ridge = max(ridge, POCKET_FILL_HEIGHT);
				}
				Vec3 nrm = i < baseContinuousNormals.size() ? baseContinuousNormals[i] : Vec3{ 0, 0, 0 };
				settledBindPositions[i] = baseSettledPositions[i] + nrm * ridge;
			}

			ApplyWaistbandFlare();
		}

		void SetBoningOptions(bool seams, bool pockets) override
		{
			settings.boningSeams = seams;
			settings.boningPockets = pockets;
			if (!isBuilt) return;
			ApplyBoningState();
			skinnedPositions.clear();
			WriteDrawArrays();
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (overrides && count > 0)
			{
				paintedTriangles.reserve((size_t)count);
				for (int32 i = 0; i < count; i++)
				{
					if (overrides[i].triangleIndex >= 0)
					{
						paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
					}
				}
			}
		}

		void WriteDrawCorners(const TrousersSettings& trousersSettings, IApparelDrawSink& sink) const override
		{
			int32 count = (int32)drawPositions.size();
			if (count <= 0 || drawUVs.size() != (size_t)count) return;
			GarmentMaterial baseMat = TrousersMaterial(trousersSettings);
			int32 nFrontTris = (count / 2) / 3;
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				bool isPainted = false;
				GarmentMaterial mat = baseMat;
				if (!paintedTriangles.empty() && nFrontTris > 0)
				{
					int32 frontTri = (i / 3) % nFrontTris;
					int32 triIdx = (size_t)frontTri < drawFrontTriSourceIdx.size() ? drawFrontTriSourceIdx[(size_t)frontTri] : frontTri;
					auto it = paintedTriangles.find(triIdx);
					if (it != paintedTriangles.end())
					{
						mat.colour = it->second;
						mat.keepsTextures = false;
						isPainted = true;
					}
				}
				GarmentDrawCorner c[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 k = i + j;
					c[j].position = drawPositions[(size_t)k];
					c[j].normal = k < (int32)drawNormals.size() ? drawNormals[(size_t)k] : Vec3{ 0, 0, 1 };
					c[j].uv = drawUVs[(size_t)k];
					c[j].material = mat;
					if (!isPainted && (size_t)k < drawShades.size() && drawShades[(size_t)k] < 0.999f)
					{
						c[j].material.colour = ScaleRGBAb(mat.colour, drawShades[(size_t)k]);
					}
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		const Vec2* DrawUVs(OUT int32& count) const override
		{
			count = (int32)drawUVs.size();
			return drawUVs.empty() ? nullptr : drawUVs.data();
		}

		void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt) return;
			SkinBodyVertices(pose);
		}

		SkinLinks GetSkinLinkData() const override
		{
			SkinLinks d;
			d.links = debugLinks.empty() ? nullptr : debugLinks.data();
			d.linkCount = (int32)debugLinks.size();
			d.clothPositions = skinnedPositions.empty() ? nullptr : skinnedPositions.data();
			d.clothCount = (int32)skinnedPositions.size();
			const auto& bodyPos = skinnedBodyPositions.size() == bodyBindPositions.size() ? skinnedBodyPositions : bodyBindPositions;
			d.bodyPositions = bodyPos.empty() ? nullptr : bodyPos.data();
			d.bodyCount = (int32)bodyPos.size();
			d.bodyTriangles = bodyTriangles.empty() ? nullptr : bodyTriangles.data();
			d.bodyTriangleCount = (int32)bodyTriangles.size();
			return d;
		}

		void Clear() override
		{
			isBuilt = false;
			bindPositions.clear();
			baseSettledPositions.clear();
			baseContinuousNormals.clear();
			settledBindPositions.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinPalette.clear();
			skinnedPositions.clear();
			orientedTris.clear();
			corners.clear();
			triSmoothGroup.clear();
			triPanelIdx.clear();
			triRowIdx.clear();
			triIsWaistband.clear();
			triIsPocket.clear();
			baseCornerUVs.clear();
			cornerUVs.clear();
			savedHemHeight = 0.0f;
			savedCrotchHeight = 0.0f;
			savedLegRings = 0;
			savedLegGridIdx[0].clear();
			savedLegGridIdx[1].clear();
			bootOpenings[0] = BootOpening{};
			bootOpenings[1] = BootOpening{};
			triHiddenByBoot.clear();
			drawFrontTriSourceIdx.clear();
			cornerShades.clear();
			particleOnSeam.clear();
			particleOnHemOrWaist.clear();
			particleOnPocketEdge.clear();
			particleInPocket.clear();
			continuousNormals.clear();
			groupNormals.clear();
			coveredBodyTriangles.clear();
			drawPositions.clear();
			drawNormals.clear();
			drawUVs.clear();
			drawShades.clear();
			debugLinks.clear();
			bodyBindPositions.clear();
			bodyBindWeights.clear();
			bodyTriangles.clear();
			skinnedBodyPositions.clear();
		}

		void SkinBodyVertices(Dolls::Skinning::ISkeletonPose& pose)
		{
			size_t n = bodyBindPositions.size();
			skinnedBodyPositions.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				const auto& bw = bodyBindWeights[i];
				Vec3 p{ 0, 0, 0 };
				float sum = 0.0f;
				for (int32 k = 0; k < 4; k++)
				{
					float w = bw.weight[k];
					if (w <= 0.0f || bw.bone[k] < 0 || bw.bone[k] >= pose.BoneCount()) continue;
					p = p + TransformPosition(pose.GetSkinMatrix(bw.bone[k]), bodyBindPositions[i]) * w;
					sum += w;
				}
				skinnedBodyPositions[i] = sum > 0.0f ? p * (1.0f / sum) : bodyBindPositions[i];
			}
		}

		// Flares the top 3 cm of the waistband out radially, then presses cloth above any active boot rim smoothly inward and cuts below the rim
		void ApplyWaistbandFlare()
		{
			if (settledBindPositions.size() != bindPositions.size()) return;
			bindPositions = settledBindPositions;
			if (baseCornerUVs.size() == cornerUVs.size()) cornerUVs = baseCornerUVs;
			triHiddenByBoot.assign(orientedTris.size(), 0);

			if (waistbandFlare > 0.0f && !bindPositions.empty())
			{
				Vec3 axis{ 0, 0, 0 };
				for (auto& q : settledBindPositions) axis = axis + q;
				axis = axis * (1.0f / (float)settledBindPositions.size());
				constexpr float BAND = 0.03f;
				for (auto& q : bindPositions)
				{
					float t = clamp((q.z - (waistHeight - BAND)) / BAND, 0.0f, 1.0f);
					if (t <= 0.0f) continue;
					t = t * t * (3.0f - 2.0f * t);
					Vec3 radial{ q.x - axis.x, q.y - axis.y, 0.0f };
					float r = Length(radial);
					if (r < 1.0e-4f) continue;
					q = q + radial * (waistbandFlare * t / r);
				}
			}

			if (savedLegRings <= 1 || bindPositions.empty()) return;

			constexpr float CUT_BELOW_RIM = 0.004f;      // Terminate tucked cloth 4 mm below the boot shaft top edge (inside the folded AO lip)
			constexpr float RIM_INSET = 0.0055f;         // Press cloth 5.5 mm inside the boot outer shaft wall (3.0 mm inside the AO shoulder crest)
			constexpr float CUT_EXTRA_INSET = 0.0008f;   // Slight extra inward bevel below the rim crest so the cut edge stays cleanly inside the shaft
			constexpr float TUCK_BAND_MAX = 0.09f;       // Smooth inward press height above the boot opening (9 cm)
			constexpr float MIN_RADIUS = 0.015f;

			std::vector<float> ringMeanZ((size_t)(savedLegRings + 1), 0.0f);
			std::vector<uint8> cutMoved(bindPositions.size(), 0);
			float cutMovedZ[2] = { 0.0f, 0.0f };
			bool hasCutMoved[2] = { false, false };

			for (int32 leg = 0; leg < 2; leg++)
			{
				const BootOpening& boot = bootOpenings[leg];
				if (!boot.active || savedLegGridIdx[leg].size() < (size_t)(savedLegRings + 1) * (size_t)N_LEG) continue;

				for (int32 r = 0; r <= savedLegRings; r++)
				{
					float sumZ = 0.0f;
					int32 cnt = 0;
					for (int32 c = 0; c < N_LEG; c++)
					{
						int32 pi = savedLegGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
						if (pi >= 0 && (size_t)pi < bindPositions.size())
						{
							sumZ += bindPositions[(size_t)pi].z;
							cnt++;
						}
					}
					ringMeanZ[(size_t)r] = cnt > 0 ? sumZ / (float)cnt : 0.0f;
				}

				const float zRim = boot.shoulderTopZ;
				const float zCut = boot.rimZ - CUT_BELOW_RIM;
				if (ringMeanZ[0] >= zRim) continue; // Trouser hem ends at or above the boot opening (e.g. shorts/knee/capri)

				int32 rCut = 0;
				if (ringMeanZ[0] < zCut)
				{
					for (int32 r = 0; r <= savedLegRings - 2; r++)
					{
						if (ringMeanZ[(size_t)r] <= zCut) rCut = r;
					}
					if (rCut + 1 <= savedLegRings - 2 && (ringMeanZ[(size_t)(rCut + 1)] - zCut) < 0.001f)
					{
						rCut++;
					}
				}

				if (rCut > 0)
				{
					for (size_t t = 0; t < orientedTris.size() && t < triPanelIdx.size() && t < triRowIdx.size(); t++)
					{
						int32 triLeg = (triPanelIdx[t] == 0 || triPanelIdx[t] == 2) ? 0 : 1;
						if (triLeg == leg && triRowIdx[t] < rCut)
						{
							triHiddenByBoot[t] = 1;
						}
					}
				}

				// Slide the cut ring cleanly up along each column edge to zCut so the hidden edge is horizontal inside the boot rim
				if (rCut < savedLegRings)
				{
					for (int32 c = 0; c < N_LEG; c++)
					{
						int32 pLo = savedLegGridIdx[leg][(size_t)rCut * (size_t)N_LEG + (size_t)c];
						int32 pHi = savedLegGridIdx[leg][(size_t)(rCut + 1) * (size_t)N_LEG + (size_t)c];
						if (pLo < 0 || pHi < 0 || (size_t)pLo >= bindPositions.size() || (size_t)pHi >= bindPositions.size()) continue;
						Vec3 vLo = bindPositions[(size_t)pLo];
						Vec3 vHi = bindPositions[(size_t)pHi];
						if (vLo.z < zCut && vHi.z > vLo.z + 1.0e-5f)
						{
							float frac = clamp((zCut - vLo.z) / (vHi.z - vLo.z), 0.0f, 0.95f);
							bindPositions[(size_t)pLo] = vLo + (vHi - vLo) * frac;
							cutMoved[(size_t)pLo] = (uint8)(leg + 1);
							cutMovedZ[leg] = zCut;
							hasCutMoved[leg] = true;
						}
					}
				}

				// Smoothly press the trouser cloth just above the boot opening inward so it tucks cleanly inside the boot rim
				const float maxBand = max(savedCrotchHeight - zRim - 0.02f, 0.02f);
				const float tuckBand = min(TUCK_BAND_MAX, maxBand);
				for (int32 r = rCut; r < savedLegRings; r++)
				{
					for (int32 c = 0; c < N_LEG; c++)
					{
						int32 pi = savedLegGridIdx[leg][(size_t)r * (size_t)N_LEG + (size_t)c];
						if (pi < 0 || (size_t)pi >= bindPositions.size()) continue;
						Vec3& p = bindPositions[(size_t)pi];
						float dz = p.z - zRim;
						if (dz >= tuckBand) continue;

						float dx = p.x - boot.centre.x;
						float dy = p.y - boot.centre.y;
						float curR = sqrtf(dx * dx + dy * dy);
						if (curR < 1.0e-5f) continue;

						float bootOuterR = SampleBootOuterRadius(boot, atan2f(dy, dx));
						float extraInset = dz < 0.0f ? CUT_EXTRA_INSET * clamp(-dz / max(zRim - zCut, 0.001f), 0.0f, 1.0f) : 0.0f;
						float targetR = max(bootOuterR - RIM_INSET - extraInset, MIN_RADIUS);

						float u = clamp(dz / tuckBand, 0.0f, 1.0f);
						float s = 1.0f - u;
						float w = s * s * (3.0f - 2.0f * s);
						float desiredR = curR + (targetR - curR) * w;
						if (desiredR < curR)
						{
							float scale = desiredR / curR;
							p.x = boot.centre.x + dx * scale;
							p.y = boot.centre.y + dy * scale;
						}
					}
				}
			}

			// Keep fabric weave V coordinates proportional on the slid cut ring so texture density does not compress
			if (hasCutMoved[0] || hasCutMoved[1])
			{
				for (size_t k = 0; k < corners.size() && k < cornerUVs.size(); k++)
				{
					int32 pi = corners[k];
					if (pi >= 0 && (size_t)pi < cutMoved.size() && cutMoved[(size_t)pi] != 0)
					{
						int32 leg = (int32)cutMoved[(size_t)pi] - 1;
						cornerUVs[k].y = (cutMovedZ[leg] - savedHemHeight) / TROUSER_UV_METRES;
						if (k < bootVDelta.size()) cornerUVs[k].y += bootVDelta[k];
					}
				}
			}
		}

		void SetWaistbandFlare(float flareMetres) override
		{
			flareMetres = max(0.0f, flareMetres);
			if (flareMetres == waistbandFlare) return;
			waistbandFlare = flareMetres;
			if (!isBuilt) return;
			ApplyWaistbandFlare();
			skinnedPositions.clear();
		}

		bool SetBootOpenings(const BootOpening& leftBoot, const BootOpening& rightBoot) override
		{
			if (SameBootOpening(bootOpenings[0], leftBoot) && SameBootOpening(bootOpenings[1], rightBoot))
			{
				return false;
			}
			bootOpenings[0] = leftBoot;
			bootOpenings[1] = rightBoot;
			if (!isBuilt) return false;
			ApplyWaistbandFlare();
			skinnedPositions.clear();
			WriteDrawArrays();
			return true;
		}

		float WaistHeight() const override { return isBuilt ? waistHeight : 0.0f; }

		const Vec3* BindPositions(OUT int32& count) const override
		{
			count = isBuilt ? (int32)bindPositions.size() : 0;
			return count > 0 ? bindPositions.data() : nullptr;
		}

		void Free() override { delete this; }
	};

	ISkinnedTrousersGeometry* CreateSkinnedTrousersGeometry()
	{
		return new SkinnedTrousersGeometry();
	}
}
