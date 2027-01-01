// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned shirt of rococo.apparel, behind ISkinnedShirtGeometry (rococo.apparel.h):
// drafts and settles a tailored shirt in the doll's bind model space, transfers skinning weights from the body (and non-Hair skin appendages)
// via Rococo::Tailor::TransferSkinWeights (barycentric closest-triangle interpolation + Laplacian edge smoothing),
// and deforms the shirt mesh each frame from the doll's live ISkeletonPose.
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include "rococo.apparel.internal.h"
#include <rococo.mplat.h>
#include <rococo.cloth.tesselator.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.weapons.h>
#include <vector>
#include <algorithm>
#include <unordered_map>

namespace Rococo::Apparel
{
	// ---- Skin link debug draw, shared by the skinned shirt and the shirt of the Cloth mode ----


	class SkinnedShirtGeometry final : public ISkinnedShirtGeometry
	{
		static constexpr float FACE_OFFSET = 0.0008f;
		static constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
		static constexpr float SHIRT_UV_METRES = 0.5f;
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr float SHIRT_MESH_CLEARANCE = 0.007f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;
		static constexpr int32 MAX_SUBDIV_K = 28; // Supports up to ~784k mesh points on a ~1k-particle shirt
		static constexpr int32 LEG_RADIUS_BINS = 8;
		static constexpr float LEG_MESH_CLEARANCE = 0.008f; // Metres the posed skirt is kept outside the fitted leg profile
		static constexpr float BONING_BAND_HALF_WIDTH = 0.012f;    // 1.2 cm solver stiffness band either side of boning seam edges
		static constexpr float BONING_PROFILE_HALF_WIDTH = 0.018f; // 1.8 cm valley-and-puff seam relief half-width
		static constexpr float BONING_MAX_SEAM_DEPTH = 0.003f;     // Metres, largest valley-and-puff seam relief
		static constexpr float BONING_NORMAL_BLEND = 0.7f;         // Fraction of the normal averaged across the seam mixed into each side, leaving a soft fold

		struct TaperedLegCollider
		{
			int32 fromBone = -1;
			int32 toBone = -1;
			Vec3 bindA{ 0, 0, 0 };
			Vec3 bindB{ 0, 0, 0 };
			float radii[LEG_RADIUS_BINS] = {};
			bool isThigh = false; // Open top endcap at bindA (hip joint) so pelvis/short-shirt hems are not pushed
		};

		struct SkirtEdge
		{
			int32 a = 0;
			int32 b = 0;
		};

		std::vector<TaperedLegCollider> legColliders;
		std::vector<uint8> skirtParticleMask; // 1 for bodice particles below the waist (candidates for runtime leg clearance)
		std::vector<SkirtEdge> skirtEdges;    // Unique undirected bodice edges touching at least one skirt particle
		int32 pelvisBone = -1;                // The bone the Pelvis capsule starts from: the skirt below the hip hangs from it rather than riding up with a swinging thigh



		std::vector<Vec3> bindPositions;
		std::vector<uint8> coveredBodyTriangles;
		std::vector<Vec3> bindNormals;
		std::vector<Tailor::GarmentSkinWeights> skinWeights; // Bone indices are indices into paletteBones
		std::vector<int32> paletteBones;
		std::vector<Matrix4x4> skinPalette;

		std::vector<Vec3> skinnedPositions;
		std::vector<Vec3> skinnedNormals;

		// Base (physics-resolution) triangles: 3 particle indices & 3 UVs per base triangle, in front-facing winding (a, c, b)
		std::vector<int32> baseCorners;
		std::vector<Vec2> baseUVs;
		// Per base triangle material kind: 0 bodice, 1 sleeve, 2 cuff band, 3 cuff turned-in lip, 4 collar/lapel outer, 5 collar/lapel stand crease
		std::vector<uint8> baseTriKind;
		int32 baseEdgeCount = 0;

		// Uniform k x k Phong subdivision state (keeps physics fast at ~1k particles while rendering ~10k..640k smooth mesh points)
		int32 meshDensityExp = 0;
		int32 subdivK = 1;
		int32 actualMeshPoints = 0;
		std::vector<Vec3> gridPosScratch;
		// Static Phong subdivision plan, built when the base mesh or k changes. Each unique sample is evaluated once a frame,
		// including samples shared by neighbouring triangles, then the draw arrays are written from those samples.
		std::vector<int32> sampleCorners;   // 3 particle indices per unique sample
		std::vector<float> sampleBary;      // 3 barycentric weights per unique sample, matching sampleCorners
		std::vector<int32> triGridSamples;  // sample index of each grid point of each base triangle
		std::vector<float> triGridBary;     // barycentric weights in the base triangle, 3 per grid point, for boning shading normals
		std::vector<int32> subTriGrid;      // 3 local grid indices per subdivided triangle, in emission order
		std::vector<Vec3> samplePositions;
		std::vector<Vec3> sampleNormals;    // Continuous smooth normal at each unique sample
		std::vector<uint8> sampleNormalValid; // 0 when the interpolated smooth normal has no direction, so the triangle fallback is used
		int32 samplePlanK = -1;
		size_t samplePlanTris = 0;
		size_t samplePlanCorners = 0;
		std::vector<Vec3> gridNormScratch;
		std::vector<Vec3> gridOffsetNormScratch; // Continuous smooth normals at the subdivision grid points, for the front/back face offset (never split at boning seams)
		mutable std::vector<Vec2> gridUVScratch;

		std::vector<Vec3> drawPositions;
		std::vector<Vec3> drawNormals;

		// Boning seam pattern and split-normal topology (zero normal interpolation across boning seams, smooth outside)
		EShirtBoning boningPattern = EShirtBoning::None;
		float boningSeamDepth = 0.001f;
		std::vector<int32> boningSeamEdgePairs;
		std::vector<uint8> particleOnBoningSeam;
		std::vector<float> particleSeamProfile;
		std::vector<int32> cornerNormalGroup;
		std::vector<int32> normalGroupParticle;
		int32 normalGroupCount = 0;
		bool gpuPhongEnabled = true;
		Graphics::IGPUClothSolver* gpuSolver = nullptr;
		std::vector<ShirtPhongSample> phongSamples;
		std::vector<ShirtPhongControlPoint> phongControlPoints;
		std::vector<Vec3> bonedPosScratch;
		std::vector<Vec3> cornerNormalsScratch;
		std::vector<Vec3> groupNormalsScratch;
		std::vector<Vec3> seamNormalSumScratch;
		bool hasPosed = false;

		// Per-triangle painted colour overrides (front-face draw triangle index -> colour)
		std::unordered_map<int32, RGBAb> paintedTriangles;
		std::vector<float> drawBindHeights;  // Tucked: bind-pose height of each front-face draw vertex, for clipping the UVs of the spares at the mesh build
		std::vector<float> gridHeightScratch; // Tucked: bind-pose height of each subdivision grid point
		bool clipSpares = false;             // Tucked with the trousers on: the draw arrays carry spare triangles for the clips
		bool builtClipSpares = false;        // Whether the draw layout was last built with the spares
		bool layoutChanged = false;          // The draw layout changed since the renderer mesh was last built
		std::vector<Vec3> drawnSkinnedPositions; // Skinned particles the draw arrays were last tessellated from
		std::vector<Vec3> drawnSkinnedNormals;
		bool drawnSkinnedValid = false;
		bool drawMeshNeedsUpload = true;
		bool isBuilt = false;
		uint64 attachmentRevision = 0;
		float tuckCutoff = 0;                // Tucked: bind-pose height below which the shirt is clipped away
		float cuffHeight = 0.025f;

		static int32 GridIndex(int32 k, int32 row, int32 col)
		{
			return row * (k + 1) - (row * (row - 1)) / 2 + col;
		}

		void ConfigureSubdivision()
		{
			int32 nBaseTris = (int32)baseTriKind.size();
			int32 nBaseVerts = (int32)bindPositions.size();
			subdivK = ShirtWeave::ChooseSubdivisionFactor(nBaseVerts, baseEdgeCount, nBaseTris, meshDensityExp, actualMeshPoints);
			if (subdivK < 1) subdivK = 1;
			if (subdivK > MAX_SUBDIV_K) subdivK = MAX_SUBDIV_K;

			size_t gridVerts = (size_t)((subdivK + 1) * (subdivK + 2) / 2);
			gridPosScratch.resize(gridVerts);
			gridNormScratch.resize(gridVerts);
			gridOffsetNormScratch.resize(gridVerts);
			gridUVScratch.resize(gridVerts);
			gridHeightScratch.resize(gridVerts);

			size_t totalDrawVerts = 6 * (size_t)nBaseTris * (size_t)subdivK * (size_t)subdivK;
			// Tucked: each drawn triangle, front and back, has a spare beside it, for the second triangle a clip against the cutoff can make
			clipSpares = hideBelowWaist;
			if (clipSpares) totalDrawVerts *= 2;
			drawPositions.resize(totalDrawVerts);
			drawNormals.resize(totalDrawVerts);
			drawBindHeights.resize(totalDrawVerts);
			BuildPhongSamples();
		}

		static int32 ClipTuckBary(const Vec2* uvIn, const float* h, float cutoff, Vec2* outUV)
		{
			int32 above = 0;
			for (int32 i = 0; i < 3; i++) if (h[i] >= cutoff) above++;
			if (above == 3)
			{
				outUV[0] = uvIn[0]; outUV[1] = uvIn[1]; outUV[2] = uvIn[2];
				return 1;
			}
			if (above == 0) return 0;

			Vec2 poly[4];
			int32 nPoly = 0;
			for (int32 i = 0; i < 3; i++)
			{
				int32 j = (i + 1) % 3;
				bool inI = h[i] >= cutoff;
				bool inJ = h[j] >= cutoff;
				if (inI) poly[nPoly++] = uvIn[i];
				if (inI != inJ)
				{
					float f = (cutoff - h[i]) / (h[j] - h[i]);
					poly[nPoly++] = Vec2{ uvIn[i].x + (uvIn[j].x - uvIn[i].x) * f, uvIn[i].y + (uvIn[j].y - uvIn[i].y) * f };
				}
			}
			if (nPoly < 3) return 0;
			outUV[0] = poly[0]; outUV[1] = poly[1]; outUV[2] = poly[2];
			if (nPoly == 3) return 1;
			outUV[3] = poly[0]; outUV[4] = poly[2]; outUV[5] = poly[3];
			return 2;
		}

		void BuildPhongSamples()
		{
			size_t nBaseTris = baseTriKind.size();
			int32 k = subdivK;
			if (k < 1 || nBaseTris == 0 || baseCorners.size() != 3 * nBaseTris)
			{
				phongSamples.clear();
				return;
			}

			size_t subTrisPerBase = (size_t)(k * k);
			size_t total = 3 * nBaseTris * subTrisPerBase;
			size_t spareBase = 2 * total;
			size_t totalDrawVerts = clipSpares ? (4 * total) : (2 * total);
			phongSamples.assign(totalDrawVerts, ShirtPhongSample{ 0, 0, 0, 0.0f, 0.0f, 0.0f });

			bool useBoning = boningPattern != EShirtBoning::None && normalGroupCount > 0 && cornerNormalGroup.size() == 3 * nBaseTris;
			float invK = 1.0f / (float)k;
			Vec3 up = NormalizeOr(bodyUp, Vec3{ 0, 0, 1 });
			ShirtPhongSample* dst = phongSamples.data();

			auto writeTri = [&](size_t slot, size_t spareSlot, uint32 c0, uint32 c1, uint32 c2, const Vec2* uvTri, const float* hTri)
			{
				Vec2 clipped[6];
				int32 made = 1;
				if (clipSpares)
				{
					made = ClipTuckBary(uvTri, hTri, tuckCutoff, clipped);
				}
				else
				{
					clipped[0] = uvTri[0]; clipped[1] = uvTri[1]; clipped[2] = uvTri[2];
				}
				for (int32 part = 0; part < 2; part++)
				{
					if (part == 1 && !clipSpares) break;
					size_t at = part == 0 ? slot : spareSlot;
					if (part < made)
					{
						const Vec2* q = clipped + 3 * part;
						dst[at + 0] = ShirtPhongSample{ c0, c1, c2, q[0].x, q[0].y,  1.0f };
						dst[at + 1] = ShirtPhongSample{ c0, c1, c2, q[1].x, q[1].y,  1.0f };
						dst[at + 2] = ShirtPhongSample{ c0, c1, c2, q[2].x, q[2].y,  1.0f };
						dst[total + at + 0] = ShirtPhongSample{ c0, c1, c2, q[0].x, q[0].y, -1.0f };
						dst[total + at + 1] = ShirtPhongSample{ c0, c1, c2, q[2].x, q[2].y, -1.0f };
						dst[total + at + 2] = ShirtPhongSample{ c0, c1, c2, q[1].x, q[1].y, -1.0f };
					}
					else
					{
						for (int32 j = 0; j < 3; j++)
						{
							dst[at + (size_t)j] = ShirtPhongSample{ 0, 0, 0, 0.0f, 0.0f, 0.0f };
							dst[total + at + (size_t)j] = ShirtPhongSample{ 0, 0, 0, 0.0f, 0.0f, 0.0f };
						}
					}
				}
			};

			size_t gridVerts = (size_t)((k + 1) * (k + 2) / 2);
			std::vector<Vec2> gridBary(gridVerts);
			for (int32 r = 0; r <= k; r++)
			{
				float v = (float)r * invK;
				int32 rowBase = GridIndex(k, r, 0);
				int32 maxC = k - r;
				for (int32 c = 0; c <= maxC; c++)
				{
					float w = (float)c * invK;
					float u = 1.0f - v - w;
					gridBary[(size_t)(rowBase + c)] = Vec2{ u, v };
				}
			}

			for (size_t t = 0; t < nBaseTris; t++)
			{
				int32 i0 = baseCorners[3 * t + 0];
				int32 i1 = baseCorners[3 * t + 1];
				int32 i2 = baseCorners[3 * t + 2];
				uint32 c0 = (uint32)(useBoning ? cornerNormalGroup[3 * t + 0] : i0);
				uint32 c1 = (uint32)(useBoning ? cornerNormalGroup[3 * t + 1] : i1);
				uint32 c2 = (uint32)(useBoning ? cornerNormalGroup[3 * t + 2] : i2);

				float h0 = 0.0f, h1 = 0.0f, h2 = 0.0f;
				if (clipSpares && (size_t)i0 < bindPositions.size() && (size_t)i1 < bindPositions.size() && (size_t)i2 < bindPositions.size())
				{
					h0 = Dot(bindPositions[(size_t)i0], up);
					h1 = Dot(bindPositions[(size_t)i1], up);
					h2 = Dot(bindPositions[(size_t)i2], up);
				}

				if (k == 1)
				{
					const Vec2 uvTri[3] = { Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, Vec2{ 0.0f, 0.0f } };
					const float hTri[3] = { h0, h1, h2 };
					size_t slot = 3 * t;
					writeTri(slot, spareBase + slot, c0, c1, c2, uvTri, hTri);
					continue;
				}

				if (clipSpares)
				{
					for (size_t g = 0; g < gridVerts; g++)
					{
						float u = gridBary[g].x;
						float v = gridBary[g].y;
						float w = 1.0f - u - v;
						gridHeightScratch[g] = h0 * u + h1 * v + h2 * w;
					}
				}

				size_t subIndex = 0;
				auto emitSub = [&](int32 gA, int32 gB, int32 gC)
				{
					const Vec2 uvTri[3] = { gridBary[(size_t)gA], gridBary[(size_t)gB], gridBary[(size_t)gC] };
					const float hTri[3] = { gridHeightScratch[(size_t)gA], gridHeightScratch[(size_t)gB], gridHeightScratch[(size_t)gC] };
					size_t slot = 3 * (t * subTrisPerBase + subIndex);
					writeTri(slot, spareBase + slot, c0, c1, c2, uvTri, hTri);
					subIndex++;
				};

				for (int32 r = 0; r < k; r++)
				{
					int32 row0 = GridIndex(k, r, 0);
					int32 row1 = GridIndex(k, r + 1, 0);
					int32 cells = k - r;
					for (int32 c = 0; c < cells; c++)
					{
						emitSub(row0 + c, row1 + c, row0 + c + 1);
						if (c + 1 < cells)
						{
							emitSub(row0 + c + 1, row1 + c, row1 + c + 1);
						}
					}
				}
			}
		}

