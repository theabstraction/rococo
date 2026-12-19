// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Garment diagnostics for rococo.tailor: seam/panel metadata extraction from IClothTesselator and
// spatial-grid surface evaluation (penetration, inverted/folded triangles, waist monotonicity, late-frame motion).
#include <rococo.tailor.h>
#include <vector>
#include <algorithm>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Graphics;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Maths::Triangulation;

namespace
{
	template<class T> T ClampVal(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

	bool IsValidIndexTri(const IndexTriangle& t, int32 vertexCount)
	{
		return t.a >= 0 && t.b >= 0 && t.c >= 0 && t.a < vertexCount && t.b < vertexCount && t.c < vertexCount;
	}

	uint64 EdgeKey(int32 u, int32 v)
	{
		int32 lo = u < v ? u : v;
		int32 hi = u < v ? v : u;
		return ((uint64)(uint32)lo << 32) | (uint64)(uint32)hi;
	}

	struct BodySurfaceGrid
	{
		Vec3 bMin{ FLT_MAX, FLT_MAX, FLT_MAX };
		Vec3 bMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
		float invCell = 1.0f;
		int32 nx = 1;
		int32 ny = 1;
		int32 nz = 1;
		float outwardSign = 1.0f;
		std::vector<int32> cellStart;
		std::vector<int32> cellTris;
		std::vector<Vec3> triNormals;
		std::vector<uint8> isBoundaryVertex;
		std::vector<int32> validTris;

		int32 CellOf(float v, float lo, int32 n) const
		{
			return ClampVal((int32)floorf((v - lo) * invCell), 0, n - 1);
		}

		int32 CellIndex(int32 x, int32 y, int32 z) const
		{
			return (z * ny + y) * nx + x;
		}

		bool Build(const Vec3* vertices, int32 vertexCount, const IndexTriangle* triangles, int32 triangleCount)
		{
			if (vertices == nullptr || triangles == nullptr || vertexCount <= 0 || triangleCount <= 0) return false;

			Vec3 centre{ 0, 0, 0 };
			int32 count = 0;
			validTris.reserve((size_t)triangleCount);
			for (int32 t = 0; t < triangleCount; t++)
			{
				const auto& tri = triangles[t];
				if (!IsValidIndexTri(tri, vertexCount)) continue;
				validTris.push_back(t);
				centre = centre + (vertices[tri.a] + vertices[tri.b] + vertices[tri.c]) * (1.0f / 3.0f);
				count++;
				const int32 idx[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					const Vec3& v = vertices[idx[k]];
					bMin = Vec3{ v.x < bMin.x ? v.x : bMin.x, v.y < bMin.y ? v.y : bMin.y, v.z < bMin.z ? v.z : bMin.z };
					bMax = Vec3{ v.x > bMax.x ? v.x : bMax.x, v.y > bMax.y ? v.y : bMax.y, v.z > bMax.z ? v.z : bMax.z };
				}
			}
			if (count == 0) return false;
			centre = centre * (1.0f / (float)count);

			double volume = 0.0;
			for (int32 t : validTris)
			{
				const auto& tri = triangles[t];
				Vec3 a = vertices[tri.a] - centre;
				volume += (double)Dot(a, Cross(vertices[tri.b] - vertices[tri.a], vertices[tri.c] - vertices[tri.a]));
			}
			outwardSign = volume < 0.0 ? -1.0f : 1.0f;

			triNormals.assign((size_t)triangleCount, Vec3{ 0, 0, 1 });
			for (int32 t : validTris)
			{
				const auto& tri = triangles[t];
				Vec3 n = Cross(vertices[tri.b] - vertices[tri.a], vertices[tri.c] - vertices[tri.a]) * outwardSign;
				float len = Length(n);
				if (len > 1.0e-12f) triNormals[(size_t)t] = n * (1.0f / len);
			}

			// Open boundary vertices (edges shared by only one triangle)
			std::vector<uint64> edges;
			edges.reserve(validTris.size() * 3);
			for (int32 t : validTris)
			{
				const auto& tri = triangles[t];
				const int32 c[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					edges.push_back(EdgeKey(c[k], c[(k + 1) % 3]));
				}
			}
			std::sort(edges.begin(), edges.end());
			isBoundaryVertex.assign((size_t)vertexCount, 0);
			for (size_t i = 0; i < edges.size(); )
			{
				size_t j = i + 1;
				while (j < edges.size() && edges[j] == edges[i]) j++;
				if (j - i == 1)
				{
					isBoundaryVertex[(size_t)(edges[i] >> 32)] = 1;
					isBoundaryVertex[(size_t)(edges[i] & 0xffffffffu)] = 1;
				}
				i = j;
			}

			Vec3 extent = bMax - bMin;
			float maxExt = extent.x > extent.y ? extent.x : extent.y;
			if (extent.z > maxExt) maxExt = extent.z;
			float cellSize = maxExt / 36.0f;
			if (cellSize < 0.02f) cellSize = 0.02f;
			invCell = 1.0f / cellSize;
			nx = ClampVal((int32)ceilf(extent.x * invCell) + 1, 1, 48);
			ny = ClampVal((int32)ceilf(extent.y * invCell) + 1, 1, 48);
			nz = ClampVal((int32)ceilf(extent.z * invCell) + 1, 1, 48);

			cellStart.assign((size_t)(nx * ny * nz) + 1, 0);
			auto forEachCell = [&](int32 t, auto&& fn)
			{
				const auto& tri = triangles[t];
				const Vec3& a = vertices[tri.a];
				const Vec3& b = vertices[tri.b];
				const Vec3& c = vertices[tri.c];
				float minX = a.x < b.x ? (a.x < c.x ? a.x : c.x) : (b.x < c.x ? b.x : c.x);
				float minY = a.y < b.y ? (a.y < c.y ? a.y : c.y) : (b.y < c.y ? b.y : c.y);
				float minZ = a.z < b.z ? (a.z < c.z ? a.z : c.z) : (b.z < c.z ? b.z : c.z);
				float maxX = a.x > b.x ? (a.x > c.x ? a.x : c.x) : (b.x > c.x ? b.x : c.x);
				float maxY = a.y > b.y ? (a.y > c.y ? a.y : c.y) : (b.y > c.y ? b.y : c.y);
				float maxZ = a.z > b.z ? (a.z > c.z ? a.z : c.z) : (b.z > c.z ? b.z : c.z);
				int32 x0 = CellOf(minX, bMin.x, nx);
				int32 y0 = CellOf(minY, bMin.y, ny);
				int32 z0 = CellOf(minZ, bMin.z, nz);
				int32 x1 = CellOf(maxX, bMin.x, nx);
				int32 y1 = CellOf(maxY, bMin.y, ny);
				int32 z1 = CellOf(maxZ, bMin.z, nz);
				for (int32 z = z0; z <= z1; z++)
					for (int32 y = y0; y <= y1; y++)
						for (int32 x = x0; x <= x1; x++)
							fn(CellIndex(x, y, z));
			};

			for (int32 t : validTris)
			{
				forEachCell(t, [&](int32 ci) { cellStart[(size_t)ci + 1]++; });
			}
			for (size_t i = 1; i < cellStart.size(); i++) cellStart[i] += cellStart[i - 1];
			cellTris.assign((size_t)cellStart.back(), 0);
			std::vector<int32> cursor = cellStart;
			for (int32 t : validTris)
			{
				forEachCell(t, [&](int32 ci) { cellTris[(size_t)cursor[(size_t)ci]++] = t; });
			}
			return true;
		}

		struct QueryResult
		{
			int32 nearestTri = -1;
			float signedDistance = 0.0f;
			Vec3 outwardNormal{ 0, 0, 1 };
			bool isOnOpenRim = false;
		};

		QueryResult Query(cr_vec3 p, const Vec3* vertices, const IndexTriangle* triangles, std::vector<uint32>& stamp, uint32& stampId) const
		{
			QueryResult res;
			int32 cx = CellOf(p.x, bMin.x, nx);
			int32 cy = CellOf(p.y, bMin.y, ny);
			int32 cz = CellOf(p.z, bMin.z, nz);

			float bestDistSq = FLT_MAX;
			int32 bestTri = -1;
			Vec3 bestQ{ 0, 0, 0 };
			Vec3 bestBary{ 1, 0, 0 };

			stampId++;
			if (stampId == 0)
			{
				std::fill(stamp.begin(), stamp.end(), 0u);
				stampId = 1;
			}

			for (int32 ring = 0; ring <= 4; ring++)
			{
				int32 x0 = ClampVal(cx - ring, 0, nx - 1);
				int32 x1 = ClampVal(cx + ring, 0, nx - 1);
				int32 y0 = ClampVal(cy - ring, 0, ny - 1);
				int32 y1 = ClampVal(cy + ring, 0, ny - 1);
				int32 z0 = ClampVal(cz - ring, 0, nz - 1);
				int32 z1 = ClampVal(cz + ring, 0, nz - 1);

				for (int32 z = z0; z <= z1; z++)
				{
					for (int32 y = y0; y <= y1; y++)
					{
						for (int32 x = x0; x <= x1; x++)
						{
							if (ring > 0 && x > cx - ring && x < cx + ring && y > cy - ring && y < cy + ring && z > cz - ring && z < cz + ring)
							{
								continue;
							}
							int32 ci = CellIndex(x, y, z);
							int32 start = cellStart[(size_t)ci];
							int32 end = cellStart[(size_t)ci + 1];
							for (int32 k = start; k < end; k++)
							{
								int32 t = cellTris[(size_t)k];
								if (stamp[(size_t)t] == stampId) continue;
								stamp[(size_t)t] = stampId;

								const auto& tri = triangles[t];
								Vec3 bary{ 0, 0, 0 };
								Vec3 q = GetClosestPointOnTriangle(p, vertices[tri.a], vertices[tri.b], vertices[tri.c], bary);
								float dSq = LengthSq(p - q);
								if (dSq < bestDistSq)
								{
									bestDistSq = dSq;
									bestTri = t;
									bestQ = q;
									bestBary = bary;
								}
							}
						}
					}
				}

				if (bestTri >= 0)
				{
					float minRingDist = (float)ring / invCell;
					if (bestDistSq <= minRingDist * minRingDist) break;
				}
			}

			// Fallback scan if point is far outside the grid
			if (bestTri < 0)
			{
				for (int32 t : validTris)
				{
					const auto& tri = triangles[t];
					Vec3 bary{ 0, 0, 0 };
					Vec3 q = GetClosestPointOnTriangle(p, vertices[tri.a], vertices[tri.b], vertices[tri.c], bary);
					float dSq = LengthSq(p - q);
					if (dSq < bestDistSq)
					{
						bestDistSq = dSq;
						bestTri = t;
						bestQ = q;
						bestBary = bary;
					}
				}
			}

			if (bestTri >= 0)
			{
				res.nearestTri = bestTri;
				res.outwardNormal = triNormals[(size_t)bestTri];
				Vec3 diff = p - bestQ;
				float dist = sqrtf(bestDistSq);
				float side = Dot(diff, res.outwardNormal);
				res.signedDistance = side < 0.0f ? -dist : dist;

				const auto& tri = triangles[bestTri];
				bool rimHit =
					(bestBary.x > 0.01f && isBoundaryVertex[(size_t)tri.a]) ||
					(bestBary.y > 0.01f && isBoundaryVertex[(size_t)tri.b]) ||
					(bestBary.z > 0.01f && isBoundaryVertex[(size_t)tri.c]);
				if (rimHit && (bestBary.x < 0.001f || bestBary.y < 0.001f || bestBary.z < 0.001f))
				{
					res.isOnOpenRim = true;
				}
			}
			return res;
		}
	};
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API cstr ShirtSeamKindName(EShirtSeamKind kind)
	{
		switch (kind)
		{
		case EShirtSeamKind::Neckline: return "neckline";
		case EShirtSeamKind::Shoulder: return "shoulder";
		case EShirtSeamKind::Armhole:  return "armhole";
		case EShirtSeamKind::Side:     return "side";
		case EShirtSeamKind::Underarm: return "underarm";
		case EShirtSeamKind::Hem:      return "hem";
		case EShirtSeamKind::Cuff:     return "cuff";
		default: return "unknown";
		}
	}

	ROCOCO_TAILOR_API cstr ShirtPanelName(EShirtPanel panel)
	{
		switch (panel)
		{
		case EShirtPanel::Front:       return "front";
		case EShirtPanel::Back:        return "back";
		case EShirtPanel::LeftSleeve:  return "left_sleeve";
		case EShirtPanel::RightSleeve: return "right_sleeve";
		case EShirtPanel::LeftCuff:    return "left_cuff";
		case EShirtPanel::RightCuff:   return "right_cuff";
		case EShirtPanel::Collar:      return "collar";
		default: return "unknown";
		}
	}

	ROCOCO_TAILOR_API int32 ExtractShirtSeamEdges(
		const Graphics::IClothTesselator& tesselator,
		OUT ShirtSeamEdge* outEdges,
		int32 capacity)
	{
		struct EdgeSpec
		{
			int32 panel;
			int32 edge;
			EShirtSeamKind kind;
		};

		// Matches ITailor::DraftShirt panel & edge numbering:
		// Bodice (Front=0, Back=1): 0 hem, 1/7 side, 2/6 armhole, 3/5 shoulder, 4 neckline
		// Sleeves (Left=2, Right=3): 0 cuff, 1/4 underarm, 2/3 sleeve cap (armhole)
		static const EdgeSpec specs[] =
		{
			{ (int32)EShirtPanel::Front, 4, EShirtSeamKind::Neckline },
			{ (int32)EShirtPanel::Back,  4, EShirtSeamKind::Neckline },
			{ (int32)EShirtPanel::Front, 3, EShirtSeamKind::Shoulder },
			{ (int32)EShirtPanel::Front, 5, EShirtSeamKind::Shoulder },
			{ (int32)EShirtPanel::Front, 2, EShirtSeamKind::Armhole },
			{ (int32)EShirtPanel::Front, 6, EShirtSeamKind::Armhole },
			{ (int32)EShirtPanel::Back,  2, EShirtSeamKind::Armhole },
			{ (int32)EShirtPanel::Back,  6, EShirtSeamKind::Armhole },
			{ (int32)EShirtPanel::Front, 1, EShirtSeamKind::Side },
			{ (int32)EShirtPanel::Front, 7, EShirtSeamKind::Side },
			{ (int32)EShirtPanel::LeftSleeve,  1, EShirtSeamKind::Underarm },
			{ (int32)EShirtPanel::RightSleeve, 1, EShirtSeamKind::Underarm },
			{ (int32)EShirtPanel::Front, 0, EShirtSeamKind::Hem },
			{ (int32)EShirtPanel::Back,  0, EShirtSeamKind::Hem },
			{ (int32)EShirtPanel::LeftSleeve,  0, EShirtSeamKind::Cuff },
			{ (int32)EShirtPanel::RightSleeve, 0, EShirtSeamKind::Cuff },
		};

		int32 panelCount = tesselator.PanelCount();
		std::vector<uint64> seen;
		seen.reserve(256);

		int32 total = 0;
		for (const auto& spec : specs)
		{
			if (spec.panel >= panelCount) continue;
			ID_CLOTH_PANEL pid(spec.panel);
			int32 prev = tesselator.GetEdgeParticle(pid, spec.edge, 0);
			if (prev < 0) continue;
			for (int32 k = 1; ; k++)
			{
				int32 curr = tesselator.GetEdgeParticle(pid, spec.edge, k);
				if (curr < 0) break;
				if (curr != prev)
				{
					uint64 key = EdgeKey(prev, curr);
					if (std::find(seen.begin(), seen.end(), key) == seen.end())
					{
						seen.push_back(key);
						if (outEdges != nullptr && total < capacity)
						{
							outEdges[total] = ShirtSeamEdge{ prev, curr, spec.kind, spec.panel };
						}
						total++;
					}
				}
				prev = curr;
			}
		}
		return total;
	}

	ROCOCO_TAILOR_API int32 ExtractShirtTrianglePanels(
		const Graphics::IClothTesselator& tesselator,
		OUT int32* outTrianglePanels,
		int32 capacity)
	{
		int32 triCount = tesselator.TriangleCount();
		if (outTrianglePanels == nullptr || capacity <= 0) return triCount;
		int32 vertCount = tesselator.VertexCount();
		const ClothVertex* verts = tesselator.Vertices();
		const ClothTriangle* vtris = tesselator.VertexTriangles();
		int32 n = triCount < capacity ? triCount : capacity;
		for (int32 t = 0; t < n; t++)
		{
			int32 va = vtris[t].a;
			outTrianglePanels[t] = (va >= 0 && va < vertCount) ? verts[va].panel.value : 0;
		}
		return n;
	}

	ROCOCO_TAILOR_API void EvaluateGarmentDiagnostics(
		const Vec3* clothPositions,
		int32 particleCount,
		const ParticleTriangle* clothTriangles,
		int32 triangleCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const uint8* pinnedFlags,
		const int32* trianglePanels,
		const Vec3* prevPositions,
		OUT GarmentDiagSummary& summary,
		OUT GarmentParticleDiag* outParticleDiags,
		OUT GarmentTriangleDiag* outTriangleDiags)
	{
		constexpr float INSIDE_TOLERANCE = 0.0015f; // 1.5 mm inside body surface

		summary = GarmentDiagSummary();
		summary.particleCount = particleCount;
		summary.triangleCount = triangleCount;
		if (clothPositions == nullptr || particleCount <= 0) return;

		// Build bodice particle mask for hemZ and waist monotonicity
		std::vector<uint8> isBodiceParticle((size_t)particleCount, 0);
		if (trianglePanels != nullptr && clothTriangles != nullptr && triangleCount > 0)
		{
			for (int32 t = 0; t < triangleCount; t++)
			{
				int32 p = trianglePanels[t];
				if (p == (int32)EShirtPanel::Front || p == (int32)EShirtPanel::Back)
				{
					const auto& tri = clothTriangles[t];
					if (tri.a >= 0 && tri.a < particleCount) isBodiceParticle[(size_t)tri.a] = 1;
					if (tri.b >= 0 && tri.b < particleCount) isBodiceParticle[(size_t)tri.b] = 1;
					if (tri.c >= 0 && tri.c < particleCount) isBodiceParticle[(size_t)tri.c] = 1;
				}
			}
		}
		else
		{
			std::fill(isBodiceParticle.begin(), isBodiceParticle.end(), (uint8)1);
		}

		float minBodiceZ = FLT_MAX;
		float maxAllZ = -FLT_MAX;
		Vec3 bodiceMean{ 0, 0, 0 };
		int32 bodiceCount = 0;

		for (int32 i = 0; i < particleCount; i++)
		{
			const Vec3& pos = clothPositions[i];
			if (pos.z > maxAllZ) maxAllZ = pos.z;
			if (isBodiceParticle[(size_t)i])
			{
				if (pos.z < minBodiceZ) minBodiceZ = pos.z;
				bodiceMean = bodiceMean + pos;
				bodiceCount++;
			}
			uint8 pinned = pinnedFlags != nullptr ? pinnedFlags[i] : 0;
			if (pinned) summary.pinnedCount++;
			if (prevPositions != nullptr && !pinned)
			{
				float disp = Length(pos - prevPositions[i]);
				if (disp > summary.lateFrameMaxMotion) summary.lateFrameMaxMotion = disp;
			}
		}
		summary.hemZ = bodiceCount > 0 ? minBodiceZ : 0.0f;
		summary.topZ = maxAllZ > -FLT_MAX ? maxAllZ : 0.0f;
		if (bodiceCount > 0) bodiceMean = bodiceMean * (1.0f / (float)bodiceCount);

		BodySurfaceGrid grid;
		bool hasBody = grid.Build(bodyVertices, bodyVertexCount, bodyTriangles, bodyTriangleCount);
		std::vector<uint32> stamp(hasBody ? (size_t)bodyTriangleCount : 0, 0u);
		uint32 stampId = 0;

		std::vector<GarmentParticleDiag> localPartDiag((size_t)particleCount);
		for (int32 i = 0; i < particleCount; i++)
		{
			auto& pd = localPartDiag[(size_t)i];
			pd.isPinned = pinnedFlags != nullptr ? pinnedFlags[i] : 0;
			if (hasBody)
			{
				auto q = grid.Query(clothPositions[i], bodyVertices, bodyTriangles, stamp, stampId);
				pd.nearestBodyTriangle = q.nearestTri;
				pd.signedDistance = (q.isOnOpenRim && q.signedDistance < 0.0f) ? -q.signedDistance : q.signedDistance;
				if (pd.signedDistance < -INSIDE_TOLERANCE)
				{
					pd.isInside = 1;
					pd.penetrationDepth = -pd.signedDistance;
					summary.insideParticleCount++;
					if (pd.penetrationDepth > summary.maxPenetrationDepth)
					{
						summary.maxPenetrationDepth = pd.penetrationDepth;
						summary.worstPenetrationParticle = i;
						summary.worstPenetrationPos = clothPositions[i];
					}
				}
			}
			if (outParticleDiags != nullptr) outParticleDiags[i] = pd;
		}

		// Per-triangle diagnostics + waist fold detection
		float waistFoldMinZ = FLT_MAX;
		float waistFoldMaxZ = -FLT_MAX;
		int32 waistFoldTris = 0;

		if (clothTriangles != nullptr && triangleCount > 0)
		{
			for (int32 t = 0; t < triangleCount; t++)
			{
				GarmentTriangleDiag td;
				const auto& tri = clothTriangles[t];
				if (tri.a < 0 || tri.a >= particleCount || tri.b < 0 || tri.b >= particleCount || tri.c < 0 || tri.c >= particleCount)
				{
					td.isDegenerate = 1;
					summary.degenerateTriangleCount++;
					if (outTriangleDiags != nullptr) outTriangleDiags[t] = td;
					continue;
				}

				const Vec3& pa = clothPositions[tri.a];
				const Vec3& pb = clothPositions[tri.b];
				const Vec3& pc = clothPositions[tri.c];
				Vec3 crossN = Cross(pb - pa, pc - pa);
				float twoArea = Length(crossN);
				td.area = 0.5f * twoArea;
				if (td.area < 1.0e-7f)
				{
					td.isDegenerate = 1;
					summary.degenerateTriangleCount++;
				}

				Vec3 cn = twoArea > 1.0e-12f ? crossN * (1.0f / twoArea) : Vec3{ 0, 0, 1 };
				Vec3 centroid = (pa + pb + pc) * (1.0f / 3.0f);

				bool centroidInside = false;
				if (hasBody)
				{
					auto q = grid.Query(centroid, bodyVertices, bodyTriangles, stamp, stampId);
					float csd = (q.isOnOpenRim && q.signedDistance < 0.0f) ? -q.signedDistance : q.signedDistance;
					centroidInside = (csd < -INSIDE_TOLERANCE);
					td.normalDotBody = Dot(cn, q.outwardNormal);
					if (!td.isDegenerate && td.normalDotBody < -0.25f)
					{
						td.isInverted = 1;
						summary.invertedTriangleCount++;
					}
				}

				if (localPartDiag[(size_t)tri.a].isInside ||
					localPartDiag[(size_t)tri.b].isInside ||
					localPartDiag[(size_t)tri.c].isInside ||
					centroidInside)
				{
					td.isPenetrating = 1;
					summary.penetratingTriangleCount++;
				}

				// Waist fold check: bodice triangles in the waist band [hemZ + 0.03, hemZ + 0.36] whose normal opposes the radial outward direction
				bool isBodiceTri = trianglePanels == nullptr || trianglePanels[t] == (int32)EShirtPanel::Front || trianglePanels[t] == (int32)EShirtPanel::Back;
				if (isBodiceTri && !td.isDegenerate && centroid.z >= summary.hemZ + 0.03f && centroid.z <= summary.hemZ + 0.36f)
				{
					Vec3 radial{ centroid.x - bodiceMean.x, centroid.y - bodiceMean.y, 0.0f };
					float rLen = Length(radial);
					if (rLen > 0.02f)
					{
						float rDot = Dot(cn, radial * (1.0f / rLen));
						if (rDot < -0.35f)
						{
							waistFoldTris++;
							if (centroid.z < waistFoldMinZ) waistFoldMinZ = centroid.z;
							if (centroid.z > waistFoldMaxZ) waistFoldMaxZ = centroid.z;
						}
					}
				}

				if (outTriangleDiags != nullptr) outTriangleDiags[t] = td;
			}
		}

		if (waistFoldTris >= 2 && waistFoldMaxZ > waistFoldMinZ)
		{
			summary.waistReversalMetres = waistFoldMaxZ - waistFoldMinZ;
			summary.isWaistMonotonic = (summary.waistReversalMetres <= 0.015f);
		}
		else
		{
			summary.waistReversalMetres = 0.0f;
			summary.isWaistMonotonic = true;
		}
	}
}
