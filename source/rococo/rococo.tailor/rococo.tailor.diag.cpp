// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Garment diagnostics for rococo.tailor: seam/panel metadata extraction from IClothTesselator and
// spatial-grid surface evaluation (penetration, inverted/folded triangles, waist monotonicity, late-frame motion).
#include <rococo.tailor.h>
#include <rococo.strings.h>
#include <vector>
#include <algorithm>
#include <unordered_map>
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
		case EShirtSeamKind::Hem:          return "hem";
		case EShirtSeamKind::Cuff:         return "cuff";
		case EShirtSeamKind::Princess:     return "princess";
		case EShirtSeamKind::FrontOpening: return "front_opening";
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

	static int32 ClassifyShirtPanelByName(cstr pName)
	{
		if (pName == nullptr) return (int32)EShirtPanel::Front;
		if (Strings::StartsWith(pName, "Front")) return (int32)EShirtPanel::Front;
		if (Strings::StartsWith(pName, "Back")) return (int32)EShirtPanel::Back;
		if (Strings::EqI(pName, "Left Sleeve")) return (int32)EShirtPanel::LeftSleeve;
		if (Strings::EqI(pName, "Right Sleeve")) return (int32)EShirtPanel::RightSleeve;
		if (Strings::EndsWithI(pName, "Left Cuff") || Strings::EndsWithI(pName, "Left Lip Cuff")) return (int32)EShirtPanel::LeftCuff;
		if (Strings::EndsWithI(pName, "Right Cuff") || Strings::EndsWithI(pName, "Right Lip Cuff")) return (int32)EShirtPanel::RightCuff;
		if (Strings::EqI(pName, "Collar")) return (int32)EShirtPanel::Collar;
		return (int32)EShirtPanel::Front;
	}

	ROCOCO_TAILOR_API int32 ExtractShirtSeamEdges(
		const Graphics::IClothTesselator& tesselator,
		OUT ShirtSeamEdge* outEdges,
		int32 capacity)
	{
		int32 panelCount = tesselator.PanelCount();
		std::vector<uint64> seen;
		seen.reserve(512);
		int32 total = 0;

		auto emitEdge = [&](ID_CLOTH_PANEL pid, int32 edge, EShirtSeamKind kind, int32 logicalPanel)
		{
			int32 prev = tesselator.GetEdgeParticle(pid, edge, 0);
			if (prev < 0) return;
			for (int32 k = 1; ; k++)
			{
				int32 curr = tesselator.GetEdgeParticle(pid, edge, k);
				if (curr < 0) break;
				if (curr != prev)
				{
					uint64 key = EdgeKey(prev, curr);
					if (std::find(seen.begin(), seen.end(), key) == seen.end())
					{
						seen.push_back(key);
						if (outEdges != nullptr && total < capacity)
						{
							outEdges[total] = ShirtSeamEdge{ prev, curr, kind, logicalPanel };
						}
						total++;
					}
				}
				prev = curr;
			}
		};

		for (int32 p = 0; p < panelCount; p++)
		{
			ID_CLOTH_PANEL pid(p);
			cstr name = tesselator.PanelName(pid);
			if (name == nullptr) continue;
			int32 logical = ClassifyShirtPanelByName(name);

			if (Strings::EqI(name, "Front Bodice") || Strings::EqI(name, "Front Centre"))
			{
				bool isPrincess = Strings::EqI(name, "Front Centre");
				int32 neckExtra = 0;
				if (tesselator.GetEdgeParticle(pid, 9, 0) >= 0) neckExtra = 2;
				else if (tesselator.GetEdgeParticle(pid, 8, 0) >= 0) neckExtra = 1;
				EShirtSeamKind outerKind = isPrincess ? EShirtSeamKind::Princess : EShirtSeamKind::Side;

				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, outerKind, logical);
				emitEdge(pid, 2, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 3, EShirtSeamKind::Shoulder, logical);
				for (int32 ne = 4; ne <= 4 + neckExtra; ne++) emitEdge(pid, ne, EShirtSeamKind::Neckline, logical);
				emitEdge(pid, 5 + neckExtra, EShirtSeamKind::Shoulder, logical);
				emitEdge(pid, 6 + neckExtra, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 7 + neckExtra, outerKind, logical);
			}
			else if (Strings::EqI(name, "Back Bodice") || Strings::EqI(name, "Back Centre"))
			{
				bool isPrincess = Strings::EqI(name, "Back Centre");
				EShirtSeamKind outerKind = isPrincess ? EShirtSeamKind::Princess : EShirtSeamKind::Side;
				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, outerKind, logical);
				emitEdge(pid, 2, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 3, EShirtSeamKind::Shoulder, logical);
				emitEdge(pid, 4, EShirtSeamKind::Neckline, logical);
				emitEdge(pid, 5, EShirtSeamKind::Shoulder, logical);
				emitEdge(pid, 6, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 7, outerKind, logical);
			}
			else if (Strings::EqI(name, "Front Left Bodice") || Strings::EqI(name, "Front Left Centre"))
			{
				EShirtSeamKind outerKind = Strings::EqI(name, "Front Left Centre") ? EShirtSeamKind::Princess : EShirtSeamKind::Side;
				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, outerKind, logical);
				emitEdge(pid, 2, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 3, EShirtSeamKind::Shoulder, logical);
				emitEdge(pid, 4, EShirtSeamKind::Neckline, logical);
				emitEdge(pid, 5, EShirtSeamKind::FrontOpening, logical);
			}
			else if (Strings::EqI(name, "Front Right Bodice") || Strings::EqI(name, "Front Right Centre"))
			{
				EShirtSeamKind outerKind = Strings::EqI(name, "Front Right Centre") ? EShirtSeamKind::Princess : EShirtSeamKind::Side;
				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, EShirtSeamKind::FrontOpening, logical);
				emitEdge(pid, 2, EShirtSeamKind::Neckline, logical);
				emitEdge(pid, 3, EShirtSeamKind::Shoulder, logical);
				emitEdge(pid, 4, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 5, outerKind, logical);
			}
			else if (Strings::EqI(name, "Front Left Side") || Strings::EqI(name, "Back Right Side"))
			{
				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, EShirtSeamKind::Side, logical);
				emitEdge(pid, 2, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 3, EShirtSeamKind::Princess, logical);
			}
			else if (Strings::EqI(name, "Front Right Side") || Strings::EqI(name, "Back Left Side"))
			{
				emitEdge(pid, 0, EShirtSeamKind::Hem, logical);
				emitEdge(pid, 1, EShirtSeamKind::Princess, logical);
				emitEdge(pid, 2, EShirtSeamKind::Armhole, logical);
				emitEdge(pid, 3, EShirtSeamKind::Side, logical);
			}
			else if (Strings::EqI(name, "Left Sleeve") || Strings::EqI(name, "Right Sleeve"))
			{
				emitEdge(pid, 0, EShirtSeamKind::Cuff, logical);
				emitEdge(pid, 1, EShirtSeamKind::Underarm, logical);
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
		int32 panelCount = tesselator.PanelCount();
		std::vector<int32> panelMap((size_t)max(panelCount, 1), 0);
		for (int32 p = 0; p < panelCount; p++)
		{
			panelMap[(size_t)p] = ClassifyShirtPanelByName(tesselator.PanelName(ID_CLOTH_PANEL(p)));
		}
		int32 vertCount = tesselator.VertexCount();
		const ClothVertex* verts = tesselator.Vertices();
		const ClothTriangle* vtris = tesselator.VertexTriangles();
		int32 n = triCount < capacity ? triCount : capacity;
		for (int32 t = 0; t < n; t++)
		{
			int32 va = vtris[t].a;
			int32 rawPanel = (va >= 0 && va < vertCount) ? verts[va].panel.value : 0;
			outTrianglePanels[t] = (rawPanel >= 0 && rawPanel < panelCount) ? panelMap[(size_t)rawPanel] : 0;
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
		OUT GarmentDiagnosticsSummary& summary,
		OUT GarmentParticleDiag* outParticleDiags,
		OUT GarmentTriangleDiag* outTriangleDiags)
	{
		constexpr float INSIDE_TOLERANCE = 0.0015f; // 1.5 mm inside body surface

		summary = GarmentDiagnosticsSummary();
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

namespace Rococo::Tailor
{
	// A collar or lapel is worn on top of the bodice, but the cloth solver has no cloth-to-cloth collision, so a settled collar or lapel can sink into or through the front bodice,
	// where it shows as a strip z-fighting with, or poking through, the chest. Each collar particle within reach of the front bodice is moved out along the bodice's outward normal
	// (the normal of the nearest front triangle, turned to face the body's forward) until it is at least clearance in front of it. Particles further than maxReach from the front
	// bodice, such as the back of the collar, are left alone
	ROCOCO_TAILOR_API int32 LiftCollarInFrontOfBodice(
		Vec3* positions,
		int32 particleCount,
		const Maths::Physics::ParticleTriangle* triangles,
		int32 triangleCount,
		const int32* trianglePanels,
		int32 frontPanel,
		int32 collarPanel,
		Vec3 forward,
		float clearance,
		float maxReach)
	{
		if (!positions || !triangles || !trianglePanels || particleCount <= 0 || triangleCount <= 0 || frontPanel < 0 || collarPanel < 0) return 0;

		std::vector<uint8> isCollar((size_t)particleCount, 0);
		std::vector<uint8> isBodice((size_t)particleCount, 0);
		int32 collarCount = 0;
		int32 frontCount = 0;
		for (int32 t = 0; t < triangleCount; t++)
		{
			const auto& tri = triangles[t];
			if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= particleCount || tri.b >= particleCount || tri.c >= particleCount) continue;
			if (trianglePanels[t] == frontPanel)
			{
				frontCount++;
				// A collar or lapel sewn to the front shares those particles with the front bodice: they are the shirt's edge, not collar or lapel lying on it
				isBodice[(size_t)tri.a] = 1;
				isBodice[(size_t)tri.b] = 1;
				isBodice[(size_t)tri.c] = 1;
			}
			if (trianglePanels[t] != collarPanel) continue;
			for (int32 k : { tri.a, tri.b, tri.c })
			{
				if (!isCollar[(size_t)k]) { isCollar[(size_t)k] = 1; collarCount++; }
			}
		}
		if (collarCount == 0 || frontCount == 0) return 0;

		Vec3 fwd = NormalizeOr(forward, Vec3{ 0, 1, 0 });
		int32 moved = 0;
		for (int32 i = 0; i < particleCount; i++)
		{
			if (!isCollar[(size_t)i] || isBodice[(size_t)i]) continue;
			Vec3 p = positions[i];
			float bestSq = maxReach * maxReach;
			Vec3 bestQ{ 0, 0, 0 };
			Vec3 bestN{ 0, 0, 0 };
			bool found = false;
			for (int32 t = 0; t < triangleCount; t++)
			{
				if (trianglePanels[t] != frontPanel) continue;
				const auto& tri = triangles[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= particleCount || tri.b >= particleCount || tri.c >= particleCount) continue;
				Vec3 a = positions[tri.a];
				Vec3 b = positions[tri.b];
				Vec3 c = positions[tri.c];
				Vec3 w{ 0, 0, 0 };
				Vec3 q = Maths::Physics::GetClosestPointOnTriangle(p, a, b, c, OUT w);
				float dSq = LengthSq(p - q);
				if (dSq >= bestSq) continue;
				Vec3 n = Cross(b - a, c - a);
				if (LengthSq(n) < 1.0e-14f) continue;
				bestSq = dSq;
				bestQ = q;
				bestN = Normalize(n);
				found = true;
			}
			if (!found) continue;
			if (Dot(bestN, fwd) < 0.0f) bestN = -bestN;
			float depth = Dot(p - bestQ, bestN);
			if (depth >= clearance) continue;
			positions[i] = p + bestN * (clearance - depth);
			moved++;
		}
		return moved;
	}
}

namespace
{
	// A uniform grid of triangle or point indices over an axis aligned box, for neighbour queries
	struct CoverGrid
	{
		Vec3 lo{ 0, 0, 0 };
		float cell = 0.02f;
		int32 nx = 1;
		int32 ny = 1;
		int32 nz = 1;
		std::vector<int32> start; // nx*ny*nz + 1 offsets into items
		std::vector<int32> items;

		int32 Coord(float v, float o, int32 n) const
		{
			int32 c = (int32)floorf((v - o) / cell);
			return c < 0 ? 0 : (c >= n ? n - 1 : c);
		}

		int32 Index(int32 x, int32 y, int32 z) const { return (z * ny + y) * nx + x; }

		void Build(Vec3 bMin, Vec3 bMax, float cellSize, const std::vector<Vec3>& mins, const std::vector<Vec3>& maxs)
		{
			cell = cellSize > 1.0e-4f ? cellSize : 1.0e-4f;
			lo = bMin;
			auto count = [&](float a, float b) { int32 n = (int32)floorf((b - a) / cell) + 1; return n < 1 ? 1 : (n > 256 ? 256 : n); };
			nx = count(bMin.x, bMax.x);
			ny = count(bMin.y, bMax.y);
			nz = count(bMin.z, bMax.z);
			// Keep the cell size consistent with a capped count
			float span = max(bMax.x - bMin.x, max(bMax.y - bMin.y, bMax.z - bMin.z));
			if (span / cell > 255.0f) cell = span / 255.0f;

			int32 cells = nx * ny * nz;
			std::vector<int32> counts((size_t)cells + 1, 0);
			auto each = [&](size_t i, auto&& fn)
			{
				int32 x0 = Coord(mins[i].x, lo.x, nx), x1 = Coord(maxs[i].x, lo.x, nx);
				int32 y0 = Coord(mins[i].y, lo.y, ny), y1 = Coord(maxs[i].y, lo.y, ny);
				int32 z0 = Coord(mins[i].z, lo.z, nz), z1 = Coord(maxs[i].z, lo.z, nz);
				for (int32 z = z0; z <= z1; z++) for (int32 y = y0; y <= y1; y++) for (int32 x = x0; x <= x1; x++) fn(Index(x, y, z));
			};
			for (size_t i = 0; i < mins.size(); i++) each(i, [&](int32 c) { counts[(size_t)c + 1]++; });
			for (int32 c = 0; c < cells; c++) counts[(size_t)c + 1] += counts[(size_t)c];
			start = counts;
			items.assign((size_t)counts[(size_t)cells], 0);
			std::vector<int32> fill(start.begin(), start.end() - 1);
			for (size_t i = 0; i < mins.size(); i++) each(i, [&](int32 c) { items[(size_t)fill[(size_t)c]++] = (int32)i; });
		}
	};


	// Conservative overlap tests. A cell is skipped only when the query cannot touch it, expanded by a small margin, so the triangles tested are the same as the box scan.
	bool SegmentHitsCell(Vec3 o, Vec3 e, Vec3 cmin, Vec3 cmax)
	{
		const float pad = 1.0e-5f;
		cmin = cmin - Vec3{ pad, pad, pad };
		cmax = cmax + Vec3{ pad, pad, pad };
		Vec3 d = e - o;
		float t0 = 0.0f, t1 = 1.0f;
		const float* ov = &o.x;
		const float* dv = &d.x;
		const float* mn = &cmin.x;
		const float* mx = &cmax.x;
		for (int32 a = 0; a < 3; a++)
		{
			if (fabsf(dv[a]) < 1.0e-12f)
			{
				if (ov[a] < mn[a] || ov[a] > mx[a]) return false;
			}
			else
			{
				float inv = 1.0f / dv[a];
				float ta = (mn[a] - ov[a]) * inv;
				float tb = (mx[a] - ov[a]) * inv;
				if (ta > tb) { float s = ta; ta = tb; tb = s; }
				if (ta > t0) t0 = ta;
				if (tb < t1) t1 = tb;
				if (t0 > t1) return false;
			}
		}
		return true;
	}

	float BoxDistanceSq(Vec3 p, Vec3 cmin, Vec3 cmax)
	{
		float dx = p.x < cmin.x ? cmin.x - p.x : (p.x > cmax.x ? p.x - cmax.x : 0.0f);
		float dy = p.y < cmin.y ? cmin.y - p.y : (p.y > cmax.y ? p.y - cmax.y : 0.0f);
		float dz = p.z < cmin.z ? cmin.z - p.z : (p.z > cmax.z ? p.z - cmax.z : 0.0f);
		return dx * dx + dy * dy + dz * dz;
	}

	Vec3 CellMin(const CoverGrid& g, int32 x, int32 y, int32 z)
	{
		return Vec3{ g.lo.x + (float)x * g.cell, g.lo.y + (float)y * g.cell, g.lo.z + (float)z * g.cell };
	}

	Vec3 CellMax(const CoverGrid& g, int32 x, int32 y, int32 z)
	{
		return Vec3{ g.lo.x + (float)(x + 1) * g.cell, g.lo.y + (float)(y + 1) * g.cell, g.lo.z + (float)(z + 1) * g.cell };
	}

	bool RayHitsTriangle(Vec3 o, Vec3 d, Vec3 a, Vec3 b, Vec3 c, float tMin, float tMax)
	{
		Vec3 e1 = b - a;
		Vec3 e2 = c - a;
		Vec3 pv = Cross(d, e2);
		float det = Dot(e1, pv);
		if (fabsf(det) < 1.0e-12f) return false;
		float inv = 1.0f / det;
		Vec3 tv = o - a;
		float u = Dot(tv, pv) * inv;
		if (u < -1.0e-5f || u > 1.0f + 1.0e-5f) return false;
		Vec3 qv = Cross(tv, e1);
		float v = Dot(d, qv) * inv;
		if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f) return false;
		float t = Dot(e2, qv) * inv;
		return t >= tMin && t <= tMax;
	}
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API void ComputeCoveredBodyTriangles(
		const Vec3* clothVertices,
		int32 clothVertexCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 clothTriangleCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const uint32* bodyTriangleRegions,
		float boundaryMargin,
		OUT uint8* outBodyTriangleCovered,
		uint32 allowedRegionMask)
	{
		if (!outBodyTriangleCovered || bodyTriangleCount <= 0) return;
		for (int32 t = 0; t < bodyTriangleCount; t++) outBodyTriangleCovered[t] = 0;
		if (!clothVertices || !clothTriangles || !bodyVertices || !bodyTriangles || clothVertexCount <= 0 || clothTriangleCount <= 0 || bodyVertexCount <= 0) return;

		constexpr float RAY_BACK = 0.015f;
		constexpr float RAY_FRONT = 0.080f;
		constexpr float NEAR_CLOTH = 0.030f;

		auto validCloth = [&](const Maths::Physics::ParticleTriangle& t)
		{
			return t.a >= 0 && t.b >= 0 && t.c >= 0 && t.a < clothVertexCount && t.b < clothVertexCount && t.c < clothVertexCount && t.a != t.b && t.b != t.c && t.c != t.a;
		};
		auto validBody = [&](const Maths::Triangulation::IndexTriangle& t)
		{
			return t.a >= 0 && t.b >= 0 && t.c >= 0 && t.a < bodyVertexCount && t.b < bodyVertexCount && t.c < bodyVertexCount;
		};

				// Open boundary edges, those used by one triangle only. Sorted keys, not a hash map: the same boundary vertices, without per-edge node allocations in Debug
		std::vector<uint64> edgeKeys;
		edgeKeys.reserve((size_t)clothTriangleCount * 3);
		auto key = [](int32 u, int32 v) { int32 lo = u < v ? u : v, hi = u < v ? v : u; return ((uint64)(uint32)lo << 32) | (uint64)(uint32)hi; };
		for (int32 t = 0; t < clothTriangleCount; t++)
		{
			const auto& tri = clothTriangles[t];
			if (!validCloth(tri)) continue;
			edgeKeys.push_back(key(tri.a, tri.b));
			edgeKeys.push_back(key(tri.b, tri.c));
			edgeKeys.push_back(key(tri.c, tri.a));
		}
		std::sort(edgeKeys.begin(), edgeKeys.end());
		std::vector<uint8> isBoundary((size_t)clothVertexCount, 0);
		uint8* isBoundaryPtr = isBoundary.data();
		const uint64* edgeKeyPtr = edgeKeys.data();
		size_t edgeKeyCount = edgeKeys.size();
		for (size_t i = 0; i < edgeKeyCount; )
		{
			size_t j = i + 1;
			while (j < edgeKeyCount && edgeKeyPtr[j] == edgeKeyPtr[i]) j++;
			if (j - i == 1)
			{
				isBoundaryPtr[(size_t)(uint32)(edgeKeyPtr[i] >> 32)] = 1;
				isBoundaryPtr[(size_t)(uint32)(edgeKeyPtr[i] & 0xFFFFFFFFull)] = 1;
			}
			i = j;
		}

		// Outward side of the body from the volume its triangles enclose
		double volume = 0.0;
		Vec3 bMin{ FLT_MAX, FLT_MAX, FLT_MAX }, bMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
		for (int32 t = 0; t < bodyTriangleCount; t++)
		{
			const auto& tri = bodyTriangles[t];
			if (!validBody(tri)) continue;
			Vec3 a = bodyVertices[tri.a], b = bodyVertices[tri.b], c = bodyVertices[tri.c];
			volume += (double)Dot(a, Cross(b, c));
			for (Vec3 q : { a, b, c })
			{
				bMin = Vec3{ min(bMin.x, q.x), min(bMin.y, q.y), min(bMin.z, q.z) };
				bMax = Vec3{ max(bMax.x, q.x), max(bMax.y, q.y), max(bMax.z, q.z) };
			}
		}
		float outwardSign = volume < 0.0 ? -1.0f : 1.0f;

		// Grids over the body box, grown by the ray reach
		float grow = RAY_FRONT + NEAR_CLOTH;
		Vec3 gMin = bMin - Vec3{ grow, grow, grow }, gMax = bMax + Vec3{ grow, grow, grow };
		std::vector<Vec3> triMin, triMax;
		std::vector<int32> triIds;
		for (int32 t = 0; t < clothTriangleCount; t++)
		{
			const auto& tri = clothTriangles[t];
			if (!validCloth(tri)) continue;
			Vec3 a = clothVertices[tri.a], b = clothVertices[tri.b], c = clothVertices[tri.c];
			triMin.push_back(Vec3{ min(a.x, min(b.x, c.x)), min(a.y, min(b.y, c.y)), min(a.z, min(b.z, c.z)) });
			triMax.push_back(Vec3{ max(a.x, max(b.x, c.x)), max(a.y, max(b.y, c.y)), max(a.z, max(b.z, c.z)) });
			triIds.push_back(t);
		}
		CoverGrid clothGrid;
		clothGrid.Build(gMin, gMax, 0.025f, triMin, triMax);

		std::vector<Vec3> bnd;
		for (int32 i = 0; i < clothVertexCount; i++) if (isBoundary[(size_t)i]) bnd.push_back(clothVertices[i]);
		std::vector<Vec3> bndBox = bnd;
		CoverGrid bndGrid;
		if (!bnd.empty()) bndGrid.Build(gMin, gMax, 0.025f, bndBox, bndBox);

		std::vector<int32> stamp((size_t)clothTriangleCount, -1);
		const int32* clothStart = clothGrid.start.data();
		const int32* clothItems = clothGrid.items.data();
		const int32* clothTriIds = triIds.data();
		const int32* bndStart = bnd.empty() ? nullptr : bndGrid.start.data();
		const int32* bndItems = bnd.empty() ? nullptr : bndGrid.items.data();
		const Vec3* bndPtr = bnd.data();
		int32* stampPtr = stamp.data();
		const Vec3* clothVerts = clothVertices;
		const Maths::Physics::ParticleTriangle* clothTris = clothTriangles;

		auto nearBoundary = [&](Vec3 p)
		{
			if (bnd.empty()) return false;
			float m = boundaryMargin;
			int32 x0 = bndGrid.Coord(p.x - m, bndGrid.lo.x, bndGrid.nx), x1 = bndGrid.Coord(p.x + m, bndGrid.lo.x, bndGrid.nx);
			int32 y0 = bndGrid.Coord(p.y - m, bndGrid.lo.y, bndGrid.ny), y1 = bndGrid.Coord(p.y + m, bndGrid.lo.y, bndGrid.ny);
			int32 z0 = bndGrid.Coord(p.z - m, bndGrid.lo.z, bndGrid.nz), z1 = bndGrid.Coord(p.z + m, bndGrid.lo.z, bndGrid.nz);
			for (int32 z = z0; z <= z1; z++) for (int32 y = y0; y <= y1; y++) for (int32 x = x0; x <= x1; x++)
			{
				int32 c = bndGrid.Index(x, y, z);
				if (x > 0 && y > 0 && z > 0 && x < bndGrid.nx - 1 && y < bndGrid.ny - 1 && z < bndGrid.nz - 1 && BoxDistanceSq(p, CellMin(bndGrid, x, y, z), CellMax(bndGrid, x, y, z)) > (m + 1.0e-5f) * (m + 1.0e-5f)) continue;
				for (int32 k = bndStart[c]; k < bndStart[c + 1]; k++)
				{
					if (LengthSq(bndPtr[bndItems[k]] - p) < m * m) return true;
				}
			}
			return false;
		};

		// Does the outward ray from q, from -RAY_BACK to +RAY_FRONT along n, hit a cloth triangle whose normal agrees with n?
		auto rayCovered = [&](Vec3 q, Vec3 n, int32 stampId)
		{
			Vec3 o = q - n * RAY_BACK;
			Vec3 e = q + n * RAY_FRONT;
			int32 x0 = clothGrid.Coord(min(o.x, e.x), clothGrid.lo.x, clothGrid.nx), x1 = clothGrid.Coord(max(o.x, e.x), clothGrid.lo.x, clothGrid.nx);
			int32 y0 = clothGrid.Coord(min(o.y, e.y), clothGrid.lo.y, clothGrid.ny), y1 = clothGrid.Coord(max(o.y, e.y), clothGrid.lo.y, clothGrid.ny);
			int32 z0 = clothGrid.Coord(min(o.z, e.z), clothGrid.lo.z, clothGrid.nz), z1 = clothGrid.Coord(max(o.z, e.z), clothGrid.lo.z, clothGrid.nz);
			for (int32 z = z0; z <= z1; z++) for (int32 y = y0; y <= y1; y++) for (int32 x = x0; x <= x1; x++)
			{
				int32 c = clothGrid.Index(x, y, z);
				if (x > 0 && y > 0 && z > 0 && x < clothGrid.nx - 1 && y < clothGrid.ny - 1 && z < clothGrid.nz - 1 && !SegmentHitsCell(o, e, CellMin(clothGrid, x, y, z), CellMax(clothGrid, x, y, z))) continue;
				for (int32 k = clothStart[c]; k < clothStart[c + 1]; k++)
				{
					int32 gi = clothItems[k];
					int32 t = clothTriIds[gi];
					if (stampPtr[t] == stampId) continue;
					stampPtr[t] = stampId;
					const auto& tri = clothTris[t];
					Vec3 a = clothVerts[tri.a], b = clothVerts[tri.b], d = clothVerts[tri.c];
					Vec3 cn = Cross(b - a, d - a);
					float len = sqrtf(LengthSq(cn));
					if (len < 1.0e-10f) continue;
					if (fabsf(Dot(cn, n)) / len <= 0.25f) continue;
					if (RayHitsTriangle(o, n, a, b, d, 0.0f, RAY_BACK + RAY_FRONT)) return true;
				}
			}
			return false;
		};

		auto nearCloth = [&](Vec3 q)
		{
			int32 x0 = clothGrid.Coord(q.x - NEAR_CLOTH, clothGrid.lo.x, clothGrid.nx), x1 = clothGrid.Coord(q.x + NEAR_CLOTH, clothGrid.lo.x, clothGrid.nx);
			int32 y0 = clothGrid.Coord(q.y - NEAR_CLOTH, clothGrid.lo.y, clothGrid.ny), y1 = clothGrid.Coord(q.y + NEAR_CLOTH, clothGrid.lo.y, clothGrid.ny);
			int32 z0 = clothGrid.Coord(q.z - NEAR_CLOTH, clothGrid.lo.z, clothGrid.nz), z1 = clothGrid.Coord(q.z + NEAR_CLOTH, clothGrid.lo.z, clothGrid.nz);
			for (int32 z = z0; z <= z1; z++) for (int32 y = y0; y <= y1; y++) for (int32 x = x0; x <= x1; x++)
			{
				int32 c = clothGrid.Index(x, y, z);
				if (x > 0 && y > 0 && z > 0 && x < clothGrid.nx - 1 && y < clothGrid.ny - 1 && z < clothGrid.nz - 1 && BoxDistanceSq(q, CellMin(clothGrid, x, y, z), CellMax(clothGrid, x, y, z)) > (NEAR_CLOTH + 1.0e-5f) * (NEAR_CLOTH + 1.0e-5f)) continue;
				for (int32 k = clothStart[c]; k < clothStart[c + 1]; k++)
				{
					const auto& tri = clothTris[clothTriIds[clothItems[k]]];
					Vec3 w{ 0, 0, 0 };
					Vec3 cp = Maths::Physics::GetClosestPointOnTriangle(q, clothVerts[tri.a], clothVerts[tri.b], clothVerts[tri.c], OUT w);
					if (LengthSq(cp - q) < NEAR_CLOTH * NEAR_CLOTH) return true;
				}
			}
			return false;
		};

		int32 stampId = 0;
		for (int32 t = 0; t < bodyTriangleCount; t++)
		{
			const auto& tri = bodyTriangles[t];
			if (!validBody(tri)) continue;
			// A shirt covers the torso, pelvis and arms only: never hide the head or the legs, or a triangle of no known region
			if (bodyTriangleRegions && (bodyTriangleRegions[t] & ~allowedRegionMask)) continue;
			if (!bodyTriangleRegions) continue;
			Vec3 a = bodyVertices[tri.a], b = bodyVertices[tri.b], c = bodyVertices[tri.c];
			Vec3 n = Cross(b - a, c - a) * outwardSign;
			float len = sqrtf(LengthSq(n));
			if (len < 1.0e-10f) continue;
			n = n / len;
			if (nearBoundary(a) || nearBoundary(b) || nearBoundary(c)) continue;
			Vec3 centroid = (a + b + c) * (1.0f / 3.0f);
			if (!rayCovered(centroid, n, stampId++)) continue;
			bool allNear = true;
			for (Vec3 q : { a, b, c })
			{
				if (!rayCovered(q, n, stampId++) && !nearCloth(q)) { allNear = false; break; }
			}
			if (allNear) outBodyTriangleCovered[t] = 1;
		}
	}
}