		void WritePhongControlPoints(const Vec3* particlePos, const Vec3* particleNorm)
		{
			drawnSkinnedValid = false;
			drawMeshNeedsUpload = true;
			size_t nParticles = bindPositions.size();
			size_t nBaseTris = baseTriKind.size();
			bool useBoning = boningPattern != EShirtBoning::None && normalGroupCount > 0
				&& normalGroupParticle.size() == (size_t)normalGroupCount
				&& cornerNormalGroup.size() == 3 * nBaseTris;

			if (!useBoning)
			{
				phongControlPoints.resize(nParticles);
				ShirtPhongControlPoint* dst = phongControlPoints.data();
				for (size_t i = 0; i < nParticles; i++)
				{
					const Vec3 p = particlePos[i];
					const Vec3 n = particleNorm[i];
					dst[i].position = p;
					dst[i].pad0 = 0.0f;
					dst[i].smoothNormal = n;
					dst[i].pad1 = 0.0f;
					dst[i].shadingNormal = n;
					dst[i].pad2 = 0.0f;
				}
				return;
			}

			ComputeBonedPositionsAndNormals(particlePos, particleNorm);
			phongControlPoints.resize((size_t)normalGroupCount);
			const int32* gp = normalGroupParticle.data();
			const Vec3* bp = bonedPosScratch.data();
			const Vec3* gn = groupNormalsScratch.data();
			ShirtPhongControlPoint* dst = phongControlPoints.data();
			for (int32 g = 0; g < normalGroupCount; g++)
			{
				int32 pIdx = gp[g];
				const Vec3 sn = particleNorm[pIdx];
				const Vec3 sumN = gn[g];
				float lenSq = sumN.x * sumN.x + sumN.y * sumN.y + sumN.z * sumN.z;
				Vec3 shN = sn;
				if (lenSq > NORMALIZE_MIN_LENGTH * NORMALIZE_MIN_LENGTH && lenSq <= FLT_MAX)
				{
					float inv = 1.0f / sqrtf(lenSq);
					shN = Vec3{ sumN.x * inv, sumN.y * inv, sumN.z * inv };
				}
				dst[g].position = bp[pIdx];
				dst[g].pad0 = 0.0f;
				dst[g].smoothNormal = sn;
				dst[g].pad1 = 0.0f;
				dst[g].shadingNormal = shN;
				dst[g].pad2 = 0.0f;
			}
		}

		// Tucked: clips a drawn triangle, given in its front winding, against the cutoff plane, by the bind-pose heights of its corners, so the cut is a
		// fixed horizontal line on the shirt. The skinned positions and normals are interpolated at the bind-pose edge fractions. Writes 0, 1 or 2 triangles
		int32 ClipTuckTriangle(const Vec3* p, const Vec3* n, const Vec3* off, const float* h, Vec3* outP, Vec3* outN, Vec3* outOff) const
		{
			int32 above = 0;
			for (int32 i = 0; i < 3; i++) if (h[i] >= tuckCutoff) above++;
			if (above == 3)
			{
				for (int32 i = 0; i < 3; i++) { outP[i] = p[i]; outN[i] = n[i]; outOff[i] = off[i]; }
				return 1;
			}
			if (above == 0) return 0;

			Vec3 polyP[4];
			Vec3 polyN[4];
			Vec3 polyOff[4];
			int32 nPoly = 0;
			for (int32 i = 0; i < 3; i++)
			{
				int32 j = (i + 1) % 3;
				bool inI = h[i] >= tuckCutoff;
				bool inJ = h[j] >= tuckCutoff;
				if (inI)
				{
					polyP[nPoly] = p[i];
					polyN[nPoly] = n[i];
					polyOff[nPoly] = off[i];
					nPoly++;
				}
				if (inI != inJ)
				{
					float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
					polyP[nPoly] = p[i] + (p[j] - p[i]) * f;
					polyN[nPoly] = NormalizeOr(n[i] + (n[j] - n[i]) * f, n[i]);
					polyOff[nPoly] = NormalizeOr(off[i] + (off[j] - off[i]) * f, off[i]);
					nPoly++;
				}
			}
			if (nPoly < 3) return 0;
			outP[0] = polyP[0]; outP[1] = polyP[1]; outP[2] = polyP[2];
			outN[0] = polyN[0]; outN[1] = polyN[1]; outN[2] = polyN[2];
			outOff[0] = polyOff[0]; outOff[1] = polyOff[1]; outOff[2] = polyOff[2];
			if (nPoly == 3) return 1;
			outP[3] = polyP[0]; outP[4] = polyP[2]; outP[5] = polyP[3];
			outN[3] = polyN[0]; outN[4] = polyN[2]; outN[5] = polyN[3];
			outOff[3] = polyOff[0]; outOff[4] = polyOff[2]; outOff[5] = polyOff[3];
			return 2;
		}

		// Writes one drawn triangle, front and back, into its slot, and when tucked clips it first; a second triangle from the clip goes to the spare slot.
		// slot and spareSlot count vertices of the front faces; the back faces follow all the front faces, total of them
		// n: shading normals, split across boning seams. off: continuous smooth normals, the same from both sides of any edge,
		// which the front face is pushed out along and the back face in along, so neighbouring triangles stay joined along boning seams
		void EmitDrawTriangle(size_t slot, size_t spareSlot, size_t total, const Vec3* p, const Vec3* n, const Vec3* off, const float* h)
		{
			Vec3 cp[6];
			Vec3 cn[6];
			Vec3 co[6];
			int32 made = 1;
			if (clipSpares)
			{
				made = ClipTuckTriangle(p, n, off, h, cp, cn, co);
			}
			else
			{
				for (int32 i = 0; i < 3; i++) { cp[i] = p[i]; cn[i] = n[i]; co[i] = off[i]; }
			}
			for (int32 part = 0; part < 2; part++)
			{
				if (part == 1 && !clipSpares) break;
				size_t at = part == 0 ? slot : spareSlot;
				if (part < made)
				{
					const Vec3* q = cp + 3 * part;
					const Vec3* m = cn + 3 * part;
					const Vec3* o = co + 3 * part;
					drawPositions[at + 0] = q[0] + o[0] * FACE_OFFSET;
					drawPositions[at + 1] = q[1] + o[1] * FACE_OFFSET;
					drawPositions[at + 2] = q[2] + o[2] * FACE_OFFSET;
					drawNormals[at + 0] = m[0];
					drawNormals[at + 1] = m[1];
					drawNormals[at + 2] = m[2];
					drawPositions[total + at + 0] = q[0] - o[0] * FACE_OFFSET;
					drawPositions[total + at + 1] = q[2] - o[2] * FACE_OFFSET;
					drawPositions[total + at + 2] = q[1] - o[1] * FACE_OFFSET;
					drawNormals[total + at + 0] = -m[0];
					drawNormals[total + at + 1] = -m[2];
					drawNormals[total + at + 2] = -m[1];
				}
				else
				{
					for (int32 j = 0; j < 3; j++)
					{
						drawPositions[at + j] = Vec3{ 0, 0, 0 };
						drawNormals[at + j] = Vec3{ 0, 0, 1 };
						drawPositions[total + at + j] = Vec3{ 0, 0, 0 };
						drawNormals[total + at + j] = Vec3{ 0, 0, 1 };
					}
				}
			}
		}

		static uint64 MakeUndirectedEdgeKey(int32 a, int32 b)
		{
			if (a > b) std::swap(a, b);
			return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
		}

		static float SmoothStep01(float edge0, float edge1, float x)
		{
			float t = clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		void RebuildBoningTopology()
		{
			boningSeamEdgePairs.clear();
			particleOnBoningSeam.clear();
			particleSeamProfile.clear();
			cornerNormalGroup.clear();
			normalGroupParticle.clear();
			normalGroupCount = 0;

			size_t nParticles = bindPositions.size();
			size_t nBaseTris = baseTriKind.size();
			if (boningPattern == EShirtBoning::None || nParticles == 0 || nBaseTris == 0 || baseCorners.size() != 3 * nBaseTris)
			{
				return;
			}

			CollectShirtBoningEdges(
				boningPattern,
				(int32)nParticles,
				seamEdges.empty() ? nullptr : seamEdges.data(),
				(int32)seamEdges.size(),
				baseCorners.data(),
				baseUVs.size() == 3 * nBaseTris ? baseUVs.data() : nullptr,
				baseTriKind.data(),
				trianglePanels.size() == nBaseTris ? trianglePanels.data() : nullptr,
				(int32)nBaseTris,
				SHIRT_UV_METRES,
				boningSeamEdgePairs);

			if (boningSeamEdgePairs.empty()) return;

			std::vector<uint64> boningEdgeKeys;
			size_t nBoningEdges = boningSeamEdgePairs.size() / 2;
			boningEdgeKeys.reserve(nBoningEdges);
			particleOnBoningSeam.assign(nParticles, 0);
			for (size_t e = 0; e < nBoningEdges; e++)
			{
				int32 ea = boningSeamEdgePairs[2 * e + 0];
				int32 eb = boningSeamEdgePairs[2 * e + 1];
				boningEdgeKeys.push_back(MakeUndirectedEdgeKey(ea, eb));
				particleOnBoningSeam[(size_t)ea] = 1;
				particleOnBoningSeam[(size_t)eb] = 1;
			}
			std::sort(boningEdgeKeys.begin(), boningEdgeKeys.end());

			// Compute edge-graph geodesic distance from boning seams for the valley-and-puff profile
			std::vector<float> seamDist;
			ComputeBoningSeamDistances(
				bindPositions.data(),
				(int32)nParticles,
				baseCorners.data(),
				(int32)nBaseTris,
				boningSeamEdgePairs.data(),
				(int32)nBoningEdges,
				BONING_PROFILE_HALF_WIDTH,
				seamDist);

			particleSeamProfile.assign(nParticles, 0.0f);
			float* profData = particleSeamProfile.data();
			const float* distData = seamDist.data();
			constexpr float PUFF_NORM = 0.58f; // Peak value of sin(pi * u) * (1 - u) around u = 0.35
			for (size_t i = 0; i < nParticles; i++)
			{
				float d = distData[i];
				if (d < BONING_PROFILE_HALF_WIDTH)
				{
					float u = d / BONING_PROFILE_HALF_WIDTH;
					float valley = -0.35f * (1.0f - SmoothStep01(0.0f, 0.28f, u));
					float puff = 0.65f * (sinf(3.14159265f * u) * (1.0f - u) / PUFF_NORM);
					profData[i] = valley + puff;
				}
			}

			// 3. Partition incident triangles around every boning-seam vertex into connected smooth groups
			// separated by boning edges (no smoothing interpolation across boning seams; smooth outside seams).
			auto isBoningEdge = [&](int32 a, int32 b) -> bool
			{
				uint64 key = MakeUndirectedEdgeKey(a, b);
				return std::binary_search(boningEdgeKeys.begin(), boningEdgeKeys.end(), key);
			};

			struct CornerRef { int32 tri = 0; int32 corner = 0; };
			std::vector<std::vector<CornerRef>> incident(nParticles);
			for (size_t t = 0; t < nBaseTris; t++)
			{
				for (int32 c = 0; c < 3; c++)
				{
					int32 pIdx = baseCorners[3 * t + (size_t)c];
					if (pIdx >= 0 && (size_t)pIdx < nParticles)
					{
						incident[(size_t)pIdx].push_back(CornerRef{ (int32)t, c });
					}
				}
			}

			cornerNormalGroup.assign(3 * nBaseTris, 0);
			normalGroupCount = 0;
			std::vector<int32> parent;
			std::vector<int32> compGroup;

			for (size_t pIdx = 0; pIdx < nParticles; pIdx++)
			{
				const auto& fan = incident[pIdx];
				if (fan.empty()) continue;

				if (!particleOnBoningSeam[pIdx])
				{
					int32 gid = normalGroupCount++;
					normalGroupParticle.push_back((int32)pIdx); // One entry per group, in group order, so the GPU Phong control points can find each group's particle
					for (const auto& cr : fan)
					{
						cornerNormalGroup[3 * (size_t)cr.tri + (size_t)cr.corner] = gid;
					}
					continue;
				}

				int32 nFan = (int32)fan.size();
				parent.resize((size_t)nFan);
				for (int32 i = 0; i < nFan; i++) parent[(size_t)i] = i;

				auto findRoot = [&](int32 x) -> int32
				{
					while (parent[(size_t)x] != x)
					{
						parent[(size_t)x] = parent[(size_t)parent[(size_t)x]];
						x = parent[(size_t)x];
					}
					return x;
				};

				for (int32 i = 0; i < nFan; i++)
				{
					int32 ti = fan[(size_t)i].tri;
					int32 oi0 = baseCorners[3 * (size_t)ti + (size_t)((fan[(size_t)i].corner + 1) % 3)];
					int32 oi1 = baseCorners[3 * (size_t)ti + (size_t)((fan[(size_t)i].corner + 2) % 3)];
					for (int32 j = i + 1; j < nFan; j++)
					{
						int32 tj = fan[(size_t)j].tri;
						int32 oj0 = baseCorners[3 * (size_t)tj + (size_t)((fan[(size_t)j].corner + 1) % 3)];
						int32 oj1 = baseCorners[3 * (size_t)tj + (size_t)((fan[(size_t)j].corner + 2) % 3)];
						int32 sharedOther = -1;
						if (oi0 == oj0 || oi0 == oj1) sharedOther = oi0;
						else if (oi1 == oj0 || oi1 == oj1) sharedOther = oi1;
						if (sharedOther >= 0 && !isBoningEdge((int32)pIdx, sharedOther))
						{
							int32 ri = findRoot(i);
							int32 rj = findRoot(j);
							if (ri != rj) parent[(size_t)max(ri, rj)] = min(ri, rj);
						}
					}
				}

				compGroup.assign((size_t)nFan, -1);
				for (int32 i = 0; i < nFan; i++)
				{
					int32 r = findRoot(i);
					if (compGroup[(size_t)r] < 0)
					{
						compGroup[(size_t)r] = normalGroupCount++;
						normalGroupParticle.push_back((int32)pIdx);
					}
					cornerNormalGroup[3 * (size_t)fan[(size_t)i].tri + (size_t)fan[(size_t)i].corner] = compGroup[(size_t)r];
				}
			}
		}

		void ComputeBonedPositionsAndNormals(const Vec3* particlePos, const Vec3* smoothNorm)
		{
			size_t nParticles = bindPositions.size();
			size_t nBaseTris = baseTriKind.size();
			bonedPosScratch.resize(nParticles);
			Vec3* bp = bonedPosScratch.data();
			const float depth = boningSeamDepth;
			const float* prof = particleSeamProfile.size() == nParticles ? particleSeamProfile.data() : nullptr;
			if (prof && depth > 0.0f)
			{
				for (size_t i = 0; i < nParticles; i++)
				{
					float pf = prof[i];
					bp[i] = (pf != 0.0f) ? (particlePos[i] + smoothNorm[i] * (pf * depth)) : particlePos[i];
				}
			}
			else
			{
				memcpy(bp, particlePos, nParticles * sizeof(Vec3));
			}

			groupNormalsScratch.assign((size_t)normalGroupCount, Vec3{ 0, 0, 0 });
			for (size_t t = 0; t < nBaseTris; t++)
			{
				int32 ia = baseCorners[3 * t + 0];
				int32 ib = baseCorners[3 * t + 1];
				int32 ic = baseCorners[3 * t + 2];
				const Vec3& pa = bonedPosScratch[(size_t)ia];
				const Vec3& pb = bonedPosScratch[(size_t)ib];
				const Vec3& pc = bonedPosScratch[(size_t)ic];
				Vec3 fn = Cross(pc - pa, pb - pa);
				Vec3 refN = smoothNorm[ia] + smoothNorm[ib] + smoothNorm[ic];
				if (Dot(fn, refN) < 0.0f) fn = fn * -1.0f;
				groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 0]] = groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 0]] + fn;
				groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 1]] = groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 1]] + fn;
				groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 2]] = groupNormalsScratch[(size_t)cornerNormalGroup[3 * t + 2]] + fn;
			}

			// Keep the groups split, but blend each seam group's normal most of the way to the area-weighted sum on both sides.
			// Blending here also softens the GPU Phong control points, which read groupNormalsScratch
			if (particleOnBoningSeam.size() == nParticles && normalGroupParticle.size() == (size_t)normalGroupCount)
			{
				seamNormalSumScratch.assign(nParticles, Vec3{ 0, 0, 0 });
				Vec3* sums = seamNormalSumScratch.data();
				Vec3* groups = groupNormalsScratch.data();
				const int32* groupParticle = normalGroupParticle.data();
				const uint8* onSeam = particleOnBoningSeam.data();
				for (int32 g = 0; g < normalGroupCount; g++)
				{
					int32 pIdx = groupParticle[g];
					if (onSeam[pIdx]) sums[pIdx] = sums[pIdx] + groups[g];
				}
				for (int32 g = 0; g < normalGroupCount; g++)
				{
					int32 pIdx = groupParticle[g];
					if (onSeam[pIdx])
					{
						Vec3 own = NormalizeOr(groups[g], smoothNorm[pIdx]);
						Vec3 across = NormalizeOr(sums[pIdx], smoothNorm[pIdx]);
						groups[g] = own * (1.0f - BONING_NORMAL_BLEND) + across * BONING_NORMAL_BLEND;
					}
				}
			}

			cornerNormalsScratch.resize(3 * nBaseTris);
			for (size_t t = 0; t < nBaseTris; t++)
			{
				for (int32 c = 0; c < 3; c++)
				{
					size_t ci = 3 * t + (size_t)c;
					int32 pIdx = baseCorners[ci];
					int32 gid = cornerNormalGroup[ci];
					cornerNormalsScratch[ci] = NormalizeOr(groupNormalsScratch[(size_t)gid], smoothNorm[pIdx]);
				}
			}
		}

		static Vec3 NormalizeShirtVector(const Vec3& v, const Vec3& fallback)
		{
			float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
			if (lengthSq > NORMALIZE_MIN_LENGTH * NORMALIZE_MIN_LENGTH && lengthSq <= FLT_MAX)
			{
				float inv = 1.0f / sqrtf(lengthSq);
				return Vec3{ v.x * inv, v.y * inv, v.z * inv };
			}
			return fallback;
		}

		void BuildSubdivisionPlan()
		{
			int32 k = subdivK;
			size_t nBaseTris = baseTriKind.size();
			if (samplePlanK == k && samplePlanTris == nBaseTris && samplePlanCorners == baseCorners.size() && (nBaseTris == 0 || !triGridSamples.empty() || k < 1))
			{
				return;
			}
			samplePlanK = k;
			samplePlanTris = nBaseTris;
			samplePlanCorners = baseCorners.size();
			sampleCorners.clear();
			sampleBary.clear();
			triGridSamples.clear();
			triGridBary.clear();
			subTriGrid.clear();
			if (k < 1 || nBaseTris == 0 || baseCorners.size() != 3 * nBaseTris) return;

			int32 gridVerts = (k + 1) * (k + 2) / 2;
			triGridSamples.assign(nBaseTris * (size_t)gridVerts, -1);
			triGridBary.assign(nBaseTris * (size_t)gridVerts * 3, 0.0f);
			std::unordered_map<uint64, int32> cornerSamples;
			std::unordered_map<uint64, int32> edgeSamples;
			cornerSamples.reserve(bindPositions.size() * 2 + 1);
			edgeSamples.reserve(nBaseTris * (size_t)k * 3 + 1);

			auto addSample = [&](int32 a, int32 b, int32 c, float u, float v, float w) -> int32
			{
				int32 id = (int32)(sampleCorners.size() / 3);
				sampleCorners.push_back(a);
				sampleCorners.push_back(b);
				sampleCorners.push_back(c);
				sampleBary.push_back(u);
				sampleBary.push_back(v);
				sampleBary.push_back(w);
				return id;
			};

			float invK = 1.0f / (float)k;
			for (size_t t = 0; t < nBaseTris; t++)
			{
				int32 i0 = baseCorners[3 * t + 0];
				int32 i1 = baseCorners[3 * t + 1];
				int32 i2 = baseCorners[3 * t + 2];
				for (int32 r = 0; r <= k; r++)
				{
					int32 rowBase = GridIndex(k, r, 0);
					int32 maxC = k - r;
					for (int32 c = 0; c <= maxC; c++)
					{
						float v = (float)r * invK;
						float w = (float)c * invK;
						float u = 1.0f - v - w;
						int32 id = -1;
						bool corner = (r == 0 && c == 0) || (r == k && c == 0) || (r == 0 && c == k);
						if (corner)
						{
							int32 particle = (r == 0 && c == 0) ? i0 : (r == k ? i1 : i2);
							uint64 key = (uint64)(uint32)particle;
							auto found = cornerSamples.find(key);
							if (found == cornerSamples.end())
							{
								id = addSample(particle, particle, particle, 1.0f, 0.0f, 0.0f);
								cornerSamples.emplace(key, id);
							}
							else id = found->second;
						}
						else if (c == 0 || r == 0 || r + c == k)
						{
							int32 ea = 0;
							int32 eb = 0;
							int32 stepFromA = 0;
							if (c == 0)
							{
								ea = i0;
								eb = i1;
								stepFromA = r;
							}
							else if (r == 0)
							{
								ea = i0;
								eb = i2;
								stepFromA = c;
							}
							else
							{
								ea = i1;
								eb = i2;
								stepFromA = k - r;
							}
							int32 step = stepFromA;
							if (ea > eb)
							{
								std::swap(ea, eb);
								step = k - stepFromA;
							}
							uint64 key = ((uint64)(uint32)ea << 40) | ((uint64)(uint32)eb << 8) | (uint64)(uint32)step;
							auto found = edgeSamples.find(key);
							if (found == edgeSamples.end())
							{
								float wb = (float)step * invK;
								float wa = 1.0f - wb;
								id = addSample(ea, eb, eb, wa, wb, 0.0f);
								edgeSamples.emplace(key, id);
							}
							else id = found->second;
						}
						else
						{
							id = addSample(i0, i1, i2, u, v, w);
						}
						triGridSamples[t * (size_t)gridVerts + (size_t)(rowBase + c)] = id;
						size_t baryAt = (t * (size_t)gridVerts + (size_t)(rowBase + c)) * 3;
						triGridBary[baryAt + 0] = u;
						triGridBary[baryAt + 1] = v;
						triGridBary[baryAt + 2] = w;
					}
				}
			}

			for (int32 r = 0; r < k; r++)
			{
				int32 row0 = GridIndex(k, r, 0);
				int32 row1 = GridIndex(k, r + 1, 0);
				int32 cells = k - r;
				for (int32 c = 0; c < cells; c++)
				{
					subTriGrid.push_back(row0 + c);
					subTriGrid.push_back(row1 + c);
					subTriGrid.push_back(row0 + c + 1);
					if (c + 1 < cells)
					{
						subTriGrid.push_back(row0 + c + 1);
						subTriGrid.push_back(row1 + c);
						subTriGrid.push_back(row1 + c + 1);
					}
				}
			}
			size_t nSamples = sampleCorners.size() / 3;
			samplePositions.resize(nSamples);
			sampleNormals.resize(nSamples);
			sampleNormalValid.resize(nSamples);
		}

		void WriteDrawArrays(const Vec3* particlePos, const Vec3* particleNorm)
		{
			drawnSkinnedValid = false;
			drawMeshNeedsUpload = true;
			size_t nBaseTris = baseTriKind.size();
			int32 k = subdivK;
			size_t subTrisPerBase = (size_t)(k * k);
			size_t total = 3 * nBaseTris * subTrisPerBase; // Vertices of the front faces; the back faces follow, then the spares when tucked
			size_t spareBase = 2 * total;
			float invK = 1.0f / (float)k;
			Vec3 up = NormalizeOr(bodyUp, Vec3{ 0, 0, 1 });

			bool useBoning = boningPattern != EShirtBoning::None && normalGroupCount > 0 && cornerNormalGroup.size() == 3 * nBaseTris;
			const Vec3* posSrc = particlePos;
			if (useBoning)
			{
				ComputeBonedPositionsAndNormals(particlePos, particleNorm);
				posSrc = bonedPosScratch.data();
			}

			BuildSubdivisionPlan();
			if (!clipSpares && k > 1 && nBaseTris > 0 && !subTriGrid.empty() && drawPositions.size() >= 2 * total && drawNormals.size() >= 2 * total)
			{
				size_t nSamples = samplePositions.size();
				for (size_t s = 0; s < nSamples; s++)
				{
					int32 a = sampleCorners[3 * s + 0];
					int32 b = sampleCorners[3 * s + 1];
					int32 c = sampleCorners[3 * s + 2];
					float u = sampleBary[3 * s + 0];
					float v = sampleBary[3 * s + 1];
					float w = sampleBary[3 * s + 2];
					Vec3 p0 = posSrc[a];
					Vec3 p1 = posSrc[b];
					Vec3 p2 = posSrc[c];
					Vec3 sn0 = particleNorm[a];
					Vec3 sn1 = particleNorm[b];
					Vec3 sn2 = particleNorm[c];
					samplePositions[s] = ShirtWeave::EvalPhongPosition(p0, p1, p2, sn0, sn1, sn2, u, v, w);
					Vec3 summed = sn0 * u + sn1 * v + sn2 * w;
					float lengthSq = summed.x * summed.x + summed.y * summed.y + summed.z * summed.z;
					if (lengthSq > NORMALIZE_MIN_LENGTH * NORMALIZE_MIN_LENGTH && lengthSq <= FLT_MAX)
					{
						float inv = 1.0f / sqrtf(lengthSq);
						sampleNormals[s] = Vec3{ summed.x * inv, summed.y * inv, summed.z * inv };
						sampleNormalValid[s] = 1;
					}
					else
					{
						sampleNormalValid[s] = 0;
					}
				}

				int32 gridVerts = (k + 1) * (k + 2) / 2;
				size_t subTris = subTriGrid.size() / 3;
				Vec3* outPos = drawPositions.data();
				Vec3* outNrm = drawNormals.data();
				for (size_t t = 0; t < nBaseTris; t++)
				{
					int32 i0 = baseCorners[3 * t + 0];
					int32 i1 = baseCorners[3 * t + 1];
					int32 i2 = baseCorners[3 * t + 2];
					Vec3 sn0 = particleNorm[i0];
					Vec3 sn1 = particleNorm[i1];
					Vec3 sn2 = particleNorm[i2];
					Vec3 n0 = useBoning ? cornerNormalsScratch[3 * t + 0] : sn0;
					Vec3 n1 = useBoning ? cornerNormalsScratch[3 * t + 1] : sn1;
					Vec3 n2 = useBoning ? cornerNormalsScratch[3 * t + 2] : sn2;
					Vec3 faceFallback = NormalizeShirtVector(n0 + n1 + n2, Vec3{ 0, 0, 1 });
					const int32* grid = triGridSamples.data() + t * (size_t)gridVerts;
					const float* bary = triGridBary.data() + t * (size_t)gridVerts * 3;
					if (useBoning)
					{
						for (int32 g = 0; g < gridVerts; g++)
						{
							float u = bary[3 * g + 0];
							float v = bary[3 * g + 1];
							float w = bary[3 * g + 2];
							gridNormScratch[(size_t)g] = NormalizeShirtVector(n0 * u + n1 * v + n2 * w, faceFallback);
						}
					}

					for (size_t sub = 0; sub < subTris; sub++)
					{
						size_t slot = 3 * (t * subTrisPerBase + sub);
						Vec3 q[3];
						Vec3 m[3];
						Vec3 o[3];
						for (int32 j = 0; j < 3; j++)
						{
							int32 local = subTriGrid[3 * sub + (size_t)j];
							int32 sid = grid[local];
							q[j] = samplePositions[(size_t)sid];
							if (useBoning)
							{
								o[j] = sampleNormalValid[(size_t)sid] ? sampleNormals[(size_t)sid] : faceFallback;
								m[j] = gridNormScratch[(size_t)local];
							}
							else
							{
								// Without boning the shading normal is the continuous normal, normalized once per emitted corner as before
								o[j] = sampleNormalValid[(size_t)sid] ? sampleNormals[(size_t)sid] : faceFallback;
								m[j] = o[j];
							}
						}
						outPos[slot + 0] = q[0] + o[0] * FACE_OFFSET;
						outPos[slot + 1] = q[1] + o[1] * FACE_OFFSET;
						outPos[slot + 2] = q[2] + o[2] * FACE_OFFSET;
						outNrm[slot + 0] = m[0];
						outNrm[slot + 1] = m[1];
						outNrm[slot + 2] = m[2];
						outPos[total + slot + 0] = q[0] - o[0] * FACE_OFFSET;
						outPos[total + slot + 1] = q[2] - o[2] * FACE_OFFSET;
						outPos[total + slot + 2] = q[1] - o[1] * FACE_OFFSET;
						outNrm[total + slot + 0] = -m[0];
						outNrm[total + slot + 1] = -m[2];
						outNrm[total + slot + 2] = -m[1];
					}
				}
				return;
			}

			for (size_t t = 0; t < nBaseTris; t++)
			{
				int32 i0 = baseCorners[3 * t + 0];
				int32 i1 = baseCorners[3 * t + 1];
				int32 i2 = baseCorners[3 * t + 2];

				Vec3 p0 = posSrc[i0];
				Vec3 p1 = posSrc[i1];
				Vec3 p2 = posSrc[i2];
				// Continuous smooth normals keep Phong subdivision watertight across boning seams;
				// split corner normals provide the crisp unsmoothed shading across boning seams.
				Vec3 sn0 = particleNorm[i0];
				Vec3 sn1 = particleNorm[i1];
				Vec3 sn2 = particleNorm[i2];
				Vec3 n0 = useBoning ? cornerNormalsScratch[3 * t + 0] : sn0;
				Vec3 n1 = useBoning ? cornerNormalsScratch[3 * t + 1] : sn1;
				Vec3 n2 = useBoning ? cornerNormalsScratch[3 * t + 2] : sn2;
				float h0 = 0.0f, h1 = 0.0f, h2 = 0.0f;
				if (clipSpares && (size_t)i0 < bindPositions.size() && (size_t)i1 < bindPositions.size() && (size_t)i2 < bindPositions.size())
				{
					h0 = Dot(bindPositions[(size_t)i0], up);
					h1 = Dot(bindPositions[(size_t)i1], up);
					h2 = Dot(bindPositions[(size_t)i2], up);
				}

				if (k == 1)
				{
					const Vec3 p[3] = { p0, p1, p2 };
					const Vec3 n[3] = { n0, n1, n2 };
					const Vec3 o[3] = { sn0, sn1, sn2 };
					const float h[3] = { h0, h1, h2 };
					size_t slot = 3 * t;
					EmitDrawTriangle(slot, spareBase + slot, total, p, n, o, h);
					if (clipSpares)
					{
						drawBindHeights[slot + 0] = h0; drawBindHeights[slot + 1] = h1; drawBindHeights[slot + 2] = h2;
					}
					continue;
				}

				Vec3 faceFallback = NormalizeOr(n0 + n1 + n2, Vec3{ 0, 0, 1 });
				for (int32 r = 0; r <= k; r++)
				{
					float v = (float)r * invK;
					int32 rowBase = GridIndex(k, r, 0);
					int32 maxC = k - r;
					for (int32 c = 0; c <= maxC; c++)
					{
						float w = (float)c * invK;
						float u = 1.0f - v - w;
						Vec3 pos = ShirtWeave::EvalPhongPosition(p0, p1, p2, sn0, sn1, sn2, u, v, w);
						Vec3 nrm = NormalizeOr(n0 * u + n1 * v + n2 * w, faceFallback);
						gridPosScratch[(size_t)(rowBase + c)] = pos;
						gridNormScratch[(size_t)(rowBase + c)] = nrm;
						// The offset normal is interpolated from the continuous particle normals, so points on a shared edge, subdivided or not, match from both sides
						gridOffsetNormScratch[(size_t)(rowBase + c)] = useBoning ? NormalizeOr(sn0 * u + sn1 * v + sn2 * w, faceFallback) : nrm;
						gridHeightScratch[(size_t)(rowBase + c)] = h0 * u + h1 * v + h2 * w;
					}
				}

				size_t subIndex = 0;
				auto emitSubTri = [&](int32 gA, int32 gB, int32 gC)
				{
					const Vec3 p[3] = { gridPosScratch[(size_t)gA], gridPosScratch[(size_t)gB], gridPosScratch[(size_t)gC] };
					const Vec3 n[3] = { gridNormScratch[(size_t)gA], gridNormScratch[(size_t)gB], gridNormScratch[(size_t)gC] };
					const Vec3 o[3] = { gridOffsetNormScratch[(size_t)gA], gridOffsetNormScratch[(size_t)gB], gridOffsetNormScratch[(size_t)gC] };
					const float h[3] = { gridHeightScratch[(size_t)gA], gridHeightScratch[(size_t)gB], gridHeightScratch[(size_t)gC] };
					size_t slot = 3 * (t * subTrisPerBase + subIndex);
					EmitDrawTriangle(slot, spareBase + slot, total, p, n, o, h);
					if (clipSpares)
					{
						for (int32 j = 0; j < 3; j++) drawBindHeights[slot + j] = h[j];
					}
					subIndex++;
				};

				for (int32 r = 0; r < k; r++)
				{
					int32 row0 = GridIndex(k, r, 0);
					int32 row1 = GridIndex(k, r + 1, 0);
					int32 cells = k - r;
					for (int32 c = 0; c < cells; c++)
					{
						emitSubTri(row0 + c, row1 + c, row0 + c + 1);
						if (c + 1 < cells)
						{
							emitSubTri(row0 + c + 1, row1 + c, row1 + c + 1);
						}
					}
				}
			}
		}

		// UVs and material kind of each draw corner, in draw order, as the mesh build adds them. Tucked: the spares follow, front then back, each taking the UVs of the triangle it belongs to, clipped as that triangle is
		// The finished solid draw corners, triangle by triangle, each triangle with the material of its part, as the animatrix's mesh build gave them
		void WriteDrawCorners(const GarmentMaterial& baseMaterial, const ShirtSettings& colours, IApparelDrawSink& sink) const override
		{
			std::vector<Vec2> cornerUVs;
			std::vector<uint8> cornerKinds;
			GetDrawAttributes(cornerUVs, cornerKinds);
			int32 count = (int32)drawPositions.size();
			if (count <= 0 || cornerUVs.size() != (size_t)count || cornerKinds.size() != (size_t)count) return;

			GarmentMaterial parts[SHIRT_MATERIAL_KIND_COUNT];
			GetShirtPartMaterials(baseMaterial, colours, parts);
			int32 nFrontTris = (int32)(baseTriKind.size() * (size_t)(subdivK * subdivK));

			for (int32 i = 0; i + 2 < count; i += 3)
			{
				uint8 kind = cornerKinds[(size_t)i];
				GarmentMaterial mat = parts[kind < SHIRT_MATERIAL_KIND_COUNT ? kind : 0];
				if (!paintedTriangles.empty() && nFrontTris > 0)
				{
					int32 triIdx = (i / 3) % nFrontTris;
					auto it = paintedTriangles.find(triIdx);
					if (it != paintedTriangles.end())
					{
						mat.colour = it->second;
						mat.keepsTextures = false;
					}
				}
				GarmentDrawCorner c[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 k = i + j;
					c[j].position = drawPositions[(size_t)k];
					c[j].normal = k < (int32)drawNormals.size() ? drawNormals[(size_t)k] : Vec3{ 0, 0, 1 };
					c[j].uv = cornerUVs[(size_t)k];
					c[j].material = mat;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		void GetDrawAttributes(std::vector<Vec2>& uvs, std::vector<uint8>& kinds) const override
		{
			uvs.clear(); kinds.clear();
			if (baseCorners.empty() || baseTriKind.empty() || drawPositions.empty()) return;

			size_t nBaseTris = baseTriKind.size();
			int32 k = subdivK;
			size_t subTrisPerBase = (size_t)(k * k);
			size_t half = 3 * nBaseTris * subTrisPerBase;
			size_t total = half;
			float invK = 1.0f / (float)k;

			auto& cornerUVs = uvs;
			auto& cornerKinds = kinds;

			for (int32 pass = 0; pass < 2; pass++)
			{
				size_t cursor = pass == 0 ? 0 : half;
				for (size_t t = 0; t < nBaseTris; t++)
				{
					Vec2 uv0 = baseUVs[3 * t + 0];
					Vec2 uv1 = baseUVs[3 * t + 1];
					Vec2 uv2 = baseUVs[3 * t + 2];

					if (k == 1)
					{
						Vec2 v[3];
						const Vec2 triUV[3] = { uv0, pass == 0 ? uv1 : uv2, pass == 0 ? uv2 : uv1 };
						for (int32 j = 0; j < 3; j++)
						{
							v[j] = triUV[j];
						}
						for (int32 j = 0; j < 3; j++) { cornerUVs.push_back(v[j]); cornerKinds.push_back(baseTriKind[t]); }
						cursor += 3;
						continue;
					}

					for (int32 r = 0; r <= k; r++)
					{
						float vf = (float)r * invK;
						int32 rowBase = GridIndex(k, r, 0);
						int32 maxC = k - r;
						for (int32 c = 0; c <= maxC; c++)
						{
							float wf = (float)c * invK;
							float uf = 1.0f - vf - wf;
							gridUVScratch[(size_t)(rowBase + c)] = uv0 * uf + uv1 * vf + uv2 * wf;
						}
					}

					auto emitUVTri = [&](int32 gA, int32 gB, int32 gC)
					{
						Vec2 v[3];
						const Vec2 triUV[3] = {
							gridUVScratch[(size_t)gA],
							gridUVScratch[(size_t)(pass == 0 ? gB : gC)],
							gridUVScratch[(size_t)(pass == 0 ? gC : gB)]
						};
						for (int32 j = 0; j < 3; j++)
						{
							v[j] = triUV[j];
						}
						for (int32 j = 0; j < 3; j++) { cornerUVs.push_back(v[j]); cornerKinds.push_back(baseTriKind[t]); }
						cursor += 3;
					};

					for (int32 r = 0; r < k; r++)
					{
						int32 row0 = GridIndex(k, r, 0);
						int32 row1 = GridIndex(k, r + 1, 0);
						int32 cells = k - r;
						for (int32 c = 0; c < cells; c++)
						{
							emitUVTri(row0 + c, row1 + c, row0 + c + 1);
							if (c + 1 < cells)
							{
								emitUVTri(row0 + c + 1, row1 + c, row1 + c + 1);
							}
						}
					}
				}
			}

			// Tucked: the spare triangles, front then back, each taking the UVs of the triangle it belongs to, clipped as that triangle is, by bind-pose height
			if (clipSpares && cornerUVs.size() == 2 * total)
			{
				std::vector<Vec2> spareUVs;
				std::vector<uint8> spareKinds;
				for (int32 pass = 0; pass < 2; pass++)
				{
					for (size_t tri = 0; tri < total / 3; tri++)
					{
						size_t src = (pass == 0 ? 0 : total) + 3 * tri;
						const Vec2 uv[3] = { cornerUVs[src], cornerUVs[src + 1], cornerUVs[src + 2] };
						// The front winding decides the clip; the back face lists its corners in the opposite order
						float h[3] = { 0, 0, 0 };
						Vec2 uvFront[3];
						for (int32 j = 0; j < 3; j++)
						{
							int32 f = pass == 0 ? j : (j == 0 ? 0 : 3 - j);
							h[j] = drawBindHeights[3 * tri + f];
							uvFront[j] = cornerUVs[3 * tri + f];
						}
						Vec2 poly[4];
						int32 nPoly = 0;
						int32 above = 0;
						for (int32 j = 0; j < 3; j++) if (h[j] >= tuckCutoff) above++;
						if (above == 1 || above == 2)
						{
							for (int32 i = 0; i < 3; i++)
							{
								int32 j = (i + 1) % 3;
								bool inI = h[i] >= tuckCutoff;
								bool inJ = h[j] >= tuckCutoff;
								if (inI) poly[nPoly++] = uvFront[i];
								if (inI != inJ)
								{
									float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
									poly[nPoly++] = uvFront[i] + (uvFront[j] - uvFront[i]) * f;
								}
							}
						}
						Vec2 v[3];
						bool second = nPoly == 4;
						const Vec2 secondFront[3] = { poly[0], poly[2], poly[3] };
						for (int32 j = 0; j < 3; j++)
						{
							int32 f = pass == 0 ? j : (j == 0 ? 0 : 3 - j);
							v[j] = second ? secondFront[f] : uv[j];
						}
						uint8 kind = cornerKinds[src];
						for (int32 j = 0; j < 3; j++) { spareUVs.push_back(v[j]); spareKinds.push_back(kind); }
					}
				}
				cornerUVs.insert(cornerUVs.end(), spareUVs.begin(), spareUVs.end());
				cornerKinds.insert(cornerKinds.end(), spareKinds.begin(), spareKinds.end());
			}

			// The shirt casts shadows, as the body did under it: the body triangles it covers are collapsed, so without this their shadow is lost

		}


		// ---- Skin link debug draw: a thin rod from each cloth particle to the body point it took its skin weights from, in the doll's model space ----

		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> bodyBindPositions;
		std::vector<Tailor::GarmentSkinWeights> bodyBindWeights;
		std::vector<Maths::Triangulation::IndexTriangle> bodyTriangles;
		std::vector<Vec3> skinnedBodyPositions;
		std::vector<Maths::Physics::ParticleTriangle> clothTriangles;
		std::vector<uint8> pinnedFlags;
		std::vector<int32> trianglePanels;
		std::vector<Tailor::ShirtSeamEdge> seamEdges;
		std::vector<Tailor::TailorCapsule> tailorCapsules;
		Vec3 bodyForward{ 1, 0, 0 };
		Vec3 bodyUp{ 0, 0, 1 };

		// Layering with the trousers
		std::vector<Vec3> trouserBind;
		float trouserWaistHeight = 0;
		bool layerTucked = false;
		bool hideBelowWaist = false;
		std::vector<Vec3> layeredBind;

		// Skins the body vertices the links use from the doll's live pose, into skinnedBodyPositions
		void SkinBodyVertices(Dolls::Skinning::ISkeletonPose& pose)
		{
			size_t n = bodyBindPositions.size();
			// Skin each body vertex from its own bones, through GetSkinMatrix, which is what the palette holds for a bone
			skinnedBodyPositions.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				const auto& bw = bodyBindWeights[i];
				Vec3 p{ 0, 0, 0 };
				float sum = 0;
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

		static float EvalTaperedRadius(const float* radii, float t)
		{
			float u = clamp(t, 0.0f, 1.0f) * (float)(LEG_RADIUS_BINS - 1);
			int32 i0 = clamp((int32)floorf(u), 0, LEG_RADIUS_BINS - 1);
			int32 i1 = min(i0 + 1, LEG_RADIUS_BINS - 1);
			float frac = u - (float)i0;
			return radii[i0] + (radii[i1] - radii[i0]) * frac;
		}

		void BuildLegColliders(
			const DollApparelSource& doll,
			const Tailor::TailorMeasurements& measurements,
			cr_vec3 up,
			const std::vector<Vec3>& colliderVerts,
			const std::vector<Maths::Triangulation::IndexTriangle>& colliderTris,
			const std::vector<uint32>& bodyRegions)
		{
			legColliders.clear();
			if (!doll.body || !doll.pose || !doll.capsules || doll.capsuleCount <= 0) return;

			auto bones = doll.body->GetBoneArray();
			auto* pose = doll.pose;

			// Mark each collider vertex with the region masks of the triangles using it
			std::vector<uint32> vertRegions(colliderVerts.size(), 0);
			for (size_t ti = 0; ti < colliderTris.size(); ti++)
			{
				uint32 rMask = bodyRegions[ti];
				const auto& tri = colliderTris[ti];
				if (tri.a >= 0 && (size_t)tri.a < vertRegions.size()) vertRegions[(size_t)tri.a] |= rMask;
				if (tri.b >= 0 && (size_t)tri.b < vertRegions.size()) vertRegions[(size_t)tri.b] |= rMask;
				if (tri.c >= 0 && (size_t)tri.c < vertRegions.size()) vertRegions[(size_t)tri.c] |= rMask;
			}

			for (int32 ci = 0; ci < doll.capsuleCount && ci < Dolls::Weapons::MAX_BODY_CAPSULES; ci++)
			{
				const auto& capSpec = doll.capsules[ci];
				Tailor::ETailorBodyPart part = ToTailorPart(capSpec.part);
				if (part != Tailor::ETailorBodyPart::Thigh && part != Tailor::ETailorBodyPart::Shin) continue;

				int32 fromIdx = FindBoneByName(bones, capSpec.from.c_str());
				int32 toIdx = FindBoneByName(bones, capSpec.to.c_str());
				if (fromIdx < 0 || toIdx < 0) continue;

				Vec3 a = pose->GetBindWorld(fromIdx).GetPosition() + capSpec.fromOffset;
				Vec3 b = pose->GetBindWorld(toIdx).GetPosition() + capSpec.toOffset;
				if (part == Tailor::ETailorBodyPart::Thigh && Dot(b, up) > Dot(a, up))
				{
					std::swap(a, b);
					std::swap(fromIdx, toIdx);
				}
				Vec3 ab = b - a;
				float lenSq = Dot(ab, ab);
				if (lenSq < 1.0e-6f) continue;

				Vec3 mid = (a + b) * 0.5f;
				float side = Dot(mid - measurements.torsoAxis, measurements.left);
				uint32 legMask = side >= 0.0f ? Tailor::BodyRegionMask::LeftLeg : Tailor::BodyRegionMask::RightLeg;

				float binMax[LEG_RADIUS_BINS] = {};
				float rejectDist = max(capSpec.radius * 1.85f, 0.14f);
				for (size_t vi = 0; vi < colliderVerts.size(); vi++)
				{
					if ((vertRegions[vi] & legMask) == 0) continue;
					const Vec3& v = colliderVerts[vi];
					float t = Dot(v - a, ab) / lenSq;
					if (t < -0.15f || t > 1.15f) continue;
					float tc = clamp(t, 0.0f, 1.0f);
					float d = Length(v - (a + ab * tc));
					if (d > rejectDist) continue;
					int32 bi = clamp((int32)floorf(tc * (float)(LEG_RADIUS_BINS - 1) + 0.5f), 0, LEG_RADIUS_BINS - 1);
					if (d > binMax[bi]) binMax[bi] = d;
				}

				TaperedLegCollider col;
				col.fromBone = fromIdx;
				col.toBone = toIdx;
				col.bindA = a;
				col.bindB = b;
				float minR = capSpec.radius * 0.55f;
				float maxR = capSpec.radius * 1.50f;
				for (int32 bi = 0; bi < LEG_RADIUS_BINS; bi++)
				{
					float fitted = binMax[bi] > 0.0f ? clamp(binMax[bi], minR, maxR) : capSpec.radius;
					col.radii[bi] = fitted + LEG_MESH_CLEARANCE;
				}
				col.isThigh = (part == Tailor::ETailorBodyPart::Thigh);
				legColliders.push_back(col);

				// For Shin capsules, also fit an ankle-to-forefoot collider rigid to the ankle bone so floor-length hems clear the instep and heel, including in heeled shoes
				if (part == Tailor::ETailorBodyPart::Shin)
				{
					bool bIsLower = Dot(b, up) <= Dot(a, up);
					int32 ankleBone = bIsLower ? toIdx : fromIdx;
					Vec3 anklePos = bIsLower ? b : a;

					Vec3 furthest = anklePos;
					float furthestSq = 0.0f;
					for (size_t vi = 0; vi < colliderVerts.size(); vi++)
					{
						if ((vertRegions[vi] & legMask) == 0) continue;
						const Vec3& v = colliderVerts[vi];
						if (Dot(v - anklePos, up) > 0.02f) continue;
						Vec3 dv = v - anklePos;
						float dSq = Dot(dv, dv);
						if (dSq < 0.28f * 0.28f && dSq > furthestSq)
						{
							furthestSq = dSq;
							furthest = v;
						}
					}

					if (furthestSq > 0.04f * 0.04f)
					{
						float footLen = sqrtf(furthestSq);
						Vec3 footDir = (furthest - anklePos) * (1.0f / footLen);
						Vec3 footEnd = anklePos + footDir * max(0.02f, footLen - 0.025f);
						Vec3 footAB = footEnd - anklePos;
						float footLenSq = Dot(footAB, footAB);

						float footBins[LEG_RADIUS_BINS] = {};
						for (size_t vi = 0; vi < colliderVerts.size(); vi++)
						{
							if ((vertRegions[vi] & legMask) == 0) continue;
							const Vec3& v = colliderVerts[vi];
							if (Dot(v - anklePos, up) > 0.03f) continue;
							float t = footLenSq > 1.0e-6f ? Dot(v - anklePos, footAB) / footLenSq : 0.0f;
							if (t < -0.25f || t > 1.25f) continue;
							float tc = clamp(t, 0.0f, 1.0f);
							float d = Length(v - (anklePos + footAB * tc));
							if (d > 0.12f) continue;
							int32 bi = clamp((int32)floorf(tc * (float)(LEG_RADIUS_BINS - 1) + 0.5f), 0, LEG_RADIUS_BINS - 1);
							if (d > footBins[bi]) footBins[bi] = d;
						}

						TaperedLegCollider footCol;
						footCol.fromBone = ankleBone;
						footCol.toBone = ankleBone;
						footCol.bindA = anklePos;
						footCol.bindB = footEnd;
						for (int32 bi = 0; bi < LEG_RADIUS_BINS; bi++)
						{
							float fitted = footBins[bi] > 0.0f ? clamp(footBins[bi], 0.025f, 0.075f) : 0.040f;
							footCol.radii[bi] = fitted + LEG_MESH_CLEARANCE;
						}
						legColliders.push_back(footCol);
					}
				}
			}
		}

		// Below the hip a long shirt takes the weights of the legs, so it opens round a stepping leg. A thigh swinging back or forwards also lifts the
		// cloth it carries: a point on the back of the thigh swings up as the thigh goes back, and one on the front swings up as it goes forwards.
		// The lifted hem is carried up past the cloth above it, which follows the pelvis, and the panel folds over outwards, showing its inside.
		// So no skirt particle is left higher, along the doll's up axis, than it would be if it followed the pelvis alone: the skirt keeps the
		// sideways and fore-and-aft motion of the legs, but hangs from the pelvis. The leg clearance afterwards still pushes it off the legs.
		void KeepSkirtFromRidingUp(Dolls::Skinning::ISkeletonPose& pose)
		{
			if (hideBelowWaist || pelvisBone < 0 || pelvisBone >= pose.BoneCount() || skirtParticleMask.size() != skinnedPositions.size()) return;

			const Matrix4x4 pelvisSkin = pose.GetSkinMatrix(pelvisBone);
			const bool layered = layeredBind.size() == bindPositions.size();
			for (size_t i = 0; i < skinnedPositions.size(); i++)
			{
				if (!skirtParticleMask[i]) continue;
				const Vec3 hanging = TransformPosition(pelvisSkin, layered ? layeredBind[i] : bindPositions[i]);
				if (skinnedPositions[i].z > hanging.z) skinnedPositions[i].z = hanging.z;
			}
		}

		void ResolveLegClearance(Dolls::Skinning::ISkeletonPose& pose)
		{
			if (hideBelowWaist || legColliders.empty() || skirtParticleMask.size() != skinnedPositions.size()) return;

			struct PosedLegCollider
			{
				Vec3 a{ 0, 0, 0 };
				Vec3 b{ 0, 0, 0 };
				Vec3 ab{ 0, 0, 0 };
				Vec3 axisDir{ 0, 0, 1 };
				float lenSq = 0.0f;
				Vec3 bbMin{ 0, 0, 0 };
				Vec3 bbMax{ 0, 0, 0 };
				float radii[LEG_RADIUS_BINS] = {};
				bool isThigh = false;
			};

			int32 boneCount = pose.BoneCount();
			PosedLegCollider posed[Dolls::Weapons::MAX_BODY_CAPSULES * 2];
			int32 posedCount = 0;
			for (const auto& col : legColliders)
			{
				if (posedCount >= (int32)(sizeof(posed) / sizeof(posed[0]))) break;
				if (col.fromBone < 0 || col.fromBone >= boneCount || col.toBone < 0 || col.toBone >= boneCount) continue;

				PosedLegCollider pc;
				pc.a = TransformPosition(pose.GetSkinMatrix(col.fromBone), col.bindA);
				pc.b = TransformPosition(pose.GetSkinMatrix(col.toBone), col.bindB);
				pc.ab = pc.b - pc.a;
				pc.lenSq = Dot(pc.ab, pc.ab);
				pc.axisDir = pc.lenSq > 1.0e-8f ? (pc.ab * (1.0f / sqrtf(pc.lenSq))) : Vec3{ 0, 0, 1 };
				float maxR = 0.0f;
				for (int32 bi = 0; bi < LEG_RADIUS_BINS; bi++)
				{
					pc.radii[bi] = col.radii[bi];
					if (col.radii[bi] > maxR) maxR = col.radii[bi];
				}
				pc.bbMin = Vec3{ min(pc.a.x, pc.b.x) - maxR, min(pc.a.y, pc.b.y) - maxR, min(pc.a.z, pc.b.z) - maxR };
				pc.bbMax = Vec3{ max(pc.a.x, pc.b.x) + maxR, max(pc.a.y, pc.b.y) + maxR, max(pc.a.z, pc.b.z) + maxR };
				pc.isThigh = col.isThigh;
				posed[posedCount++] = pc;
			}
			if (posedCount <= 0) return;

			auto computePushDir = [](cr_vec3 diff, float distSq, cr_vec3 outwardHint, cr_vec3 axisDir, float t) -> Vec3
			{
				Vec3 nPerp = (t > 0.01f && t < 0.99f) ? (outwardHint - axisDir * Dot(outwardHint, axisDir)) : outwardHint;
				float nPerpLenSq = Dot(nPerp, nPerp);
				if (distSq > 1.0e-8f)
				{
					Vec3 radialDir = diff * (1.0f / sqrtf(distSq));
					if (nPerpLenSq > 1.0e-6f && Dot(radialDir, nPerp) < -0.15f)
					{
						// Crossed past the leg centreline: push back out on the skirt's own outward side
						return nPerp * (1.0f / sqrtf(nPerpLenSq));
					}
					return radialDir;
				}
				if (nPerpLenSq > 1.0e-6f) return nPerp * (1.0f / sqrtf(nPerpLenSq));
				return Vec3{ 1, 0, 0 };
			};

			auto pushVertices = [&]() -> bool
			{
				bool moved = false;
				size_t nParticles = skinnedPositions.size();
				for (size_t i = 0; i < nParticles; i++)
				{
					if (!skirtParticleMask[i]) continue;
					Vec3 p = skinnedPositions[i];
					bool pMoved = false;
					for (int32 ci = 0; ci < posedCount; ci++)
					{
						const auto& pc = posed[ci];
						if (p.x < pc.bbMin.x || p.x > pc.bbMax.x || p.y < pc.bbMin.y || p.y > pc.bbMax.y || p.z < pc.bbMin.z || p.z > pc.bbMax.z) continue;
						float tRaw = pc.lenSq > 1.0e-8f ? Dot(p - pc.a, pc.ab) / pc.lenSq : 0.0f;
						if (pc.isThigh && tRaw <= 0.0f) continue; // Above the hip joint (pelvis zone): ignore the thigh's open top endcap
						float t = clamp(tRaw, 0.0f, 1.0f);
						Vec3 q = pc.a + pc.ab * t;
						float r = EvalTaperedRadius(pc.radii, t);
						Vec3 diff = p - q;
						float distSq = Dot(diff, diff);
						if (distSq >= r * r) continue;
						Vec3 pushDir = computePushDir(diff, distSq, skinnedNormals[i], pc.axisDir, t);
						Vec3 target = q + pushDir * r;
						float ramp = (pc.isThigh && tRaw < 0.15f) ? (tRaw / 0.15f) : 1.0f;
						p = p + (target - p) * ramp;
						pMoved = true;
					}
					if (pMoved)
					{
						skinnedPositions[i] = p;
						moved = true;
					}
				}
				return moved;
			};

			bool anyMoved = false;
			for (int32 iter = 0; iter < 2; iter++)
			{
				if (pushVertices()) anyMoved = true;

				// Edge-vs-capsule pass: prevents a stretched skirt edge between the forward and trailing legs from chord-cutting through a shin or thigh
				for (const auto& edge : skirtEdges)
				{
					Vec3 p0 = skinnedPositions[(size_t)edge.a];
					Vec3 p1 = skinnedPositions[(size_t)edge.b];
					for (int32 ci = 0; ci < posedCount; ci++)
					{
						const auto& pc = posed[ci];
						if (max(p0.x, p1.x) < pc.bbMin.x || min(p0.x, p1.x) > pc.bbMax.x) continue;
						if (max(p0.y, p1.y) < pc.bbMin.y || min(p0.y, p1.y) > pc.bbMax.y) continue;
						if (max(p0.z, p1.z) < pc.bbMin.z || min(p0.z, p1.z) > pc.bbMax.z) continue;

						Vec3 onEdge{ 0, 0, 0 };
						Vec3 onAxis{ 0, 0, 0 };
						Maths::Kinematics::GetClosestPointsOfSegments(p0, p1, pc.a, pc.b, onEdge, onAxis);
						float tEdge = pc.lenSq > 1.0e-8f ? Dot(onEdge - pc.a, pc.ab) / pc.lenSq : 0.0f;
						if (pc.isThigh && tEdge <= 0.0f) continue;
						float t = pc.lenSq > 1.0e-8f ? clamp(Dot(onAxis - pc.a, pc.ab) / pc.lenSq, 0.0f, 1.0f) : 0.0f;
						float r = EvalTaperedRadius(pc.radii, t);
						Vec3 diff = onEdge - onAxis;
						float distSq = Dot(diff, diff);
						if (distSq >= r * r) continue;

						Vec3 eVec = p1 - p0;
						float eLenSq = Dot(eVec, eVec);
						float s = eLenSq > 1.0e-8f ? clamp(Dot(onEdge - p0, eVec) / eLenSq, 0.0f, 1.0f) : 0.5f;
						Vec3 edgeHint = skinnedNormals[(size_t)edge.a] * (1.0f - s) + skinnedNormals[(size_t)edge.b] * s;
						Vec3 pushDir = computePushDir(diff, distSq, edgeHint, pc.axisDir, t);

						float currentAlong = Dot(diff, pushDir);
						float needed = r - currentAlong;
						if (pc.isThigh && tEdge < 0.15f) needed *= (tEdge / 0.15f);
						if (needed <= 0.0f) continue;

						// Both endpoints are skirt particles (filtered when skirtEdges is built), so denom >= 0.5 and per-vertex motion is capped to needed
						float w0 = 1.0f - s;
						float w1 = s;
						float denom = w0 * w0 + w1 * w1;
						float move0 = min(needed * (w0 / denom), needed);
						float move1 = min(needed * (w1 / denom), needed);
						skinnedPositions[(size_t)edge.a] = p0 + pushDir * move0;
						skinnedPositions[(size_t)edge.b] = p1 + pushDir * move1;
						p0 = skinnedPositions[(size_t)edge.a];
						p1 = skinnedPositions[(size_t)edge.b];
						anyMoved = true;
					}
				}
			}

			if (anyMoved)
			{
				pushVertices();

				// Recompute smooth vertex normals on the skirt so lighting and Phong subdivision match the pushed-out surface
				size_t nParticles = skinnedPositions.size();
				std::vector<Vec3> accum(nParticles, Vec3{ 0, 0, 0 });
				size_t nBaseTris = baseTriKind.size();
				for (size_t ti = 0; ti < nBaseTris; ti++)
				{
					int32 ia = baseCorners[3 * ti + 0];
					int32 ib = baseCorners[3 * ti + 1];
					int32 ic = baseCorners[3 * ti + 2];
					if (!skirtParticleMask[(size_t)ia] && !skirtParticleMask[(size_t)ib] && !skirtParticleMask[(size_t)ic]) continue;
					const Vec3& pa = skinnedPositions[(size_t)ia];
					const Vec3& pb = skinnedPositions[(size_t)ib];
					const Vec3& pc = skinnedPositions[(size_t)ic];
					Vec3 fn = Cross(pc - pa, pb - pa);
					Vec3 refN = skinnedNormals[(size_t)ia] + skinnedNormals[(size_t)ib] + skinnedNormals[(size_t)ic];
					if (Dot(fn, refN) < 0.0f) fn = fn * -1.0f;
					accum[(size_t)ia] = accum[(size_t)ia] + fn;
					accum[(size_t)ib] = accum[(size_t)ib] + fn;
					accum[(size_t)ic] = accum[(size_t)ic] + fn;
				}
				for (size_t i = 0; i < nParticles; i++)
				{
					if (!skirtParticleMask[i]) continue;
					skinnedNormals[i] = NormalizeOr(accum[i], skinnedNormals[i]);
				}
			}
		}

	public:

		// Works out the shirt as layered with the trousers, in the bind pose. Both are skinned from the body, so the layering holds as she moves
		void ApplyTrouserLayer()
		{
			layeredBind.clear();
			hideBelowWaist = false;
			if (trouserBind.empty() || bindPositions.empty()) return;
			LayerShirtWithTrousers(bindPositions.data(), (int32)bindPositions.size(), trouserBind.data(), (int32)trouserBind.size(), trouserWaistHeight, bodyUp, layerTucked, layeredBind);
			hideBelowWaist = layerTucked && !layeredBind.empty();
			tuckCutoff = trouserWaistHeight - 0.015f;
		}

		void LayerWithTrousers(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) override
		{
			bool beforeTucked = hideBelowWaist;
			float beforeCutoff = tuckCutoff;
			size_t beforeLayered = layeredBind.size();
			// The dresser layers the shirt every frame; only a change of the visible hem places the buttons again
			trouserBind.clear();
			if (trouserBindPositions && trouserCount > 0) trouserBind.assign(trouserBindPositions, trouserBindPositions + trouserCount);
			trouserWaistHeight = waistHeight;
			layerTucked = tucked;
			if (LengthSq(up) > 0.5f) bodyUp = up;
			ApplyTrouserLayer();
			if (beforeTucked != hideBelowWaist || beforeLayered != layeredBind.size() || (hideBelowWaist && fabsf(beforeCutoff - tuckCutoff) > 0.001f))
			{
				attachmentRevision = NextAttachmentRevision();
			}
		}

		void Free() override
		{
			delete this;
		}


		const uint8* CoveredBodyTriangles(OUT int32& count) const override { count = (int32)coveredBodyTriangles.size(); return coveredBodyTriangles.empty() ? nullptr : coveredBodyTriangles.data(); }

		// Marks the LOD 0 body triangles the settled shirt covers, so the stage can hide them while the shirt is shown opaque
		void ComputeBodyCoverage(const Dolls::Geometry::ISubModel& subModel, const Tailor::ITailoringBody& bindBody, const Tailor::TailorMeasurements& measurements)
		{
			coveredBodyTriangles.clear();
			if (subModel.GetLODCount() <= 0 || bindPositions.empty() || clothTriangles.empty()) return;
			auto& lod = subModel.Lod(0);
			auto vertices = lod.GetVertexArray();
			std::vector<Vec3> bodyVerts;
			bodyVerts.reserve(vertices.nElements);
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
			Tailor::ComputeCoveredBodyTriangles(bindPositions.data(), (int32)bindPositions.size(), clothTriangles.data(), (int32)clothTriangles.size(),
				bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data(), 0.020f, coveredBodyTriangles.data());
		}

		bool IsBuilt() const override { return isBuilt; }

		uint64 AttachmentRevision() const override { return attachmentRevision; }

		bool GetAttachmentSurface(OUT ShirtAttachment& surface) const override
		{
			surface = ShirtAttachment();
			if (!isBuilt || bindPositions.empty() || bindNormals.size() != bindPositions.size() || baseCorners.size() < 3 * baseTriKind.size()) return false;
			surface.revision = attachmentRevision;
			surface.bind = layeredBind.size() == bindPositions.size() ? layeredBind.data() : bindPositions.data();
			surface.bindNormals = bindNormals.data();
			surface.unlayeredBind = bindPositions.data();
			bool posed = hasPosed && skinnedPositions.size() == bindPositions.size() && skinnedNormals.size() == bindPositions.size();
			surface.current = posed ? skinnedPositions.data() : surface.bind;
			surface.currentNormals = posed ? skinnedNormals.data() : bindNormals.data();
			surface.particleCount = (int32)bindPositions.size();
			surface.corners = baseCorners.data();
			surface.kinds = baseTriKind.data();
			surface.triangleCount = (int32)baseTriKind.size();
			surface.curved = subdivK > 1;
			if (boningPattern != EShirtBoning::None && normalGroupCount > 0 && cornerNormalGroup.size() == 3 * baseTriKind.size()
				&& particleSeamProfile.size() == bindPositions.size() && boningSeamDepth > 0.0f)
			{
				surface.seamProfile = particleSeamProfile.data();
				surface.seamDepth = boningSeamDepth;
			}
			surface.tucked = hideBelowWaist;
			surface.tuckCutoff = tuckCutoff;
			surface.faceOffset = FACE_OFFSET;
			surface.up = NormalizeOr(bodyUp, Vec3{ 0, 0, 1 });
			return true;
		}

		void Clear() override
		{
			attachmentRevision = NextAttachmentRevision();
			isBuilt = false;
			bindPositions.clear();
			bindNormals.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinPalette.clear();
			skinnedPositions.clear();
			skinnedNormals.clear();
			baseCorners.clear();
			samplePlanK = -1;
			baseUVs.clear();
			baseTriKind.clear();
			baseEdgeCount = 0;
			subdivK = 1;
			actualMeshPoints = 0;
			drawPositions.clear();
			drawNormals.clear();
			phongSamples.clear();
			phongControlPoints.clear();
			debugLinks.clear();
			bodyBindPositions.clear();
			bodyBindWeights.clear();
			bodyTriangles.clear();
			skinnedBodyPositions.clear();
			clothTriangles.clear();
			coveredBodyTriangles.clear();
			pinnedFlags.clear();
			trianglePanels.clear();
			seamEdges.clear();
			tailorCapsules.clear();
			legColliders.clear();
			skirtParticleMask.clear();
			skirtEdges.clear();
			boningSeamEdgePairs.clear();
			particleOnBoningSeam.clear();
			cornerNormalGroup.clear();
			normalGroupParticle.clear();
			normalGroupCount = 0;
			hasPosed = false;
		}

		void Build(const DollApparelSource& doll, const ShirtSettings& shirtSettings) override
		{
			Clear();
			if (!doll.body)
			{
				Throw(0, "ISkinnedShirtGeometry::Build: the shirt cannot be made because the doll has no body sub model. Give DollApparelSource::body the doll's body");
			}
			if (!doll.pose)
			{
				Throw(0, "ISkinnedShirtGeometry::Build: the shirt cannot be made because the body %s has no pose. Give DollApparelSource::pose the pose the body is bound to", doll.body->Name());
			}
			meshDensityExp = clamp(shirtSettings.meshDensityExp, 0, 6);

			auto* subModel = doll.body;
			auto* pose = doll.pose;

			try
			{
				ApparelProfileScope shirtBuildScope(EApparelProfileSlot::GenShirt);
				ApparelProfilePhase shirtPhase;
				auto bones = subModel->GetBoneArray();
				BindDollTailoring bindBody;
				for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
				{
					auto& c = doll.capsules[i];
					int32 from = FindBoneByName(bones, c.from.c_str());
					int32 to = FindBoneByName(bones, c.to.c_str());
					if (from < 0 || to < 0)
					{
						Throw(0, "The shirt of the body %s: (BodyCapsule (Name %s) ...): her skeleton has no bone %s. Correct the capsule's bones in the doll file", subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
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
					Throw(0, "The shirt of the body %s: her doll file has no Torso capsule to measure. Add a (BodyCapsule ...) of part Torso to the doll file", subModel->Name());
				}
				if (!measurements.hasArms)
				{
					Throw(0, "The shirt of the body %s: her doll file has no UpperArm capsules on both sides, so the shirt has no arms to put sleeves on. Add a (BodyCapsule ...) of part UpperArm for each arm to the doll file", subModel->Name());
				}

				// Build collider mesh + per-vertex body skin weights in bind model space
				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);
				int32 bodyTriangleCount = (int32)colliderTris.size();

				// The caller leaves out appendages that are not skin, such as hair
				for (int32 i = 0; doll.appendages && i < doll.appendageCount; i++)
				{
					auto* appendageModel = doll.appendages[i];
					if (!appendageModel) continue;

					auto appendageBones = appendageModel->GetBoneArray();
					std::vector<int32> boneMap(appendageBones.nElements, -1);
					if (!boneMap.empty())
					{
						Dolls::IK::MapBonesByName(bones, appendageBones, boneMap.data(), (int32)boneMap.size());
					}
					AppendSkinnedCollider(*appendageModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}

				// Surfaces of a appendage inside her body, such as the inside of her neck, would hide particles inside her from the collider: drop them
				if (bodyTriangleCount > 0 && (int32)colliderTris.size() > bodyTriangleCount)
				{
					int32 kept = Tailor::RemoveAppendageTrianglesInsideBody(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyTriangleCount);
					colliderTris.resize((size_t)kept);
				}

				if (colliderTris.empty())
				{
					Throw(0, "The shirt of the body %s: the body has no triangles to settle the shirt against. Give the body's finest LOD a mesh with triangles", subModel->Name());
				}

				shirtPhase.Next(EApparelProfileSlot::GenShirtCollider);
				// Draft and settle the shirt in bind model space
				AutoFree<Graphics::IClothTesselatorSupervisor> tessSupervisor = Graphics::CreateClothTesselator();
				auto& tess = *tessSupervisor;
				Tailor::ShirtStyle style;
				style.fit = shirtSettings.fit;
				style.lengthBelowWaist = shirtSettings.lengthBelowWaist;
				style.sleeveLength = shirtSettings.sleeveLength;
				style.upperArmTaper = shirtSettings.upperArmTaper;
				style.wristTaper = shirtSettings.wristTaper;
				style.cuffHeight = shirtSettings.cuffHeight;
				style.collarStyle = shirtSettings.collar;
				style.princessSeams = shirtSettings.boning == EShirtBoning::Princess;
				style.frontStyle = shirtSettings.front;
				cuffHeight = shirtSettings.cuffHeight;
				tailor->DraftShirt(measurements, style, tess);

				int32 tessTriCount = tess.TriangleCount();
				std::vector<Vec2> cornerUVs(3 * (size_t)tessTriCount);
				auto* vt = tess.VertexTriangles();
				auto* tessVerts = tess.Vertices();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					const int32 c[3] = { vt[t].a, vt[t].b, vt[t].c };
					for (int32 k = 0; k < 3; k++)
					{
						cornerUVs[3 * (size_t)t + k] = tessVerts[c[k]].pattern * (1.0f / SHIRT_UV_METRES);
					}
				}

				shirtPhase.Next(EApparelProfileSlot::GenShirtDraft);
				Time::ticks drapeSetupStart = Time::TickCount();

				AutoFree<Tailor::IClothPhysicsSupervisor> physics(Tailor::CreateClothPhysics());
				physics->SetGPUSolver(gpuSolver);
				physics->LoadFromTesselator(tess);

				Tailor::ClothPhysicsSettings physSettings;
				physSettings.particleRadius = SHIRT_PARTICLE_RADIUS;
				physSettings.bendStiffness = 0.35f;
				physSettings.damping = 0.45f;
				physSettings.hasFloor = true;
				physSettings.floorHeight = 0.0f;
				physics->SetSettings(physSettings);

				// Apply boning stiffness band to the cloth solver before settle for every active boning pattern
				if (shirtSettings.boning != EShirtBoning::None && shirtSettings.boningStiffness > 0.0f)
				{
					Time::ticks boningBandStart = Time::TickCount();
					int32 preSeamCount = Tailor::ExtractShirtSeamEdges(tess, nullptr, 0);
					std::vector<Tailor::ShirtSeamEdge> preSeamEdges((size_t)max(preSeamCount, 0));
					if (preSeamCount > 0) Tailor::ExtractShirtSeamEdges(tess, preSeamEdges.data(), preSeamCount);

					std::vector<int32> preTessPanels((size_t)max(tessTriCount, 0), 0);
					Tailor::ExtractShirtTrianglePanels(tess, preTessPanels.data(), (int32)preTessPanels.size());

					auto* prePt = tess.ParticleTriangles();
					std::vector<int32> preCorners;
					std::vector<Vec2> preUVs;
					std::vector<uint8> preKinds;
					std::vector<int32> prePanels;
					preCorners.reserve((size_t)tessTriCount * 3);
					preUVs.reserve((size_t)tessTriCount * 3);
					preKinds.reserve((size_t)tessTriCount);
					prePanels.reserve((size_t)tessTriCount);
					for (int32 t = 0; t < tessTriCount; t++)
					{
						if (prePt[t].a == prePt[t].b || prePt[t].b == prePt[t].c || prePt[t].c == prePt[t].a) continue;
						Graphics::ID_CLOTH_PANEL panelId = tessVerts[vt[t].a].panel;
						cstr pName = tess.PanelName(panelId);
						uint8 kind = 0;
						if (Strings::EqI(pName, "Left Sleeve") || Strings::EqI(pName, "Right Sleeve")) kind = 1;
						else if (Strings::EndsWithI(pName, "Cuff")) kind = 2;
						else if (Strings::EqI(pName, "Collar")) kind = 4;
						preKinds.push_back(kind);
						prePanels.push_back(preTessPanels[(size_t)t]);
						preCorners.push_back(prePt[t].a);
						preCorners.push_back(prePt[t].c);
						preCorners.push_back(prePt[t].b);
						preUVs.push_back(cornerUVs[3 * (size_t)t + 0]);
						preUVs.push_back(cornerUVs[3 * (size_t)t + 2]);
						preUVs.push_back(cornerUVs[3 * (size_t)t + 1]);
					}

					std::vector<int32> preBoningEdges;
					CollectShirtBoningEdges(
						shirtSettings.boning,
						tess.ParticleCount(),
						preSeamEdges.empty() ? nullptr : preSeamEdges.data(),
						(int32)preSeamEdges.size(),
						preCorners.data(),
						preUVs.data(),
						preKinds.data(),
						prePanels.data(),
						(int32)preKinds.size(),
						SHIRT_UV_METRES,
						preBoningEdges);

					if (!preBoningEdges.empty())
					{
						physics->SetBoningBand(preBoningEdges.data(), (int32)(preBoningEdges.size() / 2), BONING_BAND_HALF_WIDTH, clamp(shirtSettings.boningStiffness, 0.0f, 1.0f));
					}
					AddApparelProfileTime(EApparelProfileSlot::GenShirtBoningBand, Time::TickCount() - boningBandStart);
					AddApparelProfileCount(EApparelProfileSlot::GenShirtBoningBand, (int32)(preBoningEdges.size() / 2));
				}

				Maths::Physics::GustingWind noWind;
				noWind.speed = 0.0f;
				physics->SetWind(noWind, false);

				Maths::Physics::ParticleCapsule colliders[MAX_GARMENT_COLLIDERS];
				int32 colliderCount = tailor->GetGarmentColliders(bindBody, measurements, colliders, MAX_GARMENT_COLLIDERS);
				for (int32 i = 0; i < colliderCount; i++) colliders[i].radius *= MESH_CAPSULE_BACKSTOP;
				physics->SetColliders(colliders, colliderCount);
				physics->SetColliderMesh(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), SHIRT_MESH_CLEARANCE);

				Time::ticks drapeSetupTotal = Time::TickCount() - drapeSetupStart;
				shirtPhase.Next(EApparelProfileSlot::GenShirtDrapeSetup);
				AddApparelProfileCount(EApparelProfileSlot::GenShirtDrapeSetup, (int32)colliderTris.size());
				Tailor::IClothPhysics::ColliderSetupTimings colTimings;
				physics->GetLastColliderSetupTimings(OUT colTimings);
				AddApparelProfileTime(EApparelProfileSlot::GenShirtDrapeWeldGrid, colTimings.weldAndGridTicks);
				AddApparelProfileCount(EApparelProfileSlot::GenShirtDrapeWeldGrid, colTimings.keptTriangles);
				EApparelProfileSlot sdfSlot = colTimings.sdfBuiltOnGpu ? EApparelProfileSlot::GenShirtDrapeSdfGpu : EApparelProfileSlot::GenShirtDrapeSdfCpu;
				AddApparelProfileTime(sdfSlot, colTimings.sdfBuildTicks);
				AddApparelProfileCount(sdfSlot, colTimings.sdfVoxels);
				if (colTimings.sdfUploadTicks > 0) AddApparelProfileTime(EApparelProfileSlot::GenShirtDrapeSdfUpload, colTimings.sdfUploadTicks);
				AddApparelProfileTime(EApparelProfileSlot::GenShirtDrapePinSnap, colTimings.pinSnapTicks);
				AddApparelProfileTime(EApparelProfileSlot::GenShirtDrapeArmholes, colTimings.armholeConformTicks);
				EApparelProfileSlot projSlot = colTimings.projectOutOnGpu ? EApparelProfileSlot::GenShirtDrapeProjectGpu : EApparelProfileSlot::GenShirtDrapeProjectCpu;
				AddApparelProfileTime(projSlot, colTimings.projectOutTicks);
				Time::ticks accountedTicks = colTimings.weldAndGridTicks + colTimings.sdfBuildTicks + colTimings.sdfUploadTicks + colTimings.pinSnapTicks + colTimings.armholeConformTicks + colTimings.projectOutTicks;
				AddApparelProfileTime(EApparelProfileSlot::GenShirtDrapeLoad, drapeSetupTotal > accountedTicks ? (drapeSetupTotal - accountedTicks) : 0);

				const bool usedGpuSettle = physics->IsUsingGPU();
				for (int32 frame = 0; frame < SETTLE_FRAMES; frame++)
				{
					physics->Advance(physSettings.stepSeconds);
				}
				physics->UpdateNormals();

				EApparelProfileSlot settleSlot = usedGpuSettle ? EApparelProfileSlot::GenShirtSettleGpu : EApparelProfileSlot::GenShirtSettleCpu;
				shirtPhase.Next(settleSlot);
				AddApparelProfileCount(settleSlot, SETTLE_FRAMES);

				int32 nParticles = physics->ParticleCount();
				int32 nTris = physics->TriangleCount();
				auto* particles = physics->Particles();
				auto* norms = physics->Normals();
				auto* physTris = physics->Triangles();

				bindPositions.resize((size_t)nParticles);
				bindNormals.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					bindPositions[(size_t)i] = particles[i].position;
					bindNormals[(size_t)i] = norms[i];
				}

				shirtPhase.Next(EApparelProfileSlot::GenShirtSettleReadback);
				AddApparelProfileCount(EApparelProfileSlot::GenShirtSettleReadback, nParticles);
				AddApparelProfileCount(EApparelProfileSlot::GenShirt, nParticles);
				// Transfer skinning weights from body + skin appendages onto settled shirt particles
				std::vector<Tailor::GarmentSkinWeights> rawWeights((size_t)nParticles);
				debugLinks.assign((size_t)nParticles, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferParams transferSettings;
				transferSettings.smoothingPasses = 2;
				transferSettings.smoothingFactor = 0.5f;
				// Region masks: bodice particles take weights from the torso, pelvis and legs (so a long shirt/dress follows the thighs and shins),
				// sleeve particles from their own arm only, and particles of the armhole seams, welded from a bodice and a sleeve, from either.
				// The smoothing passes then blend the weights across the seams
				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				// Compute hip height from the upper endpoints of the Thigh capsules (model-agnostic).
				// Above the hip joint, bodice particles take Torso|Pelvis weights only (preserving short-shirt behaviour);
				// below the hip joint, a long shirt/dress also takes LeftLeg|RightLeg weights.
				float hipHeightSum = 0.0f;
				int32 thighCount = 0;
				for (const auto& cap : bindBody.capsules)
				{
					if (cap.part != Tailor::ETailorBodyPart::Thigh) continue;
					hipHeightSum += max(Dot(cap.a, bindBody.up), Dot(cap.b, bindBody.up));
					thighCount++;
				}
				bool hasThighCapsules = thighCount > 0;
				float hipHeight = hasThighCapsules ? (hipHeightSum / (float)thighCount) : (measurements.waistHeight - 0.12f);

				const uint32 bodiceRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis;
				const uint32 skirtRegions = bodiceRegions | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
				const uint32 collarRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Head;
				const uint32 leftArm = Tailor::BodyRegionMask::LeftArm;
				const uint32 rightArm = Tailor::BodyRegionMask::RightArm;
				int32 panelCount = tess.PanelCount();
				std::vector<uint32> panelRegions((size_t)max(panelCount, 1), bodiceRegions);
				for (int32 p = 0; p < panelCount; p++)
				{
					cstr pName = tess.PanelName(Graphics::ID_CLOTH_PANEL(p));
					if (Strings::EqI(pName, "Left Sleeve") || Strings::EndsWithI(pName, "Left Cuff") || Strings::EndsWithI(pName, "Left Lip Cuff")) panelRegions[(size_t)p] = leftArm;
					else if (Strings::EqI(pName, "Right Sleeve") || Strings::EndsWithI(pName, "Right Cuff") || Strings::EndsWithI(pName, "Right Lip Cuff")) panelRegions[(size_t)p] = rightArm;
					else if (Strings::EqI(pName, "Collar")) panelRegions[(size_t)p] = collarRegions;
					else panelRegions[(size_t)p] = bodiceRegions;
				}
				std::vector<uint32> particleRegions((size_t)tess.ParticleCount(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, particleRegions.data());
				bool haveParticleRegions = (int32)particleRegions.size() == nParticles;
				if (haveParticleRegions && hasThighCapsules)
				{
					for (int32 pi = 0; pi < nParticles; pi++)
					{
						if (particleRegions[(size_t)pi] == bodiceRegions && Dot(bindPositions[(size_t)pi], bindBody.up) <= hipHeight)
						{
							particleRegions[(size_t)pi] = skirtRegions;
						}
					}
				}

				Tailor::TransferSkinWeights(
					bindPositions.data(),
					nParticles,
					physTris,
					nTris,
					colliderVerts.data(),
					colliderWeights.data(),
					(int32)colliderVerts.size(),
					colliderTris.data(),
					(int32)colliderTris.size(),
					transferSettings,
					rawWeights.data(),
					haveParticleRegions ? particleRegions.data() : nullptr,
					bodyRegions.data(),
					debugLinks.data());

				bodyBindPositions = colliderVerts;
				bodyBindWeights = colliderWeights;
				bodyTriangles = colliderTris;
				skinnedBodyPositions = colliderVerts;

				shirtPhase.Next(EApparelProfileSlot::GenShirtSkinWeights);
				// Store diagnostic metadata (seam edges, pin flags, panel per physics triangle, capsules)
				bindBody.GetBodyFrame(bodyForward, bodyUp);
				tailorCapsules.resize((size_t)bindBody.BodyCapsuleCount());
				for (int32 ci = 0; ci < bindBody.BodyCapsuleCount(); ci++) tailorCapsules[(size_t)ci] = bindBody.GetBodyCapsule(ci);
				clothTriangles.assign(physTris, physTris + nTris);
				pinnedFlags.assign((size_t)nParticles, 0);
				for (int32 pi = 0; pi < nParticles; pi++) pinnedFlags[(size_t)pi] = particles[pi].inverseMass <= 0.0f ? 1 : 0;
				int32 seamCount = Tailor::ExtractShirtSeamEdges(tess, nullptr, 0);
				seamEdges.resize((size_t)max(seamCount, 0));
				if (seamCount > 0) Tailor::ExtractShirtSeamEdges(tess, seamEdges.data(), seamCount);
				std::vector<int32> tessTriPanels((size_t)max(tess.TriangleCount(), 0), 0);
				Tailor::ExtractShirtTrianglePanels(tess, tessTriPanels.data(), (int32)tessTriPanels.size());
				trianglePanels.clear();
				trianglePanels.reserve((size_t)nTris);
				auto* tessPt = tess.ParticleTriangles();
				for (int32 ti = 0; ti < tess.TriangleCount(); ti++)
				{
					if (tessPt[ti].a == tessPt[ti].b || tessPt[ti].b == tessPt[ti].c || tessPt[ti].c == tessPt[ti].a) continue;
					trianglePanels.push_back(tessTriPanels[(size_t)ti]);
				}
				// A collar or lapel is worn over the bodice: lift any of its particles that settled into or behind the front or back bodice to 4 mm outside it
				if ((int32)trianglePanels.size() == nTris && shirtSettings.collar != EShirtCollar::None)
				{
					int32 frontLogical = (int32)Tailor::EShirtPanel::Front;
					int32 backLogical = (int32)Tailor::EShirtPanel::Back;
					int32 collarLogical = (int32)Tailor::EShirtPanel::Collar;
					Tailor::LiftCollarInFrontOfBodice(bindPositions.data(), nParticles, physTris, nTris, trianglePanels.data(), frontLogical, collarLogical, bindBody.forward, 0.004f, 0.030f);
					Tailor::LiftCollarInFrontOfBodice(bindPositions.data(), nParticles, physTris, nTris, trianglePanels.data(), backLogical, collarLogical, -bindBody.forward, 0.004f, 0.030f);
				}

				// Compact used bone indices into a small palette for fast per-frame LBS
				std::unordered_map<int32, int32> boneToPalette;
				paletteBones.clear();
				int32 bodyBoneCount = pose->BoneCount();
				skinWeights.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					Tailor::GarmentSkinWeights mapped = rawWeights[(size_t)i];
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
					skinWeights[(size_t)i] = mapped;
				}
				skinPalette.resize(paletteBones.size(), Matrix4x4::Identity());
				skinnedPositions.resize((size_t)nParticles);
				skinnedNormals.resize((size_t)nParticles);

				// Build front + back face corner tables matching kept triangles
				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}

				// Count unique undirected edges of the base cloth mesh for exact k x k vertex-count targeting
				std::vector<uint64> uniqueEdges;
				uniqueEdges.reserve(3 * (size_t)nTris);
				baseCorners.resize(3 * (size_t)nTris);
				samplePlanK = -1;
				baseUVs.resize(3 * (size_t)nTris);
				baseTriKind.assign((size_t)nTris, 0);
				for (int32 t = 0; t < nTris; t++)
				{
					auto& tri = physTris[t];
					int32 srcTri = kept[(size_t)t];
					Graphics::ID_CLOTH_PANEL panelId = tessVerts[vt[srcTri].a].panel;
					cstr pName = tess.PanelName(panelId);

					uint8 kind = 0;
					if (Strings::EqI(pName, "Left Sleeve") || Strings::EqI(pName, "Right Sleeve"))
					{
						kind = 1;
					}
					else if (Strings::EndsWithI(pName, "Cuff"))
					{
						float minY = 0.0f;
						for (int32 k = 0; k < 3; k++) minY = min(minY, cornerUVs[3 * (size_t)srcTri + k].y * SHIRT_UV_METRES);
						kind = minY < -cuffHeight - 0.0005f ? 3 : 2;
					}
					else if (Strings::EqI(pName, "Collar"))
					{
						float maxY = 0.0f;
						for (int32 k = 0; k < 3; k++) maxY = max(maxY, cornerUVs[3 * (size_t)srcTri + k].y * SHIRT_UV_METRES);
						kind = maxY < 0.019f ? 5 : 4;
					}
					baseTriKind[(size_t)t] = kind;

					const int32 front[3] = { tri.a, tri.c, tri.b };
					const int32 frontCorner[3] = { 0, 2, 1 };
					for (int32 k = 0; k < 3; k++)
					{
						baseCorners[3 * (size_t)t + k] = front[k];
						baseUVs[3 * (size_t)t + k] = cornerUVs[3 * (size_t)srcTri + frontCorner[k]];
						int32 ea = front[k];
						int32 eb = front[(k + 1) % 3];
						if (ea > eb) std::swap(ea, eb);
						uniqueEdges.push_back(((uint64)(uint32)ea << 32) | (uint64)(uint32)eb);
					}
				}
				std::sort(uniqueEdges.begin(), uniqueEdges.end());
				uniqueEdges.erase(std::unique(uniqueEdges.begin(), uniqueEdges.end()), uniqueEdges.end());
				baseEdgeCount = (int32)uniqueEdges.size();

				pelvisBone = -1;
				for (int32 ci = 0; doll.capsules && ci < doll.capsuleCount && ci < Dolls::Weapons::MAX_BODY_CAPSULES; ci++)
				{
					if (doll.capsules[ci].part == Dolls::Weapons::EBodyPart::Pelvis)
					{
						pelvisBone = FindBoneByName(subModel->GetBoneArray(), doll.capsules[ci].from.c_str());
						break;
					}
				}

				// Build tapered leg colliders and identify skirt particles/edges (bodice below the hip joint) for runtime leg clearance.
				// Short shirts whose hem stays above the hip joint have no skirt particles and are untouched at pose time.
				BuildLegColliders(doll, measurements, bindBody.up, colliderVerts, colliderTris, bodyRegions);
				skirtParticleMask.assign((size_t)nParticles, 0);
				if (hasThighCapsules)
				{
					for (int32 t = 0; t < nTris; t++)
					{
						if (baseTriKind[(size_t)t] != 0) continue;
						for (int32 k = 0; k < 3; k++)
						{
							int32 pi = baseCorners[3 * (size_t)t + k];
							if (Dot(bindPositions[(size_t)pi], bindBody.up) <= hipHeight)
							{
								skirtParticleMask[(size_t)pi] = 1;
							}
						}
					}
				}
				skirtEdges.clear();
				for (uint64 ek : uniqueEdges)
				{
					int32 ea = (int32)(uint32)(ek >> 32);
					int32 eb = (int32)(uint32)(ek & 0xFFFFFFFFull);
					if (skirtParticleMask[(size_t)ea] && skirtParticleMask[(size_t)eb])
					{
						skirtEdges.push_back(SkirtEdge{ ea, eb });
					}
				}

				boningPattern = shirtSettings.boning;
				boningSeamDepth = clamp(shirtSettings.seamDepth, 0.0f, BONING_MAX_SEAM_DEPTH);
				hasPosed = false;
				shirtPhase.Next(EApparelProfileSlot::GenShirtFinish);
				RebuildBoningTopology();
				ConfigureSubdivision();
				WriteDrawArrays(bindPositions.data(), bindNormals.data());
				WritePhongControlPoints(bindPositions.data(), bindNormals.data());

				builtClipSpares = clipSpares;
				layoutChanged = false;

				ComputeBodyCoverage(*subModel, bindBody, measurements);
				ApplyTrouserLayer();

				// The draw mesh stays in the bind pose: the caller builds its renderer mesh from it and poses the shirt afterwards
				isBuilt = true;
				shirtPhase.Next(EApparelProfileSlot::GenShirtDrawArrays);
			}
			catch (IException&)
			{
				// Leave nothing half built, and let the caller see why the shirt could not be made
				Clear();
				throw;
			}
		}

		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt) return;

			// Tucking or untucking changes whether the draw arrays carry the spare triangles, so the mesh is made again when that changes.
			// The draw arrays are written for the new layout in the bind pose, and the shirt is left unposed until the caller has made its mesh again
			if (builtClipSpares != hideBelowWaist)
			{
				ConfigureSubdivision();
				WriteDrawArrays(bindPositions.data(), bindNormals.data());
				WritePhongControlPoints(bindPositions.data(), bindNormals.data());
				layoutChanged = true;
				return;
			}

			if (paletteBones.empty()) return;

			pose.ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

			size_t nParticles = bindPositions.size();
			const Tailor::GarmentSkinWeights* swPtr = skinWeights.data();
			const Vec3* bpPtr = layeredBind.size() == nParticles ? layeredBind.data() : bindPositions.data();
			const Vec3* bnPtr = bindNormals.data();
			const Matrix4x4* palPtr = skinPalette.data();
			Vec3* outPos = skinnedPositions.data();
			Vec3* outNrm = skinnedNormals.data();
			constexpr float minLenSq = NORMALIZE_MIN_LENGTH * NORMALIZE_MIN_LENGTH;

			for (size_t i = 0; i < nParticles; i++)
			{
				const Tailor::GarmentSkinWeights& sw = swPtr[i];
				const Vec3 bp = bpPtr[i];
				const Vec3 bn = bnPtr[i];
				float px = 0.0f, py = 0.0f, pz = 0.0f;
				float nx = 0.0f, ny = 0.0f, nz = 0.0f;
				for (int32 k = 0; k < 4; k++)
				{
					float w = sw.weight[k];
					if (w <= 0.0f) continue;
					const Matrix4x4& m = palPtr[sw.bone[k]];
					px += (m.row0.x * bp.x + m.row0.y * bp.y + m.row0.z * bp.z + m.row0.w) * w;
					py += (m.row1.x * bp.x + m.row1.y * bp.y + m.row1.z * bp.z + m.row1.w) * w;
					pz += (m.row2.x * bp.x + m.row2.y * bp.y + m.row2.z * bp.z + m.row2.w) * w;
					nx += (m.row0.x * bn.x + m.row0.y * bn.y + m.row0.z * bn.z) * w;
					ny += (m.row1.x * bn.x + m.row1.y * bn.y + m.row1.z * bn.z) * w;
					nz += (m.row2.x * bn.x + m.row2.y * bn.y + m.row2.z * bn.z) * w;
				}
				outPos[i] = Vec3{ px, py, pz };
				float lenSq = nx * nx + ny * ny + nz * nz;
				if (lenSq > minLenSq && lenSq <= FLT_MAX)
				{
					float inv = 1.0f / sqrtf(lenSq);
					outNrm[i] = Vec3{ nx * inv, ny * inv, nz * inv };
				}
				else
				{
					outNrm[i] = bn;
				}
			}

			KeepSkirtFromRidingUp(pose);
			ResolveLegClearance(pose);
			hasPosed = true;
			// A second dresser update in the same frame, or a paused frame, leaves the particles where they were,
			// so the control-point upload (or CPU tessellation) is not repeated.
			if (drawnSkinnedValid && drawnSkinnedPositions.size() == skinnedPositions.size() && drawnSkinnedNormals.size() == skinnedNormals.size()
				&& memcmp(drawnSkinnedPositions.data(), skinnedPositions.data(), skinnedPositions.size() * sizeof(Vec3)) == 0
				&& memcmp(drawnSkinnedNormals.data(), skinnedNormals.data(), skinnedNormals.size() * sizeof(Vec3)) == 0)
			{
				return;
			}
			if (gpuPhongEnabled)
			{
				WritePhongControlPoints(skinnedPositions.data(), skinnedNormals.data());
			}
			else
			{
				WriteDrawArrays(skinnedPositions.data(), skinnedNormals.data());
			}
			drawnSkinnedPositions = skinnedPositions;
			drawnSkinnedNormals = skinnedNormals;
			drawnSkinnedValid = true;
		}

		// True when the draw mesh changed its layout since the renderer mesh was last built, as when tucking or untucking adds or removes the spare triangles
		bool NeedsMeshRebuild() const override { return builtClipSpares != hideBelowWaist || layoutChanged; }

		// The renderer mesh was made again from the current draw layout
		void MeshRebuilt() override
		{
			builtClipSpares = clipSpares;
			layoutChanged = false;
		}

		bool DrawMeshNeedsUpload() const override { return drawMeshNeedsUpload; }
		void DrawMeshUploaded() override { drawMeshNeedsUpload = false; }

		void SetGPUSolver(Graphics::IGPUClothSolver* solver) override { gpuSolver = solver; }

		void SetGpuPhongEnabled(bool enabled) override
		{
			if (gpuPhongEnabled == enabled) return;
			gpuPhongEnabled = enabled;
			drawnSkinnedValid = false;
			if (isBuilt)
			{
				const Vec3* pos = hasPosed && skinnedPositions.size() == bindPositions.size() ? skinnedPositions.data() : bindPositions.data();
				const Vec3* nrm = hasPosed && skinnedNormals.size() == bindNormals.size() ? skinnedNormals.data() : bindNormals.data();
				if (gpuPhongEnabled)
				{
					BuildPhongSamples();
					WritePhongControlPoints(pos, nrm);
				}
				else
				{
					WriteDrawArrays(pos, nrm);
				}
				layoutChanged = true;
			}
		}

		bool IsGpuPhongEnabled() const override { return gpuPhongEnabled; }

		void GetPhongSamples(OUT const ShirtPhongSample*& samples, OUT int32& count) const override
		{
			samples = phongSamples.empty() ? nullptr : phongSamples.data();
			count = (int32)phongSamples.size();
		}

		void GetPhongControlPoints(OUT const ShirtPhongControlPoint*& controlPoints, OUT int32& count) const override
		{
			controlPoints = phongControlPoints.empty() ? nullptr : phongControlPoints.data();
			count = (int32)phongControlPoints.size();
		}

		void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const override
		{
			positions = drawPositions.empty() ? nullptr : drawPositions.data();
			normals = drawNormals.empty() ? nullptr : drawNormals.data();
			count = (int32)drawPositions.size();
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

		bool GetClothData(OUT ShirtCloth& data) const override
		{
			data = ShirtCloth();
			if (!isBuilt || skinnedPositions.empty() || clothTriangles.empty()) return false;
			data.particles = skinnedPositions.data();
			data.particleCount = (int32)skinnedPositions.size();
			data.triangles = clothTriangles.data();
			data.triangleCount = (int32)clothTriangles.size();
			data.pinnedFlags = pinnedFlags.empty() ? nullptr : pinnedFlags.data();
			data.trianglePanels = trianglePanels.size() == clothTriangles.size() && !trianglePanels.empty() ? trianglePanels.data() : nullptr;
			data.seamEdges = seamEdges.empty() ? nullptr : seamEdges.data();
			data.seamEdgeCount = (int32)seamEdges.size();
			data.capsules = tailorCapsules.empty() ? nullptr : tailorCapsules.data();
			data.capsuleCount = (int32)tailorCapsules.size();
			data.bodyForward = bodyForward;
			data.bodyUp = bodyUp;
			return true;
		}

		void SetMeshDensityExp(int32 densityExp) override
		{
			int32 clamped = clamp(densityExp, 0, 6);
			if (meshDensityExp == clamped) return;
			meshDensityExp = clamped;
			if (!isBuilt || baseCorners.empty()) return;
			ConfigureSubdivision();
			const Vec3* pos = hasPosed && skinnedPositions.size() == bindPositions.size() ? skinnedPositions.data() : bindPositions.data();
			const Vec3* nrm = hasPosed && skinnedNormals.size() == bindNormals.size() ? skinnedNormals.data() : bindNormals.data();
			WriteDrawArrays(pos, nrm);
			if (gpuPhongEnabled) WritePhongControlPoints(pos, nrm);
		}

		void SetBoningPattern(EShirtBoning boning) override
		{
			if (boningPattern == boning) return;
			boningPattern = boning;
			if (!isBuilt || baseCorners.empty()) return;
			RebuildBoningTopology();
			const Vec3* pos = hasPosed && skinnedPositions.size() == bindPositions.size() ? skinnedPositions.data() : bindPositions.data();
			const Vec3* nrm = hasPosed && skinnedNormals.size() == bindNormals.size() ? skinnedNormals.data() : bindNormals.data();
			WriteDrawArrays(pos, nrm);
			if (gpuPhongEnabled)
			{
				BuildPhongSamples();
				WritePhongControlPoints(pos, nrm);
			}
		}

		void SetBoningSeamDepth(float depthMetres) override
		{
			float clamped = clamp(depthMetres, 0.0f, BONING_MAX_SEAM_DEPTH);
			if (fabsf(boningSeamDepth - clamped) <= 1.0e-5f) return;
			boningSeamDepth = clamped;
			if (!isBuilt || baseCorners.empty() || boningPattern == EShirtBoning::None) return;
			const Vec3* pos = hasPosed && skinnedPositions.size() == bindPositions.size() ? skinnedPositions.data() : bindPositions.data();
			const Vec3* nrm = hasPosed && skinnedNormals.size() == bindNormals.size() ? skinnedNormals.data() : bindNormals.data();
			WriteDrawArrays(pos, nrm);
			if (gpuPhongEnabled)
			{
				WritePhongControlPoints(pos, nrm);
			}
		}

		const int32* BoningSeamEdges(OUT int32& edgeCount) const override
		{
			edgeCount = (int32)(boningSeamEdgePairs.size() / 2);
			return boningSeamEdgePairs.empty() ? nullptr : boningSeamEdgePairs.data();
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

		bool TryGetPaintedTriangle(int32 triangleIndex, OUT RGBAb& outColour) const override
		{
			auto it = paintedTriangles.find(triangleIndex);
			if (it == paintedTriangles.end()) return false;
			outColour = it->second;
			return true;
		}

	};

	namespace ShirtWeave
	{
		int32 ChooseSubdivisionFactor(int32 baseVertices, int32 baseEdges, int32 baseTriangles, int32 densityExp, OUT int32& outActualPoints)
		{
			int32 exp = clamp(densityExp, 0, 6);
			int64 target = 10000LL << exp;
			int32 bestK = 1;
			int64 bestDiff = INT64_MAX;
			int64 bestCount = baseVertices;

			for (int32 k = 1; k <= 28; k++)
			{
				int64 km1 = (int64)(k - 1);
				int64 km2 = (int64)(k - 2);
				int64 count = (int64)baseVertices + (int64)baseEdges * km1 + (int64)baseTriangles * (km1 * km2) / 2;
				int64 diff = count >= target ? count - target : target - count;
				if (diff < bestDiff)
				{
					bestDiff = diff;
					bestK = k;
					bestCount = count;
				}
				if (count > target && diff > bestDiff) break;
			}

			outActualPoints = (int32)bestCount;
			return bestK;
		}

		Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w)
		{
			Vec3 pLin = p0 * u + p1 * v + p2 * w;
			Vec3 pi0 = pLin - n0 * Dot(pLin - p0, n0);
			Vec3 pi1 = pLin - n1 * Dot(pLin - p1, n1);
			Vec3 pi2 = pLin - n2 * Dot(pLin - p2, n2);
			Vec3 pCurved = pi0 * u + pi1 * v + pi2 * w;
			return pLin * (1.0f - 0.65f) + pCurved * 0.65f;
		}
	}

	cstr ShirtBoningName(EShirtBoning boning)
	{
		switch (boning)
		{
		case EShirtBoning::Seams:      return "Seams";
		case EShirtBoning::Princess:   return "Princess";
		case EShirtBoning::Horizontal: return "Horizontal";
		case EShirtBoning::Chevron:    return "Chevron";
		case EShirtBoning::Diamond:    return "Diamond";
		default:                       return "None";
		}
	}

	ISkinnedShirtGeometry* CreateSkinnedShirtGeometry()
	{
		return new SkinnedShirtGeometry();
	}

	// Layers a shirt with the trousers, in one space, for the skinned shirt and the shirt of the Cloth mode. shirtCorners gives the shirt's triangles as triples of particle indices.
	// Tucked: from 3.5 cm above the trouser waist down, the shirt is drawn in to 6 mm inside the trouser surface, and it is clipped 1.5 cm below the waist when drawn, Untucked: from 5 cm above the trouser waist down to the hem, vertices inside the trouser surface plus 9 mm are let out to it,
	// ramping in over those 5 cm. layered gets the moved shirt positions
	void LayerShirtWithTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered)
	{
		layered.clear();
		if (!shirt || shirtCount <= 0 || !trousers || trouserCount <= 0) return;
		Vec3 axisUp = NormalizeOr(up, Vec3{ 0, 0, 1 });
		Vec3 axis{ 0, 0, 0 };
		for (int32 i = 0; i < trouserCount; i++) axis = axis + trousers[i];
		axis = axis * (1.0f / (float)trouserCount);

		layered.assign(shirt, shirt + shirtCount);
		if (tucked)
		{
			// From 3.5 cm above the trouser waist down, draw the shirt in to 6 mm inside the trouser surface, ramping in fully by the waist,
			// so the tucked shirt stays inside the waistband. Where no trouser vertex is near, fall back to drawing it 8 mm in
			constexpr float TUCK_CLEARANCE = 0.006f;
			constexpr float TUCK_RAMP = 0.035f;
			for (auto& q : layered)
			{
				float h = Dot(q, axisUp);
				if (h > waistHeight + TUCK_RAMP) continue;
				Vec3 radial = q - axis;
				radial = radial - axisUp * Dot(radial, axisUp);
				float r = Length(radial);
				if (r < 1.0e-4f) continue;
				Vec3 dir = radial * (1.0f / r);
				// The trouser radius at this shirt height, in this direction: the rings just below and just above it,
				// interpolated. The widest vertex in a height window would be a wider ring below the fitted waistband,
				// and drawing the shirt in to 6 mm inside that wider ring leaves it outside the waistband.
				float trouserR = 0;
				for (int32 pass = 0; pass < 2 && trouserR <= 0; pass++)
				{
					float sideWindow = pass == 0 ? 0.035f : 0.07f;
					float belowH = -1.0e9f;
					float aboveH = 1.0e9f;
					for (int32 i = 0; i < trouserCount; i++)
					{
						const Vec3& tp = trousers[i];
						Vec3 tr = tp - axis;
						tr = tr - axisUp * Dot(tr, axisUp);
						float along = Dot(tr, dir);
						if (along <= 0) continue;
						Vec3 side = tr - dir * along;
						if (Length(side) > sideWindow) continue;
						float th = Dot(tp, axisUp);
						if (th <= h && th > belowH) belowH = th;
						if (th >= h && th < aboveH) aboveH = th;
					}
					if (belowH < -1.0e8f && aboveH > 1.0e8f) continue;

					constexpr float SAME_RING = 0.004f;
					float belowR = 0;
					float aboveR = 0;
					for (int32 i = 0; i < trouserCount; i++)
					{
						const Vec3& tp = trousers[i];
						Vec3 tr = tp - axis;
						tr = tr - axisUp * Dot(tr, axisUp);
						float along = Dot(tr, dir);
						if (along <= 0) continue;
						Vec3 side = tr - dir * along;
						if (Length(side) > sideWindow) continue;
						float th = Dot(tp, axisUp);
						if (belowH > -1.0e8f && fabsf(th - belowH) <= SAME_RING) belowR = max(belowR, along);
						if (aboveH < 1.0e8f && fabsf(th - aboveH) <= SAME_RING) aboveR = max(aboveR, along);
					}

					if (belowR > 0 && aboveR > 0 && aboveH > belowH + 1.0e-5f)
					{
						float f = clamp((h - belowH) / (aboveH - belowH), 0.0f, 1.0f);
						trouserR = belowR + (aboveR - belowR) * f;
					}
					else if (belowR > 0) trouserR = belowR;
					else trouserR = aboveR;
				}
				float want = trouserR > 0 ? max(0.0f, trouserR - TUCK_CLEARANCE) : r - 0.008f;
				if (r <= want) continue;
				float blend = clamp((waistHeight + TUCK_RAMP - h) / TUCK_RAMP, 0.0f, 1.0f);
				blend = blend * blend * (3.0f - 2.0f * blend);
				q = q - dir * ((r - want) * blend);
			}
			return;		}

		constexpr float CLEARANCE = 0.009f;
		constexpr float RAMP = 0.05f;
		for (auto& q : layered)
		{
			float h = Dot(q, axisUp);
			if (h > waistHeight + RAMP) continue;
			Vec3 radial = q - axis;
			radial = radial - axisUp * Dot(radial, axisUp);
			float r = Length(radial);
			if (r < 1.0e-4f) continue;
			Vec3 dir = radial * (1.0f / r);
			float trouserR = 0;
			for (int32 i = 0; i < trouserCount; i++)
			{
				const Vec3& tp = trousers[i];
				if (fabsf(Dot(tp, axisUp) - h) > 0.025f) continue;
				Vec3 tr = tp - axis;
				tr = tr - axisUp * Dot(tr, axisUp);
				float along = Dot(tr, dir);
				if (along <= 0) continue;
				Vec3 side = tr - dir * along;
				if (Length(side) > 0.035f) continue;
				trouserR = max(trouserR, along);
			}
			if (trouserR <= 0) continue;
			float want = trouserR + CLEARANCE;
			if (r >= want) continue;
			float blend = clamp((waistHeight + RAMP - h) / RAMP, 0.0f, 1.0f);
			blend = blend * blend * (3.0f - 2.0f * blend);
			q = q + dir * ((want - r) * blend);
		}
	}
}
